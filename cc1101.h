// cc1101.h — CC1101 для ESP32-C3 SuperMini (shared SPI с NRF24)
// ПИНЫ (shared SPI: SCK=4, MISO=5, MOSI=20):
//   CC1101_CSN  = GPIO2  (CSN)
//   CC1101_GDO0 = GPIO9  (опционально)

#ifndef CC1101_H
#define CC1101_H

#include <Arduino.h>
#include <SPI.h>
#include <ELECHOUSE_CC1101.h>
#include <ArduinoJson.h>
#include <LittleFS.h>

extern U8G2_SSD1306_128X64_NONAME_F_HW_I2C u8g2;

// ===== Настройки =====
#define CC1101_FREQ_MIN     300.0f
#define CC1101_FREQ_MAX     928.0f
#define CC1101_DEFAULT_FREQ 433.92f
#define CC1101_SPI_SPEED    1000000
#define CC1101_MAX_PACKET   64
#define CC1101_RAW_LEN      60

// ===== Режимы =====
enum CC1101Mode {
    CC_IDLE,
    CC_RX,
    CC_TX,
    CC_JAMMER,
    CC_SPECTRUM
};
CC1101Mode ccMode = CC_IDLE;

// ===== Переменные =====
float ccFreq = CC1101_DEFAULT_FREQ;
float ccFreqStep = 0.2f;
uint8_t ccModulation = 3;    // CC1101 MDMCFG2[6:4]: 0=2FSK, 1=GFSK, 3=ASK/OOK, 4=4FSK, 7=MSK
uint8_t ccBw = 4;            // полоса пропускания (0-7)
uint8_t ccDr = 8;            // DRATE_E
int8_t ccPower = 10;         // мощность dBm (-30..+10)
bool ccCrc = false;
bool ccWhiten = false;

uint32_t ccRxCount = 0;
uint32_t ccTxCount = 0;
uint32_t ccJamCount = 0;
float ccJamBaseFreq = CC1101_DEFAULT_FREQ;
int8_t ccNoiseFloor = -98;
int8_t ccLiveRssi = -110;
int8_t ccLastCapRssi = -110;
uint32_t ccLastCapMs = 0;

// Спектр
#define CC_SPEC_POINTS 128
uint8_t ccSpectrum[CC_SPEC_POINTS];
uint8_t ccSpecHistory[CC_SPEC_POINTS][64];

// Буфер для захвата
#define CC_CAPTURE_MAX 64
#define CC_CAPTURES_FILE "/config/cc_captures.json"
struct CapturedPkt {
    char name[24];
    float freq;
    uint8_t len;
    uint8_t data[CC1101_MAX_PACKET];
    int16_t rssi;
    int8_t lqi;
    uint32_t timestamp;
};
CapturedPkt ccCaptures[CC_CAPTURE_MAX];
int ccCaptureCount = 0;
bool ccCapturesDirty = false;

// Frequency Analyzer state
float ccAnalyzerPeakFreq = 0.0f;
int8_t ccAnalyzerPeakRssi = -110;
uint32_t ccAnalyzerPeakTime = 0;
float ccAnalyzerLiveFreq = CC1101_DEFAULT_FREQ;
int8_t ccAnalyzerLiveRssi = -110;

// ===== Внутренние: SPI-доступ к CC1101 =====
inline bool ccWaitReady(uint32_t timeoutUs = 2000) {
    uint32_t started = micros();
    while (digitalRead(NRF_MISO_PIN) != LOW) {
        if (micros() - started >= timeoutUs) return false;
        delayMicroseconds(1);
    }
    return true;
}

inline bool ccBeginTransaction() {
    digitalWrite(NRF_CSN_PIN, HIGH);
    digitalWrite(NRF_CE_PIN, LOW);
    digitalWrite(CC1101_CSN, LOW);
    if (!ccWaitReady()) {
        digitalWrite(CC1101_CSN, HIGH);
        return false;
    }
    SPI.beginTransaction(SPISettings(CC1101_SPI_SPEED, MSBFIRST, SPI_MODE0));
    return true;
}

inline void ccEndTransaction() {
    SPI.endTransaction();
    digitalWrite(CC1101_CSN, HIGH);
}

inline void ccWriteReg(uint8_t addr, uint8_t val) {
    if (!ccBeginTransaction()) return;
    SPI.transfer(addr & 0x3F);
    SPI.transfer(val);
    ccEndTransaction();
}

