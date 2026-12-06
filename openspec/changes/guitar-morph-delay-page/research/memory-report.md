# Firmware build and memory (task 4.4, 2026-12-06, tree c0331b6c)

Toolchain: /Applications/ArmGNUToolchain/14.3.rel1. Builds run one at a time with `make` in each app dir.

| build | text | data | bss | .bin | SRAM used (data+bss below SDRAM) | SDRAM |
|---|---|---|---|---|---|---|
| Guitar before change (repo-map baseline) | 83,780 | 1,500 | 140,428 | — | — | 0 |
| Guitar now | 88,304 | 1,500 | 3,684,008 | 89,812 B of 128 KB flash (41,260 B free) | 128,656 B of 512 KB | 3,538,944 B (0x360000) of 64 MB |
| Guitar `make PROFILE=1` | 88,796 | 1,500 | 3,684,036 | — | 128,684 B | same |
| Solo now | 85,008 | 1,500 | 189,704 | 86,516 B | 173,296 B | 0 |

Solo's `.bin` differs from origin/main by two bytes (the knob-loop bounds 10→8, two compare instructions); its text grew 64 B
against the repo-map baseline only from the reorganizer fix (also on main as a07308fc).

Placement (`arm-none-eabi-nm -S build/FroggersGuitar.elf`): all five delay buffers are `b` symbols in `.sdram_bss`
(`(NOLOAD)` in External/libDaisy/core/STM32H750IB_flash.lds, so nothing is copied from flash):

```
c0120000 00040000 b s_delayAp0     (65,536 floats)
c0100000 00020000 b s_delayAp1     (32,768 floats)
c0080000 00080000 b s_delayAp2     (131,072 floats)
c0000000 00080000 b s_delayAp3     (131,072 floats)
c0160000 00200000 b s_delayHistory (524,288 floats = 2 MiB)
```

Diffuser buffers total 1,441,792 B; history 2,097,152 B. Grain voice and engine state live in the engine object in
SRAM: Guitar SRAM grew 4,636 B (128,656 − 124,020 at the commit before integration).

SDRAM order: `DaisySeed::Init` runs `sdram_handle.Init()` (External/libDaisy/src/daisy_seed.cpp:130) inside
`m_field.Init()`; `DaisyIO::Init` then calls the app's `OnHardwareReady()` (clears the buffers) and only afterwards
`StartAudio` (src/common/DaisyIO.hpp). The engine constructor and `Config()` only store the addresses.
Compile-verified only: no firmware has run on a Field.
