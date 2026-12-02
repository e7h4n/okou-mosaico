# Okou for ESP-Mosaico

A native **Okou** voice and Markdown client for the **Espressif ESP-Mosaico** (`espressif/esp-mosaico`, ESP32-S31, 480×480 rounded AMOLED + CST9220 touchscreen + ES8311 microphone + BQ27220 battery gauge + EspHub SDK).

Adapted directly from [e7h4n/okou-zero](https://github.com/e7h4n/okou-zero) — preserving the PocketOrbit mascot & starry sky, folded-corner cream Markdown reader, live log-scaled voice waveform, OAuth 2.0 device flow, Okou MCP chat protocol, and Ably Realtime WebSocket v6 — redesigned for ESP-Mosaico's 480×480 rounded touchscreen and physical AI button.

## Highlights

- **480×480 Rounded-Corner AMOLED UI (LVGL 9)**:
  - Signature `okou-zero` midnight slate (`#111827`), warm cream paper (`#f0f0db`), and Okou lime (`#dafa8c`) palette with embedded **Geist**, **Silkscreen**, and **Noto Sans SC** CJK TrueType fonts.
  - **PocketOrbit** animated mascot with blinking eyes, tilted dual rings, orbiting star, tap-to-nudge orbit, and live microphone amplitude reaction.
  - **QR Code Device Sign-In**: Scan the on-screen QR code with your phone to approve Clerk device authorization and select your Okou workspace.
  - **Folded-Corner Markdown Reader**: Renders GitHub-flavored Markdown (headings, bold, code blocks, quotes, lists, tables, Chinese & English) inside a touch-scrollable folded paper card with the right-side history rail and page-turn animation.
  - **Live 48-Bar Voice Waveform**: Tap **Talk** or the physical **AI Button** to capture 16 kHz mono PCM16 through the ES8311 microphone, tap again to send, with subtle haptic feedback.
- **Full `okou-zero` Wire Protocol Parity**:
  - RFC 8628 OAuth 2.0 Device Authorization Grant + atomic token refresh with reauthorization barrier.
  - Okou MCP `POST https://api.okou.ai/mcp` (`create_chat_thread` titled `ESP-Mosaico`, `get_chat_messages` + signed NDJSON snapshots, `prepare_voice_upload` → R2 `PUT` → `complete_voice_upload` → `send_chat_message`, `get_chat_realtime_token`).
  - Durable pending-send ledger and account-scoped thread bindings persisted on the `/data` LittleFS partition.
  - Ably Realtime WebSocket v6 (`user-org:<user>:<org>`) with resume, heartbeat pings, and automatic token renewal.
- **Native EspHub Integration**:
  - Uses `esphub-sdk` `v8.3.0` (`eh_agent_start()`) for Wi-Fi management and wireless cloud OTA, and ESP-IDF SNTP for clock synchronization.
  - Compatible with `esphub-bootloader` `esp32s31-16mb` (`DIO` 80 MHz + `SPI_FLASH_AUTO_SUSPEND`, 8 MiB `app` slot + `/data` LittleFS).

## Controls

| Control | Action |
| :--- | :--- |
| **Tap Okou mascot** (Welcome / Ready) | Nudge Okou into a playful orbit |
| **Tap `Sign in`** or **AI button** | Start OAuth device sign-in (QR code + short code) |
| **Tap `Talk`** or **AI button** (in chat) | Start 16 kHz voice recording; tap again to send (< 1s skipped) |
| **Tap `Cancel`** or **Long-press AI button** (recording) | Discard recording |
| **Drag paper sheet** | Scroll long Markdown replies |
| **Tap `◀` / `▶`** | Navigate older / newer replies along the history rail |
| **Tap `⚙`** or **Long-press AI button** | Open Settings (Switch workspace, Sign out, Refresh, Enter EspHub Bootloader) |

## Build & Test

Host unit tests (no ESP-IDF required):

```bash
g++ -std=c++17 -Wall -Wextra -Werror -O2 \
  -Imain -Icomponents/nlohmann_json/include \
  main/ably_protocol.cpp tests/core_test.cpp \
  -o /tmp/okou_core_test && /tmp/okou_core_test
```

ESP32-S31 firmware build (inside `espressif/idf:release-v6.2`):

```bash
idf.py -DIDF_TARGET=esp32s31 app
python3 tools/verify_image.py build/okou-mosaico.bin
```

## Install via EspHub OTA

Every push to `main` publishes a verified `okou-mosaico-<ver>-esp32s31.bin` asset to [GitHub Releases](https://github.com/e7h4n/okou-mosaico/releases). Put your ESP-Mosaico into EspHub Bootloader mode and install the release binary URL via `ota_install(kind="app")`.

## Remote touch debugging

Send a touch event with the EspHub `devices_send` tool while the app is online.

```json
{
  "device_id": "<your ESP-Mosaico device UUID>",
  "payload": {"action": "touch", "phase": "tap", "x": 240, "y": 435}
}
```

Coordinates are integer screen pixels from 0 to 479, measured from the top left. Use `tap` for a single click, or send `down`, optional `move` events, and `up` for a gesture. A press is canceled after five seconds without another event or when EspHub disconnects.

Use `logs_read` to correlate the device reply by `reply_to`. A reply of `ok` means LVGL received the input. `invalid_event` indicates an unsupported phase or coordinate, and `invalid_sequence` indicates a missing press or a press already in progress.

## License

MIT License — see [LICENSE](LICENSE) and [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
