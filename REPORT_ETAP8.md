# Отчёт — Этап 8 (продуктовая доработка, диагностика ERR_PARSE, подготовка к фото)

Дата: 17.12.2026. Mainnet-перевод НЕ выполнялся; host-guard не снимался.
Коммиты: `d806ac1` (код кошелька V5R1, Этапы 4–7), `9be1e71` (таблица экранов,
фикс базлайнов, доки), `7dede6e` (диагностика ERR_PARSE + фикс сети хоста +
фикстура selftest), плюс последующий коммит с UI-фиксом шрифта сообщений и
сверкой отчёта (см. `git log --oneline`, HEAD).
Плата сейчас: debug+testnet сборка SHA-256
`29F413FEB0E42B5BF17A09BE6256CA7F156980757CC8A3BFA5686F8E36D9D618`
(после фиксов заголовка/подсказки; предыдущая `83DE4786…`).
Prod-сборка на диске: SHA-256
`E621E5A3BF3328D9BA3471F80620BCA9B4B87E7AD3A5A842408B5D1ABD354F03`,
1 433 728 байт, RAM 118916 / Flash 1365118 (`.work/build_prod10.log`).

## 1. Таблица экранов подтверждения (расчёт)

Метрики из заголовков u8g2 (`u8g2_fonts.c`), подтверждены устройством в selftest
(`font5x8 h=8 a=6 d=-1`, `font6x12 h=12 a=7 d=-2`): габарит строки при baseline `b`:
`[b-7, b+2]` для 6×12, `[b-6, b+1]` для 5×8; ширина — верхняя граница `x + chars × cell`.
Вывод расчёта `.work/screen_table.py` → `.work/screen_table_output.txt`: `=== TABLE: PASS ===`
(строки: review title b14/line1 b32/line2 b48/hint b62/counter b62; address friendly
b11/26/38/50/hint b62; address raw b11/22/32/42/52/hint b62; все ширины ≤128,
нижняя граница ≤63, пересечений нет; сумма/адрес/сеть — 6×12, не мельче).
Фактические ширины с устройства: `wAddrHint=124` (5×8), `wAddrHead=112` (6×12).
Обрезка заголовка «Получатель TESTNE» на фото найдена и исправлена: причина не
ширина и не отрисовка, а UTF-8-байты — «Получатель TESTNET» = 28 байт + NUL = 29,
буферы `char[28]` обрезали строку на 27 байтах (`snprintf`/`strncpy`). Фикс:
`SignPage::kTitleCap = 32` + `static_assert(>= 29)` + `ptitle[kTitleCap]`
(`src/wallet/ton_device.cpp`). В selftest добавлена проверка ширины заголовка:
`font6x12 wRecvTitle=107 wMainTitle=107 limit=126 PASS` (≤ 128 - x, x=2).
Подсказка последней страницы «OK удерж. - подпись» вынесена на отдельную строку
(b57, габарит [51,58], 5×8), счётчик остался на b62 — наложения нет.
Дополнительно (после суб-агент-ревью): экраны SUB_MESSAGE («Отменено», «Таймаут запроса»,
«Не распознано») при длине >12 знаков рисуются 6×12 вместо 10×20 — 10×20 имеет шаг
10 px и при x=6 обрезался бы после 12 знаков (`src/wallet/ton_device.cpp`, `draw_simple`).

## 2. Фикс касательной строки (raw-страница адреса)

Было 24/34/44/54 (последний габарит [47,56] касался подсказки [56,63]); стало
22/32/42/52 → [45,54], зазор 1 px. Проверено расчётом (§1) и сборкой.

## 3. Коммиты, SHA и выводы тестов

§3.1 и контрольный прогон страниц — на текущей плате (debug+testnet `29F413FE…`);
§3.2–§3.3 — на предыдущей debug-сборке `83DE4786…` (фиксы заголовка/подсказки на
эти проверки не влияли: подпись и кадра-протокол не менялись).

### 3.1 Полный selftest (37/37 на сборке `29F413FE…`)