inline void ccWriteBurst(uint8_t addr, const uint8_t* buf, uint8_t len) {
    if (!buf || !len) return;
    if (!ccBeginTransaction()) return;
    SPI.transfer(0x40 | (addr & 0x3F));
    for (uint8_t i = 0; i < len; i++) SPI.transfer(buf[i]);
    ccEndTransaction();
}

inline uint8_t ccReadReg(uint8_t addr) {
    uint8_t a = addr & 0x3F;
    uint8_t hdr = (a >= 0x30) ? (uint8_t)(0xC0 | a) : (uint8_t)(0x80 | a);
    if (!ccBeginTransaction()) return 0xFF;
    SPI.transfer(hdr);
    uint8_t val = SPI.transfer(0);
    ccEndTransaction();
    return val;
}

inline int8_t ccRssiDbm(uint8_t raw) {
    int16_t signedRssi = raw >= 128 ? (int16_t)raw - 256 : raw;
    return (int8_t)(signedRssi / 2 - 74);
}

inline uint8_t ccRssiLevel(int8_t rssiDbm) {
    int level = ((int)rssiDbm + 110) * 255 / 60;
    return (uint8_t)constrain(level, 0, 255);
}

inline void ccStrobe(uint8_t cmd) {
    if (!ccBeginTransaction()) return;
    SPI.transfer(cmd);
    ccEndTransaction();
}

inline uint8_t ccPowerToPaByte(int8_t p) {
    static const uint8_t paTable[8] = {0x03, 0x17, 0x1D, 0x26, 0x37, 0x5B, 0x8E, 0xC0};
    int idx = constrain((p + 30) * 7 / 40, 0, 7);
    return paTable[idx];
}

// ===== Базовые настройки через правильные регистры =====
void ccSetFreq(float f) {
    bool resumeRx = (ccMode == CC_RX);
    ccStrobe(0x36); // SIDLE
    ccFreq = constrain(f, CC1101_FREQ_MIN, CC1101_FREQ_MAX);
    uint32_t freq = (uint32_t)(ccFreq * 1e6 / 26e6 * (1UL << 16));
    ccWriteReg(0x0D, (freq >> 16) & 0xFF); // FREQ2
    ccWriteReg(0x0E, (freq >> 8) & 0xFF);  // FREQ1
    ccWriteReg(0x0F, freq & 0xFF);         // FREQ0
    if (resumeRx) {
        ccStrobe(0x3A); // SFRX
        ccStrobe(0x34); // SRX
    }
}

void ccSetPower(int8_t p) {
    ccPower = constrain(p, -30, 10);
    uint8_t paVal = ccPowerToPaByte(ccPower);
    if (ccModulation == 3) {
        // Для ASK/OOK: PATABLE[0]=0 (логический 0), PATABLE[1]=paVal (логическая 1)
        uint8_t paOok[2] = {0x00, paVal};
        ccWriteBurst(0x3E, paOok, 2);
        ccWriteReg(0x22, 0x11); // FREND0: PA_POWER = 1
    } else {
        ccWriteReg(0x3E, paVal);
        ccWriteReg(0x22, 0x10); // FREND0: PA_POWER = 0
    }
}

void ccSetModulation(uint8_t m) {
    if (m != 0 && m != 1 && m != 3 && m != 4 && m != 7) m = 3;
    ccModulation = m;
    uint8_t mdmcfg2 = ccReadReg(0x12);
    mdmcfg2 = (mdmcfg2 & 0x8F) | ((ccModulation & 0x07) << 4);
    ccWriteReg(0x12, mdmcfg2);
    ccSetPower(ccPower);
}

void ccSetBW(uint8_t b) {
    ccBw = constrain(b, 0, 7);
    uint8_t mdmcfg4 = ccReadReg(0x10); // MDMCFG4 (не 0x14!)
    uint8_t channelBw = ((ccBw >> 2) << 6) | ((ccBw & 0x03) << 4);
    ccWriteReg(0x10, (mdmcfg4 & 0x0F) | channelBw);
}

void ccSetDR(uint8_t d) {
    ccDr = constrain(d, 0, 15);
    uint8_t mdmcfg4 = ccReadReg(0x10); // MDMCFG4 (не 0x14!)
    ccWriteReg(0x10, (mdmcfg4 & 0xF0) | (ccDr & 0x0F));
    ccWriteReg(0x11, 0x83); // MDMCFG3 (~9.6 kbps при DRATE_E=8)
}

