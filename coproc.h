// coproc.h — ESP-NOW транспорт + команды для M5StickC Plus 2
// Платформа: ESP32-C3 SuperMini, Arduino ESP32 core 3.x (IDF 5.x)
// ESP-NOW API: esp_now_recv_info_t / wifi_tx_info_t

#ifndef COPROC_H
#define COPROC_H

#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>

#define ESPNOW_CHANNEL      1
#define COPROC_TIMEOUT_MS   200
#define COPROC_TIMEOUT_LONG 2000

extern bool useCoprocessor;
extern bool coprocOnline;
extern U8G2_SSD1306_128X64_NONAME_F_HW_I2C u8g2;

bool     coprocOnline    = false;
uint32_t coprocLastPing  = 0;
uint32_t coprocLastTime  = 0;
uint32_t coprocTasksDone = 0;
uint32_t coprocFrames    = 0;
static uint8_t coprocBmp[1024];

volatile bool     espnowReady  = false;
volatile bool     pongReceived = false;
volatile bool     frameReady   = false;
volatile uint8_t  lastFrameId  = 0xFF;
volatile uint16_t chunksGot    = 0;

volatile bool     respReceived = false;
volatile uint8_t  respCmd      = 0;
volatile uint16_t respLen      = 0;
uint8_t respBuf[512];
uint8_t frameBuf[1024];

uint8_t espnowTargetMac[6] = {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF};

struct __attribute__((packed)) EspPacket {
    uint8_t cmd;
    uint8_t seq;
    uint8_t chunk;
    uint8_t chunks;
    uint8_t len;
    uint8_t data[245];
};

