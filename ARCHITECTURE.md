# BanasisFM — test-build architecture

ESP32 (esp32dev, 4 MiB flash). BT Classic A2DP → PCM5102A over I2S. Control over a Wi-Fi web UI. No BLE.
Build: pioarduino platform (pinned release on the arduino-esp32 3.3.x line) + `custom_sdkconfig`.

## Modules (public interface only)
| File | Responsibility | Interface |
|---|---|---|
| `config.h` | constexpr pins, names, timeouts, URLs | `DAC_PIN_BCK=26, DAC_PIN_DIN=25, DAC_PIN_LCK=33`, `BT_NAME`, `AP_SSID`, `GH_OWNER_REPO`, timeouts |
| `secrets.h` (ignored) | AP/web/OTA passwords | `AP_PASS`, `WEB_USER`, `WEB_PASS`, `OTA_PASS`; `secrets.example.h` committed |
| `events.h/.cpp` | the two cross-module queues | `postEvent(Ev)`, `nextEvent(Ev&)`, `postCmd(const Cmd&)`, `nextCmd(Cmd&)` |
| `audio.h/.cpp` | A2DP sink + I2S, AVRCP volume/metadata | `audioBegin()`, `audioReady()`, `audioPlaying()`, `audioSetVolume(uint8_t)`, `audioPause()`, `audioStatus(AudioStatus&)` |
| `net.h/.cpp` | STA/AP state machine, mDNS, DNS, captive, NVS creds | `netBegin()`, `netLoop()`, `netSaveCreds(ssid, pass)`, `netForceAp()`, `netUp()`, `netStatus(NetStatus&)` |
| `web.h/.cpp` | AsyncWebServer, embedded gz UI, `/ws`, `POST /update` | `webBegin()`, `webBroadcast(const char* json)`, `webClients()` |
| `ota.h/.cpp` | ArduinoOTA, GitHub pull, image-name check, rollback validation | `otaBegin()`, `otaLoop()`, `otaCheckNow()`, `otaImageOk()` |
| `main.cpp` | wiring; drains queues, builds status JSON, does reboots | `setup()`, `loop()` |
| `lib/text/text_utils.h` | host-testable pure helpers | `copyTag()`, `semverNewer(a, b)`, `jsonEscape()` |
| `web/index.html` | single-page UI; gzipped at build by `tools/gzip_ui.py` → `board_build.embed_files` | — |
| `tools/release.sh` | bump `FW_VERSION`, build, write `version.json`, `gh release create` | — |

Deleted: `ble_control.*`, `LineBuffer` and its tests, BLE passkey, RGB placeholder, BTDM mode, `huge_app.csv`.

## Tasks / cores
| Task | Core | Prio | Stack | Owner |
|---|---|---|---|---|
| BT controller, Bluedroid BTC/BTU | 0 | IDF default (19–23) | IDF | IDF |
| Wi-Fi, lwIP tcpip | 0 | 23 / 18 | IDF | IDF |
| async_tcp (web + WS handlers) | 0 | 3 | 8 KB (`CONFIG_ASYNC_TCP_STACK_SIZE`) | ESPAsyncWebServer |
| A2DP app task + I2S write | 1 | library default (`configMAX_PRIORITIES-10`) | library default | ESP32-A2DP |
| loopTask: queues, status, state machines, OTA pull | 1 | 1 | 12 KB (`SET_LOOP_TASK_STACK_SIZE`, TLS) | main |

Audio runs on core 1 above `loop()`, so web and Wi-Fi work on core 0 can't starve I2S.

## Data flow (queues, no shared globals)
- **Event queue** (`Ev` enum, depth 16, producer never blocks): BT callbacks → `EV_BT_CONN`, `EV_BT_AUDIO`, `EV_META`, `EV_VOL`, `EV_RATE`; net → `EV_NET`; ota → `EV_OTA`. `loop()` drains it and broadcasts status if anything changed.
- **Command queue** (`Cmd{type, int v, char ssid[33], pass[65]}`, depth 8): WS handler parses JSON (ArduinoJson) → `postCmd`. `loop()` runs: volume, Wi-Fi save + reboot, OTA check, reboot, force AP, crash.
- **Snapshots:** each module keeps its status private behind a `portMUX` spinlock; `audioStatus()`/`netStatus()` return a copy. Only the owning task writes.
- `/update` upload runs in async_tcp: auth check → `audioPause()` (AVRCP passthrough, non-blocking) → `Update.write` per chunk → on final chunk `postCmd(CMD_REBOOT)`. `ESP.restart()` only ever runs in `loop()`.

