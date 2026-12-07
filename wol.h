// wol.h — Wake-on-LAN для ESP32-C3 SuperMini
// Требует: WakeOnLan (a0z), ArduinoJson
// Зависит от: coproc.h / main .ino (использует wolDetachEspNow())

#ifndef WOL_H
#define WOL_H

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <WakeOnLan.h>
#include <LittleFS.h>
#include <ArduinoJson.h>

extern "C" {
  #include "lwip/etharp.h"
  #include "lwip/netif.h"
  #include "lwip/ip_addr.h"
}

void wolDetachEspNow();
void wolScanTick();

#define WOL_NETWORKS_FILE "/config/wol_networks.json"
#define WOL_DEVICES_FILE  "/config/wol_devices.json"
#define WOL_MAX_NETWORKS  10
#define WOL_MAX_DEVICES   32

WiFiUDP wolUDP;
WakeOnLan WOL(wolUDP);

struct WolNetwork {
    String ssid;
    String pass;
};

struct WolDevice {
    IPAddress ip;
    uint8_t   mac[6];
    char      macStr[18];
};

WolNetwork wolNetworks[WOL_MAX_NETWORKS];
int wolNetworkCount = 0;

WolDevice wolDevices[WOL_MAX_DEVICES];      // найденные в текущем скане
int wolDeviceCount = 0;

WolDevice wolSavedDevices[WOL_MAX_DEVICES]; // сохранённые в FS
int wolSavedCount = 0;

extern int wolNetworkIdx;
extern int wolDeviceIdx;
extern int wolSavedIdx;
bool wolConnected = false;
bool wolScanning = false;
uint32_t wolScanStart = 0;
int wolScanCurrentIp = 0;

// ---------- Загрузка / сохранение сетей ----------
void wolLoadNetworks() {
    wolNetworkCount = 0;
    if (!LittleFS.exists(WOL_NETWORKS_FILE)) return;
    File f = LittleFS.open(WOL_NETWORKS_FILE, "r");
    if (!f) return;
    DynamicJsonDocument doc(1024);
    if (deserializeJson(doc, f)) { f.close(); return; }
    f.close();
    JsonArray arr = doc.as<JsonArray>();
    for (JsonObject obj : arr) {
        if (wolNetworkCount >= WOL_MAX_NETWORKS) break;
        wolNetworks[wolNetworkCount].ssid = obj["ssid"].as<String>();
        wolNetworks[wolNetworkCount].pass = obj["pass"].as<String>();
        wolNetworkCount++;
    }
}

void wolSaveNetworks() {
    DynamicJsonDocument doc(1024);
    JsonArray arr = doc.to<JsonArray>();
    for (int i = 0; i < wolNetworkCount; i++) {
        JsonObject obj = arr.createNestedObject();
        obj["ssid"] = wolNetworks[i].ssid;
        obj["pass"] = wolNetworks[i].pass;
    }
    File f = LittleFS.open(WOL_NETWORKS_FILE, "w");
    if (f) { serializeJson(doc, f); f.close(); }
}

void wolAddNetwork(const String& ssid, const String& pass) {
    for (int i = 0; i < wolNetworkCount; i++) {
        if (wolNetworks[i].ssid == ssid) {
            wolNetworks[i].pass = pass;
            wolSaveNetworks();
            return;
        }
    }
    if (wolNetworkCount < WOL_MAX_NETWORKS) {
        wolNetworks[wolNetworkCount].ssid = ssid;
        wolNetworks[wolNetworkCount].pass = pass;
        wolNetworkCount++;
        wolSaveNetworks();
    }
}

void wolDeleteNetwork(int idx) {
    if (idx < 0 || idx >= wolNetworkCount) return;
    for (int i = idx; i < wolNetworkCount - 1; i++)
        wolNetworks[i] = wolNetworks[i + 1];
    wolNetworkCount--;
    wolSaveNetworks();
}

// ---------- Сохранённые устройства ----------
void wolLoadDevices() {
    wolSavedCount = 0;
    if (!LittleFS.exists(WOL_DEVICES_FILE)) return;
    File f = LittleFS.open(WOL_DEVICES_FILE, "r");
    if (!f) return;
    DynamicJsonDocument doc(4096);
    if (deserializeJson(doc, f)) { f.close(); return; }
    f.close();
    JsonArray arr = doc.as<JsonArray>();
    for (JsonObject obj : arr) {
        if (wolSavedCount >= WOL_MAX_DEVICES) break;
        String ipStr  = obj["ip"].as<String>();
        String macStr = obj["mac"].as<String>();
        IPAddress ip;
        if (!ip.fromString(ipStr)) continue;
        unsigned int m[6];
        if (sscanf(macStr.c_str(), "%x:%x:%x:%x:%x:%x",
                   &m[0], &m[1], &m[2], &m[3], &m[4], &m[5]) != 6) continue;
        wolSavedDevices[wolSavedCount].ip = ip;
        for (int i = 0; i < 6; i++)
            wolSavedDevices[wolSavedCount].mac[i] = (uint8_t)m[i];
        strncpy(wolSavedDevices[wolSavedCount].macStr, macStr.c_str(), 17);
        wolSavedDevices[wolSavedCount].macStr[17] = 0;
        wolSavedCount++;
    }
}

void wolSaveDevices() {
    DynamicJsonDocument doc(4096);
    JsonArray arr = doc.to<JsonArray>();
    for (int i = 0; i < wolSavedCount; i++) {
        JsonObject obj = arr.createNestedObject();
        obj["ip"]  = wolSavedDevices[i].ip.toString();
        obj["mac"] = wolSavedDevices[i].macStr;
    }
    File f = LittleFS.open(WOL_DEVICES_FILE, "w");
    if (f) { serializeJson(doc, f); f.close(); }
}

