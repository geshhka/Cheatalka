// nrf24.h — спектр + сниффер + CW джаммер 2.4 ГГц (порт Bruce)
// Платформа: ESP32-C3 SuperMini (RISC-V)
// RF24 (TMRh20) >= 1.1.7
//
// Распиновка:
//   NRF24 CE   = GPIO1
//   NRF24 CSN  = GPIO10
//   NRF24 SCK  = GPIO4
//   NRF24 MISO = GPIO5
//   NRF24 MOSI = GPIO20
//   CC1101 CSN = GPIO2
//   ESP UART0 TX -> CH9329 RX = GPIO21; ESP RX отключён
//   BACK       = GPIO3
//   OLED SDA   = GPIO6, SCL = GPIO7

#ifndef NRF24_H
#define NRF24_H

#include <SPI.h>
#include <RF24.h>
#include <string.h>

// Extern from main .ino
extern U8G2_SSD1306_128X64_NONAME_F_HW_I2C u8g2;

// ---- Пины SPI-шины NRF24 (ESP32-C3, кастомные) ----
#define NRF_SCK_PIN       4
#define NRF_MISO_PIN      5
#define NRF_MOSI_PIN      20
#define NRF_CE_PIN        1
#define NRF_CSN_PIN       10

bool radioSpiStarted = false;

void radioSpiInit() {
    pinMode(NRF_CSN_PIN, OUTPUT);
    digitalWrite(NRF_CSN_PIN, HIGH);
    pinMode(CC1101_CSN, OUTPUT);
    digitalWrite(CC1101_CSN, HIGH);
    pinMode(NRF_CE_PIN, OUTPUT);
    digitalWrite(NRF_CE_PIN, LOW);

    if (!radioSpiStarted) {
#if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
        radioSpiStarted = SPI.begin(NRF_SCK_PIN, NRF_MISO_PIN, NRF_MOSI_PIN, -1);
#else
        SPI.begin(NRF_SCK_PIN, NRF_MISO_PIN, NRF_MOSI_PIN, -1);
        radioSpiStarted = true;
#endif
    }
}

#define NRF_CHANNELS      126
#define NRF_BAR_MAX       54

RF24 nrfRadio(NRF_CE_PIN, NRF_CSN_PIN, 1000000);

bool     nrfReady    = false;
bool     nrfJamError = false;
uint8_t  nrfLevel[NRF_CHANNELS];
uint8_t  nrfLevelHistory[NRF_CHANNELS][64];  // 64 строк истории для водопада
uint8_t  nrfMaxCh    = 0;
uint32_t nrfSweeps   = 0;
int      nrfMenuIdx  = 0;

// ===== КАНАЛЫ BRUCE (точные копии) =====

// Test channels
static const uint8_t jamTestChannels[] = {
    50, 52, 54, 56, 58, 60, 62, 64, 66, 68, 70, 72, 74, 76, 78, 80,
    2,  4,  6,  8, 10, 12, 14, 16, 18, 20, 22, 24, 26, 28, 30, 32,
    34, 36, 38, 40, 42, 44, 46, 48
};
#define JAM_TEST_COUNT 44

// WiFi channels (центры каналов 1-14)
static const uint8_t jamWifiChannels[] = {
    2, 7, 12, 17, 22, 27, 32, 37, 42, 47, 52, 57, 62, 67, 72, 77
};
#define JAM_WIFI_COUNT 16

// BLE channels (40 каналов: 0-39 = RF 2-41)
static const uint8_t jamBleChannels[] = {
    2,  3,  4,  5,  6,  7,  8,  9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21,
    22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41
};
#define JAM_BLE_COUNT 40

// BLE Advertising priority (сначала 37,38,39 - advertising)
static const uint8_t jamBleAdvPriority[] = {37, 38, 39, 1, 2, 3, 25, 26, 27, 79, 80, 81};
#define JAM_BLE_ADV_PRI_COUNT 12

// Bluetooth Classic (79 каналов: 1-79 = RF 2-80)
static const uint8_t jamBtClassicChannels[] = {
    2,  3,  4,  5,  6,  7,  8,  9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21,
    22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41,
    42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61,
    62, 63, 64, 65, 66, 67, 68, 69, 70, 71, 72, 73, 74, 75, 76, 77, 78, 79, 80
};
#define JAM_BT_CLASSIC_COUNT 79

// USB Wireless (Logitech и др.)
static const uint8_t jamUsbChannels[] = {
    32, 34, 36, 38, 40, 42, 44, 46, 48, 50, 52, 54, 56, 58, 60, 62, 64, 66, 68, 70
};
#define JAM_USB_COUNT 20

