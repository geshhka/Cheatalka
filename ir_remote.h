// ir_remote.h — IR TX (только отправка) для ESP32-C3 SuperMini
// Пин задаётся через IR_TX_PIN при создании IRsend в главном .ino.
// Библиотека: IRremoteESP8266 (Library Manager)

#ifndef IR_REMOTE_H
#define IR_REMOTE_H

#include <Arduino.h>
#include <IRremoteESP8266.h>
#include <IRsend.h>

extern IRsend irsend;

void irSetup() {
    irsend.begin();
    Serial.printf("[IR] Ready on GPIO%d\n", IR_TX_PIN);
}

// ===== База кодов TV (NEC, 32 бита: адрес + ~адрес + команда + ~команда) =====
// Формат: { "Название", 0xADDRESS_COMMAND }

struct TVCode {
    const char* name;
    uint32_t code;
};

// Samsung
static const TVCode tvSamsung[] = {
    {"Power",       0xE0E040BF}, {"Mute",        0xE0E0F00F},
    {"Vol+",        0xE0E0E01F}, {"Vol-",        0xE0E0D02F},
    {"Ch+",         0xE0E048B7}, {"Ch-",         0xE0E008F7},
    {"Source",      0xE0E0807F}, {"Menu",        0xE0E058A7},
    {"OK",          0xE0E016E9}, {"Up",          0xE0E006F9},
    {"Down",        0xE0E08679}, {"Left",        0xE0E0A659},
    {"Right",       0xE0E06699}, {"Return",      0xE0E01AE5},
    {"Home",        0xE0E032CD}, {"Settings",    0xE0E0D827},
    {"Netflix",     0xE0E08877}, {"Prime",       0xE0E048B7},
};

// LG
static const TVCode tvLG[] = {
    {"Power",       0x20DF10EF}, {"Mute",        0x20DF906F},
    {"Vol+",        0x20DF40BF}, {"Vol-",        0x20DFC03F},
    {"Ch+",         0x20DF00FF}, {"Ch-",         0x20DF807F},
    {"Input",       0x20DFD02F}, {"Menu",        0x20DF20DF},
    {"OK",          0x20DF22DD}, {"Up",          0x20DF02FD},
    {"Down",        0x20DF827D}, {"Left",        0x20DFE01F},
    {"Right",       0x20DF609F}, {"Back",        0x20DF14EB},
    {"Home",        0x20DF708F}, {"Settings",    0x20DF4AB5},
    {"Netflix",     0x20DF8877}, {"Prime",       0x20DF08F7},
};

// Sony
static const TVCode tvSony[] = {
    {"Power",       0xA90}, {"Mute",        0x290},
    {"Vol+",        0x490}, {"Vol-",        0xC90},
    {"Ch+",         0x010}, {"Ch-",         0x810},
    {"Input",       0xA50}, {"Menu",        0xD5B},
    {"OK",          0xA70}, {"Up",          0x2F0},
    {"Down",        0xAF0}, {"Left",        0x2D0},
    {"Right",       0xCD0}, {"Back",        0xE3B},
    {"Home",        0xB90}, {"Options",     0xD5B},
};

// TCL / Roku TV
static const TVCode tvTCL[] = {
    {"Power",       0xE0E09966}, {"Mute",        0xE0E0F00F},
    {"Vol+",        0xE0E0E01F}, {"Vol-",        0xE0E0D02F},
    {"Ch+",         0xE0E048B7}, {"Ch-",         0xE0E008F7},
    {"Home",        0xE0E032CD}, {"Back",        0xE0E01AE5},
    {"Up",          0xE0E006F9}, {"Down",        0xE0E08679},
    {"Left",        0xE0E0A659}, {"Right",       0xE0E06699},
    {"OK",          0xE0E016E9}, {"Netflix",     0xE0E08877},
};

// Hisense
static const TVCode tvHisense[] = {
    {"Power",       0xFE013EC1}, {"Mute",        0xFE01F807},
    {"Vol+",        0xFE01E817}, {"Vol-",        0xFE0118E7},
    {"Ch+",         0xFE0108F7}, {"Ch-",         0xFE018877},
    {"Menu",        0xFE0158A7}, {"OK",          0xFE01D827},
    {"Up",          0xFE0128D7}, {"Down",        0xFE01A857},
    {"Left",        0xFE016897}, {"Right",       0xFE01E817},
    {"Back",        0xFE0148B7}, {"Home",        0xFE019867},
};

