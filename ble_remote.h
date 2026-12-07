#pragma once

#include <Arduino.h>
#include <NimBLEDevice.h>
#include <NimBLEHIDDevice.h>

// Стандартный HID Report Map:
// Report ID 1 = Keyboard (1 байт модификаторов + 6 байт клавиш)
// Report ID 2 = Mouse (buttons, dx, dy, wheel)
// Report ID 3 = Consumer Control (медиа: громкость, play/pause, треки)
static const uint8_t BLE_HID_REPORT_MAP[] = {
    // 1. Keyboard
    0x05, 0x01,       // Usage Page (Generic Desktop)
    0x09, 0x06,       // Usage (Keyboard)
    0xA1, 0x01,       // Collection (Application)
    0x85, 0x01,       //   Report ID (1)
    0x05, 0x07,       //   Usage Page (Key Codes)
    0x19, 0xE0,       //   Usage Minimum (224)
    0x29, 0xE7,       //   Usage Maximum (231)
    0x15, 0x00,       //   Logical Minimum (0)
    0x25, 0x01,       //   Logical Maximum (1)
    0x75, 0x01,       //   Report Size (1)
    0x95, 0x08,       //   Report Count (8)
    0x81, 0x02,       //   Input (Data, Variable, Absolute) - Modifier byte
    0x95, 0x01,       //   Report Count (1)
    0x75, 0x08,       //   Report Size (8)
    0x81, 0x01,       //   Input (Constant) - Reserved byte
    0x95, 0x06,       //   Report Count (6)
    0x75, 0x08,       //   Report Size (8)
    0x15, 0x00,       //   Logical Minimum (0)
    0x25, 0x65,       //   Logical Maximum (101)
    0x05, 0x07,       //   Usage Page (Key Codes)
    0x19, 0x00,       //   Usage Minimum (0)
    0x29, 0x65,       //   Usage Maximum (101)
    0x81, 0x00,       //   Input (Data, Array) - Key arrays (6 bytes)
    0xC0,             // End Collection

    // 2. Mouse (Buttons + X/Y + Wheel)
    0x05, 0x01,       // Usage Page (Generic Desktop)
    0x09, 0x02,       // Usage (Mouse)
    0xA1, 0x01,       // Collection (Application)
    0x09, 0x01,       //   Usage (Pointer)
    0xA1, 0x00,       //   Collection (Physical)
    0x85, 0x02,       //     Report ID (2)
    0x05, 0x09,       //     Usage Page (Button)
    0x19, 0x01,       //     Usage Minimum (1)
    0x29, 0x03,       //     Usage Maximum (3)
    0x15, 0x00,       //     Logical Minimum (0)
    0x25, 0x01,       //     Logical Maximum (1)
    0x95, 0x03,       //     Report Count (3)
    0x75, 0x01,       //     Report Size (1)
    0x81, 0x02,       //     Input (Data, Variable, Absolute)
    0x95, 0x01,       //     Report Count (1)
    0x75, 0x05,       //     Report Size (5)
    0x81, 0x01,       //     Input (Constant) - Padding
    0x05, 0x01,       //     Usage Page (Generic Desktop)
    0x09, 0x30,       //     Usage (X)
    0x09, 0x31,       //     Usage (Y)
    0x09, 0x38,       //     Usage (Wheel)
    0x15, 0x81,       //     Logical Minimum (-127)
    0x25, 0x7F,       //     Logical Maximum (127)
    0x75, 0x08,       //     Report Size (8)
    0x95, 0x03,       //     Report Count (3)
    0x81, 0x06,       //     Input (Data, Variable, Relative)
    0xC0,             //   End Collection
    0xC0,             // End Collection

    // 3. Consumer Control (Media keys)
    0x05, 0x0C,       // Usage Page (Consumer)
    0x09, 0x01,       // Usage (Consumer Control)
    0xA1, 0x01,       // Collection (Application)
    0x85, 0x03,       //   Report ID (3)
    0x15, 0x00,       //   Logical Minimum (0)
    0x26, 0xFF, 0x03, //   Logical Maximum (1023)
    0x19, 0x00,       //   Usage Minimum (0)
    0x2A, 0xFF, 0x03, //   Usage Maximum (1023)
    0x75, 0x10,       //   Report Size (16)
    0x95, 0x01,       //   Report Count (1)
    0x81, 0x00,       //   Input (Data, Array)
    0xC0              // End Collection
};