// Video Stream (FPV)
static const uint8_t jamVideoChannels[] = {
    60, 62, 64, 66, 68, 70, 72, 74, 76, 78, 80, 82, 84, 86, 88, 90, 92,
    94, 96, 98, 100, 102, 104, 106, 108, 110, 112, 114, 116, 118, 120, 122, 124
};
#define JAM_VIDEO_COUNT 32

// RC channels
static const uint8_t jamRcChannels[] = {1, 3, 5, 7, 9, 11, 13, 15, 17, 19, 21, 23, 25, 27, 29, 31, 33, 35, 37, 39};
#define JAM_RC_COUNT 20

// Zigbee channels (11-26, по 3 на канал)
static const uint8_t jamZigbeeChannels[] = {
    4,  5,  6,  // ch11
    9, 10, 11,  // ch12
    14, 15, 16, // ch13
    19, 20, 21, // ch14
    24, 25, 26, // ch15
    29, 30, 31, // ch16
    34, 35, 36, // ch17
    39, 40, 41, // ch18
    44, 45, 46, // ch19
    49, 50, 51, // ch20
    54, 55, 56, // ch21
    59, 60, 61, // ch22
    64, 65, 66, // ch23
    69, 70, 71, // ch24
    74, 75, 76, // ch25
    79, 80, 81  // ch26
};
#define JAM_ZIGBEE_COUNT 48

// Full spectrum
#define JAM_FULL_MAX_CH 124

// ==================== РЕЖИМЫ DJAMMERA (порядок как у Bruce) ====================
#define NRF_JAM_MODE_TEST          0   // Test
#define NRF_JAM_MODE_WIFI          1   // WiFi
#define NRF_JAM_MODE_BLE           2   // BLE
#define NRF_JAM_MODE_BLE_ADV_PRI   3   // BLE Adv Priority
#define NRF_JAM_MODE_BT_CLASSIC    4   // Bluetooth Classic — ГЛАВНЫЙ для наушников
#define NRF_JAM_MODE_USB           5   // USB Wireless
#define NRF_JAM_MODE_VIDEO         6   // Video Stream
#define NRF_JAM_MODE_RC            7   // RC
#define NRF_JAM_MODE_ZIGBEE        8   // Zigbee
#define NRF_JAM_MODE_FULL          9   // Full
#define NRF_JAM_MODE_COUNT         10

bool     nrfJamActive      = false;
bool     nrfJamFixed       = false;
uint8_t  nrfJamMode        = NRF_JAM_MODE_BT_CLASSIC;
uint8_t  nrfJamChannel     = 0;
uint32_t nrfJamLastHop     = 0;
uint32_t nrfJamLastScan    = 0;
uint32_t nrfJamPackets     = 0;
uint8_t  nrfReactiveTarget = 26;
uint8_t  nrfHopIndex       = 0;
bool     nrfFhssMode       = false;
bool     nrfNeedReshuffle  = true;
uint8_t  nrfShuffledIdx[125];

// forward declarations
void nrfJamStop();
void nrfJamStopCW();

const char* nrfJamModeName(uint8_t m) {
    switch (m) {
        case NRF_JAM_MODE_TEST:          return "Test";
        case NRF_JAM_MODE_WIFI:          return "WiFi";
        case NRF_JAM_MODE_BLE:           return "BLE";
        case NRF_JAM_MODE_BLE_ADV_PRI:   return "BLE Adv";
        case NRF_JAM_MODE_BT_CLASSIC:    return "BT Classic";
        case NRF_JAM_MODE_USB:           return "USB";
        case NRF_JAM_MODE_VIDEO:         return "Video";
        case NRF_JAM_MODE_RC:            return "RC";
        case NRF_JAM_MODE_ZIGBEE:        return "Zigbee";
        case NRF_JAM_MODE_FULL:          return "Full";
    }
    return "?";
}

uint8_t nrfReadRegisterRaw(uint8_t reg) {
    digitalWrite(CC1101_CSN, HIGH);
    digitalWrite(NRF_CE_PIN, LOW);
    digitalWrite(NRF_CSN_PIN, LOW);
    SPI.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
    SPI.transfer(reg & 0x1F);
    uint8_t value = SPI.transfer(0xFF);
    SPI.endTransaction();
    digitalWrite(NRF_CSN_PIN, HIGH);
    return value;
}

