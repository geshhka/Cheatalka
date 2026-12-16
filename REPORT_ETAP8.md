# Отчёт — Этап 8 (продуктовая доработка, подготовка к mainnet-решению)

Дата: 16.12.2026. Mainnet-перевод НЕ выполнялся; host-guard не снимался.
Коммит: `d806ac1a6c4969107853d17995dc366ab786b76a` (`d806ac1`).

## Изменения

- `src/wallet/ton_device.cpp`: сеть в заголовке первой страницы («Получатель TESTNET/MAINNET»);
  network-aware подпись экрана адреса; ярлык `until:`; экран-сообщения «Отменено» (reject),
  «Таймаут запроса» (60 с); `ton_wallet_ui_notice`; **фикс касательной строки** на raw-странице
  адреса: базлайны 22/32/42/52 вместо 24/34/44/54 (последняя строка больше не касается
  подсказки 5×8 на baseline 62).
- `src/wallet/ton_device.h`, `src/main.cpp`: notice «Не распознано» при parse-fail.
- `src/wallet/ton_keys.cpp/.h`, `src/wallet/ton_selftest.cpp`: BIP39/SLIP-0010 и всё тело
  selftest-TU загейчены `TON_WALLET_SELFTEST_RUN` (в prod пустой TU, мёртвого кода нет).
- `docs/USER_GUIDE.md` (новый): создание кошелька, запись 24 слов, сверка в Tonkeeper,
  testnet-перевод через хост, смысл экранов, коды ошибок, mainnet-запрет.
- `README.md`: ссылка на guide + заметки (mainnet не отправляет; testnet-only до отдельного
  решения).
- `REPORT_ETAP4-7.md`: раздел Этапа 8 + mainnet-готовность + SHA/размер prod.
- `.gitignore`: добавлены `.work/`, `ton-check/node_modules/`, `__pycache__/`.
- Удалён устаревший `ETAP4_REPORT.md` (содержал тестовый PIN).

## 1. Таблица экранов подтверждения (расчёт)

Метрики шрифтов взяты из заголовков u8g2 (`u8g2_fonts.c`) и подтверждены самим устройством
в selftest (`font5x8 h=8 a=6 d=-1`, `font6x12 h=12 a=7 d=-2`):
ячейка 6×12 — ascent 7 / descent 2; ячейка 5×8 — ascent 6 / descent 1.
Габарит строки при baseline `b`: `[b-7, b+2]` для 6×12, `[b-6, b+1]` для 5×8.
Ширина — верхняя граница `x + chars × cell` (глиф не шире ячейки).

Вывод расчёта (`.work/screen_table.py` → `.work/screen_table_output.txt`):

```
--- REVIEW page (title/line1/line2/hint/counter) ---
  title      font=6x12 x=2   baseline=14  chars=18  width<=110  box=[7,16] OK
  line1      font=6x12 x=2   baseline=32  chars=19  width<=116  box=[25,34] OK
  line2      font=6x12 x=2   baseline=48  chars=17  width<=104  box=[41,50] OK
  hint       font=5x8  x=0   baseline=62  chars=19  width<=95   box=[56,63] OK
  pageno     font=5x8  x=100 baseline=62  chars=3   width<=115  box=[56,63] OK
  => PASS
--- ADDRESS friendly page ---
  label      font=6x12 x=2   baseline=11  chars=19  width<=116  box=[4,13] OK
  line1      font=6x12 x=2   baseline=26  chars=16  width<=98   box=[19,28] OK
  line2      font=6x12 x=2   baseline=38  chars=16  width<=98   box=[31,40] OK
  line3      font=6x12 x=2   baseline=50  chars=16  width<=98   box=[43,52] OK
  hint       font=5x8  x=2   baseline=62  chars=25  width<=127  box=[56,63] OK
  => PASS
--- ADDRESS raw page (after fix) ---
  label      font=6x12 x=2   baseline=11  chars=19  width<=116  box=[4,13] OK
  line1      font=6x12 x=2   baseline=22  chars=17  width<=104  box=[15,24] OK
  line2      font=6x12 x=2   baseline=32  chars=17  width<=104  box=[25,34] OK
  line3      font=6x12 x=2   baseline=42  chars=17  width<=104  box=[35,44] OK
  line4      font=6x12 x=2   baseline=52  chars=15  width<=92   box=[45,54] OK
  hint       font=5x8  x=2   baseline=62  chars=25  width<=127  box=[56,63] OK
  => PASS
--- 6x12 minimum check (сумма/адрес/сеть) ---
  Сумма TON title                    font=6x12 -> OK (>=6x12)
  Сумма line1 (TON)                  font=6x12 -> OK (>=6x12)
  Сумма line2 (nano)                 font=6x12 -> OK (>=6x12)
  Адрес title                        font=6x12 -> OK (>=6x12)
  Адрес lines                        font=6x12 -> OK (>=6x12)
  сеть в title (TESTNET/MAINNET)     font=6x12 -> OK (>=6x12)
  label адреса                       font=6x12 -> OK (>=6x12)
  адрес friendly/raw lines           font=6x12 -> OK (>=6x12)
=== TABLE: PASS ===
```