void ccSetCRC(bool en) {
    ccCrc = en;
    uint8_t pktctrl0 = ccReadReg(0x08);
    ccWriteReg(0x08, en ? (pktctrl0 | 0x04) : (pktctrl0 & 0xFB));
}

void ccSetWhitening(bool en) {
    ccWhiten = en;
    uint8_t pktctrl0 = ccReadReg(0x08);
    ccWriteReg(0x08, en ? (pktctrl0 | 0x40) : (pktctrl0 & 0xBF));
}

// Настройка CC1101 в сырой ASK/OOK режим (захват и повтор реальных брелоков без sync-слова)
void ccConfigureRawOOK(uint8_t pktLen) {
    ccStrobe(0x36); // SIDLE
    ccWriteReg(0x07, 0x04); // PKTCTRL1: APPEND_STATUS=1, CRC_AUTOFLUSH=0
    ccWriteReg(0x08, 0x00); // PKTCTRL0: Fixed packet length, CRC off, Whitening off
    ccWriteReg(0x06, pktLen); // PKTLEN
    ccWriteReg(0x10, 0x68); // MDMCFG4: RX BW ~270 kHz, DRATE_E=8
    ccWriteReg(0x11, 0x83); // MDMCFG3: DRATE_M=131 (~9.6 kbps, 104 мкс/бит)
    ccWriteReg(0x12, 0x30); // MDMCFG2: ASK/OOK (011), SYNC_MODE=0 (без преамбулы/sync)
    ccWriteReg(0x13, 0x22); // MDMCFG1
    ccWriteReg(0x14, 0xF8); // MDMCFG0
    ccWriteReg(0x19, 0x14); // FOCCFG (откл. автоподстройка для OOK)
    ccWriteReg(0x1A, 0x6C); // BSCFG
    ccWriteReg(0x1B, 0x03); // AGCCTRL2
    ccWriteReg(0x1C, 0x00); // AGCCTRL1
    ccWriteReg(0x1D, 0x91); // AGCCTRL0
    ccWriteReg(0x21, 0x56); // FREND1
    ccWriteReg(0x2C, 0x81); // TEST2
    ccWriteReg(0x2D, 0x35); // TEST1
    ccWriteReg(0x2E, 0x09); // TEST0
    ccModulation = 3;
    ccSetPower(ccPower);
}

// ===== Инициализация =====
bool cc1101Init() {
    radioSpiInit();
    SPI.setFrequency(CC1101_SPI_SPEED);

    digitalWrite(CC1101_CSN, HIGH);
    delay(1);
    if (!ccBeginTransaction()) {
        Serial.println(F("[CC1101] SPI timeout waiting for SO"));
        return false;
    }
    SPI.transfer(0x30); // SRES
    bool resetReady = ccWaitReady(5000);
    ccEndTransaction();
    if (!resetReady) {
        Serial.println(F("[CC1101] Reset timed out waiting for SO"));
        return false;
    }
    delayMicroseconds(100);

    uint8_t part = ccReadReg(0x30); // PARTNUM
    uint8_t vers = ccReadReg(0x31); // VERSION
    bool versOk = (vers == 0x04 || vers == 0x14 || vers == 0x17 || vers == 0x18);
    if (part != 0x00 || !versOk) {
        Serial.printf("[CC1101] NOT FOUND (part=0x%02X ver=0x%02X)\n", part, vers);
        return false;
    }
    Serial.printf("[CC1101] chip OK (part=0x%02X ver=0x%02X)\n", part, vers);

    ccSetFreq(ccFreq);
    ccConfigureRawOOK(CC1101_RAW_LEN);

    memset(ccSpectrum, 0, sizeof(ccSpectrum));
    memset(ccSpecHistory, 0, sizeof(ccSpecHistory));

    ccStrobe(0x36); // SIDLE
    Serial.println(F("[CC1101] Ready (RAW OOK)"));
    return true;
}

void cc1101Sleep() {
    ccStrobe(0x36); // SIDLE
    ccStrobe(0x39); // SPWD
    ccMode = CC_IDLE;
}