// ==================== SPECTRUM ====================
bool nrfInit() {
    if (nrfReady) return true;

    static uint32_t lastInitAttempt = 0;
    static bool hasTriedInit = false;
    if (hasTriedInit && millis() - lastInitAttempt < 1000) return false;
    hasTriedInit = true;
    lastInitAttempt = millis();

    radioSpiInit();
    if (!radioSpiStarted) {
        Serial.println(F("[NRF24] SPI bus initialization failed"));
        return false;
    }
    delay(5);

    if (!nrfRadio.begin(&SPI)) {
        digitalWrite(NRF_CE_PIN, LOW);
        Serial.printf("[NRF24] init failed (SETUP_AW=0x%02X CONFIG=0x%02X STATUS=0x%02X)\n",
                      nrfReadRegisterRaw(0x03),
                      nrfReadRegisterRaw(0x00),
                      nrfReadRegisterRaw(0x07));
        return false;
    }
    if (!nrfRadio.isChipConnected()) {
        digitalWrite(NRF_CE_PIN, LOW);
        Serial.println(F("[NRF24] NOT FOUND on SPI (check MISO/MOSI/CS)"));
        return false;
    }
    Serial.println(F("[NRF24] chip OK"));
    
    nrfRadio.setAutoAck(false);
    nrfRadio.disableCRC();
    nrfRadio.setRetries(0, 0);
    nrfRadio.setAddressWidth(5);
    nrfRadio.setPayloadSize(2);
    nrfRadio.setDataRate(RF24_2MBPS);
    nrfRadio.setPALevel(RF24_PA_MIN);
    
    memset(nrfLevel, 0, sizeof(nrfLevel));
    nrfReady = true;
    return true;
}

void nrfShutdown() {
    nrfJamActive = false;
    nrfJamFixed = false;
    if (!nrfReady) return;
    nrfRadio.stopConstCarrier();
    nrfRadio.stopListening();
    nrfRadio.powerDown();
    digitalWrite(NRF_CE_PIN, LOW);
    nrfReady = false;
}

void nrfResetLevels() {
    memset(nrfLevel, 0, sizeof(nrfLevel));
    memset(nrfLevelHistory, 0, sizeof(nrfLevelHistory));
    nrfMaxCh = 0;
}

void nrfSweep() {
    // RPD «залипает» в HIGH, если не выходить из RX. Поэтому для каждого канала
    // заново включаем приём: stopListening() сбрасывает защёлку RPD.
    for (uint8_t ch = 0; ch < NRF_CHANNELS; ch++) {
        nrfRadio.stopListening();
        nrfRadio.setChannel(ch);
        nrfRadio.startListening();
        delayMicroseconds(300);              // RPD валиден через ~170 мкс
        uint16_t target = nrfRadio.testRPD() ? 64 : 0;
        uint8_t val = (nrfLevel[ch] * 3 + target) / 4;
        // сдвиг истории вверх
        for (int y = 63; y > 0; y--) nrfLevelHistory[ch][y] = nrfLevelHistory[ch][y-1];
        nrfLevelHistory[ch][0] = val;
        nrfLevel[ch] = val;
        if ((ch % 20) == 0) delay(0);
    }
    nrfRadio.stopListening();
    nrfSweeps++;
    uint8_t best = 0;
    for (uint8_t ch = 1; ch < NRF_CHANNELS; ch++)
        if (nrfLevel[ch] > nrfLevel[best]) best = ch;
    nrfMaxCh = best;
}

void nrfDraw() {
    u8g2.firstPage();
    do {
        u8g2.setFont(u8g2_font_5x7_tf);
        u8g2.setCursor(0, 7);
        u8g2.print(F("2.4G PK:"));
        u8g2.print(2400 + nrfMaxCh);
        u8g2.print(F("MHz"));

        for (uint8_t ch = 0; ch < NRF_CHANNELS; ch++) {
            int x = ch * 128 / NRF_CHANNELS;
            int x2 = (ch + 1) * 128 / NRF_CHANNELS - 1;
            if (x2 < x) x2 = x;
            int height = nrfLevel[ch] * 46 / 64;
            if (height > 0) u8g2.drawBox(x, 62 - height, x2 - x + 1, height);
        }

        const uint8_t wifiCh[3] = {12, 37, 62};
        const uint8_t bleCh[3]  = { 2, 26, 80};
        for (uint8_t i = 0; i < 3; i++)
            u8g2.drawBox(wifiCh[i] * 128 / NRF_CHANNELS, 10, 2, 2);
        for (uint8_t i = 0; i < 3; i++)
            u8g2.drawBox(bleCh[i] * 128 / NRF_CHANNELS, 12, 2, 2);
    } while (u8g2.nextPage());
}

