// SPDX-License-Identifier: MPL-2.0
#include "../src/plugin/Dt81zSpec.h"
#include "../src/plugin/PluginEditor.h"
#include "../src/plugin/PluginProcessor.h"
#include "DumpPath.h"

#include <juce_gui_basics/juce_gui_basics.h>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <set>

namespace {

int gFails = 0;

void check(bool cond, const char* msg) {
    if (cond)
        return;
    std::fprintf(stderr, "FAIL: %s\n", msg);
    ++gFails;
}

juce::Button* findButtonByTitle(juce::Component& root, const juce::String& title) {
    if (auto* b = dynamic_cast<juce::Button*>(&root); b != nullptr && b->getTitle() == title)
        return b;
    for (auto* child : root.getChildren()) {
        if (auto* found = findButtonByTitle(*child, title))
            return found;
    }
    return nullptr;
}

// Collects label and button text, including tab pages that are not on screen.
void collectTexts(juce::Component& root, juce::StringArray& out) {
    if (auto* l = dynamic_cast<juce::Label*>(&root))
        out.add(l->getText());
    if (auto* b = dynamic_cast<juce::Button*>(&root))
        out.add(b->getButtonText());
    if (auto* tabs = dynamic_cast<juce::TabbedComponent*>(&root)) {
        for (int i = 0; i < tabs->getNumTabs(); ++i)
            collectTexts(*tabs->getTabContentComponent(i), out);
    }
    for (auto* child : root.getChildren())
        collectTexts(*child, out);
}

float renderPeak(tx81z::OpenAMTX81ZProcessor& p, juce::MidiBuffer& midi) {
    juce::AudioBuffer<float> buf(2, 512);
    p.processBlock(buf, midi);
    return buf.getMagnitude(0, 512);
}

// Peak of the last block after 3 s of silence, long after any INIT VOICE release.
float releasedPeak(tx81z::OpenAMTX81ZProcessor& p) {
    juce::MidiBuffer none;
    float peak = 0.0f;
    for (int i = 0; i < 282; ++i)
        peak = renderPeak(p, none);
    return peak;
}

// INIT VOICE sustains at full level, so a note that misses its note-off never decays.
std::unique_ptr<tx81z::OpenAMTX81ZProcessor> holdNote60(const std::string& romZip) {
    auto p = std::make_unique<tx81z::OpenAMTX81ZProcessor>();
    p->prepareToPlay(48000.0, 512);
    juce::String msg;
    if (!romZip.empty())
        check(p->loadRomFile(juce::File(romZip), msg), "v1.6 ROM loads for stuck-note checks");
    p->initCurrentVoice();
    juce::MidiBuffer on;
    on.addEvent(juce::MidiMessage::noteOn(1, 60, static_cast<juce::uint8>(100)), 0);
    renderPeak(*p, on);
    return p;
}

void checkStuckNotes(const std::string& romZip) {
    juce::MidiBuffer off;
    off.addEvent(juce::MidiMessage::noteOff(1, 60), 0);

    auto busy = holdNote60(romZip);
    {
        const juce::SpinLock::ScopedLockType hold(busy->engineLockForTest());
        juce::MidiBuffer lockedOff = off;
        renderPeak(*busy, lockedOff);
    }
    const float busyPeak = releasedPeak(*busy);
    std::printf("stuck notes (%s): note-off while engine busy -> %.6f\n", romZip.empty() ? "no ROM" : "v1.6 ROM", busyPeak);
    check(busyPeak < 1.0e-4f, "Note-off sent while the engine lock is busy still releases the note");

    // The pedal goes down before the host bypass; the note-off and pedal-up arrive while bypassed.
    auto bypassed = holdNote60(romZip);
    juce::MidiBuffer pedalDown;
    pedalDown.addEvent(juce::MidiMessage::controllerEvent(1, 64, 127), 0);
    renderPeak(*bypassed, pedalDown);
    {
        juce::AudioBuffer<float> buf(2, 512);
        juce::MidiBuffer bypassedOff = off;
        bypassedOff.addEvent(juce::MidiMessage::controllerEvent(1, 64, 0), 1);
        bypassed->processBlockBypassed(buf, bypassedOff);
    }
    const float bypassPeak = releasedPeak(*bypassed);
    std::printf("stuck notes (%s): note-off and pedal-up while bypassed -> %.6f\n", romZip.empty() ? "no ROM" : "v1.6 ROM", bypassPeak);
    check(bypassPeak < 1.0e-4f, "Note-off and pedal-up sent during host bypass release the note");

    // Mod wheel drags fill the UI command queue before the on-screen key is released.
    auto flooded = holdNote60(romZip);
    for (int i = 0; i < 600; ++i)
        flooded->sendUiModWheel(i % 128);
    flooded->sendUiNote(60, false);
    const float floodPeak = releasedPeak(*flooded);
    std::printf("stuck notes (%s): UI note-off behind 600 wheel moves -> %.6f\n", romZip.empty() ? "no ROM" : "v1.6 ROM", floodPeak);
    check(floodPeak < 1.0e-4f, "UI note-off queued behind a full burst of wheel moves releases the note");

    auto panicked = holdNote60(romZip);
    juce::MidiBuffer panicPedalDown;
    panicPedalDown.addEvent(juce::MidiMessage::controllerEvent(1, 64, 127), 0);
    renderPeak(*panicked, panicPedalDown);
    panicked->uiPanic();
    const float panicPeak = releasedPeak(*panicked);
    std::printf("stuck notes (%s): PANIC with the pedal down -> %.6f\n", romZip.empty() ? "no ROM" : "v1.6 ROM", panicPeak);
    check(panicPeak < 1.0e-4f, "PANIC releases a note held by the sustain pedal");

    auto soundOff = holdNote60(romZip);
    juce::MidiBuffer pedalThenSoundOff;
    pedalThenSoundOff.addEvent(juce::MidiMessage::controllerEvent(1, 64, 127), 0);
    pedalThenSoundOff.addEvent(juce::MidiMessage::allSoundOff(1), 1);
    renderPeak(*soundOff, pedalThenSoundOff);
    const float soundOffPeak = releasedPeak(*soundOff);
    std::printf("stuck notes (%s): CC 120 with the pedal down -> %.6f\n", romZip.empty() ? "no ROM" : "v1.6 ROM", soundOffPeak);
    check(soundOffPeak < 1.0e-4f, "CC 120 silences a note held by the sustain pedal");

    auto hostReset = holdNote60(romZip);
    juce::MidiBuffer pedalThenReset;
    pedalThenReset.addEvent(juce::MidiMessage::controllerEvent(1, 64, 127), 0);
    pedalThenReset.addEvent(juce::MidiMessage::controllerEvent(1, 121, 0), 1);
    pedalThenReset.addEvent(juce::MidiMessage::allNotesOff(1), 2);
    renderPeak(*hostReset, pedalThenReset);
    const float resetPeak = releasedPeak(*hostReset);
    std::printf("stuck notes (%s): CC 121 + CC 123 with the pedal down -> %.6f\n", romZip.empty() ? "no ROM" : "v1.6 ROM", resetPeak);
    check(resetPeak < 1.0e-4f, "CC 121 then CC 123 releases a note held by the sustain pedal");
}

} // namespace