Команда: `python .work/run_selftest.py` (скрипт шлёт `h` по COM12; на этой плате
линия RTS не перезагружает плату, поэтому добавлен fallback: если за 15 с нет
boot-лога, `h` отправляется из любого состояния). Полный вывод —
`.work/etap8_selftest_fixed.log`:

```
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
[wallet-selftest] v5r1_wallet_id_network_mismatch PASS
[wallet-selftest] jetton_fixture_rejected PASS
[wallet-selftest] parse_rejects_bad_inputs PASS
[wallet-selftest] ton_native_vector PASS
[wallet-selftest] ton_native_addr=0:1867eadc85b6872b8214902bdcca5dd5f2ca5c0273bc20144236f4b76ab7be09 PASS
[wallet-selftest] ton_native_indexes_acceptable PASS
[wallet-selftest] pin_charset PASS
[wallet-selftest] font5x8 h=8 a=6 d=-1 wBoth=104 wDown=49 wBack=49 wOk=94 wAddrHint=124 PASS
[wallet-selftest] font6x12 h=12 a=7 d=-2 wAddrHead=112 PASS
[wallet-selftest] font6x12 wRecvTitle=107 wMainTitle=107 limit=126 PASS
[wallet-selftest] pin_pbkdf2_ms=1492 PASS
[wallet-selftest] wallet_storage_roundtrip_wtest PASS
[wallet-selftest] rng_gen_attempts=298 PASS
[wallet-selftest] done passed=37 failed=0
```

### 3.2 Повтор перевода `--no-create` (testnet)

Команды (wtest пересоздан перед этим, т.к. selftest стирает namespace wtest):
`python tools/ton_host_client.py --create-wtest …` затем
`python tools/ton_host_client.py --no-create --dest 0:cdac97c9162b2e141ad4463828b2a70efdf8762b97e83563f352becf902e88a6 --amount 100000000 --comment "etap8 neg"`
(лог `.work/repro_nocreate2.log`):

```
device network id for BoC wallet_id: -3
signing cell hash: 1593f10938dfbfcab339d1603ddf7b989a9606fedc3609c08f4b71fdbfd2910b
SIG: 1a813547e0c8aba4a5d33b6214b53d7dd904b3f2379c4d807c1f2ed5ca2ebab48136eafd1fd19511a3832e6f3d9870cb213182374cbbb126ffc8d02867de4105
BODYHASH: 467c2b9fc7a8eff746d258ba251c879a3165a987ff43572a37166f884250931f
assembled hash: 467c2b9fc7a8eff746d258ba251c879a3165a987ff43572a37166f884250931f match: True
```

### 3.3 Негативы (текущая сборка, лог `.work/etap8_negatives2.log`)

```
=== CMD: python tools/ton_host_client.py --jetton --no-create --dest 0:cdac… --amount 100000000 --comment etap8 neg ===
ERR_PARSE from device, code: 2
=== CMD: python tools/ton_host_client.py --bad-crc --no-create … ===
BAD-CRC test -> cmd: 0x86 payload: 01
=== CMD: python tools/ton_host_client.py --action reject --no-create … ===
REJECT test -> cmd: 0x84
=== CMD: python tools/ton_host_client.py --action short --no-create … ===
SHORT-press immediate frame (expect None): None
SHORT-press then Back -> cmd: 0x84
=== CMD: python tools/ton_host_client.py --tamper --no-create … ===
SIG: 1a813547…de4105
assembled hash: 467c2b9f…931f match: True
TAMPER test assembled hash: ea6814eb…ee31 device bodyhash match: False
TAMPER_MISMATCH_REFUSED
=== CMD: python tools/ton_host_client.py --action timeout --no-create … ===
TIMEOUT test -> cmd: 0x85
```

### 3.4 Prod-сборка (по факту, без переноса старых значений)

- `Get-FileHash .pio\build\esp32-c3-supermini\firmware.bin` →
  `E621E5A3BF3328D9BA3471F80620BCA9B4B87E7AD3A5A842408B5D1ABD354F03`