bool nrfSpectrumTick() {
    if (!nrfInit()) return false;
    if (!nrfRadio.isChipConnected()) return false;
    nrfSweep();
    nrfDraw();
    return true;
}

// ==================== SNIFFER ====================
struct NrfSniffCh { uint16_t packets; unsigned long lastSeen; };
NrfSniffCh nrfSniffCh[NRF_CHANNELS];
bool       nrfSnifferActive = false;

void nrfSnifferReset() { memset(nrfSniffCh, 0, sizeof(nrfSniffCh)); }

bool nrfSnifferTick() {
    if (!nrfReady && !nrfInit()) return false;
    if (!nrfRadio.isChipConnected()) return false;
    nrfRadio.powerUp();
    delay(2);
    nrfRadio.startListening();
    uint32_t now = millis();
    for (uint8_t ch = 0; ch < NRF_CHANNELS; ch++) {
        nrfRadio.setChannel(ch);
        delayMicroseconds(200);
        if (nrfRadio.testRPD()) {
            if (nrfSniffCh[ch].packets < 65000) nrfSniffCh[ch].packets++;
            nrfSniffCh[ch].lastSeen = now;
        }
        if ((ch % 20) == 0) delay(0);
    }
    nrfRadio.stopListening();
    return true;
}

uint8_t nrfSnifferBusiestCh() {
    uint8_t best = 0xFF;
    uint16_t bestCnt = 0;
    for (uint8_t ch = 0; ch < NRF_CHANNELS; ch++) {
        if (nrfSniffCh[ch].packets > bestCnt) {
            bestCnt = nrfSniffCh[ch].packets;
            best = ch;
        }
    }
    return best;
}

void nrfDrawSniffer() {
    u8g2.firstPage();
    do {
        u8g2.setFont(u8g2_font_6x10_tf);
        u8g2.setCursor(0, 8);
        u8g2.print(F("SNIFFER 2.4G"));

        uint16_t counts[NRF_CHANNELS];
        for (int i = 0; i < NRF_CHANNELS; i++) counts[i] = nrfSniffCh[i].packets;

        u8g2.setFont(u8g2_font_5x7_tf);
        for (int i = 0; i < 3; i++) {
            uint8_t bestCh = 0;
            uint16_t bestCnt = 0;
            for (int ch = 0; ch < NRF_CHANNELS; ch++) {
                if (counts[ch] > bestCnt) { bestCnt = counts[ch]; bestCh = ch; }
            }
            if (bestCnt == 0) break;
            counts[bestCh] = 0;
            u8g2.setCursor(0, 20 + i * 10);
            u8g2.print(F("ch"));
            u8g2.print(bestCh);
            u8g2.print(F(" "));
            u8g2.print(2400 + bestCh);
            u8g2.print(F("M "));
            u8g2.print(bestCnt);
            u8g2.print(F("p"));
        }

        uint8_t busy = nrfSnifferBusiestCh();
        u8g2.setFont(u8g2_font_6x10_tf);
        u8g2.setCursor(0, 50);
        if (busy != 0xFF) {
            u8g2.print(F("BEST: ch"));
            u8g2.print(busy);
            u8g2.print(F(" "));
            u8g2.print(2400 + busy);
            u8g2.print(F("M"));
        } else {
            u8g2.print(F("no activity"));
        }

        u8g2.setFont(u8g2_font_5x8_t_cyrillic);
        u8g2.setCursor(0, 60);
        u8g2.print(F("Ent:follow-jam"));
        u8g2.setCursor(0, 64);
        u8g2.print(F("Lng:reset Back:menu"));
    } while (u8g2.nextPage());
}

// ==================== JAMMER CW MODE — ТОЧНЫЙ ПОРТ BRUCE ====================
// 1. startConstCarrier() ОДИН РАЗ при старте
// 2. В ISR ТОЛЬКО setChannel() — мгновенная перестройка PLL
// 3. Никаких stopConstCarrier/powerDown между хопами!

bool nrfJamInitCW(uint8_t startChannel) {
    // Полный сброс и инициализация для CW режима
    nrfRadio.stopListening();
    nrfRadio.stopConstCarrier();
    nrfRadio.powerDown();
    digitalWrite(NRF_CE_PIN, LOW);
    delay(2);
    
    nrfRadio.powerUp();
    delay(6);
    
    nrfRadio.setAutoAck(false);
    nrfRadio.setRetries(0, 0);
    nrfRadio.disableCRC();
    nrfRadio.setAddressWidth(5);
    nrfRadio.setPayloadSize(2);
    
    // Для CW на плате без антенны — 2MBPS (широкий пик, лучше для глушения)
    nrfRadio.setDataRate(RF24_2MBPS);
    
    nrfRadio.setPALevel(RF24_PA_MAX);
    
    // Запускаем CW ОДИН РАЗ на стартовом канале
    nrfRadio.startConstCarrier(RF24_PA_MAX, startChannel);
    delay(2);
    
    if (!nrfRadio.isChipConnected()) {
        nrfJamError = true;
        nrfRadio.stopConstCarrier();
        digitalWrite(NRF_CE_PIN, LOW);
        return false;
    }
    nrfJamError = false;
    return true;
}

