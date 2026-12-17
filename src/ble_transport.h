// ============================================================
//  ble_transport.h — BLE GATT transport for the TN frame protocol
//
//  Carries the EXACT same frame format as the USB CDC serial transport
//  ('T','N', ver=1, cmd, id, len u16 LE, payload, CRC16-CCITT-FALSE) over
//  the Nordic UART Service (NUS), so a phone app can PING / GET_ADDRESS /
//  SIGN_TX over Bluetooth.
//
//  This is a pure byte pipe: it adds NO new commands and NEVER confirms or
//  signs remotely. The physical hold-on-OK review on the device is untouched
//  — a SIGN_TX frame still drives the same on-device confirmation flow as a
//  SIGN_TX frame arriving over serial.
//
//  Threading model:
//   - The NimBLE host task writes received bytes into a ring buffer (RX).
//   - The main loop drains that ring and feeds the (non thread-safe) TN frame
//     parser byte-by-byte via the sink callback. The frame parser is NEVER
//     called from the NimBLE callback.
//   - Outgoing frames are queued by fr_send() and flushed as notifications
//     from the main loop, only while a central is connected AND subscribed.
// ============================================================
#pragma once

#include <stdint.h>

// Initialise the NimBLE host + GATT server (Nordic UART Service) and start
// advertising as "ValetBoard". Call once from setup(). Idempotent.
// Returns true on success, false if the BLE stack could not be started.
bool ble_transport_begin();

// Queue one COMPLETE TN frame (magic .. crc, exactly the bytes written to
// Serial) for BLE notification. Called from fr_send(). The data is copied,
// the caller retains ownership. No-op (safe) when BLE is not up, no central
// is connected, or the central is not subscribed. Never blocks.
void ble_transport_enqueue_tx(const uint8_t *data, uint16_t len);

// Per-byte sink used to drain the BLE receive ring on the main loop.
// Must not block; it is invoked once per received byte and is where the TN
// frame parser (fr_feed) is fed from the Bluetooth side.
typedef void (*ble_transport_rx_cb)(uint8_t byte, unsigned long now_ms);

// Main-loop service. Drains received BLE bytes into `sink` (one call per
// byte) and flushes queued notifications (only while a central is connected
// and subscribed to the TX characteristic). Call from loop().
void ble_transport_poll(ble_transport_rx_cb sink, unsigned long now_ms);

// True while a BLE central is connected to the GATT server.
bool ble_transport_connected();

// True while the connected central has notifications enabled on the TX
// characteristic (i.e. it will actually receive board->host frames).
bool ble_transport_subscribed();