- `(Get-Item …).Length` → **1433728**
- `pio run` (`.work/build_prod10.log`): RAM 118916 / Flash 1365118
- Байт-аудит (`python .work/binsearch.py …`): wallet-test NOT FOUND,
  wallet-selftest NOT FOUND, TEMP-DIAG NOT FOUND, тестовый PIN NOT FOUND,
  TON_WALLET_DEBUG_PRINT_SEED NOT FOUND, wallet-debug-seed NOT FOUND

## 4. Список страниц для фото (точный порядок кадров)

Условия: плата = debug+testnet `29F413FE…` (на сборках до фикса UTF-8 заголовок
страниц 1–2 обрезан до «Получатель TESTNE» — если так на новом фото, плата не на
этой сборке); получатель `0:cdac97c9…` не инициализирован на testnet (перепроверить
перед съёмкой); selftest стирает namespace wtest, поэтому прогон A пересоздаёт его.
Подпись не выполняется ни в одном прогоне (все с `--action timeout`/`reject`).
Порядок прогонов (подпись не выполняется нигде):
- Прогон A (кадры 1–8 и 11):
  `python tools/ton_host_client.py --create-wtest --action timeout --dest 0:cdac97c9162b2e141ad4463828b2a70efdf8762b97e83563f352becf902e88a6 --amount 100000000 --comment "etap8 neg"`
  → устройство показывает review; в течение 60 с листать физическим Down и снимать
  кадры 1–8; после таймаута снять кадр 11 («Таймаут запроса»).
- Прогон B (кадр 10): тот же_dest/--amount/--comment_ с `--action reject` (wtest уже
  существует) → экран «Отменено».
- Прогон C (кадр 9): с `--action timeout --allow-bounce-uninit` → первая страница
  «ВНИМАНИЕ» (счётчик 1/9).
ВНИМАНИЕ: хост по умолчанию `--action confirm` сам листает и подписывает через ~8 с —
поэтому во всех прогонах указан `--action timeout`/`reject`; если прогон запущен без
action: появилось `[sign] PAGE 1/8` — один раз Ctrl+C, устройство держит review-экран
и 60-с таймер. В кадрах только экран платы.

1. Review 1/8 — заголовок «Получатель TESTNET»; строки «0:cdac97c9162b2e141ad» и
   «4463828b2a70efdf8762b»; подсказка «Down далее»; счётчик «1/8».
2. Review 2/8 — «Получатель TESTNET»; «97e83563f352becf902e8» и «8a6»; «2/8».
3. Review 3/8 — «Адрес TESTNET»; «0QDNrJfJFisuFBrURjgos» и «qcO_fh2K5foNWPzUr7PkC»; «3/8».
4. Review 4/8 — «Адрес TESTNET»; «6Ipmwg»; пустая вторая строка; «4/8».
5. Review 5/8 — «Сумма TON»; «0.1 TON» и «100000000»; «5/8».
6. Review 6/8 — «Режим»; «mode:3 bounce:0» и «ihr_disabled:1»; «6/8»
   (если получатель станет active — «bounce:1»; перепроверить состояние).
7. Review 7/8 — «Комментарий»; «etap8 neg»; пустая вторая строка; «7/8».
8. Review 8/8 — «Seqno»; «seqno: 0» и «valid_until: -»; подсказка «OK удерж. - подпись»;
   «8/8». НЕ держать OK (иначе подпись и отправка кадра 0x83).
9. «ВНИМАНИЕ» первой страницей (команда с `--allow-bounce-uninit`) — заголовок
   «ВНИМАНИЕ»; «bounce -> uninit» и «средства вернутся»; счётчик «1/9».
10. «Отменено» (`--action reject`) — полный экран SUB_MESSAGE: «Отменено» (10×20)
    и «Back - меню»; держится до нажатия клавиши.
11. «Таймаут запроса» (`--action timeout` или просто 60 с без действий) — SUB_MESSAGE:
    «Таймаут запроса» (6×12 после UI-фикса, влезает целиком) и «Back - меню».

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
  `TonParseError` по проводу не передаётся.