// ===== Захват и воспроизведение (LittleFS JSON) =====
bool ccSaveCapturesJson() {
    File f = LittleFS.open(CC_CAPTURES_FILE, "w");
    if (!f) return false;
    JsonDocument doc;
    JsonArray arr = doc["captures"].to<JsonArray>();
    int cnt = min(ccCaptureCount, CC_CAPTURE_MAX);
    for (int i = 0; i < cnt; i++) {
        CapturedPkt* p = &ccCaptures[i];
        JsonObject obj = arr.add<JsonObject>();
        obj["name"] = p->name[0] ? p->name : "Signal";
        obj["freq"] = p->freq;
        obj["len"] = p->len;
        obj["rssi"] = p->rssi;
        obj["lqi"] = p->lqi;
        obj["time"] = p->timestamp;
        char hex[CC1101_MAX_PACKET * 2 + 1];
        for (int j = 0; j < p->len && j < CC1101_MAX_PACKET; j++) {
            snprintf(&hex[j * 2], 3, "%02X", p->data[j]);
        }
        hex[min((int)p->len, CC1101_MAX_PACKET) * 2] = 0;
        obj["data"] = hex;
    }
    serializeJson(doc, f);
    f.close();
    ccCapturesDirty = false;
    return true;
}

bool ccLoadCapturesJson() {
    if (!LittleFS.exists(CC_CAPTURES_FILE)) return false;
    File f = LittleFS.open(CC_CAPTURES_FILE, "r");
    if (!f) return false;
    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, f);
    f.close();
    if (err) return false;
    ccCaptureCount = 0;
    JsonArray arr = doc["captures"].as<JsonArray>();
    for (JsonObject obj : arr) {
        if (ccCaptureCount >= CC_CAPTURE_MAX) break;
        CapturedPkt* cap = &ccCaptures[ccCaptureCount];
        const char* nm = obj["name"] | "Signal";
        strncpy(cap->name, nm, sizeof(cap->name) - 1);
        cap->name[sizeof(cap->name) - 1] = 0;
        cap->freq = obj["freq"] | CC1101_DEFAULT_FREQ;
        cap->len = constrain((int)(obj["len"] | 0), 0, CC1101_MAX_PACKET);
        cap->rssi = obj["rssi"] | -100;
        cap->lqi = obj["lqi"] | 0;
        cap->timestamp = obj["time"] | 0;
        const char* hex = obj["data"] | "";
        int hexLen = strlen(hex);
        for (int j = 0; j < cap->len && j * 2 + 1 < hexLen; j++) {
            char b[3] = {hex[j * 2], hex[j * 2 + 1], 0};
            cap->data[j] = (uint8_t)strtol(b, NULL, 16);
        }
        ccCaptureCount++;
    }
    ccCapturesDirty = false;
    Serial.printf("[CC1101] Loaded %d captures from LittleFS\n", ccCaptureCount);
    return true;
}

bool ccDeleteCapture(int idx) {
    int cnt = min(ccCaptureCount, CC_CAPTURE_MAX);
    if (idx < 0 || idx >= cnt) return false;
    for (int i = idx; i < cnt - 1; i++) {
        ccCaptures[i] = ccCaptures[i + 1];
    }
    ccCaptureCount = cnt - 1;
    return ccSaveCapturesJson();
}

// ===== RX (RAW OOK Capture) =====
void ccStartRX() {
    digitalWrite(NRF_CSN_PIN, HIGH);
    digitalWrite(NRF_CE_PIN, LOW);

    ccSetFreq(ccFreq);
    ccConfigureRawOOK(CC1101_RAW_LEN);
    ccStrobe(0x36); // SIDLE
    ccStrobe(0x3A); // SFRX
    ccStrobe(0x34); // SRX

    // Замер базового шума эфира
    delay(3);
    int sum = 0;
    for (int i = 0; i < 4; i++) {
        sum += ccRssiDbm(ccReadReg(0x34));
        delayMicroseconds(300);
    }
    ccNoiseFloor = (int8_t)constrain(sum / 4, -108, -82);
    ccLiveRssi = ccNoiseFloor;
    ccMode = CC_RX;
    Serial.printf("[CC1101] RX RAW OOK @ %.2f MHz (noise=%d dBm)\n", ccFreq, ccNoiseFloor);
}

static uint16_t ccCountTransitions(const uint8_t* buf, uint8_t len) {
    uint16_t trans = 0;
    uint8_t prevBit = (buf[0] >> 7) & 1;
    for (uint8_t i = 0; i < len; i++) {
        uint8_t b = buf[i];
        for (int bit = 7; bit >= 0; bit--) {
            uint8_t cur = (b >> bit) & 1;
            if (cur != prevBit) { trans++; prevBit = cur; }
        }
    }
    return trans;
}

