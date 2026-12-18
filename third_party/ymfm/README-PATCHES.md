# Vendored ymfm (BSD-3-Clause)

Upstream: `https://github.com/aaronsgiles/ymfm` commit `7c14828` (BSD-3-Clause, preserved in `LICENSE`).

## Minimal OPZ (YM2414) Patches Applied
1. **Key-on via register `$08` (upstream issue #20):** Replaced the heuristic `$20..$27` bit-6 key-on and fake `$08` preset-restore logic with standard OPM/OPZ `$08` key-on/off (`(opmask << 3) | channel`), matching real YM2414 hardware and the TX81Z v1.6 ROM.
2. **Envelope-end IRQ (upstream issue #54 / TX81Z ROM `0x8FF6..0x907E`):** Added `$20..$27` bit-6 per-channel envelope-end IRQ enable, status bit 5 pending flag + bits 4:2 channel index, `$14` bit-6 acknowledge, and queued promotion across channels.
3. **Output selection and attack reset (upstream issue #80):**
   - Latched `$30..$37` bits 1:0 only while `$15` bit 0 is set.
   - `ch_output_0 = !pan || mono`, `ch_output_1 = pan || mono`, where `pan = $20 bit 7` and `mono = $0A bit 2 && latched($30 bit 0)`.
   - Added latched `$30..$37` bits 1:0 as semitone offset when `$0A` bit 2 is clear.
   - On key-on with non-maximal attack rate, set `m_env_attenuation |= 0x280` (`2560 >> 2` in 10-bit EG space) via `EG_RESET_ON_KEYON`.
4. **YM3012 toggle and telemetry helpers:** Added `ym2414::generate_ex(..., bool apply_ym3012)`, `active_channel_mask()`, and `channel_level(ch)`.
