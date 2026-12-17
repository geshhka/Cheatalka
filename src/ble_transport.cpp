// ============================================================
//  ble_transport.cpp — BLE GATT transport (Nordic UART Service)
//
//  Implements the byte pipe declared in ble_transport.h on top of
//  NimBLE-Arduino. See the header comment for the threading model and the
//  security note: only the bytes of the existing TN protocol travel here
//  (addresses, BoC bytes, signature, hashes, status codes). Nothing secret
//  is added, and no frame payload is ever logged.
// ============================================================

#include "ble_transport.h"

#include <Arduino.h>
#include <NimBLEDevice.h>

// ------------------------------------------------------------
// Nordic UART Service UUIDs (well known, trivial for clients)
// ------------------------------------------------------------
static const char *NUS_SERVICE_UUID = "6e400000-b5a3-f393-e0a9-e50e24dcca9e";
static const char *NUS_TX_UUID      = "6e400003-b5a3-f393-e0a9-e50e24dcca9e";  // notify, board -> host
static const char *NUS_RX_UUID      = "6e400002-b5a3-f393-e0a9-e50e24dcca9e";  // write,   host -> board
static const char *BLE_DEVICE_NAME  = "ValetBoard";

// Request a large ATT MTU so a full TN frame fits in one notification. The
// central still negotiates the final value; chunking below honours whatever
// is actually agreed.
static const uint16_t BLE_PREFERRED_MTU = 512;

// ------------------------------------------------------------
// Ring buffers
//   RX: written by the NimBLE host task, read by the main loop  -> spinlock.
//   TX: written (fr_send) and read (flush) by the main loop     -> spinlock
//       kept anyway for safety; indices are uint16_t and the size is a power
//       of two so the classic "one slot wasted" full/empty rule applies.
//   RX is 8 KiB (not the 4 KiB in the brief) because the protocol allows a
//   SIGN_TX payload up to TON_BOC_MAX_LEN (4096), i.e. a 4105-byte frame;
//   4 KiB could not hold a single maximum-size frame.
// ------------------------------------------------------------
#define BLE_RX_RING_SIZE 8192
#define BLE_RX_RING_MASK (BLE_RX_RING_SIZE - 1)
#define BLE_TX_RING_SIZE 2048
#define BLE_TX_RING_MASK (BLE_TX_RING_SIZE - 1)

static uint8_t          s_rxBuf[BLE_RX_RING_SIZE];
static volatile uint16_t s_rxHead = 0;  // producer: NimBLE task
static volatile uint16_t s_rxTail = 0;  // consumer: main loop
static portMUX_TYPE      s_rxMux = portMUX_INITIALIZER_UNLOCKED;

static uint8_t          s_txBuf[BLE_TX_RING_SIZE];
static volatile uint16_t s_txHead = 0;  // producer: main loop (fr_send)
static volatile uint16_t s_txTail = 0;  // consumer: main loop (flush)
static portMUX_TYPE      s_txMux = portMUX_INITIALIZER_UNLOCKED;

static volatile bool     s_connected  = false;
static volatile bool     s_subscribed = false;
static volatile uint16_t s_attMtu     = 23;  // safe default until negotiated

static NimBLEServer *         s_server = nullptr;
static NimBLEService *        s_service = nullptr;
static NimBLECharacteristic * s_txChar = nullptr;
static NimBLECharacteristic * s_rxChar = nullptr;
static bool                   s_started = false;

// ------------------------------------------------------------
// RX ring (spinlock protected: cross-task)
// ------------------------------------------------------------
static void ble_rx_push(const uint8_t *data, uint16_t len) {
    if (data == nullptr || len == 0) return;
    portENTER_CRITICAL(&s_rxMux);
    uint16_t head = s_rxHead;
    uint16_t count = (uint16_t)(head - s_rxTail);
    uint16_t cap = (uint16_t)(BLE_RX_RING_SIZE - 1);
    uint16_t freeSpace = (uint16_t)(cap - count);
    if (len > freeSpace) len = freeSpace;  // overflow: keep what fits (stream resyncs)
    uint16_t idx = head & BLE_RX_RING_MASK;
    for (uint16_t i = 0; i < len; i++) {
        s_rxBuf[idx] = data[i];
        idx = (uint16_t)((idx + 1) & BLE_RX_RING_MASK);
    }
    s_rxHead = (uint16_t)(head + len);
    portEXIT_CRITICAL(&s_rxMux);
}