void ccTickRX() {
    if (ccMode != CC_RX) return;

    ccLiveRssi = ccRssiDbm(ccReadReg(0x34));
    uint8_t rxBytes = ccReadReg(0x3B);

    // Overflow -> сброс FIFO и возврат в SRX
    if (rxBytes & 0x80) {
        ccStrobe(0x36);
        ccStrobe(0x3A);
        ccStrobe(0x34);
        return;
    }

    int8_t threshold = max((int8_t)-78, (int8_t)(ccNoiseFloor + 14));

    // Пока в FIFO нет полного 60-байтного окна (+2 статус байта)
    if (rxBytes < CC1101_RAW_LEN + 2) {
        // Если эфир тихий и в FIFO накопился мусор — сбрасываем, чтобы окно начиналось с реального сигнала
        if (rxBytes > 8 && ccLiveRssi < threshold) {
            ccStrobe(0x36);
            ccStrobe(0x3A);
            ccStrobe(0x34);
        }
        return;
    }

    // Читаем ровно CC1101_RAW_LEN байт + 2 байта статуса (RSSI, LQI)
    uint8_t buf[CC1101_MAX_PACKET];
    uint8_t status[2];
    if (!ccBeginTransaction()) return;
    SPI.transfer(0xFF); // RX FIFO burst read
    for (uint8_t i = 0; i < CC1101_RAW_LEN; i++) buf[i] = SPI.transfer(0);
    status[0] = SPI.transfer(0);
    status[1] = SPI.transfer(0);
    ccEndTransaction();

    // Сразу перезапускаем RX, чтобы не потерять следующий пакет
    ccStrobe(0x36);
    ccStrobe(0x3A);
    ccStrobe(0x34);

    int8_t pktRssi = ccRssiDbm(status[0]);
    int8_t bestRssi = max(pktRssi, ccLiveRssi);
    if (bestRssi < threshold) return;

    uint16_t trans = ccCountTransitions(buf, CC1101_RAW_LEN);
    if (trans < 12) return; // Отсеиваем сплошную несущую без модуляции

    uint32_t now = millis();
    if (ccCaptureCount > 0 && (now - ccLastCapMs) < 350) {
        CapturedPkt* prev = &ccCaptures[ccCaptureCount - 1];
        if (prev->len == CC1101_RAW_LEN && memcmp(prev->data, buf, CC1101_RAW_LEN) == 0) {
            return;
        }
    }

    if (ccCaptureCount >= CC_CAPTURE_MAX) {
        for (int i = 0; i < CC_CAPTURE_MAX - 1; i++) ccCaptures[i] = ccCaptures[i + 1];
        ccCaptureCount = CC_CAPTURE_MAX - 1;
    }
    CapturedPkt* p = &ccCaptures[ccCaptureCount];
    memcpy(p->data, buf, CC1101_RAW_LEN);
    snprintf(p->name, sizeof(p->name), "OOK #%d", ccCaptureCount + 1);
    p->freq = ccFreq;
    p->len = CC1101_RAW_LEN;
    p->rssi = bestRssi;
    p->lqi = status[1] & 0x7F;
    p->timestamp = now;
    ccCaptureCount++;
    ccRxCount++;
    ccLastCapRssi = bestRssi;
    ccLastCapMs = now;
    ccSaveCapturesJson();
    Serial.printf("[CC1101] CAPTURED %s @ %.2fM rssi=%d trans=%u\n",
                  p->name, p->freq, p->rssi, trans);
}

// ===== TX (Replay RAW OOK) =====
void ccSendRaw(const uint8_t* data, uint8_t len) {
    if (!data || len == 0 || len > CC1101_MAX_PACKET) return;
    digitalWrite(NRF_CSN_PIN, HIGH);
    digitalWrite(NRF_CE_PIN, LOW);

    CC1101Mode prevMode = ccMode;
    ccMode = CC_TX;
    ccConfigureRawOOK(len);
    ccStrobe(0x36); // SIDLE
    ccStrobe(0x3B); // SFTX

    ccWriteBurst(0x3F, data, len); // TX FIFO burst write (fixed len, без лишнего байта длины)
    ccStrobe(0x35); // STX
    ccTxCount++;
    Serial.printf("[CC1101] TX %d bytes @ %.2f MHz\n", len, ccFreq);

    uint32_t started = millis();
    while (millis() - started < 150) {
        uint8_t marcState = ccReadReg(0x35) & 0x1F;
        if (marcState == 0x01) break; // IDLE = передача завершена
        delay(1);
    }
    ccStrobe(0x36); // SIDLE
    ccStrobe(0x3B); // SFTX
    if (prevMode == CC_RX) {
        ccStartRX();
    } else {
        ccMode = CC_IDLE;
    }
}