void nrfJamStopCW() {
    nrfRadio.stopConstCarrier();
    delay(1);
    nrfRadio.powerDown();
    digitalWrite(NRF_CE_PIN, LOW);
}

// Перемешивание массива индексов (Fisher-Yates) — как у Bruce
static void nrfShuffleChannels(uint8_t *arr, size_t count) {
    for (size_t i = count - 1; i > 0; i--) {
        size_t j = esp_random() % (i + 1);
        uint8_t tmp = arr[i];
        arr[i] = arr[j];
        arr[j] = tmp;
    }
}

// Получить массив каналов и его размер для текущего режима (структура как у Bruce)
struct JamMode {
    const char* name;
    const uint8_t* channels;
    size_t count;
};

void nrfGetJamMode(uint8_t mode, JamMode& out) {
    static const JamMode modes[] = {
        {"Test",        jamTestChannels,        JAM_TEST_COUNT},
        {"WiFi",        jamWifiChannels,        JAM_WIFI_COUNT},
        {"BLE",         jamBleChannels,         JAM_BLE_COUNT},
        {"BLE Adv",     jamBleAdvPriority,      JAM_BLE_ADV_PRI_COUNT},
        {"BT Classic",  jamBtClassicChannels,   JAM_BT_CLASSIC_COUNT},
        {"USB",         jamUsbChannels,         JAM_USB_COUNT},
        {"Video",       jamVideoChannels,       JAM_VIDEO_COUNT},
        {"RC",          jamRcChannels,          JAM_RC_COUNT},
        {"Zigbee",      jamZigbeeChannels,      JAM_ZIGBEE_COUNT},
        {"Full",        nullptr,                125}
    };
    if (mode < NRF_JAM_MODE_COUNT) {
        out = modes[mode];
    } else {
        out = modes[NRF_JAM_MODE_BT_CLASSIC];
    }
}

// ==================== FAST HOPPING (Bruce style) ====================
// Carrier started ONCE with startConstCarrier(), then only setChannel() called.
// Hopping as fast as possible in main loop - no timer interval.

uint8_t nrfJamChannelAt(const JamMode& jm, uint8_t index) {
    // In Full mode channels are sequential 0..124
    return jm.channels ? jm.channels[index] : index;
}

void nrfJamHop() {
    JamMode jm;
    nrfGetJamMode(nrfJamMode, jm);
    if (jm.count == 0 || jm.count > 125) return;

    if (nrfFhssMode && nrfNeedReshuffle) {
        nrfShuffleChannels(nrfShuffledIdx, jm.count);
        nrfNeedReshuffle = false;
        nrfHopIndex = 0;
    }

    uint8_t index = nrfFhssMode ? nrfShuffledIdx[nrfHopIndex] : nrfHopIndex;
    nrfJamChannel = nrfJamChannelAt(jm, index);
    nrfRadio.setChannel(nrfJamChannel);
    nrfJamPackets++;

    nrfHopIndex++;
    if (nrfHopIndex >= jm.count) {
        nrfHopIndex = 0;
        if (nrfFhssMode) nrfNeedReshuffle = true;
    }
}

// ==================== JAMMER START/STOP ====================
bool nrfJamStart(uint8_t mode) {
    if (mode >= NRF_JAM_MODE_COUNT) return false;
    if (nrfJamActive) {
        if (mode == nrfJamMode) return true;
        nrfJamStop();
    }
    if (!nrfInit()) return false;
    if (!nrfRadio.isChipConnected()) { nrfJamError = true; return false; }

    nrfJamMode        = mode;
    nrfJamFixed       = false;
    nrfJamPackets     = 0;
    nrfJamLastScan    = 0;
    nrfJamError       = false;
    nrfHopIndex       = 0;
    nrfNeedReshuffle  = true;
    nrfFhssMode       = false;

    JamMode jm;
    nrfGetJamMode(mode, jm);

    if (jm.count == 0 || jm.count > 125) return false;
    for (uint8_t i = 0; i < jm.count; i++) nrfShuffledIdx[i] = i;

    // Инициализация CW как у Bruce - запускаем несущую один раз
    uint8_t firstChannel = nrfJamChannelAt(jm, 0);
    if (!nrfJamInitCW(firstChannel)) return false;

    nrfJamActive    = true;
    nrfJamChannel   = firstChannel;
    return true;
}