// HID Usage IDs (USB HID Keyboard)
static const uint8_t HID_KEY_DOWN_ARROW = 0x51;
static const uint8_t HID_KEY_UP_ARROW   = 0x52;
static const uint8_t HID_KEY_LEFT_ARROW = 0x50;
static const uint8_t HID_KEY_RIGHT_ARROW= 0x4F;

// Consumer Control Usage IDs
static const uint16_t HID_CONSUMER_VOL_UP   = 0x00E9;
static const uint16_t HID_CONSUMER_VOL_DOWN = 0x00EA;
static const uint16_t HID_CONSUMER_PLAY_PAU = 0x00CD;
static const uint16_t HID_CONSUMER_NEXT_TRK = 0x00B5;
static const uint16_t HID_CONSUMER_PREV_TRK = 0x00B6;

class BleRemoteServerCallbacks : public NimBLEServerCallbacks {
public:
    bool connected = false;

    void onConnect(NimBLEServer* pServer, NimBLEConnInfo& connInfo) override {
        connected = true;
    }

    void onDisconnect(NimBLEServer* pServer, NimBLEConnInfo& connInfo, int reason) override {
        connected = false;
        NimBLEDevice::startAdvertising();
    }
};

static NimBLEHIDDevice*      bleHid        = nullptr;
static NimBLECharacteristic* inputKbd      = nullptr;
static NimBLECharacteristic* inputMouse    = nullptr;
static NimBLECharacteristic* inputConsumer = nullptr;
static BleRemoteServerCallbacks bleCallbacks;
static bool bleRemoteActive = false;

bool bleRemoteIsConnected() {
    return bleRemoteActive && bleCallbacks.connected;
}

static bool bleInitialized = false;

void bleRemoteStop() {
    if (!bleRemoteActive) return;
    NimBLEDevice::stopAdvertising();
    NimBLEServer* pServer = NimBLEDevice::getServer();
    if (pServer) {
        for (auto connId : pServer->getPeerDevices()) {
            pServer->disconnect(connId);
        }
    }
    bleCallbacks.connected = false;
    bleRemoteActive = false;
}

bool bleRemoteBegin(const char* deviceName = "Cheatalka-BT") {
    if (bleRemoteActive) return true;

    if (!bleInitialized) {
        NimBLEDevice::init(deviceName);
        NimBLEDevice::setPower(ESP_PWR_LVL_P9);
        NimBLEDevice::setSecurityAuth(true, false, true);

        NimBLEServer* pServer = NimBLEDevice::createServer();
        pServer->setCallbacks(&bleCallbacks);

        bleHid = new NimBLEHIDDevice(pServer);
        inputKbd      = bleHid->getInputReport(1);
        inputMouse    = bleHid->getInputReport(2);
        inputConsumer = bleHid->getInputReport(3);

        bleHid->setManufacturer("Cheatalka");
        bleHid->setPnp(0x02, 0xE502, 0xA111, 0x0100);
        bleHid->setHidInfo(0x00, 0x01);
        bleHid->setReportMap((uint8_t*)BLE_HID_REPORT_MAP, sizeof(BLE_HID_REPORT_MAP));
        pServer->start();

        NimBLEAdvertising* pAdv = NimBLEDevice::getAdvertising();
        pAdv->setAppearance(HID_KEYBOARD);
        pAdv->addServiceUUID(bleHid->getHidService()->getUUID());
        pAdv->setName(deviceName);
        pAdv->enableScanResponse(true);
        bleInitialized = true;
    }

    NimBLEDevice::startAdvertising();
    bleRemoteActive = true;
    return true;
}

// --- Клавиши ---
void bleSendKey(uint8_t hidKey, uint8_t modifier = 0) {
    if (!bleRemoteIsConnected() || !inputKbd) return;
    uint8_t report[8] = {modifier, 0, hidKey, 0, 0, 0, 0, 0};
    inputKbd->setValue(report, sizeof(report));
    inputKbd->notify();
    delay(35);

    uint8_t release[8] = {0};
    inputKbd->setValue(release, sizeof(release));
    inputKbd->notify();
    delay(25);
}

// Листание ленты T
// Центрируем курсор перед свайпом, чтобы не упираться в верх/низ экрана




// --- Мышь и двойной тап (лайк) ---
void bleMouseMove(int8_t dx, int8_t dy, int8_t wheel = 0) {
    if (!bleRemoteIsConnected() || !inputMouse) return;
    uint8_t report[4] = {0, (uint8_t)dx, (uint8_t)dy, (uint8_t)wheel};
    inputMouse->setValue(report, sizeof(report));
    inputMouse->notify();
    delay(15);
}