Итог: на всех страницах подтверждения сумма, адрес и сеть нарисованы 6×12 (не мельче);
нижняя граница всех страниц ≤ 63; пересечений габаритов нет; на raw-странице адреса после
фикса зазор до подсказки 1 px (строки [45,54] и [56,63]).

Фактические ширины, измеренные устройством в selftest: подсказка адреса 5×8 = 124 px
(`wAddrHint=124`), заголовок адреса 6×12 = 112 px (`wAddrHead=112`) — обе ≤ 128.

## 2. Фикс касательной строки (raw-страница адреса)

Было: строки 24/34/44/54 (6×12), последняя габарит [47,56]; подсказка 5×8 baseline 62,
габарит [56,63] — общая строка 56 (касание). Стало: 22/32/42/52 → [15,24],[25,34],[35,44],
[45,54]; зазор до [56,63] = 1 px. Friendly-страница не менялась (26/38/50 → [43,52],
зазор до [56,63] = 3 px). Проверено расчётом выше и сборкой.

## 3. Коммит и полные выводы тестов

Коммит: `d806ac1a6c4969107853d17995dc366ab786b76a`.

### 3.1 Debug selftest (полный вывод)

Команда: сборка `PLATFORMIO_BUILD_FLAGS="-DTON_WALLET_DEBUG_PRINT_SEED=1
-DTON_WALLET_SELFTEST_RUN=1 -DTON_WALLET_TESTNET=1"`, `pio run -t upload`, затем
`python .work/run_selftest.py` (отправляет `h` по COM12; raw-лог `.work/etap8_selftest_full.log`):

```
CH9329 ready (UART0 TX=21, RX off -> GPIO20 = SPI MOSI)
ESP-NOW ready (ping via menu)
[IR] Ready on GPIO8
[CC1101] chip OK (part=0x00 ver=0x14)
[CC1101] Ready (RAW OOK)
[NRF24] chip OK
Ready
[wallet-selftest] sha256_abc PASS
[wallet-selftest] pbkdf2_hmac_sha256_iter1 PASS
[wallet-selftest] pbkdf2_hmac_sha256_iter4096 PASS
[wallet-selftest] bip39_entropy_to_mnemonic_128 PASS
[wallet-selftest] bip39_entropy_to_mnemonic_256 PASS
[wallet-selftest] bip39_mnemonic_to_seed_128_trezor PASS
[wallet-selftest] bip39_mnemonic_to_seed_256_trezor PASS
[wallet-selftest] slip0010_vector1_master PASS
[wallet-selftest] slip0010_vector1_child_hardened PASS
[wallet-selftest] ed25519_rfc8032_test1 PASS
[wallet-selftest] slip0010_ton_path5_deterministic PASS
[wallet-selftest] v4r2_code_hash PASS
[wallet-selftest] v4r2_address_wc0_all_friendly PASS
[wallet-selftest] v4r2_address_wcm1_friendly PASS
[wallet-selftest] v5r1_code_hash PASS
[wallet-selftest] v5r1_wallet_id PASS
[wallet-selftest] v5r1_address_mainnet PASS
[wallet-selftest] v5r1_address_testnet PASS
[wallet-selftest] v5r1_address_wc_minus1 PASS
[wallet-selftest] v5r1_address_subwallet PASS
[wallet-selftest] parse_fixture_fields PASS
[wallet-selftest] parse_fixture_crc_variant PASS
[wallet-selftest] sign_fixture_matches_ton_core PASS
[wallet-selftest] v5r1_parse_sign_fixture PASS
[wallet-selftest] jetton_fixture_rejected PASS
[wallet-selftest] parse_rejects_bad_inputs PASS
[wallet-selftest] ton_native_vector PASS
[wallet-selftest] ton_native_addr=0:1867eadc85b6872b8214902bdcca5dd5f2ca5c0273bc20144236f4b76ab7be09 PASS
[wallet-selftest] ton_native_indexes_acceptable PASS
[wallet-selftest] pin_charset PASS
[wallet-selftest] font5x8 h=8 a=6 d=-1 wBoth=104 wDown=49 wBack=49 wOk=94 wAddrHint=124 PASS
[wallet-selftest] font6x12 h=12 a=7 d=-2 wAddrHead=112 PASS
[wallet-selftest] pin_pbkdf2_ms=1492 PASS
[wallet-selftest] wallet_storage_roundtrip_wtest PASS
[wallet-selftest] rng_gen_attempts=296 PASS
[wallet-selftest] done passed=35 failed=0
```

