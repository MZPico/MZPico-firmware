# WiFi and cloud

With a **Raspberry Pi Pico W** on the card (and the `_w` firmware), MZPico
connects to your WiFi network and adds:

- **`cloud:/`** — a collection of MZ-800 software to browse and run from the
  explorer, without copying anything first;
- **files from a PC** — sent from a browser onto the SD card, with the card in
  the MZ-800;
- **network time** — the card's clock sets itself;
- a **REST API** for checking the card from a PC;
- **NET** — online multiplayer for games written for it.

## Connect to WiFi

1. Press `S` in the boot menu, go down to **WiFi**, press `CR`.
2. The card scans; pick your network from the list (strongest first; `open`
   marks networks without a password). For a hidden network choose
   **Other network…** and type its name.
3. Type the password (`SHIFT` for uppercase) and press `CR`.

4. When the page says "Connected", save: **Exit → Save and exit**. Without it
   the card goes back to the network it was on before.

From now on the card connects by itself at every start. The WiFi page shows the state and the card's IP
address. Details: [Setup → WiFi](settings.md#wifi).

Or put the credentials into `mzpico.ini`:

```ini
[cloud]
wifi_ssid=YourNetwork
wifi_password=YourPassword
```

The icon in the explorer's top right corner blinks while connecting and
stays on when connected.

### The password in `mzpico.ini`

A password entered on the MZ-800 (Setup → WiFi, or the `wifi_password`
row of Devices → All settings) is not written in plain text. The card stores it as

```ini
wifi_password_enc=v1:Y_AMqLcJa_cqpp7QWFXadOL_wv77kes...
```

scrambled with a key made from this Pico's unique ID. A plain
`wifi_password=` line that you typed on a PC keeps working, and is replaced
by the scrambled one the next time you open Setup (or save a network on
the WiFi page). If both lines are present, the plain one is used — you just
edited the file. Setup shows the password as `********` and never sends
the stored one to the MZ-800.

What this is for, and what it is not:

- **It protects the file.** An `mzpico.ini`, an SD card or a screenshot of
  Setup that you share, post in a forum or attach to a bug report no
  longer contains your WiFi password in readable form.
- **It does not protect against someone who holds the card.** The firmware
  is open source and the Pico's ID can be read from the Pico, so whoever has
  both the card and its ini can decode the password. The ID is also shown on
  the Setup **Card** page ("Pico ID"): an ini *together with* that ID (for
  example a Card-page screenshot of the same card) is enough. Share one or
  the other, not both — or remove the `wifi_password_enc` line first.
- **It belongs to one card.** An SD card moved to another MZPico, or an ini
  copied from one, carries a password the other card cannot read. That card
  does not connect; its WiFi page says "Stored password unreadable" — press
  `CR`, pick the network, enter the password once more and save (**Exit**).
- **Older firmware ignores it.** After a downgrade to v0.7.0 or older the
  card does not connect until the password is entered again (those versions
  store it as plain `wifi_password`).

For the curious: the value is the password padded to a fixed length,
encrypted with ChaCha20 and authenticated with keyed BLAKE2s; the keys are
BLAKE2s hashes of a firmware constant and the Pico's 64-bit ID
(`src/wifi_secret.hpp`).

## Run software from the cloud

In the [file explorer](explorer.md) press `F2` until the device is
`cloud`, browse as usual and press `CR` on a program. It is downloaded into
the card's memory and started.

- Programs up to about 49 KB load. The explorer's `F1` panel shows the
  current limit (`Cloud max`) — a large COW RAM disk in use can lower it.
- To keep a copy, press `F1` on the file, then `S`: it is saved onto the SD
  card (or the internal flash without an SD card).

## Send files from a PC

Open **Setup → Receive** on the MZ-800, start it, open the address it shows in
a browser on the PC (or `http://mzpico.local`), choose **Send files** (the
page itself is at `/send`), type the code and drop your files there. The steps, and
what happens to files that exist already: [Setup → Receive](settings.md#receive).

It works from the command line too, while the page is waiting:

```
curl -T game.mzf -H "X-MZPico: 1" -H "X-Code: 4821" "http://192.168.1.50/api/receive?name=game.mzf"
```

`&replace=1` at the end of the address replaces an existing file.

## Network time

As soon as WiFi connects — at start, after a reconnect, after a network
change — the card sets its clock from an NTP server, and again every few
hours. Files the MZ-800 saves get the right date and time, and Unicard
software reads the real time. Because the card has no battery for its clock,
this is also how the time comes back after the card restarts.

Choose your time zone in **Setup → Clock** (the default is Central
Europe, with summer time). The server can be changed there too; `off`
disables network time. Save with **Exit → Save and restart**. See [Setup → Clock](settings.md#clock).

## REST API

The card answers simple HTTP requests on port **80** of its IP address
(shown on Setup → WiFi), for example `http://192.168.1.50/api/status`. Port
8080, the only one up to v0.8.0, still answers in this release.

**Every call needs the header `X-MZPico: 1`** (new after v0.8.0), and the card
must be addressed by its IP address, by `mzpico.local` or by the name it gave
your router - a request under any other name is refused. Both keep web pages
of other sites, open in a browser on your network, from talking to the card.
Requests that change something are `POST` (a file is sent with `PUT`); no
`GET` changes anything.

```
curl -H "X-MZPico: 1" http://192.168.1.50/api/status
```

**Requests that change something need a session** (new after v0.8.0): the
RAM disk actions, `/api/command`, and everything under `/api/v1/` (the web
interface, in work). A session needs the card's web password:

1. **Set the password once**, standing at the MZ-800: open **Setup →
   Receive**, press **Start** - it shows a code - and run
   `scripts/mzpico_web.py 192.168.1.50 pair <code> <password>`.
   The same sets a new password when the old one is forgotten. Do it
   before sending files in that Receive session: a Start sets one password,
   and none after its code went out with a file. Three wrong codes and that
   Start sets none either - press Start again.
2. **Log in**: `scripts/mzpico_web.py 192.168.1.50 login <password>` prints a
   token, good from that computer until it was unused for ten minutes, and
   for twelve hours at most. After wrong passwords the card makes everybody
   new wait some seconds.
3. Send it with the call:

```
curl -H "X-MZPico: 1" -H "X-MZPico-Token: <token>" -X POST http://192.168.1.50/api/ramdisk/clear
```

The password itself is never sent to the card, only a hash of it. This keeps
other people on your network and web pages out; it does not protect against
someone who can listen to your network's traffic - least of all while the
password is being set: what is sent then logs in like the password itself,
until you set a new one.


| Request | Answer |
|---------|--------|
| `GET /api/ping` | `{"status":"ok"}` |
| `GET /api/status` | Uptime, the last MZ-800 reset's timing, memory use |
| `GET /api/heap` | Memory use in detail; `"stack"`: how deep each core's 4 KB stack has been used, and whether one overflowed |
| `GET /api/ramdisk` | The [COW RAM disk](ramdisk-cow.md)'s state: pool, learn, counters |
| `POST /api/ramdisk/clear` | Empty the COW pool at the next MZ-800 reset |
| `POST /api/ramdisk/relearn` | Blank the image and learn it again, at the next reset |
| `POST /api/ramdisk/freeze` · `/unfreeze` | Stop / resume learning, at the next reset |
| `POST /api/command` | Pass a command string to the card (developer use) |
| `GET /api/last` | The last command received |
| `PUT /api/receive?name=…` · `POST /api/receive?name=…&size=…` | A file for the card, or the question whether it would be taken — only while [Setup → Receive](settings.md#receive) waits, with its code in the header `X-Code` |

## NET multiplayer

Games written for the MZPico NET extension play online with other MZ-800s
(and with the browser emulator on mzpico.com). The card talks to the relay
server `api.mzpico.com`; it needs nothing but a working WiFi connection.
(`net_relay` / `net_port` in `[cloud]` can point it at another relay.) For
game developers: [NET extension](design/net-extension.md).

## See also

- [Setup → WiFi](settings.md#wifi) · [Configuration → `[cloud]`](configuration.md#cloud--wifi-pico-w) · [Troubleshooting](troubleshooting.md)
