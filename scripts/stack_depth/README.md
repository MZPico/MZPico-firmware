# stack_depth

Worst-case stack depth per path, from the firmware ELF. Background and the
current numbers: [docs/design/core-stacks.md](../../docs/design/core-stacks.md).

```bash
# the table for core 1 (boot, bus handlers, reset), and for core 0
scripts/stack_depth/stack_depth.py build/mzpico_deluxe_2m_w.elf scripts/stack_depth/core1.py --unres
scripts/stack_depth/stack_depth.py build/mzpico_deluxe_2m_w.elf scripts/stack_depth/core0.py

# where the bytes go on one path (frames >= 48 bytes)
scripts/stack_depth/stack_depth.py build/<elf> scripts/stack_depth/core1.py --only 'FDDMOUNT floppy' --detail 48

# the largest frames in the image
scripts/stack_depth/stack_depth.py build/<elf> scripts/stack_depth/core1.py --frames 200

# cross-check the frames against GCC's own numbers (-fstack-usage)
cmake -B build -DCMAKE_EXPORT_COMPILE_COMMANDS=ON ...   # once
scripts/stack_depth/mksu.py build /tmp/su
scripts/stack_depth/stack_depth.py build/<elf> scripts/stack_depth/core1.py --only NONE --su /tmp/su

# is the bus hot path still the same machine code as a reference build?
scripts/stack_depth/listen_loop_diff.sh reference.elf build/<elf>
```

`STACK_NOERR=1` leaves the SD driver's error report (`error_message_printf`,
~580 bytes) out of the sums. `core1.py` / `core0.py` hold the paths and the
rules for indirect calls; a new device, a new callback or a renamed handler
needs a line there (`--unres` lists reachable functions whose indirect
calls no rule covers).
