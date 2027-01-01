# OpenAM-TX81Z changes

## 1.0.12
- Set the macOS deployment target to `11.0` (Big Sur and later) across Universal `arm64;x86_64` VST3, Audio Unit, CLAP, Standalone, and PKG installer builds so validation and loading succeed on macOS 11 through 14.

## 1.0.11
- Added top-level `MIDI Learn` / `Cancel MIDI Learn` and `MIDI Unlearn (CC N)` items to every parameter right-click menu (`DT-81Z` pots and switches, `VOLUME`, `WIDTH`, and `YM3012 DAC`), plus an in-editor MIDI Learn status and confirmation banner (Esc or click to cancel) and live `SideBay` readout while learning.
- Guarded Channel Mode Messages (CC 120-127) during MIDI Learn, synced learned/mapped CC changes immediately into the FM engine and rack controls within the same audio block, and prevented consumed mapped CCs from leaking into sustain/mod-wheel routing.

## 1.0.10
- Standalone automatically opens connected and hot-plugged MIDI input devices, recovers when a saved audio device fails to open, keeps initial keyboard focus on the synth editor instead of the window's Options button, restores editor focus when overlays close, and polls/releases QWERTY notes cleanly across window focus changes.

## 1.0.9
- Switched Windows builds to `ClangCL` (`/O2 /clang:-O3`), added `HD63B03XP` direct ROM/RAM and Port 6 banked-ROM fast-memory pointers, added bounded spin-retry on audio-thread lock acquisition, and made `getCurrentProgram` lock-free.

## 1.0.8
- Added a 20 px bottom version footer bar across expanded and compact editor views displaying `v1.0.8` in the bottom-right corner clear of the resize grip and all controls.

## 1.0.7
- Expanded polyphony from 8 to 24 voices in both Standalone (`TX81ZStandaloneEngine`, 3× stacked `YM2414` OPZ cores) and Hardware ROM modes (3× stacked `TX81ZBoard` instances with least-busy/round-robin voice routing, exact note-to-board Note Off tracking, Mono mode routed solely to board 0, and idle skipping of extra boards), while preserving identical single-voice loudness and updating telemetry meters to 24 voices.
- Fixed Windows CI packaging so `pluginval` and the Windows release zip explicitly target and validate the built `Release\VST3\OpenAM-TX81Z.vst3` binary and fail immediately if validation or artefacts are missing.

## 1.0.6
- Displayed OPZ fixed-frequency operator coarse/fine readouts in actual `Hz` on `Dt81zPanel`, `SideBay`, and `HoverInfoBar`, refreshing live when `FIX`, `FINE`, or `RNG` changes.
- Extended right-click and Alt-click `MenuGuard` protection across Patch Browser and Extended Settings controls, scaled compact-rack overlays cleanly, and widened the `A>B` button.
- Direct value entry parses formatted dB, percentage, Hz, and cents text (`0` on Master Volume sets `0.0 dB`), and resetting to default clears active MIDI CC overrides.

## 1.0.5
- Operator Release Rate covers 1 to 15, matching the hardware range (a 4-bit voice value of 0 plays as rate 1). Saved sessions clamp legacy 0 values to 1 and preserve CC mapping ranges, and the reported tail drops from 233 s to 139 s.

## 1.0.4
- Right-click and Alt-click on a toolbar button or the master volume do nothing. Before, they ran the button, moved the volume to the pointer or reset it to 0 dB.
- Right-click and Alt-click on the rack-row buttons (DT-81Z, LOAD ROM, IMPORT .SYX, SAVE .SYX, SYSEX OFF, CHORD, DIAG, REBOOT and REF CARD) do nothing. Before, they ran the button.
- Right-click or Alt-click on YM3012 DAC opens Lock Param, CC Assignment and Value, as on the VOLUME and WIDTH sliders. Before, it toggled the DAC.
- The toolbar has no Drag WAV button. It had nothing to render, so a drag made no file.
- Tooltips appear on the toolbar and patch browser controls. The editor had no tooltip window, so their text never showed.
- The rack-row buttons and the VOLUME and WIDTH sliders have tooltips.
- EG SHIFT shows OFF, 48, 24 or 12, and REVERB RATE shows OFF at 0, in the DT-81Z readout and in the host, as the owner's manual gives them (pp. 20 and 24). They showed 0 to 3 and 0. Parameter IDs and saved values are unchanged.

## 1.0.3
- CRS values 43, 44, 46 and 47 play the frequency ratios of the ROM table. Two pairs were swapped and played 1.5 and 3.6 cents off.
- MIDI events play at their sample position in the host block. They played at the block start, up to one block early, and the output changed with the buffer size.
- A 5 Hz high-pass takes out the DC offset that the half-sine and absolute-sine waveforms put on the output.
- With the ROM, fast automation and parameter bursts reach the firmware, because the plugin paces the changes to the firmware's MIDI input. A burst of 102 changes lost 63 to 70 of them, and automation every 16 or 32 samples left the next note silent.
- With the ROM, PAN MOD SOURCE and PAN DIRECTION reach the firmware as set. The two were swapped, and without the ROM incoming SysEx changes to them were swapped too.
- With the ROM, a session saved after automation loads with sound. It loaded silent because the saved memory image also held the firmware's working memory; the firmware restarts after the load.
- Without the ROM, voices with 2, 3 or 4 carriers play at the ROM's level. They played 8.8 to 12.1 dB louder (median over the factory banks).
- Without the ROM, key velocity sensitivity (KVS) follows the firmware's table. Soft notes at KVS 7 were up to 36 dB too loud, and full-velocity notes at KVS 1 to 6 played up to 4.5 dB louder than with the ROM.
- Without the ROM, a saved session keeps the OP1 EG SHIFT value. It loaded as off.
- The DT-81Z EG SHIFT pot skips operator 1, which the hardware fixes at off (owner's manual p. 20), and greys when OP1 is the only selected operator.
- Host parameter text shows panel values such as "+1 ST" and "ALG 7", and each operator parameter names its operator once ("OP1 DETUNE", not "OP1 OP DETUNE"). Parameter IDs and values are unchanged, so automation and saved sessions keep working.
- The plugin reports a 233 s tail, which covers the slowest release through the Post-FX echoes (it reported 4 s), so offline bounces keep the whole tail.
- A restored Lookahead limiter reports its latency, and the latency follows limiter automation and mapped CCs. It reported 0 samples after a session load.
- The SoftClip safety limiter passes audio below 0.70 x the ceiling unchanged.
- The LIM button colour follows the limiter mode after a click or a state load.
- Switch parameters restore as fully on or off when a session loads.
- A session or preset loaded with the editor open goes into the session autosave. It was saved only after the next edit.
- The Standalone Rec WAV button records audio and the metronome clicks. Rec WAV saved a file with no audio, and the metronome was silent.
- Standalone crash recovery reads the settings file the app writes.
- pluginval, auval and the VST3 test host no longer write the last-session file.
- Extended Settings hides the controls that the TX81Z does not read.
- Extended Settings leaves out the CC profile, default preferences and tuning file buttons, which did nothing when clicked.
- The Guide tab lists the file types that drag and drop imports (.syx, .zip, .bin and .rom) and the menu items that the editor has.
- The presets README lists Alan_M_TX81Z_Bank_A.syx, the default bank.