- `src/wallet/ton_device.cpp:1122` (`ton_wallet_sign_begin`):
  `if (!ton_parse_sign_request(boc, len, wid, ver, &g_sign_req, &err)) return false;`
- `src/wallet/ton_message.cpp:439-440`: `if (out->wallet_id != expected_wallet_id)
  return fail_with(out_err, TON_PARSE_ERR_WALLET_ID);` — сработавшая проверка (код 5).
- Serial-лог причин (код + имя, без секретов): `[sign] fail reason=parse err=5(WALLET_ID)`
  и другие `reason=` точки отказа sign_begin.

### 6.2 Разбор того же BoC на хосте (@ton/core 0.63.1, `ton-check/analyze_boc.mjs`)

Вывод `.work/analyze_out.txt`: TL-B валиден полностью (opcode `0x7369676e`,
wallet_id word `0x7ffffffd`, valid_until `0xffffffff`, seqno 0, sendMsg `0x0ec3c86d`
mode 3, bounce=false, src addr_none, value 100000000, body 0x0 «etap8 neg», без хвоста).
Не проходит против mainnet-устройства поле **wallet_id**: слово `0x7ffffffd` кодирует
networkGlobalId=-3; mainnet-устройство ожидает `0x7fffff11`. На testnet-устройстве
слово совпадает — поэтому на debug+testnet перевод проходил.

### 6.3 Сравнение с фикстурами Этапа B/7

Фикстуры (`kV5FixtureSigningBoc`, word `0x7ffffffd`) парсились на debug+testnet.
Не изменилось: парсер, логика BoC, версия кошелька (v5r1 wc0 sub0). Изменилось
окружение прогона: prod-сборка (mainnet -239) против жёстко зашитых в
`gen_sign_boc.mjs` -3 с Этапа B.

### 6.4 Минимальный фикс + фикстура в selftest

Файлы коммита `7dede6e` (сверено с `git show --stat`): `tools/ton_host_client.py`
(сеть из GET_ADDRESS байты 66..70 + флаг `--net-id`), `ton-check/gen_sign_boc.mjs`
(7-й аргумент networkGlobalId), `src/wallet/ton_fixtures.h` (`kV5FixtureMainnetNetBoC`,
`kV5FixtureMainnetWalletId`), `src/wallet/ton_selftest.cpp` (проверка
`v5r1_wallet_id_network_mismatch`), `src/wallet/ton_device.cpp` (логи `reason=`),
`ton-check/analyze_boc.mjs` (новый, хост-диагностика), `REPORT_ETAP4-7.md`,
`REPORT_ETAP8.md`, `docs/USER_GUIDE.md` (SHA/размер по факту).
Selftest: 36/36 (§3.1). Повтор `--no-create`: §3.2 (match: True).

### 6.5 Проверка на fixed-сборках

- debug+testnet: ERR_PARSE исчез; подпись совпала с хостом (§3.2, match: True).
- prod (прогон на prod-сборке тех же исходных путей разбора, логи
  `.work/repro_prod_netm3.log`, `.work/repro_prod_fixed.log`): с `--net-id -3`
  старое падение воспроизводится с причиной `[sign] fail reason=parse err=5(WALLET_ID)`
  + `0x86`/code 2; с исправленным хостом (сеть с устройства -239) `0x86/02` нет —
  устройство доходит до ввода PIN (parse пройден). Подпись на prod через хост
  невозможна by design: serial-CLI и обход PIN загейчены selftest-сборкой.
- На плате сейчас debug+testnet `83DE4786…` (для фото по §4).

## 7. Ревью безопасности диффа `7dede6e` (суб-агент, read-only)

- F1 (`tools/ton_host_client.py:419-422,188,286-287,320-326,438-441`): guard
  `REFUSE_BROADCAST_MAINNET_OR_UNKNOWN` не изменён, завязан только на
  `dev.network_id != -3` (unknown тоже отказ); `--net-id` не трогает guard и
  подтверждение на устройстве. GUARD_OK: yes.