// ===== Джаммер =====
void ccJammerStart() {
    digitalWrite(NRF_CSN_PIN, HIGH);
    digitalWrite(NRF_CE_PIN, LOW);

    ccMode = CC_JAMMER;
    ccJamBaseFreq = ccFreq;
    ccStrobe(0x36); // SIDLE
    ccWriteReg(0x12, 0x10); // GFSK, no sync
    ccWriteReg(0x10, 0x0E); // Максимальная полоса + высокий DR
    ccWriteReg(0x08, 0x00); // Fixed packet format, CRC off
    ccWriteReg(0x07, 0x00);
    ccWriteReg(0x06, 0x40); // 64-byte packet
    ccWriteReg(0x22, 0x10); // FREND0: PA_POWER=0
    ccWriteReg(0x3E, 0xC0); // Max power

    uint8_t noise[64];
    for (int i = 0; i < 64; i++) noise[i] = (uint8_t)esp_random();
    ccWriteBurst(0x3F, noise, 64);

    ccStrobe(0x35); // STX
    ccJamCount = 0;
    Serial.printf("[CC1101] NOISE START @ %.2f MHz\n", ccFreq);
}

void ccJammerStop() {
    ccStrobe(0x36); // SIDLE
    ccStrobe(0x3B); // SFTX
    ccConfigureRawOOK(CC1101_RAW_LEN);
    ccMode = CC_IDLE;
    Serial.println(F("[CC1101] NOISE STOP"));
}

void ccJammerHop() {
    static uint32_t lastHop = 0;
    uint32_t now = millis();
    if (now - lastHop < 50) return;
    lastHop = now;
    ccStrobe(0x36); // SIDLE
    ccStrobe(0x3B); // SFTX
    float offset = ((esp_random() % 400) - 200) * 0.01f; // ±2 МГц
    ccSetFreq(constrain(ccJamBaseFreq + offset, CC1101_FREQ_MIN, CC1101_FREQ_MAX));

    uint8_t noise[64];
    for (int i = 0; i < 64; i++) noise[i] = (uint8_t)esp_random();
    ccWriteBurst(0x3F, noise, 64);
    ccStrobe(0x35); // STX
    ccJamCount++;
}

// ===== Спектральный анализ =====
void ccSpectrumSweep(bool restoreMode = false) {
    CC1101Mode previousMode = ccMode;
    ccMode = CC_SPECTRUM;
    const float centerFreq = ccFreq;
    const float startF = centerFreq - ((CC_SPEC_POINTS - 1) * ccFreqStep / 2.0f);
    for (int i = 0; i < CC_SPEC_POINTS; i++) {
        float f = startF + i * ccFreqStep;
        ccSetFreq(f);
        ccStrobe(0x36);
        ccStrobe(0x3A);
        ccStrobe(0x34);
        uint32_t rxStarted = micros();
        while ((ccReadReg(0x35) & 0x1F) != 0x0D && micros() - rxStarted < 2000) {
            delayMicroseconds(50);
        }
        delayMicroseconds(400);
        bool rxReady = (ccReadReg(0x35) & 0x1F) == 0x0D;
        int8_t rssiDbm = rxReady ? ccRssiDbm(ccReadReg(0x34)) : -110;
        ccStrobe(0x36);
        uint8_t v = ccRssiLevel(rssiDbm);
        for (int y = 63; y > 0; y--) ccSpecHistory[i][y] = ccSpecHistory[i][y - 1];
        ccSpecHistory[i][0] = v;
        ccSpectrum[i] = v;
    }
    ccSetFreq(centerFreq);
    if (restoreMode) {
        ccMode = previousMode;
        if (previousMode == CC_RX) ccStrobe(0x34);
        else ccStrobe(0x36);
    } else {
        ccMode = CC_SPECTRUM;
    }
}

void ccSpectrumReset() {
    memset(ccSpectrum, 0, sizeof(ccSpectrum));
    memset(ccSpecHistory, 0, sizeof(ccSpecHistory));
}

