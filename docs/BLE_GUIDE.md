# BLE-транспорт: руководство (docs/BLE_GUIDE.md)

Как устройство ESP32-C3 отдаёт существующий TN-фрейм-протокол по BLE GATT
(транспорт Nordic UART Service, NUS), и как проверить его с ПК через
`tools/ble_test.py`.

## 1. Что это

Транспорт BLE — это ещё один канал для того же протокола, что и USB-serial
(`fr_*` в `src/main.cpp`): те же команды PING / GET_ADDRESS / SIGN_TX и те же
ответы 0x81/0x82/0x83/0x84/0x85/0x86. Меняется только транспорт: вместо
последовательного порта — GATT-узел Nordic UART Service.

Гаджет рекламируется (advertising) и ждёт подключений; ПК подключается,
подписывается на уведомления и шлёт фреймы в RX-характеристику.

## 2. UUID сервиса NUS

| Элемент | UUID | Направление | Свойства |
|---|---|---|---|
| Сервис (NUS) | `6e400000-b5a3-f393-e0a9-e50e24dcca9e` | — | — |
| TX (уведомления) | `6e400003-b5a3-f393-e0a9-e50e24dcca9e` | плата -> ПК | notify |
| RX (запись) | `6e400002-b5a3-f393-e0a9-e50e24dcca9e` | ПК -> плата | write / write-without-response |

Имена «TX»/«RX» даны со стороны платы: TX = передача данных с платы,
RX = приём данных на плате.

## 3. Фрейм-протокол (справочник)

Фрейм одинаков для USB-serial и BLE:

```
'T' 'N' | ver=1 | cmd | id | len u16 LE | payload | crc16 u16 LE
```

CRC16-CCITT-FALSE: init `0xFFFF`, полином `0x1021`, без рефлексии;
считается по байтам `ver..payload` (т.е. без магических `TN`), записывается
в конец фрейма **little-endian**.

### Команды и ответы

| Команда | Payload запроса | Ответ | Payload ответа |
|---|---|---|---|
| `0x01` PING | (пусто) | `0x81` | `PONG` (4 байта) |
| `0x02` GET_ADDRESS | (пусто) | `0x82` | 70 байт (см. ниже) |
| `0x02` GET_ADDRESS | (пусто) | `0x86` | 1 байт: код ошибки |
| `0x03` SIGN_TX | `[recip_uninit][BoC]` | `0x83` | 96 байт: `sig64 + bodyhash32` |
| `0x03` SIGN_TX | `[recip_uninit][BoC]` | `0x84` | (отклонено на устройстве) |
| `0x03` SIGN_TX | `[recip_uninit][BoC]` | `0x85` | (таймаут удержания OK) |
| `0x03` SIGN_TX | `[recip_uninit][BoC]` | `0x86` | 1 байт: код ошибки |

Раскладка 70 байт ответа `0x82` GET_ADDRESS:

| Смещение | Поле | Тип |
|---|---|---|
| `[0]` | версия | u8 |
| `[1]` | workchain | i8 |
| `[2:34]` | hash адреса (32 байта) | bytes |
| `[34:66]` | public key (32 байта) | bytes |
| `[66:70]` | network_id | i32 LE |

Коды ошибки `0x86` (совпадают с USB-серийными): `1` frame crc, `2` sign parse /
wallet_id, `3` unknown command, `4` frame too large, `5` busy / pending,
`6` frame version, `250` no wallet on device.

## 4. Замечания по безопасности

- **Секреты по BLE не передаются.** Протокол не содержит ни мнемоники, ни
  приватного ключа, ни PIN. Подпись выполняет только плата; ПК получает
  лишь публичные данные (адрес, public key, network_id) и готовую подпись.
- **Подтверждение — только физическим удержанием.** Для SIGN_TX плата
  показывает экран подтверждения; средства уходят только если пользователь
  удерживает кнопку OK на плате ~1,5 с. Никакое ПО (в т.ч. `ble_test.py`)
  не может подтвердить подпись автоматически.
- **Mainnet guard не изменился.** Плата/хост-приложение по-прежнему
  блокируют отправку в mainnet и неизвестные сети; разрешён только testnet
  (`network_id == -3`). BLE-транспорт этот guard не обходит.