### 3.2 Негативы (полный вывод с командами)

Лог `.work/etap8_negatives_full.log` (каждая команда после `=== CMD ===`):

```
=== CMD: python tools/ton_host_client.py --jetton --create-wtest --dest 0:cdac97c9162b2e141ad4463828b2a70efdf8762b97e83563f352becf902e88a6 --amount 100000000 --comment etap8 neg ===
ERR_PARSE from device, code: 2
=== CMD: python .work/probe_over.py ===
OVERSIZED -> ('0x86', 99, '04')
=== CMD: python tools/ton_host_client.py --bad-crc --create-wtest --dest 0:cdac97c9162b2e141ad4463828b2a70efdf8762b97e83563f352becf902e88a6 --amount 100000000 --comment etap8 neg ===
BAD-CRC test -> cmd: 0x86 payload: 01
=== CMD: python .work/probe_over.py ===
OVERSIZED -> ('0x86', 99, '04')
=== CMD: python tools/ton_host_client.py --action reject --create-wtest --dest 0:cdac97c9162b2e141ad4463828b2a70efdf8762b97e83563f352becf902e88a6 --amount 100000000 --comment etap8 neg ===
REJECT test -> cmd: 0x84
=== CMD: python .work/probe_over.py ===
OVERSIZED -> ('0x86', 99, '04')
=== CMD: python tools/ton_host_client.py --action short --create-wtest --dest 0:cdac97c9162b2e141ad4463828b2a70efdf8762b97e83563f352becf902e88a6 --amount 100000000 --comment etap8 neg ===
SHORT-press immediate frame (expect None): None
SHORT-press then Back -> cmd: 0x84
=== CMD: python .work/probe_over.py ===
OVERSIZED -> ('0x86', 99, '04')
=== CMD: python tools/ton_host_client.py --tamper --create-wtest --dest 0:cdac97c9162b2e141ad4463828b2a70efdf8762b97e83563f352becf902e88a6 --amount 100000000 --comment etap8 neg ===
SIG: 1b3276edeaa9d85dac84cf8fefd333c2267acdf3b81edb7762c8306255ec09791422d7651549ee9ffcc21ae3c54388298a4ded96f01af048332d4509aff27001
assembled hash: 57e8181a7cf76f24f27a6f1a2b366e94034c3a5859c6b439133ac51f58dc960c match: True
TAMPER test assembled hash: b8a434d98fd71dfabfd8e498772eb592e50435590967e1c8325a28c3f254f520 device bodyhash match: False
TAMPER_MISMATCH_REFUSED
=== CMD: python .work/probe_over.py ===
OVERSIZED -> ('0x86', 99, '04')
=== CMD: python tools/ton_host_client.py --action timeout --create-wtest --dest 0:cdac97c9162b2e141ad4463828b2a70efdf8762b97e83563f352becf902e88a6 --amount 100000000 --comment etap8 neg ===
TIMEOUT test -> cmd: 0x85
=== CMD: python .work/probe_over.py ===
OVERSIZED -> ('0x86', 99, '04')
```