void bleMouseClick(uint8_t btnMask = 0x01) {
    if (!bleRemoteIsConnected() || !inputMouse) return;
    uint8_t down[4] = {btnMask, 0, 0, 0};
    inputMouse->setValue(down, sizeof(down));
    inputMouse->notify();
    delay(45);

    uint8_t up[4] = {0, 0, 0, 0};
    inputMouse->setValue(up, sizeof(up));
    inputMouse->notify();
    delay(30);
}

// Двойной тап по экрану (лайк в TikTok)
// Центрируем курсор примерно в центр экрана
static void bleMoveToCenterApprox() {
    if (!bleRemoteIsConnected() || !inputMouse) return;

    // Уводим курсор в верхний левый угол без нажатия кнопки
    for (int i = 0; i < 4; i++) {
        uint8_t corner[4] = {0, (uint8_t)-120, (uint8_t)-120, 0};
        inputMouse->setValue(corner, sizeof(corner));
        inputMouse->notify();
        delay(5);
    }

    // Сдвигаем примерно к центру экрана
    uint8_t center[4] = {0, 60, 75, 0};
    inputMouse->setValue(center, sizeof(center));
    inputMouse->notify();
    delay(12);
}

// Более длинный свайп от центра с чуть более плавной/медленной скоростью
void bleQuickSwipeFromCenter(int8_t stepY, uint8_t steps = 6, uint8_t stepDelayMs = 11) {
    if (!bleRemoteIsConnected() || !inputMouse) return;

    bleMoveToCenterApprox();

    // Нажимаем ЛКМ в центре
    uint8_t down[4] = {0x01, 0, 0, 0};
    inputMouse->setValue(down, sizeof(down));
    inputMouse->notify();
    delay(10);

    // Двигаем курсор по вертикали с зажатой кнопкой
    for (uint8_t i = 0; i < steps; i++) {
        uint8_t move[4] = {0x01, 0, (uint8_t)stepY, 0};
        inputMouse->setValue(move, sizeof(move));
        inputMouse->notify();
        delay(stepDelayMs);
    }

    // Отпускаем ЛКМ
    uint8_t up[4] = {0x00, 0, 0, 0};
    inputMouse->setValue(up, sizeof(up));
    inputMouse->notify();
    delay(15);
}

// Следующее видео: длиннее и чуть медленнее вверх от центра
void bleTiktokNext() {
    bleQuickSwipeFromCenter(-15, 6, 11);
}

// Предыдущее видео: длиннее и чуть медленнее вниз от центра
void bleTiktokPrev() {
    bleQuickSwipeFromCenter(15, 4, 11);
}

// Двойной тап по центру экрана (лайк в TikTok)
void bleTiktokDoubleTap() {
    if (!bleRemoteIsConnected()) return;
    bleMoveToCenterApprox();
    bleMouseClick(0x01);
    delay(95);
    bleMouseClick(0x01);
}
// Свайп вверх/вниз через колесо прокрутки (на части Android/iOS срабатывает как скролл ленты)
void bleScrollWheel(int8_t wheelSteps) {
    if (!bleRemoteIsConnected() || !inputMouse) return;
    uint8_t report[4] = {0, 0, 0, (uint8_t)wheelSteps};
    inputMouse->setValue(report, sizeof(report));
    inputMouse->notify();
    delay(20);
}

// --- Медиа / громкость ---
void bleConsumerKey(uint16_t usageCode) {
    if (!bleRemoteIsConnected() || !inputConsumer) return;
    uint8_t press[2] = {(uint8_t)(usageCode & 0xFF), (uint8_t)((usageCode >> 8) & 0xFF)};
    inputConsumer->setValue(press, sizeof(press));
    inputConsumer->notify();
    delay(35);

    uint8_t release[2] = {0, 0};
    inputConsumer->setValue(release, sizeof(release));
    inputConsumer->notify();
    delay(25);
}

void bleVolUp()   { bleConsumerKey(HID_CONSUMER_VOL_UP); }
void bleVolDown() { bleConsumerKey(HID_CONSUMER_VOL_DOWN); }
void blePlayPause(){ bleConsumerKey(HID_CONSUMER_PLAY_PAU); }
void bleNextTrack(){ bleConsumerKey(HID_CONSUMER_NEXT_TRK); }
void blePrevTrack(){ bleConsumerKey(HID_CONSUMER_PREV_TRK); }