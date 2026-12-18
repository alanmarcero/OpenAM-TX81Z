# OpenAM-TX81Z MIDI & SysEx Implementation

Verified against `TX81Z-v1.6.bin` (`B1:$D17C`, `B1:$D8DD`, `B1:$DD1C`, `B1:$E1AD..$E61F`).

## Parameter Change (`F0 43 1n <gg> <pp> <dd> F7`)
Only groups **`0x10`**, **`0x12`**, and **`0x13`** are accepted (group `0x11` is ignored; there is no `ACED2`).
- Channel nibble `n` (`0..15`) is encoded from the active MIDI receive channel (`$7566`, defaulting to `0` when `$7566 == 0x10` OMNI).
- **`0x12` (`VCED`):** parameters `0..86` (operator wire order `0..12 = OP4`, `13..25 = OP2`, `26..38 = OP3`, `39..51 = OP1` per ROM `B1:$DA3F`, correcting the Service Manual p. 19 print order) plus `93` (`0x5D`) Operator On/Off (`bit 3 = OP1, bit 2 = OP2, bit 1 = OP3, bit 0 = OP4` per `B1:$DB46`).
- **`0x13` (`ACED`):** parameters `0..22` (same `OP4, OP2, OP3, OP1` 5-byte stride per `B1:$D93E`) plus `0x40..0x4B` remote switch events.
- **`0x10` (`PCED` / System / Effects):** `0..109` performance edit, `0x7B` system, and 8-byte Effect Parameter Change `F0 43 1n 10 7C <sub 0..54> <dd> F7` (`0` = Delay Time, `1` = Pitch Shift, `2` = Feedback, `3` = Level, `4` = Pan Select `0..2`, `5` = Pan Direction `0..1`, `6` = Pan Range `0..99`).

## Bulk Dump Formats
| Type | Header | Payload | Total |
| --- | --- | ---: | ---: |
| `VCED` | `F0 43 0n 03 00 5D` | 93 B | 101 B |
| `ACED` | `F0 43 0n 7E 00 21 "LM  8976AE"` | 23 B | 41 B |
| `VMEM` | `F0 43 0n 04 20 00` | 32 × 128 B = 4,096 B | 4,104 B |
| `PCED` | `F0 43 0n 7E 00 78 "LM  8976PE"` | 110 B | 128 B |
| `PMEM` | `F0 43 0n 7E 13 0A "LM  8976PM"` | 32 × 76 B = 2,432 B | 2,450 B |
| `EFEDS` | `F0 43 0n 7E 00 41 "LM  8976S2"` | 55 B | 73 B |

Checksum is Yamaha standard 7-bit two's complement: `(-sum(payload)) & 0x7F`.

## Runtime DX7 Import
OpenAM-TX81Z also accepts 4,104 B DX7 32-voice `VMEM` `.syx` banks (`F0 43 0n 09 20 00 ... F7`), raw 4,096 B DX7 ROM cartridge dumps, and 163 B DX7 `VCED` `.syx` messages, converting them cleanly into native 4-op TX81Z `VCED`/`ACED` patches via `Dx7ToTx81z`.
