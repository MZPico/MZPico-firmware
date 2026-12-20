# Boot menu

The boot menu is the first screen after power-on and after every MZ-800
reset. The card's SRAM boot device serves it to the ROM, so it appears
within a fraction of a second.

![The MZPico boot menu](../resources/screenshots/menu.png)

## Keys

| Key | Action |
|-----|--------|
| `F` | Boot from the floppy (drive 1), through the ROM's own floppy boot. Shown only when the ROM finds a floppy controller. |
| `Q` | Boot from the Quick Disk. Shown only with the 9Z-504M ROM (other ROMs, such as JSS or Willy's, have no Quick Disk driver) and a Quick Disk present. |
| `C` | Load from cassette tape, through the ROM. |
| `M` | Enter the monitor. |
| `S` | Start [Settings](settings.md). |
| your keys | Entries from the `[menu]` section of `mzpico.ini`, e.g. `B` BASIC and `E` the [file explorer](explorer.md) in the default configuration. |

When a ROM boot fails (no disk, read error), the ROM's message is shown on
the menu's title line and you are back in the menu instead of the ROM's own
IPL screen.

## Your own entries

The `[menu]` section adds entries:

```ini
[menu]
key_b=Basic|@basic
key_e=Explorer|@explorer
key_y=Flappy|flash:/flappy.mzf
key_p=CP/M|sd:/cpm.dsk
```

Each line is `key_<letter or digit>=<text>|<what to start>`:

- **text**: up to 24 characters.
- **what to start**: a built-in program (`@basic`, `@explorer`, `@menu`,
  `@setup`) or a file on `sd:/` or `flash:/`:
  - `.MZF` / `.M12`: loaded and started.
  - `.DSK`: mounted into floppy drive 1 and booted through the ROM.
  - `.MZQ`: mounted into the Quick Disk and booted through the ROM.
- Up to 13 entries of your own fit next to the built-in ones.
- `F`, `Q`, `C`, `M` belong to the built-in entries; a `key_f` etc. is not
  shown. A `key_s` entry takes the `S` key, and Settings is then not shown
  in the menu.

Entries can also be added from the explorer: select a file and press
**SHIFT+F5** (see [Explorer](explorer.md#add-to-the-boot-menu)). It writes
the line into the `mzpico.ini` the card booted from.

## Fast boot through the SRAM card

The menu is served by the `[sramdisk]` device, an emulated SRAM boot card:

- it boots on power-up and reset (port `0xF8`);
- at the monitor prompt, the `EB` command starts it too (ports `0xF8` or
  `0xA8`).

`[sramdisk] image=` can boot any other `.MZF` instead of the menu — see
[Devices](devices.md#sram-boot-card).

## See also

- [File explorer](explorer.md) · [Settings](settings.md) · [Common setups](recipes.md)