static bool ble_rx_pop(uint8_t *b) {
    portENTER_CRITICAL(&s_rxMux);
    if (s_rxHead == s_rxTail) {
        portEXIT_CRITICAL(&s_rxMux);
        return false;
    }
    *b = s_rxBuf[s_rxTail & BLE_RX_RING_MASK];
    s_rxTail = (uint16_t)(s_rxTail + 1);
    portEXIT_CRITICAL(&s_rxMux);
    return true;
}

// ------------------------------------------------------------
// TX ring
// ------------------------------------------------------------
static void ble_tx_clear() {
    portENTER_CRITICAL(&s_txMux);
    s_txTail = s_txHead;  // discard everything queued
    portEXIT_CRITICAL(&s_txMux);
}

// ------------------------------------------------------------
// GATT callbacks
// ------------------------------------------------------------
class BleTransportServerCallbacks : public NimBLEServerCallbacks {
public:
    void onConnect(NimBLEServer *pServer, NimBLEConnInfo &connInfo) override {
        s_connected = true;
        s_subscribed = false;
        // Advertise only while nobody is connected.
        NimBLEDevice::stopAdvertising();
    }

    void onDisconnect(NimBLEServer *pServer, NimBLEConnInfo &connInfo, int reason) override {
        s_connected = false;
        s_subscribed = false;
        ble_tx_clear();  // pending frames cannot be delivered any more
        // Resume advertising for the next central.
        NimBLEDevice::startAdvertising();
    }

    void onMTUChange(uint16_t MTU, NimBLEConnInfo &connInfo) override {
        s_attMtu = MTU;
    }
};
static BleTransportServerCallbacks s_serverCallbacks;

class BleTransportTxCallbacks : public NimBLECharacteristicCallbacks {
public:
    // subValue bit0 = notifications enabled, bit1 = indications enabled.
    void onSubscribe(NimBLECharacteristic *pCharacteristic, NimBLEConnInfo &connInfo,
                     uint16_t subValue) override {
        s_subscribed = (subValue & 0x0001) != 0;
        if (!s_subscribed) {
            ble_tx_clear();  // will not be delivered; drop queued frames
        }
    }
};
static BleTransportTxCallbacks s_txCallbacks;

class BleTransportRxCallbacks : public NimBLECharacteristicCallbacks {
public:
    // Runs on the NimBLE host task. Only enqueue bytes; the TN frame parser
    // (fr_feed) is NOT thread-safe and is drained on the main loop instead.
    void onWrite(NimBLECharacteristic *pCharacteristic, NimBLEConnInfo &connInfo) override {
        NimBLEAttValue v = pCharacteristic->getValue();  // deep copy, safe to read
        const uint8_t *data = v.data();
        uint16_t len = (uint16_t)v.size();
        if (data != nullptr && len > 0) {
            ble_rx_push(data, len);
        }
    }
};
static BleTransportRxCallbacks s_rxCallbacks;