#if defined(ESP_IDF_VERSION) && ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 0, 0)
// ---- ESP32 core 3.x: recv cb: (const esp_now_recv_info*, const uint8_t*, int) ----
void espnow_recv(const esp_now_recv_info* info, const uint8_t* data, int len) {
    if (len < 5 || len > (int)sizeof(EspPacket) || info == nullptr || data == nullptr) return;
    const uint8_t* mac = info->src_addr;
#else
// ---- ESP32 core 2.x (IDF 4.x): recv cb: (const uint8_t*, const uint8_t*, int) ----
void espnow_recv(const uint8_t* mac, const uint8_t* data, int len) {
    if (len < 5 || len > (int)sizeof(EspPacket) || data == nullptr) return;
#endif
    if (mac == nullptr) return;

    const EspPacket* p = (const EspPacket*)data;
    if (p->len > len - 5) return;
    
    // Don't update target MAC for broadcast packets
    bool isBroadcast = true;
    for (int i = 0; i < 6; i++) if (mac[i] != 0xFF) { isBroadcast = false; break; }
    if (!isBroadcast) memcpy(espnowTargetMac, mac, 6);

    // На ESP32 send работает только зарегистрированным пирам —
    // регистрируем ответившего M5Stick автоматически.
    if (!isBroadcast && !esp_now_is_peer_exist(mac)) {
        esp_now_peer_info_t peerInfo = {};
        memcpy(peerInfo.peer_addr, mac, 6);
        peerInfo.channel = ESPNOW_CHANNEL;
        peerInfo.encrypt = false;
        peerInfo.ifidx   = WIFI_IF_STA;
        esp_now_add_peer(&peerInfo);
    }

    if (p->cmd == 0x02) {
        pongReceived = (p->len >= 1 && p->data[0] == 0x42);
        return;
    }

    // Битмап визуала (много чанков)
    if (p->cmd == 0x11) {
        if (p->chunks == 0 || p->chunks > 5 || p->chunk >= p->chunks) return;
        if (p->seq != lastFrameId) { lastFrameId = p->seq; chunksGot = 0; }
        uint16_t offset = (uint16_t)p->chunk * sizeof(p->data);
        if (offset + p->len > 1024) return;
        memcpy(&frameBuf[offset], p->data, p->len);
        chunksGot |= (uint16_t)(1U << p->chunk);
        uint16_t expect = (uint16_t)((1U << p->chunks) - 1U);
        if (chunksGot == expect) {
            memcpy(coprocBmp, frameBuf, 1024);
            frameReady = true;
            coprocFrames++;
        }
        return;
    }

    // Однопачечные ответы: 0x31 SHA, 0x41 IMU, 0x51 noise, 0x61 primes
    if (p->cmd == 0x31 || p->cmd == 0x41 || p->cmd == 0x51 || p->cmd == 0x61) {
        if (p->len > sizeof(respBuf)) return;
        memcpy(respBuf, p->data, p->len);
        respCmd = p->cmd;
        respLen = p->len;
        respReceived = true;
    }
}

#if defined(ESP_IDF_VERSION) && ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 0, 0)
// ---- ESP32 core 3.x: send cb: (const wifi_tx_info_t*, esp_now_send_status_t) ----
void espnow_sent(const wifi_tx_info_t* tx_info, esp_now_send_status_t status) {
    (void)tx_info; (void)status;
}
#else
// ---- ESP32 core 2.x (IDF 4.x): send cb: (const uint8_t*, esp_now_send_status_t) ----
void espnow_sent(const uint8_t* mac_addr, esp_now_send_status_t status) {
    (void)mac_addr; (void)status;
}
#endif

bool espnow_init() {
    if (espnowReady) return true;

    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    delay(50);

    if (esp_now_init() != ESP_OK) {
        espnowReady = false;
        return false;
    }

    // Канал ставим ПОСЛЕ esp_now_init — иначе на части ревизий IDF сбрасывается
    esp_wifi_set_channel(ESPNOW_CHANNEL, WIFI_SECOND_CHAN_NONE);

    esp_now_register_recv_cb(espnow_recv);
    esp_now_register_send_cb(espnow_sent);

    // Регистрируем broadcast-пира, чтобы первый ping ушёл «во все стороны»
    esp_now_peer_info_t peerInfo = {};
    uint8_t bc[6] = {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF};
    memcpy(peerInfo.peer_addr, bc, 6);
    peerInfo.channel = ESPNOW_CHANNEL;
    peerInfo.encrypt = false;
    peerInfo.ifidx   = WIFI_IF_STA;
    if (esp_now_add_peer(&peerInfo) != ESP_OK) {
        esp_now_deinit();
        espnowReady = false;
        return false;
    }

    espnowReady = true;
    return true;
}

void espnow_deinit() {
    if (!espnowReady) return;
    esp_now_unregister_recv_cb();
    esp_now_unregister_send_cb();
    esp_now_deinit();
    espnowReady = false;
    coprocOnline = false;
}

bool espnow_send(uint8_t cmd, const uint8_t* payload, uint16_t len) {
    if (!espnowReady || len > 245 || (len > 0 && payload == nullptr))
        return false;
    EspPacket pkt;
    pkt.cmd = cmd;
    pkt.seq = 0;
    pkt.chunk = 0;
    pkt.chunks = 1;
    pkt.len = (uint8_t)len;
    if (len) memcpy(pkt.data, payload, pkt.len);
    return esp_now_send(espnowTargetMac, (uint8_t*)&pkt, 5 + pkt.len) == ESP_OK;
}

bool coproc_ping() {
    for (int i = 0; i < 2; i++) {
        pongReceived = false;
        if (!espnow_send(0x01, nullptr, 0)) return false;
        uint32_t t0 = millis();
        while (!pongReceived && millis() - t0 < COPROC_TIMEOUT_MS) { delay(5); yield(); }
        if (pongReceived) return true;
    }
    return false;
}

// ============ Запрос визуального кадра ============
bool coproc_request_visual(uint8_t visual) {
    if (!espnowReady) return false;
    frameReady = false;
    uint8_t p[1] = { visual };
    if (!espnow_send(0x10, p, 1)) return false;

    uint32_t t0 = millis();
    while (!frameReady && millis() - t0 < COPROC_TIMEOUT_MS) { delay(2); yield(); }
    if (!frameReady) {
        coprocOnline = false;
        return false;
    }
    coprocLastTime = millis() - t0;
    coprocTasksDone++;
    return true;
}

// ============ SHA-256 ============
bool coproc_sha256(const uint8_t* data, uint16_t len, uint8_t out[32]) {
    if (!espnowReady) return false;
    respReceived = false;
    if (!espnow_send(0x30, data, len)) return false;

    uint32_t t0 = millis();
    while (!respReceived && millis() - t0 < COPROC_TIMEOUT_LONG) { delay(5); yield(); }
    if (!respReceived || respCmd != 0x31 || respLen != 32) return false;
    memcpy(out, respBuf, 32);
    coprocTasksDone++;
    return true;
}

// ============ IMU (наклон) ============
bool coproc_get_imu(int16_t* pitch100, int16_t* roll100) {
    if (!espnowReady) return false;
    respReceived = false;
    if (!espnow_send(0x40, nullptr, 0)) return false;

    uint32_t t0 = millis();
    while (!respReceived && millis() - t0 < COPROC_TIMEOUT_MS) { delay(5); yield(); }
    if (!respReceived || respCmd != 0x41 || respLen < 4) return false;
    *pitch100 = (int16_t)(respBuf[0] | (respBuf[1] << 8));
    *roll100  = (int16_t)(respBuf[2] | (respBuf[3] << 8));
    return true;
}

// ============ Уровень шума (0..100) ============
bool coproc_get_noise(uint8_t* level) {
    if (!espnowReady) return false;
    respReceived = false;
    if (!espnow_send(0x50, nullptr, 0)) return false;

    uint32_t t0 = millis();
    while (!respReceived && millis() - t0 < COPROC_TIMEOUT_MS) { delay(5); yield(); }
    if (!respReceived || respCmd != 0x51 || respLen < 1) return false;
    *level = respBuf[0];
    return true;
}

// ============ Простые числа ============
bool coproc_primes(uint32_t N, uint16_t* out, uint16_t* count) {
    if (!espnowReady) return false;
    respReceived = false;
    uint8_t p[4];
    memcpy(p, &N, 4);
    if (!espnow_send(0x60, p, 4)) return false;

    uint32_t t0 = millis();
    while (!respReceived && millis() - t0 < COPROC_TIMEOUT_LONG) { delay(5); yield(); }
    if (!respReceived || respCmd != 0x61 || respLen < 2) return false;
    uint16_t cnt = respBuf[0] | (respBuf[1] << 8);
    if (cnt * 2 + 2 > respLen) cnt = (respLen - 2) / 2;
    memcpy(out, respBuf + 2, cnt * 2);
    *count = cnt;
    return true;
}

// ============ Отрисовка 128x64 ============
void drawCoprocFrame() {
    u8g2.firstPage();
    do {
        for (int y = 0; y < 64; y++)
            for (int x = 0; x < 128; x++) {
                int bit = y * 128 + x;
                if (coprocBmp[bit >> 3] & (0x80 >> (bit & 7)))
                    u8g2.drawPixel(x, y);
            }
    } while (u8g2.nextPage());
}

// ============ Setup / Loop ============
void coproc_setup() {
    delay(100);
    if (!espnow_init()) {
        Serial.println(F("ESP-NOW init FAILED"));
        coprocOnline = false;
        return;
    }
    Serial.println(F("ESP-NOW ready (ping via menu)"));
    coprocOnline = false;
}

void coproc_loop() {
    if (WiFi.getMode() == WIFI_AP) {
        if (espnowReady) {
            espnow_deinit();
            coprocOnline = false;
        }
    }
}

void coproc_disable() { espnow_deinit(); }

#endif