## WebSocket `/ws` JSON
Server → client (on change, and at 1 Hz while clients > 0):
```json
{"t":"status",
 "bt":{"conn":"connected|connecting|disconnected","audio":"started|stopped|suspended","vol":0-127,"rate":44100,
       "title":"","artist":"","album":""},
 "wifi":{"mode":"sta|sta_lost|ap|connecting","ssid":"","rssi":-61,"ip":"192.168.1.20"},
 "sys":{"fw":"1.0.0","slot":"app0","up":1234,"heap":81234,"psram":0,"reset":"POWERON","test":false}}
{"t":"ota","state":"checking|uptodate|downloading|error|rebooting","msg":"1.0.1"}
```
Client → server: `{"c":"vol","v":0-127}` (UI throttles to 10/s), `{"c":"wifi","ssid":"…","pass":"…"}`,
`{"c":"check"}`, `{"c":"reboot"}`, and with `TEST_HOOKS` only: `{"c":"forceap"}`, `{"c":"crash"}`.
Unknown or malformed messages are dropped and logged.

## Boot sequence
1. `verifyRollbackLater()` returns true, so the core does not mark the app valid at boot.
2. Serial, log reset reason, running slot, `FW_VERSION`, PSRAM size.
3. `audioBegin()`: `esp_bt_controller_mem_release(ESP_BT_MODE_BLE)`, I2S, A2DP `start("BanasisFM")`.
4. `netBegin()` → `webBegin()` → `otaBegin()`.
5. At t = 30 s, if the slot is `ESP_OTA_IMG_PENDING_VERIFY`: when `audioReady() && netUp() && heap_caps_get_free_size(MALLOC_CAP_INTERNAL) > 40 KB`, call `esp_ota_mark_app_valid_cancel_rollback()`; otherwise `esp_ota_mark_app_invalid_rollback_and_reboot()`.

## STA/AP state machine (`netLoop()`, driven by `WiFi.onEvent` → event queue)
```
no creds ───────────────────────────────► AP
CONNECTING ──got IP──► STA_UP ──disconnect──► STA_LOST ──got IP──► STA_UP
     └──15 s timeout──► AP          STA_LOST ──60 s failed reconnects──► AP
AP: softAP "BanasisFM" WPA2, DNS catch-all → 192.168.4.1 (radio.local included), mDNS on AP netif
AP ──every 120 s, 0 stations, !audioPlaying(), creds saved: async scan──► SSID seen → reboot (→ CONNECTING)
any ──forceap (TEST_HOOKS)──► AP        provisioning save → NVS → reboot
```
STA_UP: mDNS `radio`, `_http._tcp` port 80. Modem sleep stays on (BT/Wi-Fi coexistence needs it); `WiFi.setSleep(false)` is never called.
Captive portal: `/hotspot-detect.html`, `/generate_204` and any unknown host → 302 to `http://192.168.4.1/`.

## OTA
- **ArduinoOTA:** `setPassword(OTA_PASS)`, `setRebootOnSuccess(false)`, reboot from `loop()`. PlatformIO `upload_flags --auth` comes from the ignored `secrets.ini` (`extra_configs`).
- **`POST /update`:** Basic auth (`request->authenticate`) checked in both the request handler and the first upload chunk.
- **GitHub pull (STA only):** `NetworkClientSecure` + core CA bundle, `HTTPC_FORCE_FOLLOW_REDIRECTS`. Fetch `…/releases/latest/download/version.json` (`{"version":"x.y.z"}`); if `semverNewer`, `HTTPUpdate` with `firmware.bin`, `rebootOnUpdate(false)`. Runs on UI request, and every 24 h of uptime while `!audioPlaying()` (otherwise retried hourly).
- **Image-name check (all 3 paths):** after `Update.end()`, `esp_ota_get_partition_description(next)` is compared with `esp_app_get_description()->project_name`. On mismatch, `esp_ota_set_boot_partition(running)` reverts the boot slot and the error is reported.
- **Partitions:** `nvs 0x9000/0x5000, otadata 0xE000/0x2000, app0 0x10000/0x1F0000, app1 0x200000/0x1F0000, coredump 0x3F0000/0x10000`.