void nrfJamStop() {
    // Вызываем stop даже после потери связи: CE обязан вернуться в LOW.
    nrfJamActive = false;
    nrfJamFixed = false;
    if (nrfReady) nrfJamStopCW();
    else digitalWrite(NRF_CE_PIN, LOW);
}

void nrfJamSetMode(uint8_t mode) {
    if (mode >= NRF_JAM_MODE_COUNT) return;
    if (mode == nrfJamMode && nrfJamActive) return;
    nrfJamStop();
    nrfJamStart(mode);
}

// ==================== JAM TICK (Bruce style - tight loop) ====================
void nrfJamTick() {
    if (!nrfJamActive) return;

    // Быстрые хопы в основном цикле - максимальная скорость
    // Ограничиваем до 16 хопов за тик чтобы не блокировать UI
    for (uint8_t h = 0; h < 16 && nrfJamActive && !nrfJamFixed; h++) {
        nrfJamHop();
    }

    static uint32_t lastCheck = 0;
    uint32_t nowMs = millis();
    if (nowMs - lastCheck > 500) {
        lastCheck = nowMs;
        if (!nrfRadio.isChipConnected()) {
            nrfJamError = true;
            nrfJamStopCW();
            nrfJamActive = false;
            nrfReady = false;
        }
    }

    // В фиксированном режиме держим канал
    if (nrfJamFixed) {
        nrfRadio.setChannel(nrfJamChannel);
    }
}

// ==================== JAM DRAW ====================
void nrfDrawJamming() {
    u8g2.firstPage();
    do {
        u8g2.setFont(u8g2_font_9x15_t_cyrillic);
        u8g2.setCursor(0, 14);
        if (nrfJamError) u8g2.print(F("JAM ERR"));
        else {
            u8g2.print(F("JAM "));
            u8g2.print(nrfJamModeName(nrfJamMode));
        }

        u8g2.setFont(u8g2_font_6x12_t_cyrillic);
        u8g2.setCursor(0, 30);
        if (nrfJamError) {
            u8g2.print(F("NRF24 lost!"));
        } else {
            u8g2.print(F("ch:"));
            u8g2.print(nrfJamChannel);
            u8g2.print(F(" "));
            u8g2.print(2400 + nrfJamChannel);
            u8g2.print(F("MHz"));
        }

        u8g2.setCursor(0, 44);
        if (nrfJamError) {
            u8g2.print(F("check 3.3V+cap"));
        } else {
            JamMode jm;
            nrfGetJamMode(nrfJamMode, jm);
            u8g2.print(F("ch:"));
            u8g2.print(jm.count);
            u8g2.print(nrfFhssMode ? F(" FHSS") : F(" SEQ"));
            u8g2.print(F(" @4kHz"));
        }

        // Индикатор активности
        uint32_t t = millis();
        int bar = (t / 30) % 60;
        u8g2.drawBox(0, 50, bar, 3);
        u8g2.drawBox(122 - bar, 50, bar, 3);

        u8g2.setFont(u8g2_font_5x8_t_cyrillic);
        u8g2.setCursor(0, 63);
        u8g2.print(F("Ent:mode Sel:FHSS Back:menu"));
    } while (u8g2.nextPage());
}

// ==================== NRF MENU ====================
const char* const nrfSubMenu[] = {"Spectrum", "Sniffer", "Jammer", "Locator"};
const int nrfSubMenuCount = 4;

// ==================== 2.4 GHz PROMISCUOUS PACKET SNIFFER ====================
uint8_t  nrfPktChannel = 2;
bool     nrfPkt2M = true;
uint32_t nrfPktTotal = 0;
uint8_t  nrfPktLast[16];
uint8_t  nrfPktLastLen = 0;

void nrfPktSniffStart() {
    if (!nrfInit()) return;
    nrfRadio.stopConstCarrier();
    nrfRadio.stopListening();
    nrfRadio.powerUp();
    delay(2);
    nrfRadio.setAutoAck(false);
    nrfRadio.disableCRC();
    nrfRadio.setAddressWidth(2);
    const uint8_t promiscAddr[2] = {0xAA, 0x00};
    nrfRadio.openReadingPipe(0, promiscAddr);
    nrfRadio.setPayloadSize(16);
    nrfRadio.setDataRate(nrfPkt2M ? RF24_2MBPS : RF24_1MBPS);
    nrfRadio.setChannel(nrfPktChannel);
    nrfRadio.startListening();
}