Расшифровка кодов: `0x86` = кадр отклонён/ошибка транспорта (payload 01 = bad CRC,
04 = oversized); `0x84` = отменено пользователем; `0x85` = таймаут; `ERR_PARSE code=2`
= сообщение не распознано (jetton). Tamper: устройство отказало, потому что bodyhash
подписанного != показанному (match: False → REFUSED).

### 3.3 Prod-сборка (после фикса)

- SHA-256 `31F72FDAF40619EBD0E7F60336D4B26087398075098B5A817DF918246E71073C`
  (build_prod9b, с serial-логом причин отказа; предыдущая `396F70A7…87B3`
  заменена сборкой с логом)
- Размер **1 433 680 байт**; RAM **118916** / Flash **1365082** (pio run, build_prod9b.log)
- Байт-аудит (6 маркеров: wallet-test, wallet-selftest, TEMP-DIAG, тестовый PIN,
  TON_WALLET_DEBUG_PRINT_SEED, wallet-debug-seed): все NOT FOUND
- Boot ~1 с, selftest-строк 0; mainnet-guard цел

## 4. Список страниц для фото (нумерованный)

Снимать на debug+testnet-сборке (wtest создаётся флагом `--create-wtest`; prod-сборку
для фото не шить). Команды из каталога проекта, COM12:

1. Подтверждение стр. 1/8 — «Получатель TESTNET» (raw-адрес, чанк 1)
2. Подтверждение стр. 2/8 — «Получатель TESTNET» (чанк 2)
3. Подтверждение стр. 3/8 — «Адрес TESTNET» (friendly, чанк 1)
4. Подтверждение стр. 4/8 — «Адрес TESTNET» (чанк 2)
5. Подтверждение стр. 5/8 — «Сумма TON»
6. Подтверждение стр. 6/8 — «Режим»
7. Подтверждение стр. 7/8 — «Комментарий»
8. Подтверждение стр. 8/8 — «Seqno»
9. «ВНИМАНИЕ» (bounce → uninit, средства вернутся)
10. «Отменено» (reject)
11. «Таймаут» (timeout 60 с)

Как получить:
- Страницы 1–8: `python tools/ton_host_client.py --create-wtest --dest 0:cdac97c9162b2e141ad4463828b2a70efdf8762b97e83563f352becf902e88a6 --amount 100000000 --comment etap8 neg`
  → устройство показывает review-страницы; в течение 60 с листать Down и фотографировать
  1–8 по порядку (после 60 с сам перещёлкнёт в «Таймаут»).
- Страница 9: тот же comando с `--allow-bounce-uninit` (запрос с bounce=1 на
  неинициализированный получатель) → первая страница «ВНИМАНИЕ».
- Страница 10: тот же comando с `--action reject`.
- Страница 11: тот же comando с `--action timeout` (или просто не нажимать ничего 60 с).

## 5. Mainnet-готовность (блокеры, doc-only)

1. Сторонний аудит кода (криптопуть/подпись).
2. Проверка bounce-флага в action-части на реальной сети.
3. Бэкап и восстановление из 24 слов (процедура + тест на testnet).
4. Лимиты сумм и контроль seqno/двойных трат.
5. Отдельное явное решение пользователя на снятие host-guard.

## 6. Диагностика ERR_PARSE (code 2) при обычном переводе (testnet)

Воспроизведение: `python tools/ton_host_client.py --no-create --dest 0:cdac97c9…e88a6
--amount 100000000 --comment "etap8 neg"`; наблюдение: `cmd=0x86 payload=02`,
signing cell hash `1593f109…`.

### 6.1 Место в прошивке (файл, строка, условие)

- `src/main.cpp:3808-3809`: `if (!ton_wallet_sign_begin(boc_pl, boc_len, recip_uninit))
  fr_send_err(id, 2);` — кадровый код 2 = ЛЮБОЙ отказ sign_begin; внутренний
  `TonParseError` по проводу не передаётся (поэтому jetton и этот случай оба «code 2»).