- F2 (`ton-check/gen_sign_boc.mjs:6,10,22,28`): `--net-id` меняет только wallet_id
  слово unsigned-BoC; генератор без сети/ соктов; рассогласование отклоняется
  устройством до review.
- F3 (`src/wallet/ton_device.cpp:1093,1097,1104,1110,1124-1125,1134`): логи печатают
  только причины/имена кодов; без PIN/мнемоники/ключей/адресов. LOG_SECRETS: no.
- F4 (`src/wallet/ton_fixtures.h:42-43`, `ton_selftest.cpp:456-479,801,11,22`,
  `platformio.ini:20`, `src/main.cpp:3949,3960`): фикстура и проверка только в
  selftest-TU под `#if TON_WALLET_SELFTEST_RUN`; в prod TU пустой (проверено
  компилятором проекта на scratch-реплике): PROD_LEAK: no.
- F5: других регрессий нет (analyze_boc.mjs — хост-диагностика без сети и без
  устройства; доки — без секретов).

## 8. Сверка отчёта с логами (суб-агент) и внесённые исправления

- D1: §6.4 ссылался на `.work/etap8_selftest_fixed.log` со старым содержимым;
  исправлено: лог перезаписан свежим прогоном 36/36 (§3.1).
- D2: `analyze_out.txt` показывал `[object Object]` вместо value; исправлено:
  `analyze_boc.mjs` печатает `value(grams): 100000000`, лог перезаписан (§6.2).
- D3: отчёт приписывал всё одному коммиту `d806ac1`; исправлено: шапка перечисляет
  `d806ac1` / `9be1e71` / `7dede6e` + последующий коммит.
- D4: в §6 не учитывались `ton-check/analyze_boc.mjs` и доки; исправлено в §6.4.
- Дополнительно (суб-агент фото-проверки): «Таймаут запроса»/«Не распознано» в 10×20
  обрезались (150/130 px > 128); исправлено в `draw_simple` (6×12 при >12 знаков);
  friendly-адрес на review-страницах — форма `0QD…` (testnet non-bounceable), не `EQD…`.

## 9. Статус пунктов

| Пункт | Статус |
|---|---|
| Таблица экранов, ширины/базлайны/6×12 | проверено командой (screen_table.py + selftest font-метрики) |
| Фикс касательной строки raw-страницы | проверено командой (расчёт + сборка) |
| UI-фикс шрифта SUB_MESSAGE | проверено сборкой; вёрстка ждёт фото |
| Фикс UTF-8-обрезки заголовка «Получатель …» | проверено командой (serial PAGE-строка целиком + selftest wRecvTitle/wMainTitle) |
| Подсказка 8/8 на отдельной строке | проверено сборкой; читемость ждёт фото |
| Selftest 36/36 | проверено командой (§3.1) |
| Перевод --no-create, SIG/bodyhash match | проверено командой (§3.2) |
| Негативы ×6 | проверено командой (§3.3) |
| Prod SHA/размер/RAM/Flash/аудит | проверено командой (§3.4) |
| Prod-лог причины WALLET_ID | проверено командой (§6.5, prod-прогон) |
| Ревью безопасности диффа | проверено суб-агентом (§7) |
| Сверка отчёта с логами | проверено суб-агентом; исправления внесены (§8) |
| Доступность 11 экранов для фото | проверено суб-агентом (код+логи); зрительное подтверждение — ждёт фото |
| Вёрстка по фото | ждёт фото пользователя |
| Mainnet-перевод / снятие guard | не проверено by design (guard цел) |

## 10. Что осталось открытым

1. Фото 11 кадров по §4 на сборке `29F413FE…` (закрывает вёрстку и Этап 8);
   вёрстка не считается подтверждённой до одобрения фото пользователем.
2. Mainnet-решение и блокеры §5 (отдельное решение пользователя).
3. Prod-сборка на плате не нужна для фото; prod-бинарник лежит в `.pio/build`
   (SHA §3.4) — прошивать его сейчас не требуется.
