# BanasisFM — test-build architecture

ESP32-D0WD-Q6 rev 1.0 (esp32dev, 4 MiB flash, **no PSRAM**, measured at M1). BT Classic A2DP → PCM5102A over I2S. Control over a Wi-Fi web UI. No BLE.
Build: pioarduino 55.03.313 (arduino-esp32 3.3.13, IDF 5.5) + `custom_sdkconfig`. 55.03.312 rejects PlatformIO Core 6.2.0.post1.

## Modules (public interface only)
| File | Responsibility | Interface |
|---|---|---|
| `config.h` | constexpr pins, names, timeouts, URLs | `DAC_PIN_BCK=26, DAC_PIN_DIN=25, DAC_PIN_LCK=33`, `BT_NAME`, `AP_SSID`, `AP_PASS` (public), `GH_RELEASE_URL`, timeouts |
| `admin.h/.cpp` | admin password in NVS (set on first boot) | `adminBegin()`, `adminPassword()`, `adminValid()`, `adminSave()` |
| `events.h/.cpp` | the two cross-module queues | `postEvent(Ev)`, `nextEvent(Ev&)`, `postCmd(const Cmd&)`, `nextCmd(Cmd&)` |
| `audio.h/.cpp` | A2DP sink + I2S, AVRCP volume/metadata | `audioBegin()`, `audioReady()`, `audioPlaying()`, `audioSetVolume(uint8_t)`, `audioPause()`, `audioStatus(AudioStatus&)` |
| `net.h/.cpp` | STA/AP state machine, mDNS, DNS, captive, NVS creds | `netBegin()`, `netLoop()`, `netSaveCreds(ssid, pass)`, `netForceAp()`, `netUp()`, `netStatus(NetStatus&)` |
| `web.h/.cpp` | AsyncWebServer, embedded gz UI, `/setup`, `/token`, `/ws`, `POST /update` | `webBegin()`, `webLoop()`, `webBroadcast(const char* json)`, `webClients()` |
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

## Auth (no passwords in the firmware image; the repo and its releases are public)
- Hotspot `BanasisFM` / `banasisfm`: public and the same on every radio, so a new owner can join.
- First boot: no admin password in NVS, so only `GET/POST /setup` exists. The owner picks 8-63 chars; it's stored in NVS (namespace `admin`), then the radio reboots.
- Afterwards `/token` and `/update` need Basic auth `admin:<password>`. `/ws` needs the per-boot token from `/token`. ArduinoOTA uses the same password (PlatformIO reads it from the ignored `secrets/secrets.ini`).
- `/`, `/hotspot-detect.html`, `/generate_204` stay open, so captive sheets can show the sign-in form.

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
Also `{"t":"error","msg":"…"}`. Audio state is `started|stopped` (IDF 5.5 aliases SUSPEND/STOPPED).
Client → server: `{"c":"vol","v":0-127}` (UI throttles to 10/s), `{"c":"wifi","ssid":"…","pass":"…"}`,
`{"c":"check"}`, `{"c":"reboot"}`, and with `TEST_HOOKS` only: `{"c":"forceap"}`, `{"c":"crash"}`.
Unknown or malformed messages are dropped and logged.

## Boot sequence
1. `verifyRollbackLater()` returns true, so the core does not mark the app valid at boot.
2. Serial, log reset reason, running slot, `FW_VERSION`, PSRAM size.
3. `audioBegin()`: builds the I2S stream and A2DP sink at runtime (their constructors allocate, which crashes as globals), then `start("BanasisFM")`.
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
- **ArduinoOTA:** `setPassword(adminPassword())`, not started until one is set, `setRebootOnSuccess(false)`, reboot from `loop()`. PlatformIO `upload_flags --auth` comes from the ignored `secrets/secrets.ini` (`extra_configs`, `[env:ota]`).
- **`POST /update`:** Basic auth (`request->authenticate`) checked in both the request handler and the first upload chunk.
- **GitHub pull (STA only):** `NetworkClientSecure` + core CA bundle, `HTTPC_FORCE_FOLLOW_REDIRECTS`. Fetch `…/releases/latest/download/version.json` (`{"version":"x.y.z"}`); if `semverNewer`, `HTTPUpdate` with `firmware.bin`, `rebootOnUpdate(false)`. Runs on UI request, and every 24 h of uptime while `!audioPlaying()` (otherwise retried hourly).
- **Image-name check (all 3 paths):** after `Update.end()`, `esp_ota_get_partition_description(next)` is compared with `esp_app_get_description()->project_name`. On mismatch, `esp_ota_set_boot_partition(running)` reverts the boot slot and the error is reported.
- **Partitions:** `nvs 0x9000/0x5000, otadata 0xE000/0x2000, app0 0x10000/0x1F0000, app1 0x200000/0x1F0000, coredump 0x3F0000/0x10000`.

