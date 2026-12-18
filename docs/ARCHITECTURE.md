# OpenAM-TX81Z Hardware Architecture

All facts below are verified against the Yamaha TX81Z Service Manual (pp. 4–5, 15–29), Service News `E-399..E-537`, and disassembly of `TX81Z-v1.6.bin` (CRC32 `ab9b7347`).

## Clocking
| Subsystem | Clock | Notes |
| --- | --- | --- |
| `HD63B03XP` MCU | `7.15909 MHz` crystal (`E = 1.7897725 MHz`) | Verified on Service Manual p. 5 (`7.15 MHz` marked). |
| `YM2414` OPZ | `3.579545 MHz` (`2 × E`) | Native sample rate `3,579,545 / 64 = 55,930.39 Hz` (32 CPU E-cycles per native sample). |
| SCI External Clock (`P22`) | `500 kHz` | `RMCR = $0C` (`/16`) = `31,250 bps` MIDI (`~573` E-cycles/byte). |

## CPU (`HD63B03XP`)
- Internal registers: `$0000..$001F` (32 bytes; `$0020..$003F` is external).
- Internal RAM: 192 bytes (`$0040..$00FF`), gated by `RP5CR` (`$14`) bit 6 (`RAME`). Reset `SP = $00FF`.
- Timer 1: `FRC`, `OCR1`, `OCR2` (`$19/$1A`), `TCSR2` (`$0F`, sharing `$FFF4` for `OCF1`/`OCF2`).
- Timer 2: `$1B = TCSR3` (bit 7 `CMF` write-0-to-clear without prior read; `B1:$8F1F` writes `$12` directly; bit 6 `ECMI`; bit 4 `T2E`; bits 1:0 `CKS1:0`), `$1C = TCONR` (write-only reload), `$1D = T2CNT` (up-counter), routing `CMI -> $FFEC`.
- `IRQ1` (`$FFF8`): level-sensitive from `YM2414 /IRQ`, gated by `RP5CR` (`$14`) bit 0 (`IRQ1E`) and `CCR.I`. Priority: `IRQ1 > ICF > OCF1/2 > TOF > SCI > CMI > IRQ2`.

## Memory Map
| Range | Device |
| --- | --- |
| `$2000..$2001` | `YM2414` OPZ (address write / data write / status read) |
| `$4000..$4001` | `HD44780` 16×2 character LCD (command/status / data) |
| `$6000..$7FFF` | 8 KB battery-backed SRAM (persisted in plugin state) |
| `$8000..$FFFF` | 32 KB banked window into 64 KB 27C512 ROM, switched immediately by `P6DR` (`$17`) bit 3 (`0` = low 32 KB, `1` = high 32 KB) |

## Port I/O (11 Direct Active-Low Switches, 4 Active-High LEDs)
- `P6DR` (`$17`) reads merge `(latch & ddr) | (switches & ~ddr)` so `OIM`/`AIM` bank-switch trampolines (`$800D..$8038`) never disturb LEDs or switches.
- Switches: `STORE/EG COPY = P5.1`, `UTILITY = P6.2`, `EDIT/COMPARE = P6.1`, `PLAY/PERFORM = P6.0`, `PARAM <- = P5.7`, `PARAM -> = P5.6`, `DEC = P5.5`, `INC = P5.4`, `MASTER VOL <- = P2.7`, `MASTER VOL -> = P2.6`, `CURSOR = P2.5`.
- LEDs (active-high, ROM `B1:$C900` verified): `UTILITY = P6.7` (mode 0/4), `EDIT/COMPARE = P6.6` (mode 1/5), `PLAY/PERFORM = P6.5` (mode 2/6), `CURSOR = P6.4`.

## SRAM Map (`$6000..$7FFF`)
- `$6001..$69C0`: `I01..I32` (`32 × 78 B`, seeded from ROM `0x51C0` via 32-byte index table `0x076B`).
- `$6A67..$6ABD`: Live `VCED` edit buffer (87 B); `$6ABE..$6AD4`: live `ACED` edit buffer (23 B).
- `$6DD7..$6E44`: Live `PCED` edit buffer (110 B).
- `$6E45..$7564`: `PF01..PF24` (`24 × 76 B`, seeded from ROM `0x78C0`).
- `$7565..$7570`: System block (`$7566 = 0x10` OMNI, `$756C = 0x01` SysEx ON, `$756D` memory protect).
- `$7571..$75F0`: Program Change table (128 B).
- `$75F1..$7627`: `EFEDS` (55 B: delay time/pitch/feedback/level, pan select `$75F5`, pan direction `$75F6`, pan range `$75F7`, seeded from ROM `0x19C9`).
- `$7628..$773F`: Octave (24 B) and full (256 B) microtune tables.
- `$7740..$774F`: Power-on greeting (`<Good morning!!>` from ROM `0x00EF`).
- `$776D`: Master Volume attenuation (`0x00` = max, `0xB1` = min).
- `$776E..$7771`: Operator on/off flags (`OP1..OP4`).
- `$7772`: Mode (`0` = Utility, `1` = Edit, `2` = Play; bit 2 = Perform). `$7773`: voice index (`0..159`). `$7779`: perf index (`0..23`).

## `YM2414` OPZ & `ymfm` Patches
Vendored from `aaronsgiles/ymfm` (`7c14828`, BSD-3-Clause) with OPZ-specific patches in `third_party/ymfm/README-PATCHES.md`: `EG_RESET_ON_KEYON`, `$08` key-on, `$15.0`/`$0A.2`/`$30.0` stereo/mono output routing, envelope-end IRQ (`$20..$27` bit 6 enable, status bit 5 + channel bits 4:2, `$14` bit 6 ack), and toggleable `YM3012` floating-point DAC stage.