## sdkconfig (`custom_sdkconfig`)
`CONFIG_BT_BLE_ENABLED=n`, `CONFIG_BTDM_CTRL_MODE_BR_EDR_ONLY=y`, `CONFIG_BT_SPP_ENABLED=n`, `CONFIG_BT_HFP_ENABLE=n`, `CONFIG_BT_HID_ENABLED=n`,
`CONFIG_SPIRAM=y`, `CONFIG_SPIRAM_IGNORE_NOTFOUND=y`, `CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP=y`, `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y`, `CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH=y`.
mbedTLS: `CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC=y` is set only once M1 shows PSRAM is fitted, because without PSRAM it breaks TLS. Until then, the default allocator applies.

## Budgets (estimates; M1 replaces them with measured numbers)
- **Flash (slot 0x1F0000 = 1.94 MiB):** Arduino core + Wi-Fi ~0.55 MB, Bluedroid Classic + A2DP + AudioTools ~0.55 MB, mbedTLS + bundle + HTTPClient/Update ~0.2 MB, AsyncWebServer/AsyncTCP/ArduinoJson ~0.1 MB, mDNS/DNS/ArduinoOTA ~0.05 MB, UI gz ~0.01 MB. **≈1.45–1.6 MB**. Stop line: 1.8 MB.
- **Internal RAM (no PSRAM, worst case):** BT controller + Bluedroid ~80 KB, Wi-Fi + lwIP ~55 KB, A2DP/I2S buffers ~20 KB, async_tcp + WS ~15 KB. Free after boot ≈ 60–80 KB. A TLS handshake peaks at ~45 KB, so the GitHub pull is the tightest point. The 40 KB rollback floor is checked with no TLS running.

## Risks
1. Without PSRAM, a TLS pull while BT is connected may run out of memory. Mitigation: pull only when idle, use a small mbedTLS input buffer (`CONFIG_MBEDTLS_SSL_IN_CONTENT_LEN=16384` minimum for GitHub).
2. Wi-Fi/BT coexistence on one radio: A2DP stutter under Wi-Fi load. Mitigation: UI throttling, 1 Hz status, audio task on core 1.
3. Flash writes during `/update` stall the cache on both cores, so audio drops. That's why A2DP is paused first.
4. A captive sheet behind Basic auth: the iOS/macOS sheet behaviour with a 401 is untested. The UI page itself may need to stay open in AP mode (decide at M3/M4).
5. A pioarduino hybrid compile (`custom_sdkconfig`) rebuilds the IDF libs: slow first build and a big `.pio`.
6. The Arduino `project_name` may be generic ("arduino-lib-builder") for every Arduino image, which would make the name check useless. See below.

## APIs not 100 % verified yet (each checked against installed sources before use)
- pioarduino release tag that matches core 3.3.12 (`55.03.31x`?) and its `custom_sdkconfig` key handling.
- Whether `esp_app_desc_t.project_name` can be set per project under pioarduino (`CONFIG_APP_PROJECT_NAME`? `PROJECT_NAME` define?). Fallback: compare a `const` marker struct placed in `.rodata_desc`.
- ESP32Async/ESPAsyncWebServer 3.9.x: `onUpload` signature `(req, filename, index, data, len, final)`, `authenticate(user, pass)`, `AsyncWebSocket::textAll` thread-safety from `loop()`.
- `ArduinoOTA.setRebootOnSuccess()` in core 3.3.x.
- `NetworkClientSecure::setCACertBundle` symbol for the core bundle (`x509_crt_bundle` embed name) and its use in `HTTPUpdate` on 3.3.x.
- ESP32-A2DP 1.8.12: task core/priority setters, and whether `set_avrc_rn_volumechange` + `set_on_volumechange` both fire for absolute volume.
- `WiFi.scanNetworks(true)` while in `WIFI_AP` (needs `WIFI_AP_STA`).