- `src/wallet/ton_device.cpp:1122` (`ton_wallet_sign_begin`):
  `if (!ton_parse_sign_request(boc, len, wid, ver, &g_sign_req, &err)) return false;`
- `src/wallet/ton_message.cpp:439-440`: `if (out->wallet_id != expected_wallet_id)
  return fail_with(out_err, TON_PARSE_ERR_WALLET_ID);` — сработавшая проверка (код 5).
- Причина добавлена в serial-лог (код + имя проверки, без секретов):
  `[sign] fail reason=parse err=5(WALLET_ID)` (тон_device.cpp, все точки отказа
  sign_begin теперь логируют `reason=`).

### 6.2 Разбор того же BoC на хосте (@ton/core 0.63.1, `ton-check/analyze_boc.mjs`)

Вывод: `.work/analyze_out.txt`. TL-B валиден полностью: opcode `0x7369676e`,
wallet_id word `0x7ffffffd`, valid_until `0xffffffff`, seqno 0, sendMsg tag
`0x0ec3c86d` mode 3, bounce=false, src addr_none, dest `EQDNrJfJF…`,
value 100000000, comment `"etap8 neg"`, без хвоста. Не проходит проверку против
mainnet-устройства поле **wallet_id**: слово `0x7ffffffd` кодирует
networkGlobalId=-3 (testnet); mainnet-устройство ожидает `0x7fffff11`
(-239 ^ 0x80000000). На testnet-устройстве то же слово совпадает — поэтому на
debug+testnet сборках перевод проходил.

### 6.3 Сравнение с фикстурами Этапа B/7

Фикстуры (`kV5FixtureSigningBoc`, wallet_id word `0x7ffffffd`) парсились на
debug+testnet сборках — сеть в BoC и в прошивке совпадала. Не изменилось: парсер,
логика BoC на хосте, версия кошелька (v5r1 wc0 sub0). Изменилось только окружение
прогона: команда выполнялась против **prod (mainnet -239)** сборки, тогда как
`gen_sign_boc.mjs` с Этапа B жёстко кодировал `networkGlobalId: -3`.

### 6.4 Минимальный фикс + фикстура в selftest

- `tools/ton_host_client.py`: network id берётся из ответа GET_ADDRESS (байты 66..70,
  уже парсились) и передаётся в `gen_sign_boc.mjs`; флаг `--net-id` для диагностики.
- `ton-check/gen_sign_boc.mjs`: 7-й аргумент networkGlobalId (по умолчанию -3).
- `src/wallet/ton_fixtures.h`: `kV5FixtureMainnetNetBoC` (то же сообщение,
  wallet_id word для -239) + `kV5FixtureMainnetWalletId`.
- `src/wallet/ton_selftest.cpp`: проверка `v5r1_wallet_id_network_mismatch`
  (testnet-парсер отклоняет mainnet-net BoC с `TON_PARSE_ERR_WALLET_ID`; принимает
  при совпадении ожидаемого слова). Selftest: **36/36 PASS**
  (лог `.work/etap8_selftest_fixed.log`).
- Повтор перевода с `--no-create` (debug+testnet): SIG
  `510b123a…06047d06`, BODYHASH `9c605fd2…1c13e2` == assembled hash,
  `match: True` (`.work/repro_nocreate.log`, `.work/repro_create.log`).

### 6.5 Проверка на fixed-сборках

- debug+testnet: ERR_PARSE исчез; подпись совпала с хостом (SIG/bodyhash match: True).
- prod: с `--net-id -3` старое падение воспроизводится **с причиной**:
  `[sign] fail reason=parse err=5(WALLET_ID)` + `0x86/02`
  (`.work/repro_prod_netm3.log`); с исправленным хостом (сеть с устройства = -239)
  `0x86/02` нет — устройство доходит до ввода PIN (parse пройден;
  `.work/repro_prod_fixed.log`). Подпись на prod через хост невозможна by design:
  serial-CLI и обход PIN загейчены selftest-сборкой.
- На плате сейчас debug+testnet сборка SHA `C15D79B624F30E5A8A222662505C5E1BCA32C718A05B10E77FDFDF77ECAC761E`
  (для фото по п. 4).

## Статус

Этап 8 закрывается пользователем после фото (п. 4). Mainnet-перевод — только после
отдельного решения.