bool wolSaveFoundDevice(const IPAddress& ip, const uint8_t* mac) {
    for (int i = 0; i < wolSavedCount; i++) {
        if (memcmp(wolSavedDevices[i].mac, mac, 6) == 0) {
            wolSavedDevices[i].ip = ip;
            return false;
        }
    }
    if (wolSavedCount < WOL_MAX_DEVICES) {
        wolSavedDevices[wolSavedCount].ip = ip;
        memcpy(wolSavedDevices[wolSavedCount].mac, mac, 6);
        snprintf(wolSavedDevices[wolSavedCount].macStr, 18,
                 "%02X:%02X:%02X:%02X:%02X:%02X",
                 mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
        wolSavedCount++;
        return true;
    }
    return false;
}

void wolDeleteSaved(int idx) {
    if (idx < 0 || idx >= wolSavedCount) return;
    for (int i = idx; i < wolSavedCount - 1; i++)
        wolSavedDevices[i] = wolSavedDevices[i + 1];
    wolSavedCount--;
    wolSaveDevices();
}

// ---------- Подключение (ESP32) ----------
bool wolConnectTo(int idx) {
    if (idx < 0 || idx >= wolNetworkCount) return false;

    wolDetachEspNow();

    // Полный сброс WiFi — на ESP32 это надёжнее, чем просто mode(WIFI_OFF)
    WiFi.persistent(false);
    WiFi.disconnect(true, true);     // отключить + стереть креды
    delay(100);

    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(false);    // чтобы статус не «прыгал» во время скана
    WiFi.setSleep(false);            // отключаем modem-sleep — критично для ARP-скана
    WiFi.begin(wolNetworks[idx].ssid.c_str(), wolNetworks[idx].pass.c_str());

    unsigned long start = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - start < 15000) {
        delay(200);                  // delay() уже yield'ит на ESP32
    }

    if (WiFi.status() == WL_CONNECTED) {
        WOL.calculateBroadcastAddress(WiFi.localIP(), WiFi.subnetMask());
        wolConnected = true;
        return true;
    }
    wolConnected = false;
    return false;
}

void wolDisconnect() {
    wolScanning = false;
    WiFi.disconnect(true, true);
    WiFi.mode(WIFI_OFF);
    wolConnected = false;
    wolDetachEspNow();
}

// ---------- Сканирование ----------
void wolStartScan() {
    wolDeviceCount = 0;
    wolScanCurrentIp = 1;
    wolScanning = true;
    wolScanStart = millis();
}

void wolResumeScan() {
    if (wolScanCurrentIp <= 254) {
        wolScanning = true;
        wolScanStart = millis();
    }
}

void wolStopScan() {
    wolScanning = false;
}

// ОДИН IP за тик. Не блокирует кнопки.
// ARP-запрос напрямую через lwIP (без ping-библиотеки).
void wolScanTick() {
    if (!wolScanning) return;
    if (!wolConnected || WiFi.status() != WL_CONNECTED) { wolScanning = false; return; }
    if (netif_default == nullptr) { wolScanning = false; return; }

    IPAddress local = WiFi.localIP();

    while (wolScanCurrentIp <= 254) {
        int cur = wolScanCurrentIp++;
        if (cur == local[3]) continue;

        ip4_addr_t requestIP;
        IP4_ADDR(&requestIP, local[0], local[1], local[2], cur);
        etharp_request(netif_default, &requestIP);

        delay(15);

        struct eth_addr* eth_ret = nullptr;
        const ip4_addr_t* ip_ret = nullptr;
        if (etharp_find_addr(netif_default, &requestIP, &eth_ret, &ip_ret) >= 0 && eth_ret) {
            bool bad = true;
            for (int i = 0; i < 6; i++) if (eth_ret->addr[i]) { bad = false; break; }
            if (eth_ret->addr[0] & 0x01) bad = true;

            if (!bad && wolDeviceCount < WOL_MAX_DEVICES) {
                IPAddress foundIP(local[0], local[1], local[2], cur);
                bool dup = false;
                for (int j = 0; j < wolDeviceCount; j++) {
                    if (memcmp(wolDevices[j].mac, eth_ret->addr, 6) == 0) {
                        dup = true;
                        wolDevices[j].ip = foundIP;
                        break;
                    }
                }
                if (!dup) {
                    wolDevices[wolDeviceCount].ip = foundIP;
                    memcpy(wolDevices[wolDeviceCount].mac, eth_ret->addr, 6);
                    snprintf(wolDevices[wolDeviceCount].macStr, 18,
                             "%02X:%02X:%02X:%02X:%02X:%02X",
                             eth_ret->addr[0], eth_ret->addr[1], eth_ret->addr[2],
                             eth_ret->addr[3], eth_ret->addr[4], eth_ret->addr[5]);
                    wolDeviceCount++;
                }
            }
        }
        return;
    }
    wolScanning = false;
}

// ---------- Отправка ----------
void wolSend(int idx) {
    if (idx < 0 || idx >= wolDeviceCount) return;
    WOL.sendMagicPacket(wolDevices[idx].mac, 6);
}

void wolSendSaved(int idx) {
    if (idx < 0 || idx >= wolSavedCount) return;
    WOL.sendMagicPacket(wolSavedDevices[idx].mac, 6);
}

#endif