// ------------------------------------------------------------
// Public API
// ------------------------------------------------------------
bool ble_transport_begin() {
    if (s_started) return true;

    if (!NimBLEDevice::init(BLE_DEVICE_NAME)) {
        return false;
    }
    // Ask for a large MTU (negotiated down to min(central request, this)).
    NimBLEDevice::setMTU(BLE_PREFERRED_MTU);

    s_server = NimBLEDevice::createServer();
    if (s_server == nullptr) return false;
    s_server->setCallbacks(&s_serverCallbacks);

    s_service = s_server->createService(NUS_SERVICE_UUID);
    if (s_service == nullptr) return false;

    // TX: board -> host, notify. The 0x2902 CCCD is created automatically by
    // the NimBLE host for NOTIFY characteristics (do not add one manually).
    s_txChar = s_service->createCharacteristic(NUS_TX_UUID, NIMBLE_PROPERTY::NOTIFY, 512);
    if (s_txChar != nullptr) s_txChar->setCallbacks(&s_txCallbacks);

    // RX: host -> board, write with and without response.
    s_rxChar = s_service->createCharacteristic(NUS_RX_UUID,
                                               NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR, 512);
    if (s_rxChar != nullptr) s_rxChar->setCallbacks(&s_rxCallbacks);

    // Configure advertising. startAdvertising() also brings up the GATT server
    // and registers the service/characteristics, so no explicit start() here.
    NimBLEAdvertising *pAdv = NimBLEDevice::getAdvertising();
    pAdv->setName(BLE_DEVICE_NAME);
    pAdv->addServiceUUID(s_service->getUUID());
    pAdv->enableScanResponse(true);

    s_started = true;
    return NimBLEDevice::startAdvertising();
}

void ble_transport_enqueue_tx(const uint8_t *data, uint16_t len) {
    if (!s_started || data == nullptr || len == 0) return;
    // Only queue when there is somewhere to deliver it.
    if (!s_connected || !s_subscribed) return;

    portENTER_CRITICAL(&s_txMux);
    uint16_t head = s_txHead;
    uint16_t count = (uint16_t)(head - s_txTail);
    uint16_t cap = (uint16_t)(BLE_TX_RING_SIZE - 1);
    uint16_t freeSpace = (uint16_t)(cap - count);
    if (len > freeSpace) len = freeSpace;  // overflow: drop (Serial already has it)
    uint16_t idx = head & BLE_TX_RING_MASK;
    for (uint16_t i = 0; i < len; i++) {
        s_txBuf[idx] = data[i];
        idx = (uint16_t)((idx + 1) & BLE_TX_RING_MASK);
    }
    s_txHead = (uint16_t)(head + len);
    portEXIT_CRITICAL(&s_txMux);
}

// Flush queued frames as notifications, chunked to the negotiated MTU.
// Runs on the main loop. Stops early if the controller cannot accept more
// (leaves the remainder queued for the next poll) — no data is lost.
static void ble_tx_flush() {
    if (!s_connected || !s_subscribed || s_txChar == nullptr) {
        ble_tx_clear();
        return;
    }

    uint16_t mtu = s_attMtu;
    uint16_t chunkMax = (mtu >= 23) ? (uint16_t)(mtu - 3) : 20;
    if (chunkMax > 512) chunkMax = 512;

    uint8_t chunk[512];
    for (;;) {
        uint16_t count;
        portENTER_CRITICAL(&s_txMux);
        count = (uint16_t)(s_txHead - s_txTail);
        portEXIT_CRITICAL(&s_txMux);
        if (count == 0) break;

        uint16_t n = (count < chunkMax) ? count : chunkMax;

        // Peek n bytes (do not advance yet).
        uint16_t idx;
        portENTER_CRITICAL(&s_txMux);
        idx = s_txTail & BLE_TX_RING_MASK;
        for (uint16_t i = 0; i < n; i++) {
            chunk[i] = s_txBuf[idx];
            idx = (uint16_t)((idx + 1) & BLE_TX_RING_MASK);
        }
        portEXIT_CRITICAL(&s_txMux);

        // Send outside the spinlock.
        if (!s_txChar->notify(chunk, n)) {
            break;  // controller busy; retry next poll, remainder stays queued
        }

        portENTER_CRITICAL(&s_txMux);
        s_txTail = (uint16_t)(s_txTail + n);  // commit only after a successful send
        portEXIT_CRITICAL(&s_txMux);
    }
}

void ble_transport_poll(ble_transport_rx_cb sink, unsigned long now_ms) {
    if (!s_started) return;

    // 1) Drain received bytes into the TN frame parser (main-loop task only).
    uint8_t b;
    while (ble_rx_pop(&b)) {
        if (sink != nullptr) sink(b, now_ms);
    }

    // 2) Flush any board -> host frames.
    ble_tx_flush();
}

bool ble_transport_connected() {
    return s_connected;
}

bool ble_transport_subscribed() {
    return s_connected && s_subscribed;
}