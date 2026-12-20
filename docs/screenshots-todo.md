# Screenshots

The documentation references these screenshots under
`resources/screenshots/`. They are captured from mz800emu running the
firmware's Unicard code; drop each file in under the name below. Until a file
exists, the docs show its alt text.

| File | Used in | What should be on screen |
|------|---------|--------------------------|
| `menu.png` | [quick-start](quick-start.md), [boot-menu](boot-menu.md) | The boot menu of the default configuration: F, Q, C, M, B Basic, E Explorer, S Settings |
| `explorer.png` | [explorer](explorer.md) | The explorer on `sd:/` with a few folders and programs, a selection, the footer |
| `explorer-info.png` | [explorer](explorer.md#f1--file-information) | F1 on an MZF: name, type, size, MZF name and addresses, firmware (and IP / Cloud max on a Pico W) |
| `explorer-mounts.png` | [explorer](explorer.md#f3--mount-manager) | F3 with a DSK selected: drives 1–4 and Q, footer `1-4 mount  B boot  ESC` |
| `explorer-recent.png` | [explorer](explorer.md#f4--recent-launches) | F4 with a few recent launches numbered 1–8 |
| `settings-card.png` | [settings](settings.md) | Settings, Card page: firmware, board, flash, Pico ID, uptime, RAM, config, volumes, SD card identity |
| `settings-wifi.png` | [settings](settings.md#wifi) | WiFi page: network, state `connected`, IP, REST API port |
| `settings-wifi-scan.png` | [settings](settings.md#wifi) | The network list after a scan: names, signal bars, `open`, *Other network…* |
| `settings-sound.png` | [settings](settings.md#sound) | Sound page (Deluxe): PSG Volume, Tone 1–3, Noise, Beeper and Bp pan sliders, one selected |
| `settings-clock.png` | [settings](settings.md#clock) | Clock page: date, time, zone name, source (e.g. `NTP, 5 min ago`), NTP server |
| `settings-config.png` | [settings](settings.md#config) | Config page with the cursor in the action list |
| `settings-options-sections.png` | [settings](settings.md#options) | Options: the section list with a "(switched off)" mark and *Add a section…* |
| `settings-options-keys.png` | [settings](settings.md#options) | Options: an open section (e.g. `fdc`), keys with values and dimmed defaults, the description line |

The older images `resources/MZPico-menu.png` (README) and
`resources/MZPico-explorer.png` predate Settings; the README keeps the menu
photo until `menu.png` replaces it.
