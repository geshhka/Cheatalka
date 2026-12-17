# Отчёт — ПК-приложение testnet (pc_app)

Дата: 17.12.2026. Коммит `6a9d4be`. Mainnet не тронут, guard не снят.
Подпись выполняет плата; подтверждение — только физическим удержанием OK 1,5 с
на экране платы. Приложение секретов не принимает и не хранит.

## Структура

- `pc_app/ton_protocol.py` — кадры/CRC/serial (PING 0x01, GET_ADDRESS 0x02,
  SIGN_TX 0x03; ответы 0x83/0x84/0x85/0x86), guard `assert_network` (-3 только),
  парсинг сумм/комментариев/адресов (raw + friendly testnet), `verify_bodyhash`
  через `ton-check/assemble_signed.mjs`.
- `pc_app/ton_http.py` — toncenter **testnet v2** (keyless): состояние получателя,
  seqno-попытка, sendBoc, опрос транзакций, ссылка tonviewer.
- `pc_app/ton_broadcast.py` — сборка BoC / обёртка external / broadcast + опрос
  (через существующие node-скрипты `gen_sign_boc.mjs`, `wrap_external.mjs`).
- `pc_app/app.py` — tkinter UI: COM-порт + «Обновить», «Подключиться» (PING +
  GET_ADDRESS: адрес, сеть, версия), поля получатель/сумма TON/комментарий/seqno
  (+ «Запросить seqno»), сводка перед отправкой, кнопка
  «Подтвердите на плате: удержите OK 1,5 с. Back — отмена», статус «ждём
  подтверждения на плате» + «Отменить», блокировка повторного seqno, таймаут UI
  60 с = таймауту платы.
- `pc_app/manual_test.py` — ручной сценарий на плате (CLI, те же модули).
- `pc_app/test_protocol.py` — юнит-тесты без устройства (36).
- Раздел «Приложение ПК (testnet)» в корневом `README.md`.

## Запуск

```
cd pc_app
pip install pyserial
python app.py
python test_protocol.py
python manual_test.py --port COM12 --dest 0:<hash> --amount-ton 0.05
```

Требования: Python 3.10+, Node.js на PATH, `ton-check/node_modules` установлены.

## Вывод тестов (без устройства)

`python test_protocol.py` → `Ran 36 tests ... OK` (CRC-вектор 0x29B1, кадры
roundtrip/сплит/битый CRC/битый magic, разборы 0x82/0x83/0x84/0x85/0x86, guard
-3/-239/None, суммы (без float, строкой в nano), комментарий ≤128 байт, адреса
raw/friendly + отказ mainnet-формы + битый CRC, bodyhash match/mismatch,
sign_tx-потоки на фейковом serial).

## Ручной сценарий на плате (headless-часть выполнена мной)

`python manual_test.py --port COM12 --dest 0:cdac97c9… --amount-ton 0.05`:

```
[09:15:11] PING ...
[09:15:13] device: 0:60e8a5cd72782dc438ceb8f10d0fffbc7b30d09f918e0fd6b47b078653e99098 network_id=-3 ver=5
[09:15:14] recipient 0:cdac97c9… state=uninitialized bounce=False amount=50000000 nano comment='pc app test' seqno=0
[09:15:14] signing cell hash e03049de…; sending SIGN_TX, wait for the hold on the device (60 s)
[09:16:25] плата ждёт PIN/разблокировки: разблокируйте кошелёк на клавиатуре платы и повторите
```

Полный сценарий с хешем в tonviewer требует физических действий пользователя
(разблокировка кошелька на плате + удержание OK): повторите ту же команду после
разблокировки; хеш транзакции и ссылку tonviewer скрипт напечатает сам.
Плата сейчас висит на PIN-экране, потому что namespace wtest стёрт
selftest-прогоном, а default-кошелёк платы = скомпрометированный `0:60e8a5cd…`
(средств нет; для теста лучше пересоздать wtest или разблокировать свой кошелёк
на клавиатуре платы).

## Ревью безопасности (суб-агент, read-only)

- F1 (исправлено): `sign_tx` был вложен в `parse_sign_response` (отступ) → метод
  перенесён в `Device`, добавлены регрессионные тесты потоков sign/reject/timeout.
- F2 секреты: none — логи/метки несут только статусы, адреса, суммы, хеши, коды.
- F3 обход подтверждения: none — хост шлёт только кадры 0x01/0x02/0x03; CLI-символы
  клавиш не пишутся; подтверждение только физическое на плате.
- F4 guard: ok — `ton_http` знает только testnet-URL; `assert_network(-3)` перед
  каждым broadcast в app.py и manual_test.py; mainnet-friendly форма получателя
  отклоняется; сеть != -3 → отправка заблокирована с причиной.
- F5 bodyhash: ok — сравнение полных 32 байт; mismatch → return до broadcast.
- F6 паритет с прошивкой: ok — магические байты/CRC/длины/коды совпадают с `src/main.cpp`;
  добавлен код 6 в ERR_NAMES.
- F7 прочее: subprocess без shell, с timeout; повторный вызов assemble убран;
  seqno-парсинг в manual_test защищён.

## Не сделано

- Телефонное приложение, BLE, mainnet — вне объёма.
- seqno из toncenter: `getWalletInformation` v2 не возвращает поле seqno
  (проверено на testnet) — приложение предлагает ручной ввод и по умолчанию 0;
  источник задокументирован.
- GUI-приложение не запускалось в моём окружении (нужен интерактивный десктоп
  пользователя); протокольный путь проверен manual_test.py и юнит-тестами.