bool nrfPktSniffTick() {
    if (!nrfReady && !nrfInit()) return false;
    if (!nrfRadio.isChipConnected()) return false;
    bool got = false;
    while (nrfRadio.available()) {
        nrfRadio.read(nrfPktLast, 16);
        nrfPktLastLen = 16;
        nrfPktTotal++;
        got = true;
    }
    return got;
}

void nrfDrawPktSniffer() {
    u8g2.firstPage();
    do {
        u8g2.setFont(u8g2_font_6x10_tf);
        u8g2.setCursor(0, 10);
        u8g2.printf("PKT ch:%d %s", nrfPktChannel, nrfPkt2M ? "2M" : "1M");

        u8g2.setCursor(0, 22);
        u8g2.printf("Total: %lu", (unsigned long)nrfPktTotal);

        u8g2.setFont(u8g2_font_5x7_tf);
        if (nrfPktLastLen > 0) {
            u8g2.setCursor(0, 36);
            for (int i = 0; i < 8; i++) u8g2.printf("%02X ", nrfPktLast[i]);
            u8g2.setCursor(0, 48);
            for (int i = 8; i < 16; i++) u8g2.printf("%02X ", nrfPktLast[i]);
        } else {
            u8g2.setCursor(0, 40);
            u8g2.print(F("Listening 2.4G..."));
        }

        u8g2.setFont(u8g2_font_5x8_t_cyrillic);
        u8g2.setCursor(0, 64);
        u8g2.print(F("U/D:ch Ent:1M/2M Back"));
    } while (u8g2.nextPage());
}

// ==================== 2.4 GHz LOCATOR ====================
uint8_t nrfLocChannel = 37;
uint8_t nrfLocDensity = 0;
uint8_t nrfLocMode = 0; // 0=scan, 1=jam

bool nrfLocatorTick() {
    if (!nrfReady && !nrfInit()) return false;
    if (!nrfRadio.isChipConnected()) return false;
    
    if (nrfLocMode == 0) {
        // Режим сканирования
        nrfRadio.powerUp();
        nrfRadio.setChannel(nrfLocChannel);
        int hits = 0;
        const int samples = 40;
        for (int i = 0; i < samples; i++) {
            nrfRadio.startListening();
            delayMicroseconds(180);
            if (nrfRadio.testRPD()) hits++;
            nrfRadio.stopListening();
        }
        uint8_t pct = (uint8_t)(hits * 100 / samples);
        nrfLocDensity = (uint8_t)((nrfLocDensity * 2 + pct) / 3);
    } else {
        // Режим джаммера - просто держим CW на текущем канале
        nrfRadio.setChannel(nrfLocChannel);
        if (!nrfRadio.isChipConnected()) {
            // Переинициализация если связь потеряна
            if (!nrfJamInitCW(nrfLocChannel)) return false;
        }
    }
    return true;
}

void nrfDrawLocator() {
    u8g2.firstPage();
    do {
        u8g2.setFont(u8g2_font_9x15_t_cyrillic);
        u8g2.setCursor(0, 14);
        u8g2.printf("%s %dMHz", nrfLocMode ? "JAM" : "LOC", 2400 + nrfLocChannel);

        if (nrfLocMode == 0) {
            u8g2.setFont(u8g2_font_10x20_t_cyrillic);
            u8g2.setCursor(0, 38);
            u8g2.printf("SIG: %3d%%", nrfLocDensity);

            int barW = constrain(nrfLocDensity * 124 / 100, 0, 124);
            u8g2.drawFrame(0, 44, 128, 10);
            if (barW > 0) u8g2.drawBox(2, 46, barW, 6);
        } else {
            u8g2.setFont(u8g2_font_10x20_t_cyrillic);
            u8g2.setCursor(0, 38);
            u8g2.print("JAM ACTIVE");

            u8g2.setFont(u8g2_font_6x12_t_cyrillic);
            u8g2.setCursor(0, 52);
            u8g2.printf("CH:%d %dMHz", nrfLocChannel, 2400 + nrfLocChannel);
        }

        u8g2.setFont(u8g2_font_5x8_t_cyrillic);
        u8g2.setCursor(0, 64);
        if (nrfLocMode == 0) {
            u8g2.printf("ch:%d  U/D:ch Ent:mode Back:exit", nrfLocChannel);
        } else {
            u8g2.printf("Ent:stop Back:exit");
        }
    } while (u8g2.nextPage());
}