## sdkconfig (`custom_sdkconfig`, see platformio.ini)
- BT: `BT_BLE_ENABLED=n`, `BLE_MESH=n`, `BT_GATTS/GATTC/BLE_SMP=n`, `BTDM_CTRL_MODE_BR_EDR_ONLY=y`, `BT_SPP/HFP/HID=n`; plus `-DA2DP_SPP_SUPPORT=0`.
- No PSRAM: `SPIRAM=n`, so the §4 PSRAM item doesn't apply. Wi-Fi uses dynamic TX buffers (`ESP_WIFI_DYNAMIC_TX_BUFFER=y`, the static pool pinned ~25 KB) and `STATIC_RX_BUFFER_NUM=6`.
- `BOOTLOADER_APP_ROLLBACK_ENABLE=y`, `ESP_COREDUMP_ENABLE_TO_FLASH=y`, `ESP_WIFI_ENTERPRISE_SUPPORT=n`, `ESP_WIFI_SOFTAP_SAE_SUPPORT=n`.
- BLE controller memory is released by the core (`esp32-hal-misc.c:358`, `bleInUse()` is false).

## Budgets (measured at M1 skeleton; updated per milestone)
- **Flash (slot 0x1F0000 = 2,031,616 B):** 1,671,583 B (82.3 %). Biggest: libbt 268 KB, net80211 173 KB, lwIP 135 KB, mbedTLS ~226 KB. Stop line 1.8 MB.
- **Internal heap:** 201 KB free before `setup()`; A2DP up −73 KB; Wi-Fi AP + web + DNS + mDNS + OTA → **50,308 B free** (was 24 KB with static Wi-Fi TX buffers). The TLS pull (~45 KB peak) is the tightest point: it runs only with audio idle, plus mbedTLS dynamic buffers (M6).

## Risks
1. No PSRAM and ~50 KB free: a TLS pull while BT is connected may run out of memory. Mitigation: pull only when idle, `MBEDTLS_DYNAMIC_BUFFER`, check free heap before starting.
2. Wi-Fi/BT coexistence on one radio: A2DP stutter under Wi-Fi load. Mitigation: UI throttling, 1 Hz status, audio task on core 1.
3. Flash writes during `/update` stall the cache on both cores, so audio drops. That's why A2DP is paused first.
4. A captive sheet behind Basic auth: the iOS/macOS sheet behaviour with a 401 is untested. The UI page itself may need to stay open in AP mode (decide at M3/M4).
5. A pioarduino hybrid compile (`custom_sdkconfig`) rebuilds the IDF libs: slow first build and a big `.pio`.
6. The Arduino `project_name` may be generic ("arduino-lib-builder") for every Arduino image, which would make the name check useless. See below.

## APIs not 100 % verified yet (each checked against installed sources before use)
- `esp_app_desc_t.project_name`: the generated `CMakeLists.txt` says `project(BanasisFM)`, so it's probably "BanasisFM". Verify in the ELF at M5.
- ESP32Async/ESPAsyncWebServer 3.9.x: `onUpload` signature `(req, filename, index, data, len, final)`, `authenticate(user, pass)`, `AsyncWebSocket::textAll` thread-safety from `loop()`.
- `ArduinoOTA.setRebootOnSuccess()` in core 3.3.x.
- `NetworkClientSecure::setCACertBundle` symbol for the core bundle (`x509_crt_bundle` embed name) and its use in `HTTPUpdate` on 3.3.x.
- `WiFi.scanNetworks(true)` while in `WIFI_AP` (needs `WIFI_AP_STA`).
