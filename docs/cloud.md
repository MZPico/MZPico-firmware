# WiFi and cloud

With a **Raspberry Pi Pico W** on the card (and the `_w` firmware), MZPico
connects to your WiFi network and adds:

- **`cloud:/`** — a collection of MZ-800 software to browse and run from the
  explorer, without copying anything first;
- **network time** — the card's clock sets itself;
- a **REST API** for checking the card from a PC;
- **NET** — online multiplayer for games written for it.

## Connect to WiFi

1. Press `S` in the boot menu, go down to **WiFi**, press `CR`.
2. The card scans; pick your network from the list (strongest first; `open`
   marks networks without a password). For a hidden network choose
   **Other network…** and type its name.
3. Type the password (`SHIFT` for uppercase) and press `CR`.

The card joins at once and remembers the network: from now on it connects by
itself at every start. The WiFi page shows the state and the card's IP
address. Details: [Settings → WiFi](settings.md#wifi).

Or put the credentials into `mzpico.ini`:

```ini
[cloud]
wifi_ssid=YourNetwork
wifi_password=YourPassword
```

The icon in the explorer's top right corner blinks while connecting and
stays on when connected.

## Run software from the cloud

In the [file explorer](explorer.md) press `F2` until the device is
`cloud`, browse as usual and press `CR` on a program. It is downloaded into
the card's memory and started.

- Programs up to about 49 KB load. The explorer's `F1` panel shows the
  current limit (`Cloud max`) — a large COW RAM disk in use can lower it.
- To keep a copy, press `F1` on the file, then `S`: it is saved onto the SD
  card (or the internal flash without an SD card).

## Network time

As soon as WiFi connects — at start, after a reconnect, after a network
change — the card sets its clock from an NTP server, and again every few
hours. Files the MZ-800 saves get the right date and time, and Unicard
software reads the real time. Because the card has no battery for its clock,
this is also how the time comes back after the card restarts.

Choose your time zone in **Settings → Clock** (the default is Central
Europe, with summer time). The server can be changed there too; `off`
disables network time. See [Settings → Clock](settings.md#clock).

## REST API

The card answers simple HTTP requests on port **8080** of its IP address
(shown on Settings → WiFi), for example `http://192.168.1.50:8080/api/status`:

| Request | Answer |
|---------|--------|
| `GET /api/ping` | `{"status":"ok"}` |
| `GET /api/status` | Uptime, the last MZ-800 reset's timing, memory use |
| `GET /api/heap` | Memory use in detail; `"stack"`: how deep each core's 4 KB stack has been used, and whether one overflowed |
| `GET /api/ramdisk` | The [COW RAM disk](ramdisk-cow.md)'s state: pool, learn, counters |
| `GET /api/ramdisk/clear` | Empty the COW pool at the next MZ-800 reset |
| `POST /api/ramdisk/relearn` | Blank the image and learn it again, at the next reset |
| `POST /api/ramdisk/freeze` · `/unfreeze` | Stop / resume learning, at the next reset |
| `GET /api/command?cmd=…` · `POST /api/command` | Pass a command string to the card (developer use) |
| `GET /api/last` | The last command received |

## NET multiplayer

Games written for the MZPico NET extension play online with other MZ-800s
(and with the browser emulator on mzpico.com). The card talks to the relay
server `api.mzpico.com`; it needs nothing but a working WiFi connection.
(`net_relay` / `net_port` in `[cloud]` can point it at another relay.) For
game developers: [NET extension](design/net-extension.md).

## See also

- [Settings → WiFi](settings.md#wifi) · [Configuration → `[cloud]`](configuration.md#cloud--wifi-pico-w) · [Troubleshooting](troubleshooting.md)
