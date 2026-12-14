# How to use the gateway

This guide walks through the web page, tab by tab. It assumes the gateway is
flashed and powered (see [Build and flash](../README.md#build-and-flash) in the
README). Everything shown here can also be done from the
[serial console](../README.md#serial-console) or the
[REST API](../README.md#rest-api).

## 1. Connect

1. **First time, no Wi-Fi configured:** join the access point
   `CAN-Filter-XXXX` (the default password is `AP_PASS_DEFAULT` in
   `src/config.h`) and browse to <http://192.168.4.1>
   or <http://cangw.local>.
2. **On your network:** browse to the IP address the gateway got from your
   router. The router's device list shows it under the name `cangw`, and
   `status` on the serial console prints it. <http://cangw.local> also works
   from Windows, macOS, iOS and most Linux PCs on the same network, but
   usually not from Android phones or through routers that filter multicast;
   see [Finding the gateway](../README.md#finding-the-gateway).

The pill next to the **CANGW** logo shows the live connection: **live** while
the page is receiving updates, **offline** if the gateway is unreachable. The
page reconnects by itself.

If an admin password is set, the page opens read-only. Click **Log in** at the
top right to change anything.

## 2. Monitor: watch both buses

![Monitor tab](images/monitor.png)

The three cards at the top summarise the system:

| Card | What to look at |
|---|---|
| **CAN1** | Bitrate, bus load (also the bar under the title), frames received and sent, **TX failed** (frames from CAN2 abandoned because CAN1 could not send them within 100 ms), error counters. **Missed** counts frames the controller could not take in; it should stay 0. |
| **Gateway** | One column per direction, **CAN1 → CAN2** and **CAN2 → CAN1**: whether that direction is forwarding, **Forwarded** and **Blocked** frames with their current rate, **Unblocked** (blocked IDs passed while the timed unblock was open), **Dropped** frames (the other bus could not keep up), and the queue fill with its peak. Below: the number of blocked IDs, the **Timed unblock** state (see [Timed unblock](#timed-unblock)) and uptime. The pill in the title reads **both ways**, **one way** (CAN1 is listen-only) or **stopped**. |
| **CAN2** | Bitrate and detected crystal, load, frames sent and received, **TX failed** (frames abandoned because nothing acknowledged them in 100 ms), error counters. |

Below the cards is a table with one row per CAN ID seen: data length, last
data bytes, total count and current rate. Rows for IDs that have gone quiet
for more than 2.5 s are greyed out and show a rate of 0.

- **Bus selector:** show frames received on CAN1, on CAN2, or on both.
- **Search:** filter by hex ID (`18`, `0x182`) or, with a DBC loaded, by
  message name.
- **Pause:** freeze the table to read it. Counting continues in the
  background.
- **Clear counters:** reset the table and the queue peak marks.

The **Status** column tells you what happens to each ID received on that row's
bus: **to CAN2** or **to CAN1** when it is forwarded to the other bus,
**to CAN2 (timed)** or **to CAN1 (timed)** for a blocked ID passed while the
timed unblock is open, **blocked**, or **not forwarded** when the master switch
is off (or, for CAN2 rows, when CAN1 is listen-only).

**To block an ID, tick its Block box** on a row of either bus. The blocklist
is shared: a blocked ID is stopped in both directions. The change applies to
the very next frame and is saved immediately. Untick to forward it again.

**To see decoded signals, click a row.** This needs a DBC file for that bus
(see [DBC](#4-dbc-decode-messages-and-signals)); without one the row says so.

### Forwarding master switch

The **Forwarding** switch at the top right of every tab stops or resumes all
forwarding, in both directions. Both buses are still monitored while it is
off.

## 3. Filters: manage the blocklist

![Filters tab](images/filters.png)

Every frame received on CAN1 is forwarded to CAN2, and every frame received on
CAN2 is forwarded to CAN1, except the IDs listed here. Each ID in the list is
blocked in both directions.

- **Add an ID:** type it in hex (`182`, `0x2A0`, `18FF50E5`), choose
  **Standard (11-bit)** or **Extended (29-bit)**, and click **Block**.
  Standard IDs go up to `7FF`, extended IDs up to `1FFFFFFF`. A standard and
  an extended frame with the same number are different IDs.
- **Find an ID by name:** with a DBC loaded for either bus, type part of a
  message name in the search box and click **Block** or **Unblock** next to the
  result.
- **Remove an ID:** click **Remove** on its row. **Remove all** clears the
  whole list after asking for confirmation.

The defaults after a factory reset are `0x182` and `0x427`.

### Timed unblock

Below the blocklist, **Timed unblock** lets a trigger frame open the gateway
for a short time:

- **Enabled** switches the feature on or off at once. Switching it off while
  the gateway is open blocks again immediately.
- Choose the bus the trigger arrives on (**Trigger on CAN1** or **Trigger on
  CAN2**), type the trigger ID in hex, choose **Standard** or **Extended**,
  set the **Delay** in milliseconds (1 to 600000) and the **Re-arm** time
  (10 to 600000 ms), and click **Save**.
- When the trigger ID appears on that bus, the blocklist is suspended in both
  directions for the delay, once: every ID is forwarded, the trigger frame
  that opened it included. If the trigger keeps arriving, the delay is not
  restarted; the blocklist applies again when it runs out.
- The trigger counts as gone once no frame of it has arrived for the re-arm
  time. Its next appearance opens the window again. Keep the re-arm time well
  above the trigger's send interval: for a trigger sent every 20 ms, the
  default 500 ms is plenty.
- The pill next to the title reads **off**, **armed** (waiting for the
  trigger to appear), **open** with the time left, or **used, ID present**
  (the window has run out and the trigger is still arriving). The line under
  the form says whether the trigger is present and how many times the window
  has opened since start.

While the gateway is open, the Monitor tab shows a banner, the Gateway card's
**Timed unblock** pill reads **open**, blocklisted rows show **to CAN1/CAN2
(timed)**, and the **Unblocked** row counts the blocklisted frames that were
passed. The **Forwarding** switch and CAN1 listen-only still apply.

The factory setting is off, with trigger `0x18F00503` (extended) on CAN2 and
a 1000 ms delay.

## 4. DBC: decode messages and signals

![DBC tab](images/dbc.png)

You can store one DBC file per bus on the gateway. The gateway itself does
not use them; your browser does, to add message names to the monitor and the
blocklist, and to decode signal values when you click a monitor row.

1. Click **Choose File**, pick a `.dbc` file, and click **Upload**.
   The panel then shows how many messages and signals the file holds.
2. To replace a file, upload a new one. To remove it, click **Delete**.

Uploading writes to flash, which pauses forwarding briefly (see
[Behaviour worth knowing](../README.md#behaviour-worth-knowing)). Do it when
the bus is quiet if you can.

## 5. Send: inject a test frame

![Send tab](images/send.png)

Use this to check wiring and termination, or to wake up a node.

1. Choose the **Bus**. CAN2 is the default.
2. Enter the **ID** in hex and the **Data** as hex bytes (`11 22 33 44` or
   `11223344`, up to 8 bytes).
3. Tick **Extended ID** for a 29-bit ID, or **Remote frame** to send a
   request without data.
4. Leave **Repeat every** at `0` to send once, or enter a period in
   milliseconds (20 or more) to send repeatedly. A **Stop** button appears
   while repeating; leaving the page also stops it.
5. Click **Send**. The counter next to the button shows how many frames went
   out. If no other node acknowledges a frame on CAN2, it shows up as
   **TX failed** on the Monitor tab.

A test frame is sent by the gateway itself on the bus you choose; it is not
forwarded to the other bus.

## 6. Settings

![Settings tab](images/settings.png)

### CAN buses

- **CAN1 / CAN2 bitrate:** 25 to 1000 kbit/s, set independently. If one bus
  is slower than the other and the traffic does not fit, frames are queued
  and then counted as **Dropped** for that direction.
- **CAN1 listen-only:** the gateway never acknowledges or transmits on CAN1.
  Use it when tapping a bus you must not influence. Another node on CAN1 has
  to acknowledge frames. Since the gateway cannot send on CAN1, frames from
  CAN2 are no longer forwarded to CAN1; CAN1 to CAN2 carries on.
- **CAN2 controller crystal:** leave on **Detect automatically** unless the
  CAN2 bitrate is wrong; then set it to the crystal fitted on your board.

Click **Apply** to use the new values. They are saved at once.

### Wi-Fi

The line at the top shows one of:

- **Connected to "network" at address (signal):** normal operation. Note the
  address; it is the one to bookmark.
- **Cannot reach "network" (still retrying):** the saved network is out of
  range, the password is wrong, or the router is down. You are reading this
  through the access point.
- **No network configured:** only the access point is running.

Enter a network name and password and click **Save and reboot**. Leave the
name empty to clear the credentials and go back to access point mode. After
the reboot the gateway joins the network and its access point closes, so
move your PC or phone to that network too.

The gateway never gives up on the saved network: it retries every 5 s at
first, slowing to once a minute. If the network is unreachable for 20 s, it
also opens its `CAN-Filter-XXXX` access point (address 192.168.4.1) until it
reconnects, so you can always get back in.

### Access point password

The access point uses WPA2 with the default password from the factory
(`AP_PASS_DEFAULT` in `src/config.h`).
Enter a new one (8 to 63 characters) and click **Save and reboot**; anything
joined to the access point then has to reconnect with the new password. A
factory reset restores the default.

### Admin password

Set one on every installed unit: without it, anyone who reaches the page,
on your network or through the access point, can change the settings. With a
password set, visitors see the page read-only until they log in. Leave the
field empty and click **Set password** to remove it.

After a wrong password, the login is locked for 1 s per failed attempt in a
row, up to 30 s.

### Configuration

- **Export** downloads `cangw-config.json` with bitrates, blocklist and other
  settings (passwords are not included).
- **Import** loads such a file into the gateway. Use it to back up a setup or
  copy it to a second gateway.

### Firmware update

The line under the heading shows the running version, the flash partition,
the cause of the last restart (power on, software restart, brownout, task
watchdog, crash, ...) and free memory with its lowest point since start-up.
Anything other than *power on* or *software restart* on an installed unit is
worth investigating. Choose a `firmware.bin` (from
`.pio/build/esp32s3/` after `pio run`) and click **Upload**. Settings are
kept. If the new firmware fails to start CAN and the web server, the next
reset goes back to the previous version.

Updating writes a lot to flash; do it while the bus is quiet.

### Device

The serial number (`CF-` and six hex digits) is shown here and in the
`status` output on the serial console. It comes from the chip's factory MAC
address, so it stays the same after a factory reset or firmware update.

- **Reboot:** forwarding resumes about one second after the restart.
- **Factory reset:** erases bitrates, blocklist, Wi-Fi and the admin
  password, sets the access point password back to the default, then
  reboots. DBC files are kept. Holding the **BOOT** button for 5 s while the gateway is running
  does the same, which helps if you are locked out.

## Troubleshooting

| Symptom | Check |
|---|---|
| `cangw.local` does not open | Use the IP address instead: <http://192.168.4.1> on the access point; on your network, the router's device list or `status` on the serial console. On your network, Android and many routers do not handle `.local` names; on the access point, a phone that has switched to mobile data looks names up there instead. Type `http://cangw.local` in full; without `http://` the browser may search for it. |
| Page shows **offline** | Is the gateway powered and your device on the same network? If the gateway rebooted after a Wi-Fi change, it has left the access point and joined your network. |
| Cannot find the gateway at all | Wait 20 s and look for the `CAN-Filter-XXXX` access point (default password unless changed); it opens whenever the saved network is unreachable. |
| Forgot the access point password | Type `appass <new>` on the serial console, or hold BOOT for 5 s (factory reset). |
| Gateway restarted by itself | Check the last restart cause under **Settings → Firmware update** or with `status`. *Brownout* points to the power supply. |
| CAN1 table stays empty | Bitrate matches the bus? 120 Ω termination at both ends of the bus? With listen-only on, is another node acknowledging? |
| **TX failed** rising on CAN1 or CAN2 | Nothing on that bus acknowledges: check wiring, termination, bitrate, and that at least one other node is powered. |
| **CAN2 → CAN1** shows **off (listen-only)** | Untick **CAN1 listen-only** under **Settings → CAN buses**. |
| **Dropped** rising | The receiving bus of that direction is slower or faulty. Raise its bitrate or block IDs you do not need. `status` on the serial console shows how full the queues have been. |
| CAN2 bitrate is off | Set **CAN2 controller crystal** to the value fitted on the board. |
| Forgot the admin password | Hold BOOT for 5 s (factory reset), or type `password off` on the serial console. |