// ===== Frequency Analyzer (быстрый поиск частоты сигнала) =====
int8_t ccMeasureRssiAt(float freq) {
    ccSetFreq(freq);
    ccStrobe(0x36); // SIDLE
    ccStrobe(0x3A); // SFRX
    ccStrobe(0x34); // SRX
    uint32_t t0 = micros();
    while ((ccReadReg(0x35) & 0x1F) != 0x0D && micros() - t0 < 1800) {
        delayMicroseconds(40);
    }
    delayMicroseconds(250);
    bool ready = (ccReadReg(0x35) & 0x1F) == 0x0D;
    int8_t rssi = ready ? ccRssiDbm(ccReadReg(0x34)) : -110;
    ccStrobe(0x36);
    return rssi;
}

void ccFreqAnalyzerReset() {
    ccAnalyzerPeakFreq = 0.0f;
    ccAnalyzerPeakRssi = -110;
    ccAnalyzerPeakTime = 0;
    ccAnalyzerLiveFreq = CC1101_DEFAULT_FREQ;
    ccAnalyzerLiveRssi = -110;
}

void ccFreqAnalyzerTick() {
    static const float bands[] = {
        300.00f, 310.00f, 315.00f, 318.00f,
        390.00f, 418.00f,
        433.075f, 433.42f, 433.92f, 434.42f, 434.775f,
        868.00f, 868.35f, 868.95f, 915.00f
    };
    const int nBands = sizeof(bands) / sizeof(bands[0]);
    float bestF = bands[0];
    int8_t bestRssi = -110;

    for (int i = 0; i < nBands; i++) {
        int8_t r = ccMeasureRssiAt(bands[i]);
        if (r > bestRssi) {
            bestRssi = r;
            bestF = bands[i];
        }
    }

    if (bestRssi > -80) {
        float center = bestF;
        for (float f = center - 0.4f; f <= center + 0.41f; f += 0.1f) {
            int8_t r = ccMeasureRssiAt(f);
            if (r > bestRssi) {
                bestRssi = r;
                bestF = f;
            }
        }
    }

    ccAnalyzerLiveFreq = bestF;
    ccAnalyzerLiveRssi = bestRssi;

    if (bestRssi > -82 && (bestRssi >= ccAnalyzerPeakRssi || millis() - ccAnalyzerPeakTime > 3000)) {
        ccAnalyzerPeakFreq = bestF;
        ccAnalyzerPeakRssi = bestRssi;
        ccAnalyzerPeakTime = millis();
    } else if (millis() - ccAnalyzerPeakTime > 3000) {
        ccAnalyzerPeakRssi = bestRssi;
    }
}

void ccDrawFreqAnalyzer() {
    u8g2.firstPage();
    do {
        u8g2.setFont(u8g2_font_6x12_tf);
        u8g2.setCursor(0, 10);
        u8g2.print(F("Freq Analyzer"));

        u8g2.setFont(u8g2_font_10x20_tf);
        u8g2.setCursor(0, 34);
        if (ccAnalyzerPeakFreq > 100.0f) {
            u8g2.printf("%.2f MHz", ccAnalyzerPeakFreq);
        } else {
            u8g2.print(F("---.-- MHz"));
        }

        u8g2.setFont(u8g2_font_6x12_tf);
        u8g2.setCursor(0, 48);
        u8g2.printf("Peak:%ddBm Now:%.1f", ccAnalyzerPeakRssi, ccAnalyzerLiveFreq);

        int barW = constrain((ccAnalyzerPeakRssi + 110) * 124 / 65, 0, 124);
        u8g2.drawFrame(0, 52, 128, 6);
        if (barW > 0) u8g2.drawBox(2, 54, barW, 2);

        u8g2.setFont(u8g2_font_5x7_tf);
        u8g2.setCursor(0, 64);
        u8g2.print(F("ENTER:Tune  BACK:Exit"));
    } while (u8g2.nextPage());
}

void ccReplayAll(int repeat, int delayMs) {
    for (int r = 0; r < repeat; r++)
        for (int i = 0; i < ccCaptureCount; i++) {
            CapturedPkt* p = &ccCaptures[i];
            ccSetFreq(p->freq);
            ccSendRaw(p->data, p->len);
            if (delayMs > 0) delay(delayMs);
        }
}

