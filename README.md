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

## TON wallet

Optional cold-wallet module (Wallet V5 R1 by default; V4 R2 only via
`TON_WALLET_VERSION=4`) under `src/wallet/`. Offline signing by the
device is implemented and testnet-verified (Etapa 5); mainnet broadcast
is refused by the host client by default (testnet only).
**The device does not send funds to mainnet yet** - device signing has
been tested only on testnet ("подпись на устройстве, testnet-проверено").
The default prod build uses `network_id=-239` (mainnet), so testnet
transfers run only on a debug+testnet build (`TON_WALLET_TESTNET=1`).
**Warning:** the throwaway `wtest` test wallet and the Etapa D wallet
were created on debug builds that print the seed to serial once - treat
their mnemonics as compromised and never use them for real funds.
The mnemonic
scheme is TON-native (ton-crypto), so a paper backup of the 24 words imports
in Tonkeeper/MyTonWallet with the same address. The private key exists in NVS
only as an AEAD (XChaCha20-Poly1305, Monocypher) blob encrypted with a key
derived from the user PIN via PBKDF2-HMAC-SHA256 (16-byte salt; iteration
count is `TON_PIN_PBKDF2_ITERATIONS` in `src/wallet/ton_wallet.h`).

PIN: exactly 6 characters from the fixed set `0-9a-z` (36 values per
position). Note the limits: 36^6 ≈ 2.2e9 possibilities is a usability
compromise, not secure-element protection - an attacker with a flash dump
can brute-force the PIN offline at KDF speed, and neither the failure
counter nor its increasing delays (which also live in flash) stop that;
they only slow online guessing on the device. Wipe-after-N-failures is
disabled by default (`TON_WALLET_PIN_WIPE_AFTER=0`). Wallet wipe is logical
(NVS entry deletion): records may remain recoverable from a raw flash dump
until their pages are erased and reused.

Build with `-DTON_WALLET_SELFTEST_RUN=1` (via `PLATFORMIO_BUILD_FLAGS`) to
enable the on-device vector self-test on demand (serial CLI `h`; it never
runs at boot). Flash encryption and secure boot
are not enabled by this firmware; do not run `erase_flash` - a normal
`pio run -t upload` rewrites only the application and preserves NVS/LittleFS.
Note: device settings on LittleFS were reset once by a full flash erase
during Etapa 4/5 bring-up; after `pio run -t erase` a normal upload is
required before first use.

User guide: [docs/USER_GUIDE.md](docs/USER_GUIDE.md). The device does **not** send funds to
mainnet (signing is testnet-verified only); mainnet requires a separate explicit decision.
Test wallets created on debug builds that print the seed are compromised - do not use them for
funds.

## Приложение ПК (testnet)

В каталоге `pc_app/` — локальное desktop-приложение (Windows, Python 3 + tkinter)
для тестового перевода через плату по USB-serial. Приложение НЕ хранит и НЕ
видит секретов: подпись выполняет плата, подтверждение — только удержанием OK
1,5 с на экране платы. Broadcast только в testnet (`network_id == -3`); при
иной сети сети отправка блокируется с показом причины.

Запуск:

```
cd pc_app
pip install pyserial
python app.py            # GUI
python test_protocol.py  # юнит-тесты протокола (без устройства)
python manual_test.py --port COM12 --dest 0:<hash> --amount-ton 0.05
```

Требования: Python 3.10+, Node.js на PATH и установленные `ton-check/node_modules`
(`npm install` в `ton-check/`) — сборка/обёртка BoC выполняется существующими
node-скриптами `gen_sign_boc.mjs` / `assemble_signed.mjs` / `wrap_external.mjs`.
Протокол прошивки не изменяется: используются существующие команды PING (0x01),
GET_ADDRESS (0x02), SIGN_TX (0x03) и ответы 0x83/0x84/0x85/0x86.

Опционально exe: `pip install pyinstaller; pyinstaller --onefile --windowed app.py`
(в каталоге `dist/`; node-скрипты при этом должны оставаться рядом с приложением
или быть добавлены в bundle).

## BLE-транспорт (тест)

Плата отдаёт тот же TN-фрейм-протокол (PING 0x01/0x81, GET_ADDRESS 0x02/0x82,
SIGN_TX 0x03/0x83-0x86) ещё и по BLE GATT через Nordic UART Service:
сервис `6e400000-b5a3-f393-e0a9-e50e24dcca9e`, TX-notify `6e400003-...`,
RX-write `6e400002-...`. Секреты по BLE не передаются, подпись выполняется
на плате, подтверждение — только удержанием OK; mainnet-guard не изменился.
Тест-клиент с ПК: `python tools/ble_test.py` (bleak; скан/подключение,
PING/PONG, GET_ADDRESS, опционально `--sign-demo` с физическим удержанием).
Подробности: [docs/BLE_GUIDE.md](docs/BLE_GUIDE.md).

## Privacy

This repository does not include personal Wi-Fi credentials, passwords, tokens, private keys, runtime captures, saved macros, vault contents, local machine paths, or user-specific configuration. Runtime data is stored on device LittleFS or in RAM and is not required to build the firmware.

## License

Project code is released under the MIT License; see [LICENSE](LICENSE). Third-party libraries and vendored components retain their original copyright notices and licenses. The vendored `ELECHOUSE_CC1101.h` retains its MIT permission notice; see [LICENSES/ELECHOUSE_CC1101-MIT.txt](LICENSES/ELECHOUSE_CC1101-MIT.txt).
## Mainnet migration (2026-12-17)

The project now targets MAINNET by default: firmware builds with TON_WALLET_TESTNET=0
(networkGlobalId -239); testnet builds only via -DTON_WALLET_TESTNET=1.
The phone app (Valet, AndroidStudioProjects\Valet) and pc_app broadcast only when the
board reports network_id == -239 (Guard). The old testnet wallet on the board was
wiped on 2026-12-17; a new mainnet wallet must be created on the board and funded
before real transfers.## Version

v2.0.0 — TON wallet edition: offline V5R1 wallet signing (mainnet), BLE GATT
transport (NUS), USB frame protocol, pc_app desktop client, selftest suite.
The boot log prints the firmware version (`Starting Cheatalka ... v2.0.0`).## Python-скрипты и подтверждение транзакций

В репозитории (и в zip-ассете релиза v2.0.0) лежат питон-скрипты:

- `pc_app/app.py` — GUI-клиент (tkinter): подключение к плате, сводка, запуск
  запроса на подпись, broadcast после сверки bodyhash.
- `pc_app/manual_test.py` — CLI-сценарий ручного перевода на плате.
- `pc_app/ton_protocol.py`, `pc_app/ton_http.py`, `pc_app/ton_broadcast.py`,
  `pc_app/test_protocol.py` — протокол/сеть/сборка BoC/тесты.
- `tools/ble_test.py` — BLE-проверка связи (PING / GET_ADDRESS).
- `tools/ton_host_client.py` — клиент по USB-serial (кадры TN-протокола).

ВАЖНО про подтверждение: ни один скрипт не подтверждает подпись сам.
Подписывает и подтверждает ТОЛЬКО плата физическим удержанием OK (1.5 с) на
своём экране review; скрипты лишь отправляют запрос (SIGN_TX), ждут результат
и делают broadcast только после совпадения bodyhash и проверки сети (guard).