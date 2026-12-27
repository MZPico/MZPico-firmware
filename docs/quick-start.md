# Quick start

Only the steps you really need. Details are linked at the end.

1. **Flash the firmware.** From the
   [Releases page](https://github.com/MZPico/MZPico-firmware/releases) take
   the file for your card: `mzpico_frugal_…` or `mzpico_deluxe_…`, `2m` for a
   normal Pico (`16m` for a 16 MB purple clone, Frugal only), and the `_w`
   variant if your Pico is a **Pico W**. Hold **BOOTSEL** on the Pico,
   connect it to USB, and copy the `.uf2` onto the drive that appears.

2. **Prepare an SD card** *(optional)*. Format it FAT32 (or exFAT) and copy
   your MZ-800 files onto it — `.MZF` programs, `.DSK` floppy images,
   `.MZQ` Quick Disk images, in any folders you like. No configuration file
   is needed: the card uses `mzpico.ini` from the SD card if there is one,
   otherwise the one on its internal flash, which is created with sensible
   defaults. (Without an SD card, connect the card to USB with the MZ-800
   off: its internal flash appears as the `MZ800PICO` drive.)

3. **Insert the card with the MZ-800 switched OFF.** Disconnect the USB
   cable first — a card powered from USB starts as a USB drive and does not
   serve the MZ-800. Put the SD card into the card's slot, then plug the
   card into the MZ-800's expansion slot (the Deluxe board fits the upper
   slot rails).

4. **Switch the MZ-800 on.** The MZPico boot menu appears:

   ![The MZPico boot menu](../resources/screenshots/menu.png)

   | Key | |
   |-----|-|
   | `E` | File explorer |
   | `B` | BASIC |
   | `S` | Setup |
   | `F` / `Q` / `C` | Boot from floppy / Quick Disk / cassette |
   | `M` | Monitor |

5. **Load a program.** Press `E`, choose the device with `F2` (`sd`,
   `flash`), move with the cursor keys (type a letter to jump), and press
   `CR` on a program or disk image to start it. `F5` returns to the menu.
   `ESC` in these docs is the MZ-800's **BREAK** key: it closes a panel or
   goes back.

6. **Pico W only: connect to WiFi.** Press `S`, go down to **WiFi**, press
   `CR`, pick your network from the list, type its password (`SHIFT` for
   uppercase), `CR`. Then **save**: `ESC` twice (to the **Exit** page), `CR`
   on **Save and exit**. From now on the card connects by itself: the explorer
   shows the `cloud` device with downloadable software, and the clock is set
   automatically (Setup → Clock).

7. **If something goes wrong:** press RESET on the MZ-800 **twice within a
   few seconds** to restart the card completely (press once more if the menu
   does not appear). More in [Troubleshooting](troubleshooting.md).

**Next:** [Getting started](getting-started.md) (all firmware files, USB
mode, formatting) · [File explorer](explorer.md) · [Setup](settings.md)
