# Design notes

Internal documents for developers: how parts of the firmware work and why.
User documentation starts at the [README](../../README.md).

| Document | Topic |
|----------|-------|
| [unicard-migration-plan.md](unicard-migration-plan.md) | The Unicard file interface: protocol contract, MZPico extensions, migration history. The extension table there is historical — the current list is in [../unicard.md](../unicard.md#mzpico-extensions) |
| [net-extension.md](net-extension.md) | NET multiplayer: commands 0xA0–0xA9, relay link, queues |
| [ramdisk-cow-learn.md](ramdisk-cow-learn.md) | COW RAM disk and learn in full detail: write-back, stalls, hot blocks, convergence, wear cap, counters |
| [manager-cleanup-plan.md](manager-cleanup-plan.md) | Clean-up plan for the Z80 manager programs |
| [settings-forms.md](settings-forms.md) | Settings pages as forms the card composes: the FORM command, records, how to add a page |
| [firmware-update.md](firmware-update.md) | The firmware update from the SD card and over the air: the checks, the signatures and their keys, the installer that runs from RAM, what a power failure leaves |
| [receive-files.md](receive-files.md) | Files from a browser onto the card: who may write when, the hand-over between the cores, the HTTP requests |
| [web-interface.md](web-interface.md) | **Design, not built**: the web interface for Pico W boards - the rule (the card never holds the Z80 on its own), what core 0 does at any time and what waits for the menu, jobs for core 1, core 0 reading files, the page, the API, Setup in the browser, security without TLS, the tape deck's needs, the steps |
| [core-stacks.md](core-stacks.md) | The two 4 KB core stacks: layout, what an overflow hits, the depth budget per path, how to measure it on the card, rules for new code |

Screenshots used by the docs: [resources/screenshots/](../../resources/screenshots/README.md).

See also [Building from source](../building.md).