- GATT-подключение не требует сопряжения/пары (см. troubleshooting).

## 5. Как запустить `tools/ble_test.py`

Скрипт самодостаточен (CRC и сборка фреймов внутри), зависит только от `bleak`.

```powershell
python -m pip install bleak        # один раз

# полный прогон: скан + PING + GET_ADDRESS
python tools/ble_test.py

# только PING/PONG
python tools/ble_test.py --ping-only

# другое имя рекламной трансляции
python tools/ble_test.py --name Cheatalka

# подключение прямо по адресу (без скана)
python tools/ble_test.py --address AA:BB:CC:DD:EE:FF

# демо SIGN_TX (подтверждение всё равно только удержанием OK на плате)
python tools/ble_test.py --sign-demo
```

Флаги:

| Флаг | По умолчанию | Назначение |
|---|---|---|
| `--name` | `ValetBoard` | подстрока имени для скана |
| `--address` | — | подключение по адресу, пропуская скан |
| `--ping-only` | выкл | только PING/PONG |
| `--sign-demo` | выкл | одно демо SIGN_TX (нужено физическое удержание OK) |
| `--boc-hex` | — | Hex неподписанного BoC для `--sign-demo` |
| `--scan-timeout` | `10` | длительность скана, с |
| `--timeout` | `10` | таймаут ответа на команду, с |
| `--sign-timeout` | `70` | таймаут результата SIGN_TX, с |

### Ожидаемый вывод

```
[..] scanning 10 s for a device named like 'ValetBoard' ...
[OK] found 'ValetBoard' at AA:BB:CC:DD:EE:FF (rssi -57 dBm)
[..] connecting ...
[OK] NUS service found; TX=6e400003-... (notify), RX=6e400002-... (write-without-response)
[OK] connected, MTU=185
[OK] subscribed to TX notifications
[..] PING ...
[OK] PING -> PONG
[..] GET_ADDRESS ...
[OK] GET_ADDRESS
     ver=5 workchain=0 network_id=-3
     address : 0:<64 hex>
     pubkey  : <64 hex>  (public key, not a secret)
```

Для `--sign-demo` скрипт сначала печатает предупреждение и просит ввести
`yes`; затем отправляет один SIGN_TX и печатает один из исходов
`0x83/0x84/0x85/0x86`. Без физического удержания OK плата ответит `0x85`.

## 6. Troubleshooting

- **Сопряжение не нужно.** Для GATT-чтения/записи NUS и уведомлений
  Windows не требует создания пары. Если система просит сопряжение —
  его можно отменить; транспорт работает без него.
- **MTU.** По умолчанию ATT MTU = 23 (20 байт на уведомление), поэтому
  70-байтовый ответ GET_ADDRESS приходит несколькими notification-чалями.
  `ble_test.py` собирает фреймы из потока байтов, поэтому это не проблема.
  Windows автоматически согласует больший MTU при подключении (печатается
  в строке `connected, MTU=...`).
- **Имя рекламной трансляции.** Скрипт ищет подстроку в имени. Если имя
  другое — укажите `--name <часть>` или подключитесь по `--address`.
- **Устройство не найдено.** Проверьте, что включён Bluetooth, плата
  запущена и рекламируется, нет другого приложения, держащего адаптер.
  Увеличьте `--scan-timeout`.
- **`250 no wallet on device`.** На плате нет кошелька — сначала создайте/
  импортируйте его на устройстве.
- **`5 busy / pending`.** Предыдущий SIGN_TX ещё не завершён; дождитесь
  исхода или перезагрузите плату.
- **Нет ответа PING.** Убедитесь, что прошита прошивка с BLE-транспортом и
  что вы подключились к нужному узлу (проверьте `--address`).

## 7. Связанные файлы

- `tools/ble_test.py` — CLI-клиент (этот тест).
- `src/main.cpp` — реализация фрейм-протокола (`fr_*`) и BLE-транспорта.
- `pc_app/` — ПК-приложение (USB-serial), использует тот же протокол.## Network

Since 2026-12-17 the project is MAINNET (networkGlobalId -239): the board advertises
the same NUS service, but GET_ADDRESS returns -239 and the app broadcasts to
toncenter.com mainnet only. Testnet firmware exists only via the
-DTON_WALLET_TESTNET=1 build flag.