# esp32s3-can-gateway

A two-way CAN gateway for the [Waveshare ESP32-S3-CAN-2CH](https://www.waveshare.com/esp32-s3-can-2ch.htm).
Every frame received on **CAN1** is forwarded to **CAN2**, and every frame
received on **CAN2** is forwarded to **CAN1**, except the IDs on a blocklist
that you edit from a web page, the serial console or a REST API. A blocked ID
is stopped in both directions.

- Standard and extended frames, remote frames included, forwarded in arrival order
- Blocklist changes apply to the very next frame and are saved automatically
- Timed unblock: when a trigger ID appears on CAN1 or CAN2, the blocklist is suspended once for a set time (default 1000 ms)
- Live monitor: per-ID count, rate and last data for both buses, bus load, error counters
- Optional DBC file per bus, decoded in the browser (message names and signal values)
- Independent bitrates (25 to 1000 kbit/s), CAN1 listen-only mode, forwarding master switch
- Test-frame sender, config export/import, firmware update from the browser with rollback
- Wi-Fi station that keeps retrying, with fallback to its own password-protected access point
- Watchdog restart, last-restart cause and queue peak marks for unattended installs

Out of the box, `0x182` and `0x427` are blocked and both buses run at 250 kbit/s.
Timed unblock is off; its trigger is preset to the extended ID `0x18F00503` on
CAN2 with a 1000 ms delay, re-armed after 500 ms of trigger silence.

A step-by-step guide to the web page, with screenshots, is in
[docs/HOW_TO_USE.md](docs/HOW_TO_USE.md). Design notes are in
[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

![Monitor tab of the web page](docs/images/monitor.png)

## Hardware

| | |
|---|---|
| CAN1 | ESP32-S3 TWAI controller, TX GPIO15, RX GPIO16 |
| CAN2 | XL2515 (MCP2515-compatible) on SPI: CS 17, INT 18, SCLK 21, MOSI 41, MISO 42 |
| Button | BOOT (GPIO0): hold 5 s while running to restore factory defaults |

Each CAN bus needs 120 Ω at both ends. The board has a termination jumper per
channel; neither is fitted from the factory. CAN FD is not supported.

## Build and flash

You need [PlatformIO](https://platformio.org/install/cli). The first build
downloads ESP-IDF 5.5 and takes a few minutes.

```sh
pio run                                    # build
pio run -t upload --upload-port COM12      # flash (use your port; /dev/ttyACM0 on Linux)
pio device monitor --port COM12            # serial console
```

Instead of `--upload-port` you can set the `PLATFORMIO_UPLOAD_PORT` environment
variable. The board's USB-C port is the ESP32-S3's built-in USB serial, so no
driver is needed. If it does not enter the bootloader by itself, hold BOOT,
tap RESET, release BOOT, then flash.

## First start

1. With no Wi-Fi configured, the gateway opens an access point named
   `CAN-Filter-XXXX`, protected by the default password (`AP_PASS_DEFAULT` in
   `src/config.h`). Join it and open <http://192.168.4.1>
   (or <http://cangw.local>; see [Finding the gateway](#finding-the-gateway)).
2. Under **Settings → Wi-Fi**, enter your network and click **Save and
   reboot**. The gateway reboots, joins that network and closes its access
   point, so move your PC or phone to the same network and find the gateway's
   address (see [Finding the gateway](#finding-the-gateway)).

   The gateway keeps trying to join the network for as long as it takes.
   While the network has been unreachable for 20 s (wrong password, router
   still starting after a power cut), the access point is open as well, and it
   closes again once the gateway is connected.
3. Under **Settings → Access point password**, replace the default password.
4. Under **Settings → Admin password**, set a password. Without one, anyone
   who can reach the page can change settings. With one, the page is
   read-only until you log in.

Forwarding starts as soon as the board has power. It does not wait for Wi-Fi.

### Finding the gateway

On your network the gateway gets its address from the router (DHCP). To find it:

- **The router's list of connected devices**, where it appears as `cangw`.
- **`status` on the serial console**, on the `Wi-Fi` line.
- **<http://cangw.local>**, the name the gateway announces over mDNS. This
  works from Windows 10 and 11, macOS, iOS, and Linux with Avahi, when your
  device is on the same network and subnet. It usually fails from Android,
  across VLANs or guest networks, and on routers or mesh systems that filter
  multicast. Type the `http://` part in full, or the browser may search for
  the name instead.

On the access point `CAN-Filter-XXXX` the address is always <http://192.168.4.1>,
and <http://cangw.local> (or <http://cangw>) works there as well: besides
mDNS, the gateway answers ordinary DNS lookups of its own name on the access
point, which its DHCP server hands out as the DNS server. That covers clients
without mDNS, Android included, as long as the phone uses the Wi-Fi network
for DNS. A phone that switches to mobile data because the access point has no
internet may not; then use the IP address, or turn mobile data off.

Once the page is open, **Settings → Wi-Fi** shows the address. For a
permanent installation, reserve that address for the gateway in the router
(DHCP reservation) and use the IP address rather than `cangw.local`.

On the gateway's own access point the address is always <http://192.168.4.1>.

## Web page

| Tab | What it does |
|---|---|
| **Monitor** | Bus and gateway cards, and a table of every ID seen. Tick **Block** on a row to stop forwarding that ID, in both directions. Click a row to see its decoded signals. |
| **Filters** | The blocklist: add an ID in hex, remove one, or search the DBC files by message name. |
| **DBC** | Upload, replace or delete the DBC file for each bus. |
| **Send** | Send a test frame on either bus, once or repeatedly. |
| **Settings** | Bitrates, listen-only, Wi-Fi, access point password, admin password, config export/import, firmware update, reboot, factory reset. |

See [docs/HOW_TO_USE.md](docs/HOW_TO_USE.md) for a walkthrough of each tab.

## Serial console

Open the USB port at any baud rate and type `help`.

| Command | |
|---|---|
| `status` | Buses, counters, queue peaks, Wi-Fi, cause of the last restart |
| `clear` | Clear the per-ID table and the queue peak marks |
| `block <id>` / `unblock <id>` | Hex ID. Append `x` for an extended ID below 0x800, e.g. `block 182x` |
| `list` | Show the blocklist |
| `bitrate <1\|2> <kbps>` | 25, 50, 100, 125, 250, 500, 800 or 1000 |
| `listen on\|off` | CAN1 listen-only mode (stops forwarding from CAN2 to CAN1) |
| `fwd on\|off` | Forwarding master switch, both directions |
| `unlock [on\|off]` | Show, enable or disable the timed unblock |
| `unlock <1\|2> <id>` | Timed unblock trigger: the bus it arrives on and its hex ID, e.g. `unlock 2 18F00503` |
| `unlock delay <ms>` | How long the blocklist is suspended after a trigger (1 to 600000) |
| `unlock rearm <ms>` | How long the trigger must be silent to count as gone (10 to 600000) |
| `send <1\|2> <id> [data]` | Test frame, e.g. `send 2 123 DEADBEEF` |
| `wifi <ssid> [password]` | Save credentials and reboot (`wifi ""` clears them) |
| `appass <password>` | Set the access point password (8 to 63 characters) and reboot |
| `password <new>\|off` | Set or remove the web admin password |
| `xtal <0\|8\|12\|16\|20>` | XL2515 crystal in MHz; 0 detects it at start-up (the default) |
| `factory-reset`, `reboot` | |

## REST API

Requests that change something must carry the header `X-CANGW: 1` and, when an
admin password is set, the session cookie from `/api/login`. After a wrong
password, `/api/login` answers `429` for 1 s per failed attempt in a row (at
most 30 s). IDs are JSON numbers or hex strings (`386` or `"0x182"`). The
examples use `cangw.local`; use the IP address if that name does not resolve
(see [Finding the gateway](#finding-the-gateway)).

| Method | Path | Body or result |
|---|---|---|
| GET | `/api/status` | Version, uptime, Wi-Fi, bus states, counters, queue peaks, last restart cause, lowest free RAM |
| GET, PUT | `/api/config` | Whole configuration as JSON (export/import, passwords excluded) |
| GET | `/api/filters` | `[{"id": 386, "ext": false}, ...]` |
| POST, DELETE | `/api/filters` | `{"id": "0x182", "ext": false}`; DELETE also takes `{"all": true}` |
| PUT | `/api/bus/1` | `{"bitrate": 500, "listen_only": false}` |
| PUT | `/api/bus/2` | `{"bitrate": 500, "xtal_mhz": 0}` |
| PUT | `/api/forwarding` | `{"enabled": true}` |
| PUT | `/api/unlock` | `{"enabled": true, "bus": 2, "id": "0x18F00503", "ext": true, "delay_ms": 1000, "rearm_ms": 500}`; missing keys keep their value |
| POST | `/api/tx` | `{"bus": 2, "id": "0x123", "ext": false, "rtr": false, "data": "11 22 33"}` |
| GET, PUT, DELETE | `/api/dbc/1`, `/api/dbc/2` | Raw DBC file |
| POST | `/api/ota` | Firmware `.bin` as the request body |
| POST | `/api/login`, `/api/logout` | `{"password": "..."}` |
| PUT | `/api/password` | `{"password": "..."}`; empty removes it |
| PUT | `/api/wifi` | `{"ssid": "...", "password": "..."}`; reboots |
| PUT | `/api/ap-password` | `{"password": "..."}` (8 to 63 characters); reboots |
| POST | `/api/stats/clear` | Clears the per-ID table and the queue peak marks |
| POST | `/api/reboot`, `/api/factory-reset` | |
| WebSocket | `/ws` | Server to client, about 4 times a second: counters, and the per-ID rows that changed |

```sh
curl -X POST http://cangw.local/api/filters -H "X-CANGW: 1" -d '{"id":"0x2A0","ext":false}'
```

## Firmware update

**Settings → Firmware update** takes `.pio/build/esp32s3/firmware.bin`. The new
image is confirmed only after CAN and the web server have started; if it fails
to get that far, the next reset boots the previous image again.

## Behaviour worth knowing

- **Ordering.** In each direction, frames leave in the order they arrived.
- **Overload.** Reception never waits for the other bus. If one bus cannot keep
  up (slower bitrate, nothing acknowledging, bus fault) up to 2048 frames per
  direction are queued and the rest are counted as *dropped*.
- **No loops.** Neither controller receives its own transmissions, so a
  forwarded frame is never forwarded back.
- **Flash writes pause forwarding.** Saving settings, uploading a DBC file and
  updating the firmware write to flash, which stops both CPU cores for a few
  to a few tens of milliseconds at a time. Frames received on CAN1 meanwhile
  wait in a 1024-frame queue (about 450 ms of full load at 250 kbit/s, 130 ms
  at 1 Mbit/s) and go out on CAN2 afterwards, so nothing is lost, but CAN2
  falls silent for that moment. A firmware update or DBC upload at high bus
  load can overflow the queues; do those during maintenance. `status` shows
  the peak fill of the queues, so you can see how much margin is left. CAN2
  has only two hardware receive buffers, so frames arriving on CAN2 during a
  flash write are lost and counted as *rx overflow*.
- **Watchdog.** If a task stops responding for 5 s, the gateway restarts and
  forwards again about 1 s later. `status` and the Settings page show the
  cause of the last restart (power on, brownout, task watchdog, crash, ...).
- **Firmware updates keep settings.** Each setting is stored separately, so
  a newer firmware that adds settings keeps the existing ones.
- **Unplugged bus.** On either bus, a frame that cannot be sent within 100 ms
  is abandoned together with the stale queue, so old frames are not replayed
  on reconnect. It is counted as *TX failed*.
- **Bus-off.** Both controllers recover by themselves; the events are counted.
- **Listen-only.** In listen-only mode CAN1 does not acknowledge or send
  frames, so another node on that bus has to acknowledge, and frames from CAN2
  are not forwarded to CAN1 (they are counted as *not forwarded*). Forwarding
  from CAN1 to CAN2 carries on.
- **Timed unblock.** When enabled, the appearance of the trigger ID on its
  bus suspends the blocklist in both directions for the delay, once, so every
  ID is forwarded. A trigger that keeps arriving (for example every 20 ms)
  does not extend it: the blocklist applies again when the delay runs out.
  The trigger counts as gone once it has been silent for the re-arm time
  (default 500 ms; set it well above the trigger's send interval), and its
  next appearance opens the window again. The frame that opens the window is
  forwarded even if it is blocklisted; later trigger frames follow the
  blocklist. Switching the feature on while the trigger is already arriving
  does not open the window. The Forwarding switch and CAN1 listen-only still
  apply. Blocklisted frames passed this way are counted as *unblocked* (and
  as forwarded). Disabling the feature closes an open window at once.
- **Monitor limit.** The table tracks 1024 different IDs per bus. Further IDs
  are still forwarded, just not listed.
- **Access point.** The fallback access point `CAN-Filter-XXXX` (the last
  four hex digits of the board's MAC address) opens by itself whenever the
  configured network is unreachable. Its WPA2 password is the default until
  you change it under **Settings → Access point password** or with `appass`;
  a factory reset restores it. The name prefix and the default password are
  `AP_SSID_PREFIX` and `AP_PASS_DEFAULT` in `src/config.h`.
- **Start-up after a restart.** After a software restart (reboot command,
  settings that need one, firmware update, watchdog) the chip's first boot
  attempt can fail with `Invalid image block, can't boot` on the serial
  console. A hardware watchdog boots it again within about a second, and the
  restart cause still reads correctly. A power-on start is not affected.

## Security

The gateway is meant for a closed machine network. Before installing one:

- Change the access point password from the default.
- Set an admin password. Without one, anyone who reaches the page can change
  the blocklist.

What it does not protect: the web page and API use plain HTTP, so passwords
and settings cross the network unencrypted, and the Wi-Fi and access point
passwords are stored unencrypted in the board's flash. Anyone with physical
access can read them over USB, or hold BOOT for 5 s to reset everything.

## Tests

Host tests (filter, ring buffer, bit timing, config JSON, DBC decoder), no
hardware needed:

```sh
python test/run_tests.py
```

This needs Node.js and a C compiler (gcc, clang, or `pip install ziglang`).

Bench tests with one or two CAN adapters (PEAK PCAN-USB by default, anything
python-can supports via `--interface`):

```sh
pip install -r tools/requirements.txt
python tools/can_test.py --channel PCAN_USBBUS1 --rx-channel PCAN_USBBUS2 --host 192.168.1.50 all   # gateway IP or cangw.local
python tools/can_test.py --channel PCAN_USBBUS1 --port COM12 sweep burst     # one adapter
```

`sweep` checks that every ID except the blocked ones comes out on CAN2,
`toggle` blocks and unblocks an ID while it is flowing, `burst` runs the bus at
full load and checks for drops and ordering, `latency` measures the
forwarding delay, and `reverse` sends the sweep on CAN2 and checks what comes
out on CAN1 (it needs both adapters). Run `python tools/can_test.py --help` for the options.

To work on the web page without hardware, `python tools/mock_server.py` serves
`web/` with simulated traffic on <http://localhost:8080>.

## License

[GPL-3.0](LICENSE)