// ===== Отрисовка на OLED =====
void ccDrawSpectrum() {
    int bestIdx = 0;
    for (int i = 1; i < CC_SPEC_POINTS; i++) {
        if (ccSpectrum[i] > ccSpectrum[bestIdx]) bestIdx = i;
    }
    const float startF = ccFreq - ((CC_SPEC_POINTS - 1) * ccFreqStep / 2.0f);
    float peakF = startF + bestIdx * ccFreqStep;

    u8g2.firstPage();
    do {
        u8g2.setFont(u8g2_font_5x7_tf);
        u8g2.setCursor(0, 7);
        u8g2.printf("CC %.1fM PK:%.2fM", ccFreq, peakF);

        for (int i = 0; i < CC_SPEC_POINTS; i++) {
            int x = i * 128 / CC_SPEC_POINTS;
            int x2 = (i + 1) * 128 / CC_SPEC_POINTS - 1;
            if (x2 < x) x2 = x;
            int v = ccSpectrum[i];
            int h = (v > 106) ? ((v - 106) * 48 / (255 - 106)) : 0;
            if (h > 0) u8g2.drawBox(x, 62 - h, x2 - x + 1, h);
        }
        u8g2.drawHLine(0, 63, 128);
    } while (u8g2.nextPage());
}

void ccDrawRxStatus() {
    u8g2.firstPage();
    do {
        u8g2.setFont(u8g2_font_6x12_tf);
        u8g2.setCursor(0, 10);
        u8g2.printf("RX %.2fM [%s]", ccFreq, (ccMode == CC_RX) ? "RUN" : "PAUSE");
        u8g2.setCursor(0, 24);
        u8g2.printf("RSSI:%ddB Nf:%ddB", ccLiveRssi, ccNoiseFloor);
        int barW = constrain((ccLiveRssi + 110) * 124 / 70, 0, 124);
        u8g2.drawFrame(0, 28, 128, 6);
        if (barW > 0) u8g2.drawBox(2, 30, barW, 2);
        u8g2.setCursor(0, 46);
        if (ccCaptureCount > 0) {
            u8g2.printf("Saved:%d Last:%ddB", ccCaptureCount, ccLastCapRssi);
        } else {
            u8g2.print(F("Waiting OOK signal..."));
        }
        u8g2.setFont(u8g2_font_5x7_tf);
        u8g2.setCursor(0, 63);
        u8g2.print(F("Up/Dn:Freq Ent:Run/Pause"));
    } while (u8g2.nextPage());
}

void ccDrawStatus() {
    u8g2.firstPage();
    do {
        u8g2.setFont(u8g2_font_6x12_tf);
        u8g2.setCursor(0, 10);
        u8g2.printf("CC1101 @ %.2f MHz", ccFreq);
        u8g2.setCursor(0, 24);
        u8g2.printf("Mode: %s", (ccMode == CC_JAMMER) ? "JAMMER" : "IDLE");
        u8g2.setCursor(0, 38);
        u8g2.printf("Power: %d dBm", ccPower);
        u8g2.setCursor(0, 52);
        u8g2.printf("Cap:%d Jams:%u", ccCaptureCount, ccJamCount);
        u8g2.setFont(u8g2_font_5x7_tf);
        u8g2.setCursor(0, 63);
        u8g2.print(F("Up/Dn:Freq  Back:Stop"));
    } while (u8g2.nextPage());
}

void ccDrawCaptures(int selectedIdx = -1) {
    u8g2.firstPage();
    do {
        u8g2.setFont(u8g2_font_5x8_t_cyrillic);
        u8g2.setCursor(0, 7);
        u8g2.printf("Captures: %d", ccCaptureCount);
        int cnt = min(ccCaptureCount, CC_CAPTURE_MAX);
        if (cnt == 0) {
            u8g2.setCursor(0, 32);
            u8g2.print(F("No captures yet"));
        } else {
            int start = 0;
            if (selectedIdx >= 6) start = selectedIdx - 5;
            for (int i = 0; i < 6 && (start + i) < cnt; i++) {
                int idx = start + i;
                CapturedPkt* p = &ccCaptures[idx];
                int y = 17 + i * 7;
                u8g2.setCursor(0, y);
                const char* mark = (idx == selectedIdx) ? ">" : " ";
                u8g2.printf("%s%.8s %.2f %dd", mark, p->name[0] ? p->name : "Sig", p->freq, p->rssi);
            }
        }
        u8g2.setFont(u8g2_font_5x7_tf);
        u8g2.setCursor(0, 64);
        u8g2.print(F("Ent:Play  Ent^:Delete"));
    } while (u8g2.nextPage());
}

#endif