int main() {
    juce::ScopedJuceInitialiser_GUI guiInit;

    // 1. Exact 37 pots + 17 switches count & zero overlap at nominal 897 x 526 size.
    int pots = 0;
    int switches = 0;
    for (const auto& d : tx81z::kDt81zControls) {
        if (d.kind == tx81z::DtControlKind::Pot) ++pots;
        if (d.kind == tx81z::DtControlKind::Switch) ++switches;
    }
    check(pots == 37, "DT-81Z has exactly 37 pots");
    check(switches == 17, "DT-81Z has exactly 17 switches");

    tx81z::OpenAMTX81ZProcessor proc;
    proc.prepareToPlay(48000.0, 256);
    check(!proc.extendedSettings().rt.postFx.enabled, "PostFxRack bypassed by default");

    tx81z::OpenAMTX81ZEditor ed(proc);
    ed.setSize(1440, ed.currentLogicalHeight());
    ed.refreshFromProcessorNow();

    // 2. DT-81Z exact 278:163 aspect ratio and non-overlapping control hit boxes.
    const auto dtBounds = ed.dt81zPanel().getBounds();
    const double ratio = static_cast<double>(dtBounds.getWidth()) / static_cast<double>(dtBounds.getHeight());
    check(std::fabs(ratio - (278.0 / 163.0)) < 0.01, "DT-81Z panel preserves 278:163 aspect ratio");
    bool overlap = false;
    for (size_t i = 0; i < tx81z::kDt81zControls.size(); ++i) {
        const auto ri = ed.dt81zPanel().controlBoundsLocal(i);
        for (size_t j = i + 1; j < tx81z::kDt81zControls.size(); ++j) {
            if (ri.intersects(ed.dt81zPanel().controlBoundsLocal(j)))
                overlap = true;
        }
    }
    check(!overlap, "DT-81Z 54 controls do not overlap");

    // 3. Render once into software buffer and confirm software-backed caches are valid.
    {
        juce::Image img(juce::Image::ARGB, 1440, ed.currentLogicalHeight(), true, juce::SoftwareImageType());
        juce::Graphics g(img);
        ed.paintEntireComponent(g, true);
    }
    check(ed.dt81zPanel().hasValidSoftwareCache(), "DT-81Z uses software-backed chassis cache");

    // 4. syncQwertyKeys: 25-key 1:1 map (no duplicate MIDI 60, ',' ignored), modifier-shortcut noteOff safety.
    std::set<int> downKeys{'Q', ','};
    ed.syncQwertyKeys([&](int kc) { return downKeys.count(kc) != 0; }, juce::ModifierKeys(), true);
    juce::AudioBuffer<float> buf(2, 64);
    juce::MidiBuffer mb;
    proc.processBlock(buf, mb);
    auto snap = proc.readUiSnapshot();
    check(((snap.heldNotesLo >> 60) & 1ull) == 1ull, "QWERTY Q triggers MIDI 60");
    // ',' should not trigger any extra note; count bits set in heldNotesLo.
    int heldCount = 0;
    for (int n = 0; n < 64; ++n) heldCount += static_cast<int>((snap.heldNotesLo >> n) & 1ull);
    check(heldCount == 1, "QWERTY ',' does not duplicate MIDI 60");
    // Holding Cmd/Ctrl releases active QWERTY notes.
    ed.syncQwertyKeys([&](int kc) { return downKeys.count(kc) != 0; }, juce::ModifierKeys(juce::ModifierKeys::commandModifier), true);
    proc.processBlock(buf, mb);
    snap = proc.readUiSnapshot();
    check(snap.heldNotesLo == 0, "Modifier shortcut releases held QWERTY notes");
    // Unfocused timer tick releases any held QWERTY note so window focus loss never leaves stuck notes.
    ed.syncQwertyKeys([&](int kc) { return downKeys.count(kc) != 0; }, juce::ModifierKeys(), true);
    proc.processBlock(buf, mb);
    check(((proc.readUiSnapshot().heldNotesLo >> 60) & 1ull) == 1ull, "QWERTY Q held before focus loss");
    ed.timerCallback();
    proc.processBlock(buf, mb);
    check(proc.readUiSnapshot().heldNotesLo == 0, "Unfocused editor timer tick releases held QWERTY notes");

    // 5. Pitch bend spring-return, Mod wheel latching + CC 121 reset.
    proc.sendUiPitchBend(14000);
    proc.sendUiModWheel(100);
    proc.processBlock(buf, mb);
    ed.refreshFromProcessorNow();
    check(ed.perfDeck().pitchBend14() == 14000 && ed.perfDeck().modWheel7() == 100, "Wheels mirror telemetry");
    ed.perfDeck().releaseAllInputs();
    proc.processBlock(buf, mb);
    check(ed.perfDeck().pitchBend14() == 8192, "Pitch bend spring-returns to 8192");
    check(ed.perfDeck().modWheel7() == 100, "Mod wheel latches on releaseAllInputs");
    mb.addEvent(juce::MidiMessage::controllerEvent(1, 121, 0), 0);
    proc.processBlock(buf, mb);
    ed.refreshFromProcessorNow();
    check(ed.perfDeck().modWheel7() == 0, "CC 121 resets mod wheel");

    // 6. DT-81Z multi-op OP SEL broadcast & 1:1 automation gesture pairing.
    int begins = 0;
    int ends = 0;
    tx81z::Dt81zPanel testPanel(proc.apvts(), proc.midiCc(), tx81z::Dt81zPanel::Callbacks{
        {}, {}, {}, {},
        [&](juce::RangedAudioParameter&, bool begin) { if (begin) ++begins; if (!begin) ++ends; },
        {}
    });
    testPanel.setSize(897, 526);
    testPanel.setSelectedOpMask(0x05); // OP1 + OP3
    // Find OP ATTACK RATE index.
    size_t arIdx = 0;
    for (size_t i = 0; i < tx81z::kDt81zControls.size(); ++i) {
        if (std::string(tx81z::kDt81zControls[i].idStem) == "ar") { arIdx = i; break; }
    }
    testPanel.applyPotValue(arIdx, 19);
    const int op1Ar = static_cast<int>(std::lround(proc.apvts().getRawParameterValue("op1_ar")->load()));
    const int op3Ar = static_cast<int>(std::lround(proc.apvts().getRawParameterValue("op3_ar")->load()));
    check(op1Ar == 19 && op3Ar == 19, "Multi-op OP SEL broadcasts edit to OP1 and OP3");
    check(begins == ends && begins == 2, "Strict 1:1 automation gesture pairing");
    size_t egsftIdx = 0;
    for (size_t i = 0; i < tx81z::kDt81zControls.size(); ++i) {
        if (std::string(tx81z::kDt81zControls[i].idStem) == "egsft") { egsftIdx = i; break; }
    }
    testPanel.applyPotValue(egsftIdx, 2);
    const int op1Egsft = static_cast<int>(std::lround(proc.apvts().getRawParameterValue("op1_egsft")->load()));
    const int op3Egsft = static_cast<int>(std::lround(proc.apvts().getRawParameterValue("op3_egsft")->load()));
    check(op1Egsft == 0 && op3Egsft == 2, "EG SHIFT edits OP3 and leaves OP1 at off, as the owner's manual fixes it");

    // 7. State round-trip (APVTS + SRAM + CC map + locks + expanded state).
    proc.midiCc().assignCc("alg", 74);
    proc.midiCc().setLocked("alg", true);
    proc.setDt81zExpanded(false);
    proc.setLimiterMode(3);
    auto* op1Shift = proc.apvts().getParameter("op1_egsft");
    op1Shift->setValueNotifyingHost(op1Shift->convertTo0to1(2.0f));
    juce::MidiBuffer noMidi;
    renderPeak(proc, noMidi);
    juce::MemoryBlock state;
    proc.getStateInformation(state);

    tx81z::OpenAMTX81ZProcessor proc2;
    proc2.prepareToPlay(48000.0, 256);
    auto* dac = proc2.apvts().getParameter("ym3012_dac");
    dac->setValueNotifyingHost(0.6f);
    proc2.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    check(proc2.getLatencySamples() == 64, "State restore with Lookahead reports 64 samples latency");
    check(dac->getValue() == 1.0f, "State restore snaps a raw 0.6 YM3012 DAC value back to on");
    check(!proc2.isDt81zExpanded(), "State round-trip preserves DT-81Z collapsed state");
    check(std::lround(proc2.apvts().getRawParameterValue("op1_egsft")->load()) == 2,
          "State round-trip keeps OP1 EG SHIFT without the ROM");
    check(proc2.midiCc().isLocked("alg"), "State round-trip preserves parameter lock");
    bool foundCc74 = false;
    for (const auto& m : proc2.midiCc().allMappings(true)) {
        if (m.paramId == "alg" && m.cc == 74) foundCc74 = true;
    }
    check(foundCc74, "State round-trip preserves CC mapping");

    // 8. Unified 3-item context menu (Lock Param, CC Assignment, Value; zero padlocks).
    juce::PopupMenu menu;
    proc.midiCc().addLockMenuItem(menu, "alg", 1);
    juce::PopupMenu ccSub; proc.midiCc().addMenuItems(ccSub, "alg", 10000);
    menu.addSubMenu("CC Assignment", ccSub);
    juce::PopupMenu valSub; std::vector<float> vals; proc.midiCc().addValueMenuItems(valSub, "alg", vals, 20000);
    menu.addSubMenu("Value", valSub);
    check(menu.getNumItems() == 3, "Unified context menu has exactly 3 top-level items");

    // 9. Compact vs expanded logical dimensions & bottom version footer clearance.
    ed.setDt81zExpanded(true);
    check(ed.currentLogicalHeight() == 930, "Expanded height is 930");
    check(ed.getLocalBounds().withTrimmedBottom(tx81z::OpenAMTX81ZEditor::kFooterH)
              .contains(ed.getLocalArea(&ed.stageComponent(), ed.stageComponent().getLocalBounds())),
          "Expanded stage stays completely above the version footer");
    ed.setDt81zExpanded(false);
    check(ed.currentLogicalHeight() == 380, "Compact height is 380");
    check(ed.getLocalBounds().withTrimmedBottom(tx81z::OpenAMTX81ZEditor::kFooterH)
              .contains(ed.getLocalArea(&ed.stageComponent(), ed.stageComponent().getLocalBounds())),
          "Compact stage stays completely above the version footer");

    // 10. computeFittedWidth fits smaller display userArea.
    const int fit = tx81z::OpenAMTX81ZEditor::computeFittedWidth(1440, 930, {0, 0, 1280, 720});
    check(fit >= 720 && fit < 1280, "computeFittedWidth fits 1280x720 display");

    // 11. Extended Settings hides the controls that no TX81Z code reads.
    findButtonByTitle(ed, "Settings")->onClick();
    juce::StringArray settingsTexts;
    collectTexts(ed, settingsTexts);
    check(settingsTexts.contains("Velocity Curve:"), "Settings dialog shows the wired Velocity Curve");
    for (const char* unread : {"Realtime Quality:", "Offline Render Quality:", "HW Safety Buffer:", "CPU Multicore Processing",
                               "OpenGL UI Acceleration (restart editor)", "Pitch Bend Override:",
                               "Enable MPE (Per-Note Bend / Slide CC74 / Pressure)", "Assignable Macros (1-8):",
                               "Master A4 (Hz):", "Fine Tune (cents):", "Polyphony Limit (0=Def):", "Vintage Drift:",
                               "Stereo Voice Spread:", "Voice Steal Priority:", "Mono Note Priority:", "Show Tooltips",
                               "Show Docked Bottom Hover Parameter Bar"})
        check(!settingsTexts.contains(unread), unread);
    for (const char* noCallback : {"Save CC Profile", "Load CC Profile", "Save as Default Preferences"})
        check(!settingsTexts.contains(noCallback), noCallback);

    // 12. Stuck notes, without a ROM and with the v1.6 ROM when the dump is present.
    checkStuckNotes({});
    const auto romZip = std::filesystem::absolute(tx81z_test::findDumpDir() + "/yamaha_tx81z_v1.6.zip");
    if (std::filesystem::exists(romZip))
        checkStuckNotes(romZip.string());
    if (!std::filesystem::exists(romZip))
        std::printf("stuck notes: v1.6 ROM dump not found, ROM checks skipped\n");

    // 13. Crash recovery reads the file that the Standalone app writes (src/suite/LowLatencyStandaloneApp.cpp).
    juce::PropertiesFile::Options standaloneOptions;
    standaloneOptions.applicationName = "OpenAM-TX81Z";
    standaloneOptions.filenameSuffix = ".settings";
    standaloneOptions.osxLibrarySubFolder = "Application Support";
    check(suite::LastSessionState(proc, "OpenAM-TX81Z").standaloneSettingsFile() == standaloneOptions.getDefaultFile(),
          "Crash recovery checks the Standalone app settings file");

    // 14. Validators and test hosts do not overwrite the last-session file.
    check(suite::LastSessionState::isPluginHelperProcessName("auvaltool")
              && suite::LastSessionState::isPluginHelperProcessName("pluginval")
              && suite::LastSessionState::isPluginHelperProcessName("vst3plugintesthost"),
          "auvaltool, pluginval and vst3plugintesthost count as helper processes");
    check(!suite::LastSessionState::isPluginHelperProcessName("reaper"), "A DAW does not count as a helper process");

    // 15. A state loaded while the editor is open is marked for the session autosave.
    const auto sessionFile = juce::File::createTempFile(".bin");
    {
        tx81z::OpenAMTX81ZProcessor restored;
        std::unique_ptr<juce::AudioProcessorEditor> restoredEditor(restored.createEditorIfNeeded());
        restored.lastSessionForTest().enableForTesting(sessionFile);
        restored.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
        check(restored.lastSessionForTest().isDirty(), "A state loaded with the editor open is marked for the session autosave");
    }
    sessionFile.deleteFile();

    // 16. The LIM button is lit only while the limiter is on, after a click or a host change.
    auto* limBtn = findButtonByTitle(ed, "Safety Limiter");
    const auto darkColour = findButtonByTitle(ed, "Previous Patch")->findColour(juce::TextButton::buttonColourId);
    while (limBtn->getButtonText() != "LIM:-")
        limBtn->onClick();
    check(limBtn->findColour(juce::TextButton::buttonColourId) == darkColour, "LIM button goes dark when a click turns the limiter off");
    limBtn->onClick();
    check(limBtn->findColour(juce::TextButton::buttonColourId) != darkColour, "LIM button lights when a click turns the limiter on");
    proc.setLimiterMode(0);
    ed.refreshFromProcessorNow();
    check(limBtn->getButtonText() == "LIM:-" && limBtn->findColour(juce::TextButton::buttonColourId) == darkColour,
          "LIM button goes dark when the host turns the limiter off");

    // 17. A note keeps its sample position at any host block size.
    const auto renderNoteAt1000 = [](int blockSize) {
        tx81z::OpenAMTX81ZProcessor p;
        p.prepareToPlay(48000.0, 2048);
        juce::AudioBuffer<float> out(2, 4096);
        for (int start = 0; start < out.getNumSamples(); start += blockSize) {
            juce::AudioBuffer<float> block(2, blockSize);
            juce::MidiBuffer midi;
            if (start <= 1000 && 1000 < start + blockSize)
                midi.addEvent(juce::MidiMessage::noteOn(1, 60, static_cast<juce::uint8>(100)), 1000 - start);
            p.processBlock(block, midi);
            for (int c = 0; c < 2; ++c)
                out.copyFrom(c, start, block, c, 0, blockSize);
        }
        return out;
    };
    const auto blocks512 = renderNoteAt1000(512);
    auto diff2048 = renderNoteAt1000(2048);
    for (int c = 0; c < 2; ++c)
        diff2048.addFrom(c, 0, blocks512, c, 0, blocks512.getNumSamples(), -1.0f);
    check(blocks512.getMagnitude(0, blocks512.getNumSamples()) > 0.01f && diff2048.getMagnitude(0, diff2048.getNumSamples()) == 0.0f,
          "A note at sample 1000 renders the same with 512 and 2048 sample blocks");

    // 18. Program 31 has no DC offset at the output, as on the AC-coupled hardware output.
    {
        tx81z::OpenAMTX81ZProcessor p;
        p.prepareToPlay(48000.0, 512);
        p.setCurrentProgram(31);
        juce::AudioBuffer<float> block(2, 512);
        double sum = 0.0;
        double sumSq = 0.0;
        for (int b = 0; b < 94; ++b) {
            juce::MidiBuffer midi;
            if (b == 0)
                midi.addEvent(juce::MidiMessage::noteOn(1, 60, static_cast<juce::uint8>(100)), 0);
            p.processBlock(block, midi);
            if (b < 47)
                continue;
            for (int i = 0; i < block.getNumSamples(); ++i) {
                sum += block.getSample(0, i);
                sumSq += block.getSample(0, i) * block.getSample(0, i);
            }
        }
        const double count = 47.0 * block.getNumSamples();
        const double dcRatio = std::abs(sum / count) / std::sqrt(sumSq / count);
        std::printf("program 31 DC ratio %.4f\n", dcRatio);
        check(dcRatio < 0.02, "Program 31 output has no DC offset");
    }

    // 19. Host parameters show the panel's display values and name each operator once.
    {
        tx81z::OpenAMTX81ZProcessor p;
        auto* det = p.apvts().getParameter("op1_det");
        auto* alg = p.apvts().getParameter("alg");
        check(det->getName(64) == "OP1 DETUNE", "Per-operator names say OP once");
        check(det->getText(det->convertTo0to1(0.0f), 16) == "-3" && det->getText(det->convertTo0to1(6.0f), 16) == "+3",
              "Detune text is signed");
        check(det->getValueForText("+3") == det->convertTo0to1(6.0f), "Detune text +3 maps back to its value");
        check(alg->getText(alg->convertTo0to1(0.0f), 16) == "ALG 1", "Algorithm text counts from 1");
        auto* shift = p.apvts().getParameter("op2_egsft");
        auto* reverb = p.apvts().getParameter("reverb");
        check(shift->getText(0.0f, 16) == "OFF" && shift->getText(shift->convertTo0to1(1.0f), 16) == "48"
                  && shift->getText(1.0f, 16) == "12" && shift->getValueForText("24") == shift->convertTo0to1(2.0f),
              "EG SHIFT text is OFF, 48, 24 or 12 (Owner's Manual p. 20)");
        check(reverb->getText(0.0f, 16) == "OFF" && reverb->getText(1.0f, 16) == "7",
              "REVERB RATE text is OFF or 1-7 (Owner's Manual p. 24)");
        int doubledOp = 0;
        for (auto* prm : p.getParameters())
            doubledOp += prm->getName(64).contains(" OP ") ? 1 : 0;
        check(doubledOp == 0, "No parameter name repeats OP");
    }

    // 20. With the ROM, a state saved after a program change plays at the same level when loaded.
    if (std::filesystem::exists(romZip)) {
        const auto noteDb = [](tx81z::OpenAMTX81ZProcessor& p) {
            juce::MidiBuffer none;
            for (int b = 0; b < 94; ++b)
                renderPeak(p, none);
            juce::AudioBuffer<float> block(2, 512);
            double sumSq = 0.0;
            for (int b = 0; b < 47; ++b) {
                juce::MidiBuffer midi;
                if (b == 0)
                    midi.addEvent(juce::MidiMessage::noteOn(1, 60, static_cast<juce::uint8>(100)), 0);
                p.processBlock(block, midi);
                for (int i = 0; i < block.getNumSamples(); ++i)
                    sumSq += block.getSample(0, i) * block.getSample(0, i);
            }
            return 10.0 * std::log10(sumSq / (47.0 * block.getNumSamples()) + 1.0e-30);
        };
        juce::String msg;
        tx81z::OpenAMTX81ZProcessor saved;
        saved.prepareToPlay(48000.0, 512);
        check(saved.loadRomFile(juce::File(romZip.string()), msg), "v1.6 ROM loads for the state reload check");
        saved.setCurrentProgram(3);
        const double savedDb = noteDb(saved);
        juce::MemoryBlock romState;
        saved.getStateInformation(romState);
        tx81z::OpenAMTX81ZProcessor restored;
        restored.prepareToPlay(48000.0, 512);
        restored.loadRomFile(juce::File(romZip.string()), msg);
        restored.setStateInformation(romState.getData(), static_cast<int>(romState.getSize()));
        const double restoredDb = noteDb(restored);
        std::printf("ROM state reload: note %.2f dB when saved, %.2f dB after loading\n", savedDb, restoredDb);
        check(std::abs(restoredDb - savedDb) < 1.0, "A ROM state saved after a program change plays at the same level when loaded");
    }

    // 21. The Standalone Rec WAV records the output, and the metronome clicks while it is on.
    {
        auto& bridge = suite::StandaloneAudioBridge::instance();
        tx81z::OpenAMTX81ZProcessor p;
        p.prepareToPlay(48000.0, 512);
        const auto take = juce::File::createTempFile(".wav");
        bridge.startRecordingWav(take, 48000.0);
        juce::MidiBuffer none;
        for (int b = 0; b < 10; ++b)
            renderPeak(p, none);
        bridge.stopRecordingWav();
        std::unique_ptr<juce::AudioFormatReader> reader(juce::WavAudioFormat().createReaderFor(take.createInputStream().release(), true));
        const auto frames = reader != nullptr ? reader->lengthInSamples : juce::int64{-1};
        reader.reset();
        take.deleteFile();

        juce::AudioDeviceManager standaloneDevices;
        bridge.setDeviceManager(&standaloneDevices);
        bridge.setMetronomeEnabled(true);
        const float clickPeak = renderPeak(p, none);
        bridge.setMetronomeEnabled(false);
        bridge.setDeviceManager(nullptr);
        std::printf("Standalone: Rec WAV wrote %lld of 5120 frames, metronome peak %.3f\n", static_cast<long long>(frames),
                    static_cast<double>(clickPeak));
        check(frames == 5120, "Rec WAV writes every rendered sample");
        check(clickPeak > 0.05f, "The Standalone metronome clicks while it is on");
    }

    // 22. With the ROM, PAN MOD SOURCE and PAN DIRECTION reach the firmware as themselves.
    if (std::filesystem::exists(romZip)) {
        juce::String msg;
        tx81z::OpenAMTX81ZProcessor panned;
        panned.prepareToPlay(48000.0, 512);
        panned.loadRomFile(juce::File(romZip.string()), msg);
        auto* source = panned.apvts().getParameter("ef_psel");
        auto* direction = panned.apvts().getParameter("ef_pdir");
        source->setValueNotifyingHost(source->convertTo0to1(2.0f));
        direction->setValueNotifyingHost(direction->convertTo0to1(1.0f));
        juce::MidiBuffer none;
        for (int b = 0; b < 47; ++b)
            renderPeak(panned, none);
        juce::MemoryBlock panState;
        panned.getStateInformation(panState);
        tx81z::OpenAMTX81ZProcessor loaded;
        loaded.prepareToPlay(48000.0, 512);
        loaded.loadRomFile(juce::File(romZip.string()), msg);
        loaded.setStateInformation(panState.getData(), static_cast<int>(panState.getSize()));
        const auto loadedSource = std::lround(loaded.apvts().getRawParameterValue("ef_psel")->load());
        const auto loadedDirection = std::lround(loaded.apvts().getRawParameterValue("ef_pdir")->load());
        std::printf("ROM pan: source %ld, direction %ld after a state reload\n", loadedSource, loadedDirection);
        check(loadedSource == 2 && loadedDirection == 1, "PAN MOD SOURCE and PAN DIRECTION keep their own values in ROM mode");
    }

    // 23. With the ROM, host parameter bursts reach the firmware and the saved state.
    if (std::filesystem::exists(romZip)) {
        const auto noteDb = [](tx81z::OpenAMTX81ZProcessor& p) {
            juce::AudioBuffer<float> block(2, 32);
            juce::MidiBuffer none;
            for (int b = 0; b < 450; ++b)
                p.processBlock(block, none);
            double sumSq = 0.0;
            for (int b = 0; b < 750; ++b) {
                juce::MidiBuffer midi;
                if (b == 0)
                    midi.addEvent(juce::MidiMessage::noteOn(1, 48, static_cast<juce::uint8>(100)), 0);
                if (b == 749)
                    midi.addEvent(juce::MidiMessage::noteOff(1, 48), 0);
                p.processBlock(block, midi);
                for (int i = 0; i < block.getNumSamples(); ++i)
                    sumSq += block.getSample(0, i) * block.getSample(0, i);
            }
            return 10.0 * std::log10(sumSq / (750.0 * 32.0) + 1.0e-30);
        };
        juce::String msg;
        tx81z::OpenAMTX81ZProcessor swept;
        swept.prepareToPlay(48000.0, 32);
        swept.loadRomFile(juce::File(romZip.string()), msg);
        const double beforeDb = noteDb(swept);
        auto* ams = swept.apvts().getParameter("ams");
        const float amsDefault = ams->getValue();
        juce::Random rng(99);
        juce::AudioBuffer<float> block(2, 32);
        juce::MidiBuffer none;
        for (int b = 0; b < 750; ++b) {
            ams->setValueNotifyingHost(rng.nextFloat());
            swept.processBlock(block, none);
        }
        ams->setValueNotifyingHost(amsDefault);
        const double afterDb = noteDb(swept);
        std::printf("ROM automation every 32 samples: note %.2f dB before, %.2f dB after\n", beforeDb, afterDb);
        check(std::abs(afterDb - beforeDb) < 1.0, "A parameter changed every 32 samples leaves the next note at its level");

        tx81z::OpenAMTX81ZProcessor burst;
        burst.prepareToPlay(48000.0, 512);
        burst.loadRomFile(juce::File(romZip.string()), msg);
        for (int b = 0; b < 94; ++b)
            renderPeak(burst, none);
        for (auto* prm : burst.getParameters())
            prm->setValueNotifyingHost(rng.nextFloat());
        for (int b = 0; b < 19; ++b)
            renderPeak(burst, none);
        juce::MemoryBlock burstState;
        burst.getStateInformation(burstState);
        tx81z::OpenAMTX81ZProcessor loaded;
        loaded.prepareToPlay(48000.0, 512);
        loaded.loadRomFile(juce::File(romZip.string()), msg);
        loaded.setStateInformation(burstState.getData(), static_cast<int>(burstState.getSize()));
        for (int b = 0; b < 47; ++b)
            renderPeak(loaded, none);
        int lost = 0;
        for (int i = 0; i < burst.getParameters().size(); ++i) {
            auto* want = burst.getParameters()[i];
            auto* got = loaded.getParameters()[i];
            const auto wantText = want->getText(want->getValue(), 32);
            const auto gotText = got->getText(got->getValue(), 32);
            if (wantText == gotText)
                continue;
            ++lost;
            std::printf("  %s: %s saved, %s loaded\n", want->getName(32).toRawUTF8(), wantText.toRawUTF8(), gotText.toRawUTF8());
        }
        std::printf("ROM burst: %d of %d parameters lost by a state saved 0.2 s after the burst\n", lost,
                    burst.getParameters().size());
        check(lost == 0, "A state saved 0.2 s after a burst of host parameter changes keeps every value");
    }

    // 24. A 0 dBFS note with the slowest release (RR 1) through the Post-FX delay and reverb at their maximums ends
    // within the tail.
    {
        const double tail = tx81z::OpenAMTX81ZProcessor().getTailLengthSeconds();
        constexpr double sr = 48000.0;
        constexpr int kBlock = 480;
        // OP1 alone plays a fixed 120 Hz (FIX RANGE 0, CRS 7, FINE 8). Both delay taps hold whole cycles, so the echoes add in phase.
        auto v = tx81z::makeInitVoice();
        v.opEnableMask = 0x08;
        v.vced[3 * 13 + 3] = 1;
        v.vced[3 * 13 + 11] = 7;
        v.aced[3 * 5 + 0] = 1;
        v.aced[3 * 5 + 1] = 0;
        v.aced[3 * 5 + 2] = 8;
        tx81z::TX81ZStandaloneEngine eng;
        eng.loadVoice(v, "INT", 0);
        eng.noteOn(36, 127);
        std::vector<float> l(4096), r(4096);
        eng.processAudio(l.data(), r.data(), 4096, sr);
        float peak = 0.0f;
        for (size_t i = 2048; i < 4096; ++i)
            peak = std::max({peak, std::abs(l[i]), std::abs(r[i])});
        const float gain = 1.0f / peak;
        suite::PostFxRack fx;
        fx.prepare(sr);
        suite::PostFxRack::Params fxp;
        fxp.enabled = true;
        fxp.delayOn = true;
        fxp.delayDiv = 5; // A half note at 30 BPM clamps to the 1.9 s maximum.
        fxp.delayFeedback = 0.88f;
        fxp.delayDamp = 0.0f;
        fxp.delayMix = 1.0f;
        fxp.reverbOn = true;
        fxp.reverbSize = 0.95f;
        fxp.reverbDamp = 0.0f;
        fxp.reverbMix = 1.0f;
        const int noteOff = static_cast<int>(2.0 * sr);
        const int total = static_cast<int>((2.0 + tail + 5.0) * sr);
        int lastLoud = 0;
        for (int start = 0; start < total; start += kBlock) {
            if (start == noteOff)
                eng.noteOff(36);
            eng.processAudio(l.data(), r.data(), kBlock, sr);
            for (int i = 0; i < kBlock; ++i) {
                l[size_t(i)] *= gain;
                r[size_t(i)] *= gain;
            }
            fx.process(l.data(), r.data(), kBlock, fxp, 30.0);
            for (int i = 0; i < kBlock; ++i)
                if (std::max(std::abs(l[size_t(i)]), std::abs(r[size_t(i)])) >= 1.0e-3f)
                    lastLoud = start + i;
        }
        const double ring = (lastLoud - noteOff) / sr;
        std::printf("Tail: output falls below -60 dBFS %.1f s after note-off; tail %.0f s\n", ring, tail);
        check(ring < tail, "The slowest release through the Post-FX delay and reverb ends within the reported tail");
    }

    // 25. The toolbar has no Drag WAV button, because this editor gives it nothing to render.
    check(findButtonByTitle(ed, "Drag WAV") == nullptr, "The toolbar has no Drag WAV button");

    // The toolbar controls and the stage controls: the rack row and the DT-81Z toggle.
    std::vector<juce::Component*> barAndRack;
    for (auto* c : ed.stageComponent().getChildren()) {
        if (dynamic_cast<suite::SuiteToolbar*>(c) == nullptr) {
            barAndRack.push_back(c);
            continue;
        }
        for (auto* t : c->getChildren())
            barAndRack.push_back(t);
    }

    // 26. Right-click and Alt-click press no toolbar or rack button, and a right or Alt drag moves no slider.
    {
        const auto event = [](juce::Component& c, juce::Point<float> at, int mods, bool dragged) {
            const auto t = juce::Time::getCurrentTime();
            return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), at, juce::ModifierKeys(mods), 0.0f,
                                    0.0f, 0.0f, 0.0f, 0.0f, &c, &c, t, c.getLocalBounds().getCentre().toFloat(), t, 1,
                                    dragged);
        };
        const auto press = [&event](juce::Component& c, int mods, float dx) {
            const auto at = c.getLocalBounds().getCentre().toFloat();
            c.mouseDown(event(c, at, mods, false));
            if (dx != 0.0f)
                c.mouseDrag(event(c, at.translated(dx, 0.0f), mods, true));
            c.mouseUp(event(c, at.translated(dx, 0.0f), mods, dx != 0.0f));
            return juce::PopupMenu::dismissAllActiveMenus();
        };
        const int right = juce::ModifierKeys::rightButtonModifier;
        const int alt = juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::altModifier;
        int buttons = 0;
        int fired = 0;
        int sliders = 0;
        int moved = 0;
        for (auto* c : barAndRack) {
            if (!c->isVisible())
                continue;
            if (auto* b = dynamic_cast<juce::Button*>(c)) {
                ++buttons;
                const auto action = b->onClick;
                b->onClick = [&fired] { ++fired; };
                press(*b, right, 0.0f);
                press(*b, alt, 0.0f);
                b->onClick = action;
            }
            if (auto* s = dynamic_cast<juce::Slider*>(c)) {
                ++sliders;
                press(*s, juce::ModifierKeys::leftButtonModifier, 4.0f);
                const double value = s->getValue();
                press(*s, right, -30.0f);
                const double afterRight = s->getValue();
                press(*s, alt, -30.0f);
                std::printf("slider %d: %.2f, after a right drag %.2f, after an Alt drag %.2f\n", sliders, value, afterRight,
                            s->getValue());
                moved += (afterRight != value || s->getValue() != value) ? 1 : 0;
            }
        }
        std::printf("right-click and Alt-click: %d presses from %d buttons, %d of %d sliders moved\n", fired, buttons,
                    moved, sliders);
        check(buttons > 0 && fired == 0, "Right-click and Alt-click press no toolbar or rack button");
        check(sliders > 0 && moved == 0, "A right or Alt drag moves no toolbar or rack slider");

        // A right-click on YM3012 DAC opens its parameter menu and keeps the DAC setting.
        auto* dac = proc.apvts().getParameter("ym3012_dac");
        const float dacValue = dac->getValue();
        juce::Button* dacButton = nullptr;
        for (auto* c : barAndRack)
            if (auto* b = dynamic_cast<juce::Button*>(c); b != nullptr && b->getButtonText() == "YM3012 DAC")
                dacButton = b;
        check(dacButton != nullptr && press(*dacButton, right, 0.0f) && dac->getValue() == dacValue,
              "Right-click on YM3012 DAC opens its parameter menu and keeps the DAC setting");
    }

    // 27. The editor has a TooltipWindow, which the toolbar tooltips need to show.
    {
        int tipWindows = 0;
        for (auto* c : ed.getChildren())
            tipWindows += (dynamic_cast<juce::TooltipWindow*>(c) != nullptr) ? 1 : 0;
        check(tipWindows == 1, "The editor has a TooltipWindow");
    }

    // 28. Each toolbar and rack control has hover text.
    {
        int noTip = 0;
        for (auto* c : barAndRack) {
            auto* b = dynamic_cast<juce::Button*>(c);
            const bool control = b != nullptr || dynamic_cast<juce::Slider*>(c) != nullptr
                                 || dynamic_cast<juce::ComboBox*>(c) != nullptr;
            if (!control || !c->isVisible() || dynamic_cast<juce::SettableTooltipClient*>(c)->getTooltip().isNotEmpty())
                continue;
            ++noTip;
            std::printf("no hover text: %s\n", b != nullptr ? b->getButtonText().toRawUTF8() : "slider");
        }
        check(noTip == 0, "Each toolbar and rack control has hover text");
    }

    // 29. TX81Z-c11: Operator Release Rate (RR) spans 1..15 and v1.0.4 state migrates 0 -> 1 while preserving 1..15.
    {
        auto* rr1 = dynamic_cast<juce::RangedAudioParameter*>(proc.apvts().getParameter("op1_rr"));
        check(rr1 != nullptr && std::lround(rr1->getNormalisableRange().start) == 1
                  && std::lround(rr1->getNormalisableRange().end) == 15,
              "Operator RR parameter spans 1..15");

        proc.midiCc().setLocked("op2_rr", true);
        proc.midiCc().setLocked("op4_rr", true);
        juce::MemoryBlock curMb;
        proc.getStateInformation(curMb);
        auto v1Xml = juce::AudioProcessor::getXmlFromBinary(curMb.getData(), static_cast<int>(curMb.getSize()));
        if (v1Xml != nullptr) {
            v1Xml->setAttribute("version", 1);
            juce::MemoryBlock epMb;
            if (epMb.fromBase64Encoding(v1Xml->getStringAttribute("editPatch"))
                && epMb.getSize() >= tx81z::kVcedSize) {
                auto* vced = static_cast<uint8_t*>(epMb.getData());
                vced[static_cast<size_t>(tx81z::opNumToWireSlot(1) * 13 + 3)] = 7u;
                vced[static_cast<size_t>(tx81z::opNumToWireSlot(3) * 13 + 3)] = 0u;
                v1Xml->setAttribute("editPatch", epMb.toBase64Encoding());
            }
            if (auto* apvXml = v1Xml->getChildByName(proc.apvts().state.getType())) {
                int ci = 0;
                while (ci < apvXml->getNumChildElements()) {
                    auto* ch = apvXml->getChildElement(ci);
                    if (ch->hasTagName("PARAM") && ch->getStringAttribute("id") == "op2_rr")
                        ch->setAttribute("value", 7.0);
                    if (ch->hasTagName("PARAM") && ch->getStringAttribute("id") == "op4_rr")
                        ch->setAttribute("value", 0.0);
                    ++ci;
                }
            }
            juce::MemoryBlock v1Mb;
            juce::AudioProcessor::copyXmlToBinary(*v1Xml, v1Mb);
            tx81z::OpenAMTX81ZProcessor migrated;
            migrated.setStateInformation(v1Mb.getData(), static_cast<int>(v1Mb.getSize()));
            check(std::lround(migrated.apvts().getRawParameterValue("op1_rr")->load()) == 7
                      && std::lround(migrated.apvts().getRawParameterValue("op2_rr")->load()) == 7
                      && std::lround(migrated.apvts().getRawParameterValue("op3_rr")->load()) == 1
                      && std::lround(migrated.apvts().getRawParameterValue("op4_rr")->load()) == 1,
                  "Legacy v1.0.4 state preserves RR 7 and clamps RR 0 to 1 across editPatch and APVTS");
        }
        proc.midiCc().setLocked("op2_rr", false);
        proc.midiCc().setLocked("op4_rr", false);
    }

    // 30. TX81Z-c12: In FIXED frequency mode, DT-81Z CRS readout displays actual Hz instead of "FIX n".
    {
        size_t crsIdx = 0;
        for (size_t i = 0; i < tx81z::kDt81zControls.size(); ++i) {
            if (std::string(tx81z::kDt81zControls[i].idStem) == "crs") { crsIdx = i; break; }
        }
        const auto& crsDef = tx81z::kDt81zControls[crsIdx];
        check(tx81z::Dt81zPanel::formatControlValue(crsDef, 7, true, 8, 0) == "120 Hz",
              "DT-81Z CRS in FIXED mode (FIX RANGE 0, CRS 7, FINE 8) formats as 120 Hz");
        check(tx81z::Dt81zPanel::formatControlValue(crsDef, 0, true, 0, 0) == "8 Hz",
              "DT-81Z CRS in FIXED mode (FIX RANGE 0, CRS 0, FINE 0) formats as 8 Hz");

        juce::String hoverLbl, hoverVal;
        tx81z::Dt81zPanel hzPanel(proc.apvts(), proc.midiCc(), tx81z::Dt81zPanel::Callbacks{
            {}, {},
            [&](const juce::String& l, const juce::String& v) { hoverLbl = l; hoverVal = v; },
            {}, {}, {}
        });
        hzPanel.setSize(897, 526);
        hzPanel.setSelectedOpMask(0x01);
        auto* op1Fix = proc.apvts().getParameter("op1_fix");
        auto* op1FixRg = proc.apvts().getParameter("op1_fixrg");
        auto* op1Fine = proc.apvts().getParameter("op1_fine");
        op1Fix->setValueNotifyingHost(op1Fix->convertTo0to1(1.0f));
        op1FixRg->setValueNotifyingHost(op1FixRg->convertTo0to1(0.0f));
        op1Fine->setValueNotifyingHost(op1Fine->convertTo0to1(8.0f));
        hzPanel.applyPotValue(crsIdx, 7);
        check(hoverLbl == "OP1 FREQ COARSE" && hoverVal == "120 Hz",
              "Hovering/editing DT-81Z CRS in FIXED mode reports live Hz frequency");
        op1Fix->setValueNotifyingHost(op1Fix->convertTo0to1(0.0f));
        op1Fine->setValueNotifyingHost(op1Fine->convertTo0to1(0.0f));
    }

    // 31. TX81Z-c13 & ATC1-c11: PatchBrowserComponent & ExtendedSettingsDialog ignore right-click/Alt-click;
    //     compact overlays stay unclipped; direct value entry parses human text cleanly.
    {
        check(proc.midiCc().setParamFromText("trps", "0")
                  && std::lround(proc.apvts().getRawParameterValue("trps")->load()) == 24,
              "setParamFromText(trps, 0) sets +0 ST (24), not -24 ST (0)");
        check(proc.midiCc().setParamFromText("op1_det", "0")
                  && std::lround(proc.apvts().getRawParameterValue("op1_det")->load()) == 3,
              "setParamFromText(op1_det, 0) sets +0 (3), not -3 (0)");
        check(proc.midiCc().setParamFromText("master_vol", "0")
                  && std::fabs(proc.apvts().getRawParameterValue("master_vol")->load()) < 0.01f,
              "setParamFromText(master_vol, 0) sets 0.0 dB");

        const auto clickComp = [](juce::Component& c, int mods) {
            const auto at = c.getLocalBounds().getCentre().toFloat();
            const auto t = juce::Time::getCurrentTime();
            const juce::MouseEvent ev(juce::Desktop::getInstance().getMainMouseSource(), at, juce::ModifierKeys(mods),
                                      0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c, t, at, t, 1, false);
            c.mouseDown(ev);
            c.mouseUp(ev);
            juce::PopupMenu::dismissAllActiveMenus();
        };
        const int right = juce::ModifierKeys::rightButtonModifier;
        const int alt = juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::altModifier;

        auto collectButtons = [](auto& self, juce::Component& root, std::vector<juce::Button*>& out) -> void {
            if (auto* b = dynamic_cast<juce::Button*>(&root))
                out.push_back(b);
            if (auto* tabs = dynamic_cast<juce::TabbedComponent*>(&root)) {
                for (int i = 0; i < tabs->getNumTabs(); ++i)
                    if (auto* page = tabs->getTabContentComponent(i))
                        self(self, *page, out);
            }
            for (auto* ch : root.getChildren())
                self(self, *ch, out);
        };

        ed.setDt81zExpanded(false);
        ed.setKeyboardVisible(false);
        findButtonByTitle(ed, "Patch Browser")->onClick();
        suite::PatchBrowserComponent* pb = nullptr;
        for (auto* ch : ed.stageComponent().getChildren())
            if (auto* p = dynamic_cast<suite::PatchBrowserComponent*>(ch); p != nullptr && p->isVisible())
                pb = p;
        check(pb != nullptr, "Patch Browser opens in compact mode");
        if (pb != nullptr) {
            const auto shown = ed.stageComponent().getLocalArea(pb, pb->getLocalBounds());
            check(ed.stageComponent().getLocalBounds().withTrimmedTop(tx81z::OpenAMTX81ZEditor::kToolbarH).contains(shown),
                  "Compact Patch Browser fits below toolbar without clipping");
            std::vector<juce::Button*> pbBtns;
            collectButtons(collectButtons, *pb, pbBtns);
            int pbFired = 0;
            for (auto* b : pbBtns) {
                const auto saved = b->onClick;
                b->onClick = [&pbFired] { ++pbFired; };
                clickComp(*b, right);
                clickComp(*b, alt);
                b->onClick = saved;
            }
            check(pbBtns.size() >= 35 && pbFired == 0,
                  "PatchBrowserComponent ignores right-click and Alt-click across all buttons");
        }

        findButtonByTitle(ed, "Settings")->onClick();
        suite::ExtendedSettingsDialog* sd = nullptr;
        for (auto* ch : ed.stageComponent().getChildren())
            if (auto* s = dynamic_cast<suite::ExtendedSettingsDialog*>(ch); s != nullptr && s->isVisible())
                sd = s;
        check(sd != nullptr, "ExtendedSettingsDialog opens in compact mode");
        if (sd != nullptr) {
            const auto shown = ed.stageComponent().getLocalArea(sd, sd->getLocalBounds());
            check(ed.stageComponent().getLocalBounds().withTrimmedTop(tx81z::OpenAMTX81ZEditor::kToolbarH).contains(shown),
                  "Compact ExtendedSettingsDialog fits below toolbar without clipping");
            std::vector<juce::Button*> sdBtns;
            collectButtons(collectButtons, *sd, sdBtns);
            int sdFired = 0;
            for (auto* b : sdBtns) {
                const auto saved = b->onClick;
                b->onClick = [&sdFired] { ++sdFired; };
                clickComp(*b, right);
                clickComp(*b, alt);
                b->onClick = saved;
            }
            check(!sdBtns.empty() && sdFired == 0,
                  "ExtendedSettingsDialog ignores right-click and Alt-click across all buttons");
        }
        ed.setKeyboardVisible(true);
        ed.setDt81zExpanded(true);
    }

    // 32. Wave 2: All parameters round-trip getText <-> getValueForText & bare "0", CC overrides clear on reset at default,
    //     PerfDeck resets aftertouch on off-keybed drag and ignores secondary right-button mouseUp, and overlays release held QWERTY notes.
    {
        for (auto* baseParam : proc.getParameters()) {
            auto* rp = dynamic_cast<juce::RangedAudioParameter*>(baseParam);
            if (rp == nullptr) continue;
            for (const float step : {0.0f, 0.5f, 1.0f}) {
                const auto txt = rp->getText(step, 64).trim();
                const float parsed = rp->getValueForText(txt);
                const bool ok = std::isfinite(parsed)
                             && rp->getText(std::clamp(parsed, 0.0f, 1.0f), 64).trim() == txt;
                if (!ok)
                    std::fprintf(stderr, "round-trip mismatch on %s: step=%.2f txt='%s' parsed=%.4f\n",
                                 rp->paramID.toRawUTF8(), step, txt.toRawUTF8(), parsed);
                check(ok, "Parameter text round-trip succeeds");
            }
            check(std::isfinite(rp->getValueForText("0")), "Parameter parses bare '0'");
        }
        auto* mv = dynamic_cast<juce::RangedAudioParameter*>(proc.apvts().getParameter("master_vol"));
        check(mv != nullptr && std::abs(mv->convertFrom0to1(mv->getValueForText("0"))) < 0.05f,
              "Bare '0' on master_vol sets 0.0 dB rather than -36 dB");

        // CC override reset when host parameter is already at default (0.0 dB).
        if (mv != nullptr)
            mv->setValueNotifyingHost(mv->getDefaultValue());
        proc.midiCc().assignCc("master_vol", 7);
        proc.midiCc().applyCc(7, 0);
        check(proc.midiCc().valueFor("master_vol") < -30.0f, "CC7=0 overrides master_vol to -36 dB");
        proc.midiCc().resetParamToDefault("master_vol");
        check(std::abs(proc.midiCc().valueFor("master_vol")) < 0.05f,
              "resetParamToDefault clears CC override even when host value is already at 0.0 dB");
        proc.midiCc().assignCc("master_vol", -1);

        // PerfDeck off-keybed drag resets aftertouch to 0 and secondary right-button mouseUp keeps left key held.
        int lastAt = -1;
        int noteOffs = 0;
        tx81z::PerfDeck deck(tx81z::PerfDeck::Callbacks{
            [&](int, bool isOn, int) { if (!isOn) ++noteOffs; },
            {}, {},
            [&](int at) { lastAt = at; }
        });
        deck.setBounds(0, 0, 1440, 148);
        auto src = juce::Desktop::getInstance().getMainMouseSource();
        auto mk = [&](juce::Point<float> pt, juce::ModifierKeys m, bool dragged) {
            const auto t = juce::Time::getCurrentTime();
            return juce::MouseEvent(src, pt, m, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &deck, &deck, t, pt, t, 1, dragged);
        };
        const juce::Point<float> keyStart(300.0f, 60.0f);
        deck.mouseDown(mk(keyStart, juce::ModifierKeys::leftButtonModifier, false));
        deck.mouseDrag(mk(keyStart.translated(0.0f, 30.0f), juce::ModifierKeys::leftButtonModifier, true));
        check(lastAt > 20, "Dragging downward on held key sends positive channel aftertouch");
        deck.mouseUp(mk(keyStart.translated(0.0f, 30.0f), juce::ModifierKeys::rightButtonModifier, false));
        check(noteOffs == 0, "Secondary right-button mouseUp does not release held left-button key");
        deck.mouseDrag(mk({-20.0f, -20.0f}, juce::ModifierKeys::leftButtonModifier, true));
        check(noteOffs == 1 && lastAt == 0, "Off-keybed glissando drag sends Note-Off and resets aftertouch to 0");
        deck.mouseUp(mk({-20.0f, -20.0f}, juce::ModifierKeys::leftButtonModifier, false));
    }

    // 33. 24-voice polyphony in both Standalone and stacked 3-board Hardware ROM modes (plus Mono mode routing).
    {
        auto verify24Voices = [](tx81z::OpenAMTX81ZProcessor& p, const char* label) {
            p.initCurrentVoice();
            juce::MidiBuffer none;
            // Let the TX81Z firmware finish its "MIDI Received!" banner after the VCED/ACED bulk dump.
            for (int b = 0; b < 94; ++b)
                renderPeak(p, none);

            juce::MidiBuffer on;
            for (int n = 48; n < 72; ++n)
                on.addEvent(juce::MidiMessage::noteOn(1, n, static_cast<juce::uint8>(100)), 0);
            float peak = renderPeak(p, on);
            for (int b = 0; b < 12; ++b)
                peak = std::max(peak, renderPeak(p, none));
            const auto snap = p.readUiSnapshot();
            std::printf("24-voice (%s, rom=%d): voiceMask=0x%06X peak=%.4f\n",
                        label, snap.romLoaded ? 1 : 0, snap.voiceMask, peak);
            check(snap.voiceMask == 0x00FFFFFFu && std::isfinite(peak) && peak > 0.05f, label);

            juce::MidiBuffer off;
            for (int n = 48; n < 72; ++n)
                off.addEvent(juce::MidiMessage::noteOff(1, n), 0);
            renderPeak(p, off);
            const float afterRelease = releasedPeak(p);
            check(afterRelease < 1.0e-4f && p.readUiSnapshot().voiceMask == 0u,
                  "Releasing all 24 notes leaves zero stuck voices");
        };

        tx81z::OpenAMTX81ZProcessor polyProc;
        polyProc.prepareToPlay(48000.0, 512);
        verify24Voices(polyProc, "Processor 24-voice polyphony");

        if (std::filesystem::exists(romZip)) {
            juce::String msg;
            tx81z::OpenAMTX81ZProcessor polyRom;
            polyRom.prepareToPlay(48000.0, 512);
            check(polyRom.loadRomFile(juce::File(romZip.string()), msg), "v1.6 ROM loads for 24-voice check");
            verify24Voices(polyRom, "Hardware ROM 3-board 24-voice polyphony");

            auto* monoParam = polyRom.apvts().getParameter("poly_mono");
            monoParam->setValueNotifyingHost(1.0f);
            juce::MidiBuffer none;
            for (int b = 0; b < 12; ++b)
                renderPeak(polyRom, none);
            juce::MidiBuffer monoChord;
            monoChord.addEvent(juce::MidiMessage::noteOn(1, 60, static_cast<juce::uint8>(100)), 0);
            monoChord.addEvent(juce::MidiMessage::noteOn(1, 64, static_cast<juce::uint8>(100)), 16);
            renderPeak(polyRom, monoChord);
            for (int b = 0; b < 6; ++b)
                renderPeak(polyRom, none);
            const uint32_t monoMask = polyRom.readUiSnapshot().voiceMask;
            check((monoMask & 0xFFu) != 0u && (monoMask & ~0xFFu) == 0u,
                  "Hardware ROM Mono mode routes notes solely to primary board 0");
        }
    }

    // 34. Interactive MIDI Learn: arm, ignore CC 120/121/123, capture CC 0-119 through processBlock,
    //     immediate value apply to both MidiCcMapping and live FM voice, flushHostNotification(), unlearn, and Esc banner cancel.
    {
        tx81z::OpenAMTX81ZProcessor mlProc;
        mlProc.prepareToPlay(48000.0, 256);
        tx81z::OpenAMTX81ZEditor mlEd(mlProc);
        mlEd.setSize(1440, mlEd.currentLogicalHeight());
        auto* algParam = mlProc.apvts().getParameter("alg");
        if (algParam != nullptr)
            algParam->setValueNotifyingHost(algParam->convertTo0to1(1.0f));
        juce::AudioBuffer<float> mlBuf(2, 256);
        juce::MidiBuffer empty;
        mlProc.processBlock(mlBuf, empty);

        const int baseChildren = mlEd.getNumChildComponents();
        mlProc.midiCc().startLearn("alg", &mlEd.dt81zPanel());
        const bool armedOk = mlProc.midiCc().isLearning("alg")
                          && algParam != nullptr
                          && mlProc.midiCc().learningDisplayName() == algParam->getName(64)
                          && mlEd.getNumChildComponents() == baseChildren + 1;

        juce::MidiBuffer modeMsgs;
        modeMsgs.addEvent(juce::MidiMessage::controllerEvent(1, 120, 0), 0);
        modeMsgs.addEvent(juce::MidiMessage::controllerEvent(1, 121, 0), 1);
        modeMsgs.addEvent(juce::MidiMessage::controllerEvent(1, 123, 0), 2);
        mlProc.processBlock(mlBuf, modeMsgs);
        const bool ignoredModeMsgs = mlProc.midiCc().isLearning("alg")
                                  && mlProc.midiCc().assignment("alg") == -1;

        juce::MidiBuffer learnCc0;
        learnCc0.addEvent(juce::MidiMessage::controllerEvent(1, 0, 127), 0);
        mlProc.processBlock(mlBuf, learnCc0);
        const bool learnedCc0 = !mlProc.midiCc().isLearning()
                             && mlProc.midiCc().assignment("alg") == 0
                             && mlProc.midiCc().hasMapping(0)
                             && std::lround(mlProc.midiCc().valueFor("alg")) == 7
                             && mlProc.readUiSnapshot().voice.algorithm() == 7
                             && mlProc.midiCc().flushHostNotification()
                             && !mlProc.midiCc().flushHostNotification();

        mlProc.midiCc().startLearn("alg", &mlEd.dt81zPanel());
        juce::MidiBuffer learnCc74;
        learnCc74.addEvent(juce::MidiMessage::controllerEvent(1, 74, 0), 0);
        mlProc.processBlock(mlBuf, learnCc74);
        const bool learnedCc74 = !mlProc.midiCc().isLearning()
                              && mlProc.midiCc().assignment("alg") == 74
                              && std::lround(mlProc.midiCc().valueFor("alg")) == 0
                              && mlProc.readUiSnapshot().voice.algorithm() == 0
                              && mlProc.midiCc().flushHostNotification()
                              && !mlProc.midiCc().hasMapping(0);

        mlProc.midiCc().assignCc("alg", -1);
        mlProc.processBlock(mlBuf, empty);
        const bool unlearnedOk = mlProc.midiCc().assignment("alg") == -1
                              && !mlProc.midiCc().hasMapping(74)
                              && std::lround(mlProc.midiCc().valueFor("alg")) == 1
                              && mlProc.readUiSnapshot().voice.algorithm() == 1;

        mlProc.midiCc().startLearn("alg", &mlEd.dt81zPanel());
        const bool rearmedBanner = mlEd.getNumChildComponents() == baseChildren + 1;
        const bool escConsumed = mlEd.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey));
        const bool escCancelled = escConsumed
                               && !mlProc.midiCc().isLearning()
                               && mlEd.getNumChildComponents() == baseChildren;

        juce::PopupMenu ccSubCheck;
        mlProc.midiCc().addMenuItems(ccSubCheck, "alg", 10000);
        juce::PopupMenu::MenuItemIterator ccIt(ccSubCheck);
        const bool learnLabelOk = ccIt.next() && ccIt.getItem().text == "MIDI Learn";

        check(armedOk && ignoredModeMsgs && learnedCc0 && learnedCc74
                  && unlearnedOk && rearmedBanner && escCancelled && learnLabelOk,
              "MIDI Learn ignores CC 120/121/123, captures CC 0-119 with immediate DSP apply, flushHostNotification, unlearn, and Esc banner cancel");
    }

    std::printf("test_tx81z_ui: %d failures\n", gFails);
    return (gFails == 0) ? 0 : 1;
}
