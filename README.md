# OpenAM-TX81Z

Cross-platform JUCE 8 synthesizer plugin and standalone app (**Windows VST3 / CLAP / Standalone**, **macOS 11.0+ Universal `arm64;x86_64` VST3 / AU / CLAP / Standalone + PKG**, **Linux VST3 / LV2 / CLAP / Standalone**) emulating the **1987–88 TX81Z** 8-part multitimbral, 4-operator, 8-waveform FM Tone Generator—expanded to **24-voice polyphony** in both standalone and firmware ROM modes—paired with an integrated **DT-81Z** hardware programmer and a **DX11-style** wheel bay and 49-key performance deck.

![OpenAM-TX81Z Preview](docs/screenshots/preview.png)

[Install plugins with OpenVST Manager](https://github.com/alanmarcero/alan-m-OpenVSTManager/releases/latest) | [All plugins at alanmarcero.com/plugins](https://alanmarcero.com/plugins)

## Features
- **Genuine `HD63B03XP` firmware emulation:** Runs the real 64 KB 27C512 EPROM (`v1.6` primary, plus `v1.0`–`v1.5` and alt `v1.6`) with exact `7.15909 MHz` CPU clocking (`E = 1.7897725 MHz`), immediate `P6.3` ROM bank switching, 192-byte gated internal RAM, Timer 2 (`$1B/$1C/$1D` -> `CMI $FFEC`), level-sensitive `IRQ1` gated by `RP5CR.0`, `HD44780` 16×2 LCD, 8 KB battery-backed SRAM (persisted in DAW state), all 11 direct switches, and all 4 panel LEDs.
- **`YM2414` OPZ synthesis core (24-voice polyphony):** Powered by 3× stacked BSD-3-Clause `ymfm` OPZ cores (and 3× stacked `TX81ZBoard` instances in firmware ROM mode, stepping extra boards only while active) at native `3.579545 MHz / 64 = 55,930.39 Hz` with OPZ fixes (envelope-end IRQ for voice stealing, `$08` key-on, `$15.0`/`$0A.2`/`$30.0` stereo/mono routing, `EG_RESET_ON_KEYON`, and toggleable `YM3012` floating-point DAC stage).
- **Instant zero-ROM playback & `Alan M Bank A`:** No proprietary firmware EPROM is included in this repository. Cold boot loads **`Alan M Bank A`** (`presets/Alan_M_TX81Z_Bank_A.syx`, 32 4-operator FM voices translated from Alan Marcero's NL2X, Slim Phatty, SH-01A, and JP-08 banks) alongside the bundled factory banks on the pure-C++ `TX81ZStandaloneEngine` driving the same `YM2414` core. Drop or load a 64 KB TX81Z EPROM (`.bin`/`.rom`/`.zip`) at any time to switch into full firmware emulation.
- **Clean-room DX7 → TX81Z 4-op converter:** Includes all 128 original 1983 DX7 voices (`ROM1A`, `ROM1B`, `ROM2A`, `ROM2B`) converted into native 4-op TX81Z `VCED`/`ACED` patches, plus runtime import of DX7 `.syx` banks and raw 4,096-byte cartridge dumps.
- **Integrated DT-81Z programmer:** Rendered at its true `278 × 163 mm` (`1.706:1`) aspect ratio with all 37 trim pots and 17 backlit switches, simultaneous multi-operator `OP SEL 1–4` editing, real Parameter Change SysEx (`0x10`, `0x12`, `0x13`), bidirectional edit-buffer sync, DAW automation, and unified right-click (`Lock Param`, `CC Assignment`, `Value`) menus.
- **Factory-fresh 1U TX81Z & DX11 deck:** Matte-black 2.5D steel shading with 4-pass additive Kawase bloom (software-backed for Windows Direct2D safety), live 4-op algorithm and waveform side bay, 24-voice telemetry, spring-return pitch wheel, latching mod wheel, 49-key velocity + aftertouch keybed, and 25-key QWERTY input.

## Loading a Firmware ROM (Optional)
OpenAM-TX81Z searches for a verified 64 KB TX81Z 27C512 dump (`.bin`, `.rom`, or `.zip`) on startup in:
1. `<Documents>/OpenAM-TX81Z/ROMs/`
2. `<Documents>/OpenAM-TX81Z/roms/`
3. `<Documents>/Alan Marcero/OpenAM-TX81Z/ROMs/`
4. `<Downloads>/`
5. The plugin or executable folder

You can also click **LOAD ROM** or drag and drop a ROM/ZIP onto the window. Local builds may pass `-DOPENAM_TX81Z_EMBED_ROM_PATH=/path/to/TX81Z-v1.6.bin`.

## Building
```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j 4
ctest --test-dir build --output-on-failure
```
Pass `-DOPENAM_TX81Z_JUCE_DIR=<path>` to reuse a local JUCE 8.0.9 checkout.

## Documentation
- [Hardware Architecture](docs/ARCHITECTURE.md)
- [MIDI & SysEx Implementation](docs/SYSEX.md)
- [Bundled Preset Inventory & Licensing](presets/README.md)

## License

Distributed under the **GNU Affero General Public License v3.0 (AGPL-3.0)** — see [LICENSE](LICENSE) and [THIRD_PARTY.md](THIRD_PARTY.md). Bundled UI fonts under `fonts/` are licensed under the SIL Open Font License 1.1 (`fonts/OFL-*.txt`).

- Historical/community third-party `.syx` banks under `presets/` are excluded from the AGPL-3.0 source grant; see [`presets/README.md`](presets/README.md).