// Xiaomi TV
static const TVCode tvXiaomi[] = {
    {"Power",       0xFD02F00F}, {"Mute",        0xFD02708F},
    {"Vol+",        0xFD02E01F}, {"Vol-",        0xFD0210EF},
    {"Ch+",         0xFD0248B7}, {"Ch-",         0xFD02C837},
    {"Menu",        0xFD0258A7}, {"OK",          0xFD02D827},
    {"Up",          0xFD0228D7}, {"Down",        0xFD02A857},
    {"Left",        0xFD026897}, {"Right",       0xFD02E817},
    {"Back",        0xFD0238C7}, {"Home",        0xFD028877},
};

// Philips
static const TVCode tvPhilips[] = {
    {"Power",       0xE0E040BF}, {"Mute",        0xE0E0F00F},
    {"Vol+",        0xE0E0E01F}, {"Vol-",        0xE0E0D02F},
    {"Ch+",         0xE0E048B7}, {"Ch-",         0xE0E008F7},
    {"Menu",        0xE0E058A7}, {"OK",          0xE0E016E9},
    {"Up",          0xE0E006F9}, {"Down",        0xE0E08679},
    {"Left",        0xE0E0A659}, {"Right",       0xE0E06699},
    {"Back",        0xE0E01AE5}, {"Home",        0xE0E032CD},
};

// ===== Проекторы (NEC) =====
static const TVCode projEpson[] = {
    {"Power", 0xC1AA09F6}, {"Source", 0xC1AA29D6}, {"Menu", 0xC1AA59A6},
    {"OK", 0xC1AA49B6}, {"Up", 0xC1AA0DF2}, {"Down", 0xC1AA4DB2},
    {"Vol+", 0xC1AA21DE}, {"Vol-", 0xC1AAA15E}, {"Mute", 0xC1AAC936},
};
static const TVCode projBenQ[] = {
    {"Power", 0x000C10EF}, {"Source", 0x000C40BF}, {"Menu", 0x000C8877},
    {"OK", 0x000C28D7}, {"Up", 0x000C08F7}, {"Down", 0x000CC837},
    {"Vol+", 0x000CE01F}, {"Vol-", 0x000C609F}, {"Mute", 0x000CA05F},
};
static const TVCode projOptoma[] = {
    {"Power", 0x4CB3817E}, {"Source", 0x4CB3D12E}, {"Menu", 0x4CB351AE},
    {"OK", 0x4CB3A15E}, {"Up", 0x4CB3619E}, {"Down", 0x4CB3E11E},
    {"Vol+", 0x4CB311EE}, {"Vol-", 0x4CB3916E}, {"Mute", 0x4CB341BE},
};

// ===== Аудио / Саундбары (NEC) =====
static const TVCode audJBL[] = {
    {"Power", 0x8F7000FF}, {"Mute", 0x8F70807F}, {"Vol+", 0x8F7040BF},
    {"Vol-", 0x8F70C03F}, {"BT", 0x8F7020DF}, {"Source", 0x8F70A05F},
    {"Play", 0x8F70609F}, {"Next", 0x8F70E01F}, {"Prev", 0x8F7010EF},
};
static const TVCode audSamsung[] = {
    {"Power", 0xE0E040BF}, {"Mute", 0xE0E0F00F}, {"Vol+", 0xE0E0E01F},
    {"Vol-", 0xE0E0D02F}, {"Source", 0xE0E0807F}, {"Play", 0xE0E0E21D},
    {"Next", 0xE0E012ED}, {"Prev", 0xE0E0A25D},
};
static const TVCode audLG[] = {
    {"Power", 0x20DF10EF}, {"Mute", 0x20DF906F}, {"Vol+", 0x20DF40BF},
    {"Vol-", 0x20DFC03F}, {"Input", 0x20DFD02F}, {"Play", 0x20DF0DF2},
};

// ===== LED-ленты / RGB контроллеры (NEC) =====
static const TVCode ledRGB24[] = {
    {"ON", 0x00F7C03F}, {"OFF", 0x00F740BF}, {"Bright+", 0x00F700FF},
    {"Bright-", 0x00F7807F}, {"Red", 0x00F720DF}, {"Green", 0x00F7A05F},
    {"Blue", 0x00F7609F}, {"White", 0x00F7E01F}, {"Flash", 0x00F7D02F},
    {"Strobe", 0x00F7F00F}, {"Fade", 0x00F7C837}, {"Smooth", 0x00F7E817},
};
static const TVCode ledRGB44[] = {
    {"Power", 0x00FF02FD}, {"Pause", 0x00FF827D}, {"Bright+", 0x00FF3AC5},
    {"Bright-", 0x00FFBA45}, {"Red", 0x00FF1AE5}, {"Green", 0x00FF9A65},
    {"Blue", 0x00FFA25D}, {"White", 0x00FF22DD}, {"Auto", 0x00FFF00F},
    {"Fade", 0x00FFE01F}, {"Jump", 0x00FFD02F},
};