struct MenuAnimationState {
    float position = 0.0f;
    int itemCount = 0;
    unsigned long lastUpdate = 0;
    unsigned long lastCall = 0;
    bool initialized = false;
};

bool advanceMenuAnimation(MenuAnimationState& animation, int selected, int count) {
    if (count <= 0) return false;
    selected = constrain(selected, 0, count - 1);
    unsigned long now = millis();
    if (!animation.initialized || animation.itemCount != count ||
        now - animation.lastCall > 250) {
        animation.position = (float)selected;
        animation.itemCount = count;
        animation.lastUpdate = now;
        animation.lastCall = now;
        animation.initialized = true;
        return false;
    }

    animation.lastCall = now;
    float dt = (now - animation.lastUpdate) / 1000.0f;
    animation.lastUpdate = now;
    if (dt > 0.1f) dt = 0.1f;

    float target = (float)selected;
    float itemCount = (float)count;
    if (target - animation.position > itemCount / 2.0f) target -= itemCount;
    if (animation.position - target > itemCount / 2.0f) target += itemCount;
    float diff = target - animation.position;
    if (fabsf(diff) < 0.01f) {
        animation.position = (float)selected;
        return false;
    }
    animation.position += diff * (1.0f - expf(-28.0f * dt));
    if (fabsf(target - animation.position) < 0.01f) {
        animation.position = (float)selected;
    } else {
        while (animation.position < 0.0f) animation.position += itemCount;
        while (animation.position >= itemCount) animation.position -= itemCount;
    }
    return true;
}

void drawToolSubMenuPage(const char* title, const char* const* items, int count,
                         int selected, const MenuAnimationState& animation) {
    if (count <= 0) return;
    selected = constrain(selected, 0, count - 1);

    u8g2.setFont(u8g2_font_5x8_t_cyrillic);
    u8g2.setCursor(0, 9);
    u8g2.print(F("> "));
    u8g2.print(title);

    int base = (int)floorf(animation.position);
    int first = count == 1 ? base : base - 1;
    int last = count == 1 ? base : base + 1;
    for (int item = first; item <= last; item++) {
        int idx = ((item % count) + count) % count;
        bool closerDuplicate = false;
        for (int other = first; other <= last; other++) {
            int otherIdx = ((other % count) + count) % count;
            float otherDistance = fabsf((float)other - animation.position);
            float itemDistance = fabsf((float)item - animation.position);
            if (other != item && otherIdx == idx &&
                (otherDistance < itemDistance ||
                 (otherDistance == itemDistance && other < item))) {
                closerDuplicate = true;
                break;
            }
        }
        if (closerDuplicate) continue;

        float relativePosition = (float)item - animation.position;
        int centerY = 35 + (int)lroundf(relativePosition * 17.0f);
        if (centerY < -8 || centerY > 72) continue;
        bool isSelected = idx == selected;
        const uint8_t* font = isSelected
            ? u8g2_font_10x20_t_cyrillic
            : u8g2_font_6x12_t_cyrillic;
        u8g2.setFont(font);
        int textWidth = u8g2.getUTF8Width(items[idx]);
        if (isSelected && textWidth > 116) {
            u8g2.setFont(u8g2_font_9x15_t_cyrillic);
            textWidth = u8g2.getUTF8Width(items[idx]);
        }
        if (textWidth > 116) {
            u8g2.setFont(u8g2_font_6x12_t_cyrillic);
            textWidth = u8g2.getUTF8Width(items[idx]);
        }
        if (isSelected) {
            u8g2.setCursor(0, centerY + 7);
            u8g2.print(F(">"));
            u8g2.setCursor(12 + max(0, (116 - textWidth) / 2), centerY + 7);
        } else {
            u8g2.setCursor(max(0, (128 - textWidth) / 2), centerY + 4);
        }
        u8g2.print(items[idx]);
    }
}

void drawToolSubMenuPage(const char* title, const char* const* items, int count, int selected) {
    MenuAnimationState staticPosition;
    staticPosition.position = (float)selected;
    drawToolSubMenuPage(title, items, count, selected, staticPosition);
}

void drawToolSubMenu(const char* title, const char* const* items, int count,
                     int selected, MenuAnimationState& animation) {
    u8g2.firstPage();
    do {
        drawToolSubMenuPage(title, items, count, selected, animation);
    } while (u8g2.nextPage());
}

void nrfDrawMenu(MenuAnimationState& animation) {
    drawToolSubMenu("NRF24", nrfSubMenu, nrfSubMenuCount, nrfMenuIdx, animation);
}

#endif