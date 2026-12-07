# Cheatalka

Cheatalka is firmware for an ESP32-C3 SuperMini handheld controller with a 128x64 OLED display. The project includes local menus, a web dashboard, BLE HID, keyboard macros, IR remote control, CC1101, NRF24, Wake-on-LAN, Wi-Fi tools, password vault, reader, visual scenes, games, and optional coprocessor support.

## Build

PlatformIO is required.

```sh
pio run
pio run -t upload
pio run -t uploadfs
pio device monitor -b 115200
```

The default environment is `esp32-c3-supermini`. Build-time defaults for the local access point are:

- `WEB_AP_SSID`: `cheatalka`
- `WEB_AP_PASSWORD`: `change-me-1234`

Change `WEB_AP_PASSWORD` before flashing, or override these macros at build time. Do not commit real Wi-Fi credentials, tokens, personal data, or runtime vault data.

## Hardware

- Board: ESP32-C3 SuperMini
- OLED: SSD1306 128x64, SDA GPIO6, SCL GPIO7
- Buttons: UP/DOWN/ENTER resistor ladder on GPIO0, BACK GPIO3
- NRF24: CE GPIO1, CSN GPIO10, SCK GPIO4, MISO GPIO5, MOSI GPIO20
- CC1101: CSN GPIO2, shared SPI GPIO4/GPIO5/GPIO20, GDO0 GPIO9 optional
- IR TX: GPIO8
- CH9329: UART TX GPIO21

Check the actual wiring and local radio regulations before use.

## Privacy

This repository does not include personal Wi-Fi credentials, passwords, tokens, private keys, runtime captures, saved macros, vault contents, local machine paths, or user-specific configuration. Runtime data is stored on device LittleFS or in RAM and is not required to build the firmware.

## License

Project code is released under the MIT License; see [LICENSE](LICENSE). Third-party libraries and vendored components retain their original copyright notices and licenses. The vendored `ELECHOUSE_CC1101.h` retains its MIT permission notice; see [LICENSES/ELECHOUSE_CC1101-MIT.txt](LICENSES/ELECHOUSE_CC1101-MIT.txt).