// ===== Категории и таблицы =====
static const char* const irCatNames[] = {"Телевизор", "Проектор", "Аудио", "LED-лента"};
static const int irCatCount = sizeof(irCatNames) / sizeof(irCatNames[0]);

struct TVBrand {
    const char* name;
    const TVCode* codes;
    int count;
    uint8_t cat;
};

static const TVBrand tvBrands[] = {
    {"Samsung",   tvSamsung,  sizeof(tvSamsung)/sizeof(TVCode),  0},
    {"LG",        tvLG,       sizeof(tvLG)/sizeof(TVCode),       0},
    {"Sony",      tvSony,     sizeof(tvSony)/sizeof(TVCode),     0},
    {"TCL",       tvTCL,      sizeof(tvTCL)/sizeof(TVCode),      0},
    {"Hisense",   tvHisense,  sizeof(tvHisense)/sizeof(TVCode),  0},
    {"Xiaomi",    tvXiaomi,   sizeof(tvXiaomi)/sizeof(TVCode),   0},
    {"Philips",   tvPhilips,  sizeof(tvPhilips)/sizeof(TVCode),  0},
    {"Epson",     projEpson,  sizeof(projEpson)/sizeof(TVCode),  1},
    {"BenQ",      projBenQ,   sizeof(projBenQ)/sizeof(TVCode),   1},
    {"Optoma",    projOptoma, sizeof(projOptoma)/sizeof(TVCode), 1},
    {"JBL",       audJBL,     sizeof(audJBL)/sizeof(TVCode),     2},
    {"Samsung S", audSamsung, sizeof(audSamsung)/sizeof(TVCode), 2},
    {"LG Audio",  audLG,      sizeof(audLG)/sizeof(TVCode),      2},
    {"RGB 24k",   ledRGB24,   sizeof(ledRGB24)/sizeof(TVCode),   3},
    {"RGB 44k",   ledRGB44,   sizeof(ledRGB44)/sizeof(TVCode),   3},
};
static const int tvBrandCount = sizeof(tvBrands)/sizeof(TVBrand);

// ===== API =====
void irSendCode(uint32_t necCode) {
    irsend.sendNEC(necCode, 32);
    delay(50); // пауза между повторами
}

void irSendTV(int brandIdx, int codeIdx) {
    if (brandIdx < 0 || brandIdx >= tvBrandCount) return;
    if (codeIdx < 0 || codeIdx >= tvBrands[brandIdx].count) return;
    irSendCode(tvBrands[brandIdx].codes[codeIdx].code);
}

int irGetCatCount() { return irCatCount; }
const char* irGetCatName(int cat) {
    if (cat < 0 || cat >= irCatCount) return "?";
    return irCatNames[cat];
}
int irGetBrandCountInCat(int cat) {
    int c = 0;
    for (int i = 0; i < tvBrandCount; i++) if (tvBrands[i].cat == cat) c++;
    return c;
}
int irGetBrandIdxInCat(int cat, int pos) {
    int c = 0;
    for (int i = 0; i < tvBrandCount; i++) {
        if (tvBrands[i].cat == cat) {
            if (c == pos) return i;
            c++;
        }
    }
    return 0;
}
uint8_t irGetBrandCat(int brandIdx) {
    if (brandIdx < 0 || brandIdx >= tvBrandCount) return 0;
    return tvBrands[brandIdx].cat;
}

const char* irGetBrandName(int idx) {
    if (idx < 0 || idx >= tvBrandCount) return "?";
    return tvBrands[idx].name;
}

int irGetBrandCount() { return tvBrandCount; }
int irGetCodeCount(int brandIdx) {
    if (brandIdx < 0 || brandIdx >= tvBrandCount) return 0;
    return tvBrands[brandIdx].count;
}

const char* irGetCodeName(int brandIdx, int codeIdx) {
    if (brandIdx < 0 || brandIdx >= tvBrandCount) return "?";
    if (codeIdx < 0 || codeIdx >= tvBrands[brandIdx].count) return "?";
    return tvBrands[brandIdx].codes[codeIdx].name;
}

#endif