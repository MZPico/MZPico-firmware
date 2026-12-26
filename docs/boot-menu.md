# Boot menu

The boot menu is the first screen after power-on and after every MZ-800
reset. The card's SRAM boot device serves it to the ROM, so it appears
within a fraction of a second.

![The MZPico boot menu with the default entries](../resources/screenshots/menu.png)

## Keys

| Key | Action |
|-----|--------|
| `F` | Boot from the floppy (drive 1), through the ROM's own floppy boot. Shown only when the ROM finds a floppy controller. |
| `Q` | Boot from the Quick Disk. Shown only with the 9Z-504M ROM (other ROMs, such as JSS or Willy's, have no Quick Disk driver) and a Quick Disk present. |
| `C` | Load from cassette tape, through the ROM. |
| `M` | Enter the monitor. |
| `S` | Start [Setup](settings.md). |
| your keys | Entries from the `[menu]` section of `mzpico.ini`, e.g. `B` BASIC and `E` the [file explorer](explorer.md) in the default configuration. |

When a ROM boot fails (no disk, read error), the ROM's message is shown on
the menu's title line and you are back in the menu instead of the ROM's own
IPL screen.

## Your own entries

The easiest way is **[Setup](settings.md#menu) → Menu**: `S` in the boot
menu, then the Menu page. It lists your entries; *Add an entry…* lets you
pick a program or disk image from `sd:/` or `flash:/`, `CR` on an entry
changes its key, name or target or moves it up or down in the menu, `DEL`
removes it. Leave with **Exit → Save and exit**: the boot menu shows the
change.

From the explorer, `SHIFT`+`F5` on a program or disk image adds it too (see
[below](#adding-an-entry-from-the-explorer)).

Both write lines into the `[menu]` section of `mzpico.ini`, which you can
also edit on a PC. The default menu has `B` Basic and `E` Explorer; with
three entries of your own it looks like this:

![The boot menu with three entries of your own](../resources/screenshots/menu-custom.png)

```ini
[menu]
key_b=Basic|@basic
key_e=Explorer|@explorer
key_1=Flappy|sd:/games/flappy.mzf
key_2=CP/M 2.2|sd:/disks/cpm.dsk
key_3=Quick Disk demo|sd:/qd/demo.mzq
```

Each line is `key_<letter or digit>=<text>|<what to start>`:

- **text**: up to 24 characters.
- **what to start**: a built-in program (`@basic`, `@explorer`, `@menu`,
  `@setup`) or a file on `sd:/` or `flash:/`:
  - `.MZF` / `.M12`: loaded and started.
  - `.DSK`: mounted into floppy drive 1 and booted through the ROM.
  - `.MZQ`: mounted into the Quick Disk and booted through the ROM.
- Up to 13 `[menu]` entries fit in total (the default `B` and `E` count);
  Setup (`S`) is always added on top.
- Name and path together hold at most 62 characters.
- Entries appear in the order of the file. Setup → Menu → an entry →
  *Move up* / *Move down* changes it; a new entry goes to the end.
- `F`, `Q`, `C`, `M` and `S` belong to the built-in entries; don't use them
  for your own. (A `key_s` line takes the `S` key: Setup is then not in
  the menu. Setup and the explorer never write one.)

### Adding an entry from the explorer

In the explorer, select the file and press `SHIFT`+`F5`, then press the key
for it and type its name. The line is written into the `mzpico.ini` the card
booted from, and the menu shows it at its next start (see
[Explorer](explorer.md#add-to-the-boot-menu)).

## Fast boot through the SRAM card

The menu is served by the `[sramdisk]` device, an emulated SRAM boot card:

- it boots on power-up and reset;
- at the monitor prompt, the `EB` command starts it too.

The card can boot the explorer or any `.MZF` program instead of the menu:
**[Setup](settings.md#menu) → Menu → At power-on** (the key is
`[sramdisk] image=`, see [Devices](devices.md#sram-boot-card)), then
**Exit → Save and restart**. With a
program there, the menu and Setup are gone until the line is removed
again on a PC.

## See also

- [File explorer](explorer.md) · [Setup](settings.md) · [Common setups](recipes.md)
