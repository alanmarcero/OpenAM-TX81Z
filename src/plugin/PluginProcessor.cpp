// SPDX-License-Identifier: MPL-2.0
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "BinaryData.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <optional>
#if defined(_M_X64) || defined(_M_IX86) || defined(__x86_64__) || defined(__i386__)
#include <immintrin.h>
#endif

namespace tx81z {
namespace {

uint8_t getVoiceControlValue(const VoicePatch& v, const EffectSettings& e, const DtControlDef& def, int op1to4) {
    const int wire = opNumToWireSlot(op1to4);
    if (def.target == DtTarget::GlobalVced) return v.vced[def.paramIndex];
    if (def.target == DtTarget::GlobalAced) return v.aced[def.paramIndex];
    if (def.target == DtTarget::GlobalEfeds) {
        if (def.paramIndex == 0) return e.delayTime;
        if (def.paramIndex == 1) return e.delayPitch;
        if (def.paramIndex == 2) return e.delayFeedback;
        if (def.paramIndex == 3) return e.delayLevel;
        if (def.paramIndex == 4) return e.panSelect;
        if (def.paramIndex == 5) return e.panDirection;
        if (def.paramIndex == 6) return e.panRange;
    }
    if (def.target == DtTarget::OpVced) return v.vced[static_cast<size_t>(wire * 13 + def.paramIndex)];
    if (def.target == DtTarget::OpAced) return v.aced[static_cast<size_t>(wire * 5 + def.paramIndex)];
    if (def.target == DtTarget::OpEnable) {
        const uint8_t bit = static_cast<uint8_t>(1u << (3 - (def.paramIndex & 3)));
        return ((v.opEnableMask & bit) != 0) ? 1u : 0u;
    }
    return 0;
}

uint64_t hashVoice(const VoicePatch& v) {
    uint64_t h = 14695981039346656037ull;
    for (uint8_t b : v.vced) { h ^= b; h *= 1099511628211ull; }
    for (uint8_t b : v.aced) { h ^= b; h *= 1099511628211ull; }
    return h;
}

juce::String formatHex32(uint32_t v) {
    char buf[16]{};
    std::snprintf(buf, sizeof(buf), "%08x", v);
    return juce::String(buf);
}

juce::File userBanksFolder() {
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
        .getChildFile("OpenAM-TX81Z")
        .getChildFile("UserBanks");
}

} // namespace

juce::AudioProcessorValueTreeState::ParameterLayout OpenAMTX81ZProcessor::createParameterLayout() {
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> params;
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"master_vol", 1}, "Master Volume",
        juce::NormalisableRange<float>(-36.0f, 6.0f, 0.1f), 0.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction([](float v, int) {
                return (v > 0.05f ? "+" : "") + juce::String(v, 1) + " dB";
            })
            .withValueFromStringFunction([](const juce::String& s) {
                const auto t = s.trim();
                if (t.equalsIgnoreCase("-inf") || t.equalsIgnoreCase("mute"))
                    return -36.0f;
                return std::clamp(t.upToFirstOccurrenceOf("d", false, true).trim().getFloatValue(), -36.0f, 6.0f);
            })));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"stereo_width", 1}, "Stereo Width",
        juce::NormalisableRange<float>(0.0f, 2.0f, 0.01f), 1.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction([](float v, int) {
                return juce::String(static_cast<int>(std::lround(v * 100.0f))) + "%";
            })
            .withValueFromStringFunction([](const juce::String& s) {
                const auto t = s.trim();
                const bool hasPct = t.endsWithChar('%');
                const float v = t.trimCharactersAtEnd("% ").getFloatValue();
                if (!hasPct && t.containsChar('.') && std::fabs(v) <= 2.0f)
                    return std::clamp(v, 0.0f, 2.0f);
                return std::clamp(v * 0.01f, 0.0f, 2.0f);
            })));
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{"ym3012_dac", 1}, "YM3012 DAC", true));
    params.push_back(std::make_unique<juce::AudioParameterInt>(
        juce::ParameterID{"limiter_mode", 1}, "Safety Limiter", 0, 3, 1,
        juce::AudioParameterIntAttributes()
            .withStringFromValueFunction([](int v, int) {
                static constexpr const char* kModes[4] = {"Off", "Soft Clip", "Brickwall", "Lookahead"};
                return juce::String(kModes[std::clamp(v, 0, 3)]);
            })
            .withValueFromStringFunction([](const juce::String& s) {
                const auto t = s.trim();
                if (t.equalsIgnoreCase("Off")) return 0;
                if (t.startsWithIgnoreCase("Soft")) return 1;
                if (t.startsWithIgnoreCase("Brick")) return 2;
                if (t.startsWithIgnoreCase("Look")) return 3;
                return std::clamp(t.getIntValue(), 0, 3);
            })));

    const VoicePatch init = makeInitVoice();
    const EffectSettings initEff;
    for (const auto& def : kDt81zControls) {
        if (def.idStem == nullptr || def.idStem[0] == '\0')
            continue;
        const int ops = isPerOpTarget(def.target) ? 4 : 1;
        for (int op = 1; op <= ops; ++op) {
            const std::string id = dtParamId(def, op);
            const juce::String label = isPerOpTarget(def.target)
                ? ("OP" + juce::String(op) + " " + juce::String(def.readoutName))
                : juce::String(def.readoutName);
            const int dv = static_cast<int>(getVoiceControlValue(init, initEff, def, op));
            const auto valueText = [&def](int v) { return Dt81zPanel::formatControlValue(def, v, false); };
            params.push_back(std::make_unique<juce::AudioParameterInt>(
                juce::ParameterID{id, 1}, label,
                static_cast<int>(def.minVal), static_cast<int>(def.maxVal), dv,
                juce::AudioParameterIntAttributes()
                    .withStringFromValueFunction([valueText](int v, int) { return valueText(v); })
                    .withValueFromStringFunction([&def, valueText](const juce::String& text) {
                        const auto t = text.trim();
                        for (int v = def.minVal; v <= def.maxVal; ++v)
                            if (valueText(v).equalsIgnoreCase(t))
                                return v;
                        if ((def.target == DtTarget::GlobalVced && def.paramIndex == 62)
                            || (def.target == DtTarget::GlobalEfeds && def.paramIndex == 1))
                            return std::clamp(t.getIntValue() + 24, static_cast<int>(def.minVal), static_cast<int>(def.maxVal));
                        if (def.target == DtTarget::OpVced && def.paramIndex == 12)
                            return std::clamp(t.getIntValue() + 3, static_cast<int>(def.minVal), static_cast<int>(def.maxVal));
                        if ((def.target == DtTarget::GlobalVced && def.paramIndex == 52)
                            || (def.target == DtTarget::OpAced && def.paramIndex == 3))
                            return std::clamp(t.getIntValue() - 1, static_cast<int>(def.minVal), static_cast<int>(def.maxVal));
                        return std::clamp(t.getIntValue(), static_cast<int>(def.minVal), static_cast<int>(def.maxVal));
                    })));
        }
    }
    return {params.begin(), params.end()};
}

OpenAMTX81ZProcessor::OpenAMTX81ZProcessor()
    : AudioProcessor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      apvts_(*this, nullptr, "OpenAMTX81ZState", createParameterLayout()),
      midiCc_(apvts_) {
    for (auto& b : boards_)
        b = std::make_unique<TX81ZBoard>();
    clearRomVoiceRouting();

    extSettings_.rt.turboMidi = false;
    extSettings_.rt.postFx.enabled = false;
    extSettings_.rt.authenticDac = true;
    extSettings_.qwertyCaptureEnabled = (wrapperType == wrapperType_Standalone);
    rtSettings_.publish(extSettings_.rt);

    ccMasterVol_ = midiCc_.findEntry(apvts_.getRawParameterValue("master_vol"));
    ccStereoWidth_ = midiCc_.findEntry(apvts_.getRawParameterValue("stereo_width"));
    ccYm3012Dac_ = midiCc_.findEntry(apvts_.getRawParameterValue("ym3012_dac"));
    ccLimiterMode_ = midiCc_.findEntry(apvts_.getRawParameterValue("limiter_mode"));

    dtCcBindings_.reserve(100);
    for (const auto& def : kDt81zControls) {
        if (def.idStem == nullptr || def.idStem[0] == '\0')
            continue;
        if (isPerOpTarget(def.target)) {
            for (int op = 1; op <= 4; ++op) {
                const int wire = opNumToWireSlot(op);
                DtCcBinding b;
                b.entry = midiCc_.findEntry(apvts_.getRawParameterValue(dtParamId(def, op)));
                if (def.target == DtTarget::OpVced) {
                    b.group = 0x12;
                    b.param = static_cast<uint8_t>(wire * 13 + def.paramIndex);
                } else {
                    b.group = 0x13;
                    b.param = static_cast<uint8_t>(wire * 5 + def.paramIndex);
                }
                if (b.entry != nullptr)
                    dtCcBindings_.push_back(b);
            }
            continue;
        }
        DtCcBinding b;
        b.entry = midiCc_.findEntry(apvts_.getRawParameterValue(def.idStem));
        if (b.entry == nullptr)
            continue;
        if (def.target == DtTarget::GlobalVced) {
            b.group = 0x12;
            b.param = def.paramIndex;
        } else if (def.target == DtTarget::GlobalAced) {
            b.group = 0x13;
            b.param = def.paramIndex;
        } else if (def.target == DtTarget::GlobalEfeds) {
            b.group = 0x10;
            b.param = def.paramIndex;
            b.isEffect = true;
        } else if (def.target == DtTarget::OpEnable) {
            b.isOpEnable = true;
            b.opBit = static_cast<uint8_t>(1u << (3 - (def.paramIndex & 3)));
        } else {
            continue;
        }
        dtCcBindings_.push_back(b);
    }

    cachedVoice_ = makeInitVoice();
    cachedLcd_ = HD44780::fromStrings("PLAY (NO ROM)   ", "I01  GrandPiano ");

    for (auto* p : getParameters()) {
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*>(p))
            apvts_.addParameterListener(rp->paramID, this);
    }

    loadBundledPresets();
    rebuildPatchManagerBanks();
    if (!banks_.empty() && !banks_[0].voices.empty()) {
        standalone_.loadVoice(banks_[0].voices[0], "U", 0);
        cachedVoice_ = banks_[0].voices[0];
        cachedLcd_ = standalone_.lcdSnapshot();
        syncApvtsFromVoice(cachedVoice_, cachedEffects_);
    }

    // Check optional privately embedded ROM first, then standard discovery directories.
#if defined(OPENAM_TX81Z_HAS_EMBEDDED_ROM)
    {
        int sz = 0;
        if (const char* ptr = BinaryData::getNamedResource("embedded_tx81z_rom_bin", sz)) {
            juce::String msg;
            loadRomBytes(reinterpret_cast<const uint8_t*>(ptr), static_cast<size_t>(sz), "Embedded ROM", msg);
        }
    }
#endif
    if (!romLoaded_.load(std::memory_order_relaxed))
        autoDiscoverAndLoadRom();

    limiter_.setMode(suite::SafetyLimiter::Mode::SoftClip);
    limiter_.setMasterVolumeDb(0.0f);
    for (auto& b : dtCcBindings_)
        b.lastVal = static_cast<int>(std::lround(MidiCcMapping::valueForEntry(b.entry)));
    lastSyncedVoiceHash_ = hashVoice(cachedVoice_);
    undoMgr_.reset(capturePatchMemory());
    lastSession_.initialize();
    startTimerHz(10);
}

OpenAMTX81ZProcessor::~OpenAMTX81ZProcessor() {
    lastSession_.shutdown();
    stopTimer();
    for (auto* p : getParameters()) {
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*>(p))
            apvts_.removeParameterListener(rp->paramID, this);
    }
}

void OpenAMTX81ZProcessor::prepareToPlay(double sampleRate, int samplesPerBlock) {
    int latency = 0;
    {
        const juce::SpinLock::ScopedLockType guard(engineLock_);
        sampleRate_ = std::max(8000.0, sampleRate);
        const size_t cap = static_cast<size_t>(std::max(1024, samplesPerBlock * 2));
        scratchL_.assign(cap, 0.0f);
        scratchR_.assign(cap, 0.0f);
        boardScratchL_.assign(cap, 0.0f);
        boardScratchR_.assign(cap, 0.0f);
        deferredMidi_.ensureSize(4096);
        postFx_.prepare(sampleRate_);
        limiter_.prepare(sampleRate_);
        const auto dcCoeff = static_cast<float>(std::exp(-juce::MathConstants<double>::twoPi * 5.0 / sampleRate_));
        dcL_ = {dcCoeff};
        dcR_ = {dcCoeff};
        const int limMode = static_cast<int>(std::lround(MidiCcMapping::valueForEntry(ccLimiterMode_)));
        const auto eff = suite::SafetyLimiter::effectiveMode(limMode, extSettings_.rt.zeroLatencyMode);
        limiter_.setMode(eff);
        latency = suite::SafetyLimiter::latencyForMode(eff);
    }
    setLatencySamples(latency);
}

void OpenAMTX81ZProcessor::releaseResources() {
}

void OpenAMTX81ZProcessor::reset() {
    const juce::SpinLock::ScopedLockType guard(engineLock_);
    standalone_.allNotesOff();
    for (auto& b : boards_)
        b->releaseAllSwitches();
    clearRomVoiceRouting();
    if (romLoaded_.load(std::memory_order_relaxed)) {
        const uint8_t ch = boards_[0]->midiTxChannelForSysex();
        romBroadcastCc(ch, 64, 0);
        romBroadcastCc(ch, 123, 0);
        romBroadcastCc(ch, 120, 0);
    }
    clearHeldNotes();
    postFx_.reset();
    limiter_.reset();
}

void OpenAMTX81ZProcessor::clearRomVoiceRouting() {
    for (auto& row : romNoteBoard_)
        row.fill(-1);
    for (auto& row : romNoteState_)
        row.fill(0);
    romSustainDown_.fill(false);
    romBoardHeld_.fill(0);
    romBoardSustained_.fill(0);
    romBoardWakeSamples_.fill(0);
    nextRomBoard_ = 0;
}

void OpenAMTX81ZProcessor::wakeRomBoard(int boardIdx, double seconds) {
    if (boardIdx <= 0 || boardIdx >= kNumRomBoards)
        return;
    const int minWake = std::max(256, static_cast<int>(sampleRate_ * seconds));
    auto& wake = romBoardWakeSamples_[static_cast<size_t>(boardIdx)];
    if (wake < minWake)
        wake = minWake;
}

void OpenAMTX81ZProcessor::romLoadVoice(const VoicePatch& v) {
    for (int b = 0; b < kNumRomBoards; ++b) {
        boards_[static_cast<size_t>(b)]->loadVoiceIntoEditBuffer(v);
        wakeRomBoard(b, 0.5);
    }
}

void OpenAMTX81ZProcessor::romRouteNoteOn(uint8_t ch, uint8_t note, uint8_t vel) {
    const uint8_t c = ch & 0x0Fu;
    const uint8_t n = note & 0x7Fu;
    const uint8_t v = vel & 0x7Fu;
    if (v == 0) {
        romRouteNoteOff(c, n);
        return;
    }

    const auto boardLoad = [this](int b) {
        const auto idx = static_cast<size_t>(b);
        return std::max(romBoardHeld_[idx] + romBoardSustained_[idx],
                        std::popcount(boards_[idx]->synth().activeChannelMask()));
    };

    const bool mono = boards_[0]->isSingleMonoMode();
    int8_t& owner = romNoteBoard_[c][n];
    uint8_t& state = romNoteState_[c][n];
    int target = -1;

    if (owner >= 0 && owner < kNumRomBoards) {
        target = owner;
        if (mono && owner != 0) {
            const auto prev = static_cast<size_t>(owner);
            boards_[prev]->sendMidiNoteOff(c, n);
            wakeRomBoard(owner);
            if (state == 1 && romBoardHeld_[prev] > 0) --romBoardHeld_[prev];
            if (state == 2 && romBoardSustained_[prev] > 0) --romBoardSustained_[prev];
            owner = -1;
            state = 0;
            target = 0;
        }
    }
    if (target < 0 && mono)
        target = 0;
    if (target < 0 && boardLoad(0) == 0) {
        target = 0;
        nextRomBoard_ = 1;
    }
    if (target < 0) {
        int bestBoard = nextRomBoard_;
        int bestLoad = INT_MAX;
        for (int step = 0; step < kNumRomBoards; ++step) {
            const int cand = (nextRomBoard_ + step) % kNumRomBoards;
            const int load = boardLoad(cand);
            if (load < bestLoad) {
                bestLoad = load;
                bestBoard = cand;
            }
        }
        target = bestBoard;
        nextRomBoard_ = (target + 1) % kNumRomBoards;
    }

    const auto ti = static_cast<size_t>(target);
    if (state == 2 && romBoardSustained_[ti] > 0) {
        --romBoardSustained_[ti];
        ++romBoardHeld_[ti];
    }
    if (state == 0)
        ++romBoardHeld_[ti];
    owner = static_cast<int8_t>(target);
    state = 1;
    boards_[ti]->sendMidiNoteOn(c, n, v);
    wakeRomBoard(target);
}

void OpenAMTX81ZProcessor::romRouteNoteOff(uint8_t ch, uint8_t note) {
    const uint8_t c = ch & 0x0Fu;
    const uint8_t n = note & 0x7Fu;
    int8_t& owner = romNoteBoard_[c][n];
    uint8_t& state = romNoteState_[c][n];
    if (owner < 0 || owner >= kNumRomBoards) {
        boards_[0]->sendMidiNoteOff(c, n);
        for (int b = 1; b < kNumRomBoards; ++b) {
            if (boards_[static_cast<size_t>(b)]->synth().activeChannelMask() != 0u) {
                boards_[static_cast<size_t>(b)]->sendMidiNoteOff(c, n);
                wakeRomBoard(b);
            }
        }
        return;
    }

    const int b = owner;
    const auto bi = static_cast<size_t>(b);
    boards_[bi]->sendMidiNoteOff(c, n);
    wakeRomBoard(b);
    if (state == 1 && romBoardHeld_[bi] > 0)
        --romBoardHeld_[bi];
    if (romSustainDown_[c]) {
        if (state != 2)
            ++romBoardSustained_[bi];
        state = 2;
        return;
    }
    if (state == 2 && romBoardSustained_[bi] > 0)
        --romBoardSustained_[bi];
    state = 0;
    owner = -1;
}

void OpenAMTX81ZProcessor::romBroadcastMidi(const uint8_t* data, size_t len) {
    for (int b = 0; b < kNumRomBoards; ++b) {
        boards_[static_cast<size_t>(b)]->sendMidiBytes(data, len);
        wakeRomBoard(b);
    }
}

void OpenAMTX81ZProcessor::romBroadcastCc(uint8_t ch, uint8_t cc, uint8_t val) {
    for (int b = 0; b < kNumRomBoards; ++b) {
        boards_[static_cast<size_t>(b)]->sendMidiCc(ch, cc, val);
        wakeRomBoard(b);
    }
}

void OpenAMTX81ZProcessor::romBroadcastParam(uint8_t group, uint8_t param, uint8_t value) {
    for (int b = 0; b < kNumRomBoards; ++b) {
        boards_[static_cast<size_t>(b)]->queueParamChange(group, param, value);
        wakeRomBoard(b);
    }
}

bool OpenAMTX81ZProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const {
    if (!layouts.inputBuses.isEmpty() && !layouts.getMainInputChannelSet().isDisabled())
        return false;
    const auto out = layouts.getMainOutputChannelSet();
    return out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo();
}

void OpenAMTX81ZProcessor::pushCmd(const UiCmd& cmd) {
    // Keep room for note-offs and panic so a burst of wheel or knob moves cannot drop them.
    const bool isRelease = cmd.type == CmdType::NoteOff || cmd.type == CmdType::Panic;
    if (!isRelease && cmdFifo_.getFreeSpace() <= kReleaseReserve)
        return;
    const auto scope = cmdFifo_.write(1);
    if (scope.blockSize1 > 0)
        cmdBuf_[static_cast<size_t>(scope.startIndex1)] = cmd;
}

void OpenAMTX81ZProcessor::sendUiNote(int midiNote, bool isOn, int velocity) {
    if (midiNote < 0 || midiNote > 127)
        return;
    UiCmd c;
    c.type = (isOn && velocity > 0) ? CmdType::NoteOn : CmdType::NoteOff;
    c.a = static_cast<uint8_t>(midiNote);
    c.b = static_cast<uint8_t>(std::clamp(velocity, 1, 127));
    pushCmd(c);
}

void OpenAMTX81ZProcessor::sendUiPitchBend(int value14) {
    const int clamped = std::clamp(value14, 0, 16383);
    pitchBendNow_.store(clamped, std::memory_order_relaxed);
    UiCmd c;
    c.type = CmdType::PitchBend;
    c.i16 = static_cast<int16_t>(clamped);
    pushCmd(c);
}

void OpenAMTX81ZProcessor::sendUiModWheel(int value7) {
    const int clamped = std::clamp(value7, 0, 127);
    modWheelNow_.store(clamped, std::memory_order_relaxed);
    UiCmd c;
    c.type = CmdType::ModWheel;
    c.a = static_cast<uint8_t>(clamped);
    pushCmd(c);
}

void OpenAMTX81ZProcessor::sendUiAftertouch(int value7) {
    UiCmd c;
    c.type = CmdType::Aftertouch;
    c.a = static_cast<uint8_t>(std::clamp(value7, 0, 127));
    pushCmd(c);
}

void OpenAMTX81ZProcessor::sendPanelSwitch(PanelSwitch sw, bool down, bool momentary) {
    UiCmd c;
    c.type = momentary ? CmdType::SwitchPress : (down ? CmdType::SwitchDown : CmdType::SwitchUp);
    c.a = static_cast<uint8_t>(sw);
    pushCmd(c);
}

void OpenAMTX81ZProcessor::sendDtParamSysex(uint8_t group, uint8_t param, uint8_t value, bool isEffect) {
    UiCmd c;
    c.type = isEffect ? CmdType::EffectChange : CmdType::ParamChange;
    c.a = group;
    c.b = param;
    c.c = value & 0x7Fu;
    pushCmd(c);
    patchDirty_.store(true, std::memory_order_relaxed);
    lastSession_.markDirty();
}

void OpenAMTX81ZProcessor::uiPanic() {
    UiCmd c;
    c.type = CmdType::Panic;
    pushCmd(c);
}

void OpenAMTX81ZProcessor::triggerTestChord() {
    UiCmd c;
    c.type = CmdType::Chord;
    pushCmd(c);
}

void OpenAMTX81ZProcessor::stopTestChord() {
    UiCmd c;
    c.type = CmdType::StopChord;
    pushCmd(c);
}

void OpenAMTX81ZProcessor::recordHeldNote(uint8_t note, bool isOn) noexcept {
    if (note < 64) {
        const uint64_t bit = 1ull << note;
        if (isOn) { heldNotesLo_.fetch_or(bit, std::memory_order_relaxed); return; }
        heldNotesLo_.fetch_and(~bit, std::memory_order_relaxed);
        return;
    }
    const uint64_t bit = 1ull << (note - 64);
    if (isOn) { heldNotesHi_.fetch_or(bit, std::memory_order_relaxed); return; }
    heldNotesHi_.fetch_and(~bit, std::memory_order_relaxed);
}

void OpenAMTX81ZProcessor::clearHeldNotes() noexcept {
    heldNotesLo_.store(0, std::memory_order_relaxed);
    heldNotesHi_.store(0, std::memory_order_relaxed);
}

void OpenAMTX81ZProcessor::drainCmdsOnAudioThread(double sampleRate) {
    const bool useRom = romLoaded_.load(std::memory_order_relaxed);
    const uint8_t ch = useRom ? boards_[0]->midiTxChannelForSysex() : 0u;
    const int avail = cmdFifo_.getNumReady();
    if (avail <= 0)
        return;
    const auto scope = cmdFifo_.read(avail);
    auto runOne = [&](const UiCmd& c) {
        if (c.type == CmdType::NoteOn) {
            recordHeldNote(c.a, true);
            if (useRom) { romRouteNoteOn(ch, c.a, c.b); return; }
            standalone_.noteOn(c.a, c.b);
            return;
        }
        if (c.type == CmdType::NoteOff) {
            recordHeldNote(c.a, false);
            if (useRom) { romRouteNoteOff(ch, c.a); return; }
            standalone_.noteOff(c.a);
            return;
        }
        if (c.type == CmdType::PitchBend) {
            if (useRom) {
                for (int b = 0; b < kNumRomBoards; ++b) {
                    boards_[static_cast<size_t>(b)]->sendMidiPitchBend(ch, c.i16);
                    wakeRomBoard(b);
                }
                return;
            }
            standalone_.setPitchBend(c.i16);
            return;
        }
        if (c.type == CmdType::ModWheel) {
            if (useRom) { romBroadcastCc(ch, 1, c.a); return; }
            standalone_.setModWheel(c.a);
            return;
        }
        if (c.type == CmdType::Aftertouch) {
            if (useRom) {
                const uint8_t msg[2] = {static_cast<uint8_t>(0xD0u | ch), c.a};
                romBroadcastMidi(msg, 2);
                return;
            }
            standalone_.setChannelAftertouch(c.a);
            return;
        }
        if (c.type == CmdType::SwitchDown) {
            if (useRom) {
                const auto idx = static_cast<size_t>(c.a);
                for (int b = 0; b < kNumRomBoards; ++b) {
                    boards_[static_cast<size_t>(b)]->setSwitchDown(static_cast<PanelSwitch>(c.a), true);
                    wakeRomBoard(b);
                }
                if (idx < swHoldSamples_.size()) {
                    swPendingUp_[idx] = false;
                    swHoldSamples_[idx] = std::max(256, static_cast<int>(sampleRate * 0.050));
                }
                return;
            }
            const auto sw = static_cast<PanelSwitch>(c.a);
            if (sw == PanelSwitch::Inc || sw == PanelSwitch::ParamRight)
                pendingStandaloneStep_.fetch_add(1, std::memory_order_relaxed);
            else if (sw == PanelSwitch::Dec || sw == PanelSwitch::ParamLeft)
                pendingStandaloneStep_.fetch_sub(1, std::memory_order_relaxed);
            return;
        }
        if (c.type == CmdType::SwitchUp) {
            if (!useRom) return;
            const auto idx = static_cast<size_t>(c.a);
            if (idx < swHoldSamples_.size() && swHoldSamples_[idx] > 0) {
                swPendingUp_[idx] = true;
                return;
            }
            for (int b = 0; b < kNumRomBoards; ++b) {
                boards_[static_cast<size_t>(b)]->setSwitchDown(static_cast<PanelSwitch>(c.a), false);
                wakeRomBoard(b);
            }
            return;
        }
        if (c.type == CmdType::SwitchPress) {
            if (useRom) {
                for (int b = 0; b < kNumRomBoards; ++b) {
                    boards_[static_cast<size_t>(b)]->pressSwitch(static_cast<PanelSwitch>(c.a), 50);
                    wakeRomBoard(b);
                }
                return;
            }
            const auto sw = static_cast<PanelSwitch>(c.a);
            if (sw == PanelSwitch::Inc || sw == PanelSwitch::ParamRight)
                pendingStandaloneStep_.fetch_add(1, std::memory_order_relaxed);
            else if (sw == PanelSwitch::Dec || sw == PanelSwitch::ParamLeft)
                pendingStandaloneStep_.fetch_sub(1, std::memory_order_relaxed);
            return;
        }
        if (c.type == CmdType::ParamChange) {
            if (useRom) {
                romBroadcastParam(c.a, c.b, c.c);
                return;
            }
            standalone_.applyParamChange(c.a, c.b, c.c);
            return;
        }
        if (c.type == CmdType::EffectChange) {
            if (useRom) {
                romBroadcastParam(c.a, c.b, c.c);
                return;
            }
            standalone_.applyEffectParamChange(c.b, c.c);
            return;
        }
        if (c.type == CmdType::Panic) {
            clearHeldNotes();
            chordReleaseSamples_.store(0, std::memory_order_relaxed);
            pitchBendNow_.store(8192, std::memory_order_relaxed);
            modWheelNow_.store(0, std::memory_order_relaxed);
            if (useRom) {
                clearRomVoiceRouting();
                // The firmware ignores CC 121 and keeps pedal-held notes through CC 123.
                romBroadcastCc(ch, 64, 0);
                romBroadcastCc(ch, 121, 0);
                romBroadcastCc(ch, 123, 0);
                romBroadcastCc(ch, 120, 0);
                return;
            }
            standalone_.resetAllControllers();
            standalone_.allSoundOff();
            return;
        }
        if (c.type == CmdType::Chord) {
            for (uint8_t n : chordNotes_) {
                recordHeldNote(n, true);
                if (useRom) romRouteNoteOn(ch, n, 96);
                if (!useRom) standalone_.noteOn(n, 96);
            }
            chordReleaseSamples_.store(static_cast<int>(sampleRate * 0.9), std::memory_order_relaxed);
            return;
        }
        if (c.type == CmdType::StopChord) {
            if (chordReleaseSamples_.exchange(0, std::memory_order_relaxed) <= 0)
                return;
            for (uint8_t n : chordNotes_) {
                recordHeldNote(n, false);
                if (useRom) romRouteNoteOff(ch, n);
                if (!useRom) standalone_.noteOff(n);
            }
        }
    };
    for (int i = 0; i < scope.blockSize1; ++i)
        runOne(cmdBuf_[static_cast<size_t>(scope.startIndex1 + i)]);
    for (int i = 0; i < scope.blockSize2; ++i)
        runOne(cmdBuf_[static_cast<size_t>(scope.startIndex2 + i)]);
}

void OpenAMTX81ZProcessor::processBlockBypassed(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) {
    buffer.clear();
    if (bypassReleaseQueued_)
        return;

    // The host drops note-offs and pedal-ups while bypassed, so release everything on resume.
    bypassReleaseQueued_ = true;
    deferredMidi_.clear();
    for (int ch = 1; ch <= 16; ++ch) {
        deferredMidi_.addEvent(juce::MidiMessage::controllerEvent(ch, 64, 0), 0);
        deferredMidi_.addEvent(juce::MidiMessage::allNotesOff(ch), 0);
    }
}

void OpenAMTX81ZProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) {
    juce::ScopedNoDenormals noDenormals;
    bypassReleaseQueued_ = false;
    const int numSamples = buffer.getNumSamples();
    const int numCh = buffer.getNumChannels();
    if (numSamples <= 0 || numCh <= 0) {
        midiMessages.clear();
        return;
    }

    std::optional<juce::SpinLock::ScopedTryLockType> guard(std::in_place, engineLock_);
    int retry = 0;
    while (!guard->isLocked() && retry < 8) {
        int spin = 0;
        while (spin < 64) {
#if defined(_M_X64) || defined(_M_IX86) || defined(__x86_64__) || defined(__i386__)
            _mm_pause();
#elif defined(__aarch64__)
            __asm__ __volatile__("yield" ::: "memory");
#endif
            ++spin;
        }
        guard.emplace(engineLock_);
        ++retry;
    }
    if (!guard->isLocked()) {
        // A message-thread call holds the engine: keep this block's MIDI so its note-offs still arrive.
        for (const auto meta : midiMessages)
            deferredMidi_.addEvent(meta.data, meta.numBytes, 0);
        buffer.clear();
        midiMessages.clear();
        return;
    }
    if (!deferredMidi_.isEmpty()) {
        deferredMidi_.addEvents(midiMessages, 0, -1, 0);
        midiMessages.swapWith(deferredMidi_);
        deferredMidi_.clear();
    }

    const auto t0 = std::chrono::steady_clock::now();
    const auto rt = rtSettings_.read();
    const bool useRom = romLoaded_.load(std::memory_order_relaxed);
    const uint8_t ch = useRom ? boards_[0]->midiTxChannelForSysex() : 0u;
    for (auto& b : boards_)
        b->setTurboMidi(rt.turboMidi);

    float width = 1.0f;
    auto syncCcParams = [&]() {
        if (!suppressingParamCb_.load(std::memory_order_acquire)) {
            uint8_t curOpMask = 0;
            bool hasOpMask = false;
            for (auto& b : dtCcBindings_) {
                const int v = std::clamp(static_cast<int>(std::lround(MidiCcMapping::valueForEntry(b.entry))), 0, 127);
                if (b.isOpEnable) {
                    hasOpMask = true;
                    if (v > 0) curOpMask |= b.opBit;
                    b.lastVal = v;
                    continue;
                }
                if (v == b.lastVal)
                    continue;
                b.lastVal = v;
                if (useRom) {
                    romBroadcastParam(b.group, b.param, static_cast<uint8_t>(v));
                    continue;
                }
                if (b.isEffect) {
                    standalone_.applyEffectParamChange(b.param, static_cast<uint8_t>(v));
                    continue;
                }
                standalone_.applyParamChange(b.group, b.param, static_cast<uint8_t>(v));
            }
            if (hasOpMask && curOpMask != lastOpEnableMask_) {
                lastOpEnableMask_ = curOpMask;
                if (useRom)
                    romBroadcastParam(0x12, 93, curOpMask);
                if (!useRom)
                    standalone_.applyParamChange(0x12, 93, curOpMask);
            }
        }
        width = std::clamp(MidiCcMapping::valueForEntry(ccStereoWidth_), 0.0f, 2.0f);
        const bool dacOn = MidiCcMapping::valueForEntry(ccYm3012Dac_) >= 0.5f;
        for (auto& b : boards_)
            b->synth().setAuthenticDac(dacOn);
        standalone_.setAuthenticDac(dacOn);
        limiter_.setMasterVolumeDb(MidiCcMapping::valueForEntry(ccMasterVol_));
        limiter_.setCeilingDb(rt.limiterCeilingDb);
        const int limMode = static_cast<int>(std::lround(MidiCcMapping::valueForEntry(ccLimiterMode_)));
        limiter_.setMode(suite::SafetyLimiter::effectiveMode(limMode, rt.zeroLatencyMode));
    };

    const auto dispatchMidi = [&](const juce::MidiMessage& msg) {
        const uint8_t* raw = msg.getRawData();
        const int sz = msg.getRawDataSize();
        if (sz <= 0)
            return;
        if (msg.isSysEx()) {
            if (useRom) romBroadcastMidi(raw, static_cast<size_t>(sz));
            if (!useRom) standalone_.handleMidiMessage(raw, static_cast<size_t>(sz));
            return;
        }
        if (rt.midiChannelFilter > 0 && msg.getChannel() != rt.midiChannelFilter)
            return;

        if (msg.isController()) {
            const int cc = msg.getControllerNumber();
            const int val = msg.getControllerValue();
            if (cc == 121) {
                midiCc_.clearPerformance();
                syncCcParams();
                pitchBendNow_.store(8192, std::memory_order_relaxed);
                modWheelNow_.store(0, std::memory_order_relaxed);
            }
            if (cc != 120 && cc != 121 && cc != 123) {
                if (midiCc_.applyCc(cc, val)) {
                    syncCcParams();
                    return;
                }
                if (cc == 1)
                    modWheelNow_.store(val, std::memory_order_relaxed);
            }
            const auto channel = static_cast<uint8_t>(msg.getChannel() - 1);
            if (cc == 64) {
                const uint8_t effVal = static_cast<uint8_t>(rt.sustainInverted ? (127 - val) : val);
                if (useRom) {
                    const uint8_t c = channel & 0x0Fu;
                    const bool down = (effVal & 0x7Fu) >= 64u;
                    const bool omni = boards_[0]->midiRcvChannel() >= 16u;
                    romBroadcastCc(c, 64u, effVal & 0x7Fu);
                    const int cBegin = omni ? 0 : static_cast<int>(c);
                    const int cEnd = omni ? 16 : static_cast<int>(c) + 1;
                    for (int mc = cBegin; mc < cEnd; ++mc) {
                        romSustainDown_[static_cast<size_t>(mc)] = down;
                        if (down)
                            continue;
                        for (int n = 0; n < 128; ++n) {
                            auto& st = romNoteState_[static_cast<size_t>(mc)][static_cast<size_t>(n)];
                            auto& own = romNoteBoard_[static_cast<size_t>(mc)][static_cast<size_t>(n)];
                            if (st != 2)
                                continue;
                            if (own >= 0 && own < kNumRomBoards) {
                                if (romBoardSustained_[static_cast<size_t>(own)] > 0)
                                    --romBoardSustained_[static_cast<size_t>(own)];
                                wakeRomBoard(own);
                            }
                            st = 0;
                            own = -1;
                        }
                    }
                    return;
                }
                const uint8_t sustainMsg[3] = {raw[0], 64u, effVal};
                standalone_.handleMidiMessage(sustainMsg, 3);
                return;
            }
            // The firmware ignores CC 120 and 121: send the pedal-up both imply, and All Notes Off for 120.
            if (useRom && (cc == 120 || cc == 121))
                romBroadcastCc(channel, 64, 0);
            if (useRom && cc == 120)
                romBroadcastCc(channel, 123, 0);
            if (useRom && (cc == 120 || cc == 121 || cc == 123)) {
                const uint8_t c = channel & 0x0Fu;
                const bool omni = boards_[0]->midiRcvChannel() >= 16u;
                const int cBegin = omni ? 0 : static_cast<int>(c);
                const int cEnd = omni ? 16 : static_cast<int>(c) + 1;
                for (int mc = cBegin; mc < cEnd; ++mc) {
                    if (cc == 120 || cc == 121)
                        romSustainDown_[static_cast<size_t>(mc)] = false;
                    for (int n = 0; n < 128; ++n) {
                        auto& st = romNoteState_[static_cast<size_t>(mc)][static_cast<size_t>(n)];
                        auto& own = romNoteBoard_[static_cast<size_t>(mc)][static_cast<size_t>(n)];
                        if (st == 0 || own < 0 || own >= kNumRomBoards)
                            continue;
                        const auto b = static_cast<size_t>(own);
                        if (cc == 121) {
                            if (st == 2) {
                                if (romBoardSustained_[b] > 0) --romBoardSustained_[b];
                                st = 0;
                                own = -1;
                            }
                            continue;
                        }
                        if (cc == 123 && romSustainDown_[static_cast<size_t>(mc)]) {
                            if (st == 1) {
                                if (romBoardHeld_[b] > 0) --romBoardHeld_[b];
                                ++romBoardSustained_[b];
                                st = 2;
                            }
                            continue;
                        }
                        if (st == 1 && romBoardHeld_[b] > 0) --romBoardHeld_[b];
                        if (st == 2 && romBoardSustained_[b] > 0) --romBoardSustained_[b];
                        st = 0;
                        own = -1;
                    }
                }
            }
            if (useRom) romBroadcastMidi(raw, static_cast<size_t>(sz));
            if (!useRom) standalone_.handleMidiMessage(raw, static_cast<size_t>(sz));
            return;
        }
        if (msg.isProgramChange()) {
            if (rt.ignoreProgramChange)
                return;
            midiCc_.clearPerformance();
            if (useRom) romBroadcastMidi(raw, static_cast<size_t>(sz));
            else pendingStandalonePc_.store(std::clamp(msg.getProgramChangeNumber(), 0, 127), std::memory_order_relaxed);
            return;
        }
        if (msg.isPitchWheel()) {
            pitchBendNow_.store(msg.getPitchWheelValue(), std::memory_order_relaxed);
            if (useRom) romBroadcastMidi(raw, static_cast<size_t>(sz));
            if (!useRom) standalone_.handleMidiMessage(raw, static_cast<size_t>(sz));
            return;
        }
        if (msg.isNoteOn()) {
            const int note = suite::applyScaleLock(msg.getNoteNumber(), rt.scaleLockRoot,
                                                   static_cast<suite::ScaleLockType>(rt.scaleLockType));
            const uint8_t vel = static_cast<uint8_t>(suite::shapeVelocity127(msg.getVelocity(), rt.velocityCurve));
            recordHeldNote(static_cast<uint8_t>(note & 0x7F), true);
            if (useRom) {
                romRouteNoteOn(static_cast<uint8_t>(raw[0] & 0x0Fu), static_cast<uint8_t>(note & 0x7F), vel);
                return;
            }
            const uint8_t shaped[3] = {raw[0], static_cast<uint8_t>(note & 0x7F), vel};
            standalone_.handleMidiMessage(shaped, 3);
            return;
        }
        if (msg.isNoteOff()) {
            const int note = suite::applyScaleLock(msg.getNoteNumber(), rt.scaleLockRoot,
                                                   static_cast<suite::ScaleLockType>(rt.scaleLockType));
            recordHeldNote(static_cast<uint8_t>(note & 0x7F), false);
            if (useRom) {
                romRouteNoteOff(static_cast<uint8_t>(raw[0] & 0x0Fu), static_cast<uint8_t>(note & 0x7F));
                return;
            }
            const uint8_t shaped[3] = {raw[0], static_cast<uint8_t>(note & 0x7F), raw[2]};
            standalone_.handleMidiMessage(shaped, 3);
            return;
        }
        if (msg.isChannelPressure()) {
            const uint8_t shapedVal = static_cast<uint8_t>(suite::shapeVelocity127(msg.getChannelPressureValue(), rt.aftertouchCurve));
            const uint8_t atMsg[2] = {raw[0], shapedVal};
            if (useRom) romBroadcastMidi(atMsg, 2);
            if (!useRom) standalone_.handleMidiMessage(atMsg, 2);
            return;
        }
        if (useRom) romBroadcastMidi(raw, static_cast<size_t>(sz));
        if (!useRom) standalone_.handleMidiMessage(raw, static_cast<size_t>(sz));
    };

    drainCmdsOnAudioThread(sampleRate_);
    syncCcParams();

    const int chordRem = chordReleaseSamples_.load(std::memory_order_relaxed);
    if (chordRem > 0) {
        if (chordRem <= numSamples) {
            chordReleaseSamples_.store(0, std::memory_order_relaxed);
            for (uint8_t n : chordNotes_) {
                recordHeldNote(n, false);
                if (useRom) romRouteNoteOff(ch, n);
                if (!useRom) standalone_.noteOff(n);
            }
        }
        if (chordRem > numSamples)
            chordReleaseSamples_.store(chordRem - numSamples, std::memory_order_relaxed);
    }

    const int chunkMax = static_cast<int>(scratchL_.size());
    float* outL = buffer.getWritePointer(0);
    float* outR = (numCh > 1) ? buffer.getWritePointer(1) : outL;
    if (chunkMax <= 0) {
        for (const auto meta : midiMessages)
            dispatchMidi(meta.getMessage());
        midiMessages.clear();
        buffer.clear();
        return;
    }

    double bpm = 120.0;
    if (auto* ph = getPlayHead()) {
        if (const auto pos = ph->getPosition()) {
            if (pos->getBpm().hasValue())
                bpm = std::max(20.0, *pos->getBpm());
        }
    }

    // Send each MIDI event when the render reaches its sample position.
    auto nextEvent = midiMessages.cbegin();
    int offset = 0;
    while (offset < numSamples) {
        for (; nextEvent != midiMessages.cend() && (*nextEvent).samplePosition <= offset; ++nextEvent)
            dispatchMidi((*nextEvent).getMessage());
        const int end = nextEvent != midiMessages.cend() ? std::min((*nextEvent).samplePosition, numSamples) : numSamples;
        const int n = std::min(end - offset, chunkMax);
        float* sl = scratchL_.data();
        float* sr = scratchR_.data();
        if (useRom) {
            boards_[0]->processAudio(sl, sr, n, sampleRate_);
            for (int b = 1; b < kNumRomBoards; ++b) {
                const auto bi = static_cast<size_t>(b);
                const bool busy = romBoardHeld_[bi] > 0
                               || romBoardSustained_[bi] > 0
                               || romBoardWakeSamples_[bi] > 0
                               || boards_[bi]->synth().activeChannelMask() != 0u
                               || boards_[bi]->hasPendingWork();
                if (!busy)
                    continue;
                boards_[bi]->processAudio(boardScratchL_.data(), boardScratchR_.data(), n, sampleRate_);
                for (int i = 0; i < n; ++i) {
                    sl[i] += boardScratchL_[static_cast<size_t>(i)];
                    sr[i] += boardScratchR_[static_cast<size_t>(i)];
                }
                const bool sounding = boards_[bi]->synth().activeChannelMask() != 0u;
                if (sounding)
                    romBoardWakeSamples_[bi] = std::max(romBoardWakeSamples_[bi], 32);
                if (!sounding && romBoardHeld_[bi] == 0 && romBoardSustained_[bi] == 0 && !boards_[bi]->hasPendingWork())
                    romBoardWakeSamples_[bi] = std::max(0, romBoardWakeSamples_[bi] - n);
            }
        }
        if (!useRom) standalone_.processAudio(sl, sr, n, sampleRate_);

        // Modest headroom gain matching reference OpenAM FM plugins (limiter prevents clipping).
        constexpr float kGain = 1.65f;
        for (int i = 0; i < n; ++i) {
            const float l = dcL_.process(sl[i]) * kGain;
            const float r = dcR_.process(sr[i]) * kGain;
            const float mid = 0.5f * (l + r);
            const float side = 0.5f * (l - r) * width;
            sl[i] = mid + side;
            sr[i] = mid - side;
        }
        postFx_.process(sl, sr, n, rt.postFx, bpm);
        limiter_.process(sl, sr, n);
        auto& bridge = suite::StandaloneAudioBridge::instance();
        bridge.mixMetronomeIfEnabled(sl, sr, n, sampleRate_);
        const float* tapPtrs[2] = {sl, sr};
        bridge.tapAudioBlock(tapPtrs, 2, n);

        if (numCh == 1) {
            for (int i = 0; i < n; ++i)
                outL[offset + i] = 0.5f * (sl[i] + sr[i]);
        }
        if (numCh >= 2) {
            std::memcpy(outL + offset, sl, static_cast<size_t>(n) * sizeof(float));
            std::memcpy(outR + offset, sr, static_cast<size_t>(n) * sizeof(float));
        }
        offset += n;
    }
    for (; nextEvent != midiMessages.cend(); ++nextEvent)
        dispatchMidi((*nextEvent).getMessage());
    midiMessages.clear();

    if (useRom) {
        for (size_t i = 0; i < swHoldSamples_.size(); ++i) {
            if (swHoldSamples_[i] <= 0) continue;
            swHoldSamples_[i] -= numSamples;
            if (swHoldSamples_[i] > 0) continue;
            swHoldSamples_[i] = 0;
            if (!swPendingUp_[i]) continue;
            swPendingUp_[i] = false;
            for (int b = 0; b < kNumRomBoards; ++b) {
                boards_[static_cast<size_t>(b)]->setSwitchDown(static_cast<PanelSwitch>(i), false);
                wakeRomBoard(b);
            }
        }
    }

    const auto t1 = std::chrono::steady_clock::now();
    const double elapsedUs = std::chrono::duration<double, std::micro>(t1 - t0).count();
    const double blockUs = (static_cast<double>(numSamples) / sampleRate_) * 1e6;
    const float cpu = static_cast<float>(std::clamp((elapsedUs / std::max(1.0, blockUs)) * 100.0, 0.0, 100.0));
    publishAudioSnapshot(limiter_.peakL(), limiter_.peakR(), cpu, outL, numSamples);
}

void OpenAMTX81ZProcessor::publishAudioSnapshot(float peakL, float peakR, float cpuPct,
                                                const float* scopeL, int numSamples) {
    peakL_.store(peakL, std::memory_order_relaxed);
    peakR_.store(peakR, std::memory_order_relaxed);
    const float prevCpu = cpuPct_.load(std::memory_order_relaxed);
    cpuPct_.store(prevCpu * 0.85f + cpuPct * 0.15f, std::memory_order_relaxed);

    const bool useRom = romLoaded_.load(std::memory_order_relaxed);
    if (useRom) {
        ledMask_.store(boards_[0]->ledMask(), std::memory_order_relaxed);
        uint32_t mask = 0;
        for (uint32_t b = 0; b < static_cast<uint32_t>(kNumRomBoards); ++b) {
            mask |= static_cast<uint32_t>(boards_[b]->synth().activeChannelMask()) << (b * 8u);
            for (uint32_t ch = 0; ch < 8u; ++ch)
                voiceLevels_[b * 8u + ch].store(boards_[b]->synth().channelLevel(ch), std::memory_order_relaxed);
        }
        voiceMask_.store(mask, std::memory_order_relaxed);
        sysexEnabled_.store(boards_[0]->sysexEnabled(), std::memory_order_relaxed);
        midiRcvCh_.store(boards_[0]->midiRcvChannel(), std::memory_order_relaxed);
        mode_.store(boards_[0]->currentMode(), std::memory_order_relaxed);
    }
    if (!useRom) {
        ledMask_.store(0x04u, std::memory_order_relaxed);
        voiceMask_.store(standalone_.activeChannelMask(), std::memory_order_relaxed);
        for (uint32_t i = 0; i < static_cast<uint32_t>(kTotalVoices); ++i)
            voiceLevels_[i].store(standalone_.channelLevel(i), std::memory_order_relaxed);
        sysexEnabled_.store(true, std::memory_order_relaxed);
        midiRcvCh_.store(0x10u, std::memory_order_relaxed);
        mode_.store(2u, std::memory_order_relaxed);
    }

    if (!freezeScope_.load(std::memory_order_relaxed) && scopeL != nullptr && numSamples > 0) {
        const int stride = std::max(1, numSamples / 32);
        for (int i = 0; i < numSamples; i += stride) {
            scopeBuf_[static_cast<size_t>(scopeWritePos_)] = std::clamp(scopeL[i], -1.0f, 1.0f);
            scopeWritePos_ = (scopeWritePos_ + 1) & 127;
        }
    }

    const juce::SpinLock::ScopedTryLockType sg(snapLock_);
    if (!sg.isLocked())
        return;
    cachedLcd_ = useRom ? boards_[0]->lcd().snapshot() : standalone_.lcdSnapshot();
    cachedVoice_ = useRom ? boards_[0]->readVoiceEditBuffer() : standalone_.currentVoice();
    cachedEffects_ = useRom ? boards_[0]->readEffectSettings() : standalone_.currentEffects();
}

// Host automation and mapped CCs change the limiter mode on the audio thread.
void OpenAMTX81ZProcessor::timerCallback() {
    const int limMode = static_cast<int>(std::lround(MidiCcMapping::valueForEntry(ccLimiterMode_)));
    setLatencySamples(suite::SafetyLimiter::latencyForMode(
        suite::SafetyLimiter::effectiveMode(limMode, extSettings_.rt.zeroLatencyMode)));
}

void OpenAMTX81ZProcessor::parameterChanged(const juce::String& paramId, float newValue) {
    if (suppressingParamCb_.load(std::memory_order_relaxed))
        return;
    if (paramId == "master_vol") {
        extSettings_.rt.masterVolumeDb = newValue;
        return;
    }
    if (paramId == "limiter_mode") {
        extSettings_.rt.limiterMode = static_cast<int>(std::lround(newValue));
        return;
    }
    if (paramId == "ym3012_dac") {
        extSettings_.rt.authenticDac = newValue >= 0.5f;
        return;
    }
    if (paramId == "stereo_width") {
        extSettings_.rt.postFx.stereoWidth = newValue;
        return;
    }

    const uint8_t iv = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(newValue)), 0, 127));
    for (const auto& def : kDt81zControls) {
        if (def.idStem == nullptr || def.idStem[0] == '\0')
            continue;
        if (isPerOpTarget(def.target)) {
            for (int op = 1; op <= 4; ++op) {
                if (paramId == juce::String(dtParamId(def, op))) {
                    const int wire = opNumToWireSlot(op);
                    if (def.target == DtTarget::OpVced)
                        sendDtParamSysex(0x12, static_cast<uint8_t>(wire * 13 + def.paramIndex), iv);
                    if (def.target == DtTarget::OpAced)
                        sendDtParamSysex(0x13, static_cast<uint8_t>(wire * 5 + def.paramIndex), iv);
                    return;
                }
            }
            continue;
        }
        if (paramId != def.idStem)
            continue;
        if (def.target == DtTarget::GlobalVced) { sendDtParamSysex(0x12, def.paramIndex, iv); return; }
        if (def.target == DtTarget::GlobalAced) { sendDtParamSysex(0x13, def.paramIndex, iv); return; }
        if (def.target == DtTarget::GlobalEfeds) { sendDtParamSysex(0x10, def.paramIndex, iv, true); return; }
        if (def.target == DtTarget::OpEnable) {
            uint8_t mask = 0;
            for (int o = 0; o < 4; ++o) {
                const auto* raw = apvts_.getRawParameterValue("op_on_" + juce::String(o + 1));
                if (raw != nullptr && raw->load() >= 0.5f)
                    mask |= static_cast<uint8_t>(1u << (3 - o));
            }
            sendDtParamSysex(0x12, 93, mask);
            return;
        }
    }
}

void OpenAMTX81ZProcessor::syncApvtsFromVoice(const VoicePatch& v, const EffectSettings& e) {
    suppressingParamCb_.store(true, std::memory_order_release);
    for (const auto& def : kDt81zControls) {
        if (def.idStem == nullptr || def.idStem[0] == '\0')
            continue;
        const int ops = isPerOpTarget(def.target) ? 4 : 1;
        for (int op = 1; op <= ops; ++op) {
            const std::string id = dtParamId(def, op);
            if (midiCc_.isLocked(id))
                continue;
            if (auto* p = apvts_.getParameter(id)) {
                const float val = static_cast<float>(getVoiceControlValue(v, e, def, op));
                p->setValueNotifyingHost(p->convertTo0to1(val));
            }
        }
    }
    {
        const juce::SpinLock::ScopedLockType guard(engineLock_);
        lastSyncedVoiceHash_ = hashVoice(v);
        lastOpEnableMask_ = v.opEnableMask & 0x0Fu;
        for (auto& b : dtCcBindings_)
            b.lastVal = static_cast<int>(std::lround(MidiCcMapping::valueForEntry(b.entry)));
    }
    suppressingParamCb_.store(false, std::memory_order_release);
}

void OpenAMTX81ZProcessor::loadBundledPresets() {
    banks_.clear();
    struct Bundled { const char* id; const char* name; const char* data; int size; };
    const Bundled list[] = {
        {"alan_m_a",    "Alan M Bank A",      BinaryData::Alan_M_TX81Z_Bank_A_syx,    BinaryData::Alan_M_TX81Z_Bank_A_syxSize},
        {"tx81z_int",   "TX81Z Internal (I)", BinaryData::tx81z_factory_internal_syx, BinaryData::tx81z_factory_internal_syxSize},
        {"tx81z_a",     "TX81Z Bank A",       BinaryData::tx81z_factory_bank_a_syx,   BinaryData::tx81z_factory_bank_a_syxSize},
        {"tx81z_b",     "TX81Z Bank B",       BinaryData::tx81z_factory_bank_b_syx,   BinaryData::tx81z_factory_bank_b_syxSize},
        {"tx81z_c",     "TX81Z Bank C",       BinaryData::tx81z_factory_bank_c_syx,   BinaryData::tx81z_factory_bank_c_syxSize},
        {"tx81z_d",     "TX81Z Bank D",       BinaryData::tx81z_factory_bank_d_syx,   BinaryData::tx81z_factory_bank_d_syxSize},
        {"dx7_rom1a",   "DX7 ROM1A (4-OP)",   BinaryData::tx81z_dx7_rom1a_4op_syx,    BinaryData::tx81z_dx7_rom1a_4op_syxSize},
        {"dx7_rom1b",   "DX7 ROM1B (4-OP)",   BinaryData::tx81z_dx7_rom1b_4op_syx,    BinaryData::tx81z_dx7_rom1b_4op_syxSize},
        {"dx7_rom2a",   "DX7 ROM2A (4-OP)",   BinaryData::tx81z_dx7_rom2a_4op_syx,    BinaryData::tx81z_dx7_rom2a_4op_syxSize},
        {"dx7_rom2b",   "DX7 ROM2B (4-OP)",   BinaryData::tx81z_dx7_rom2b_4op_syx,    BinaryData::tx81z_dx7_rom2b_4op_syxSize},
    };
    for (const auto& b : list) {
        const auto parsed = parseTx81zSysex(reinterpret_cast<const uint8_t*>(b.data), static_cast<size_t>(b.size));
        VoiceBank vb;
        vb.id = b.id;
        vb.name = b.name;
        vb.readOnly = true;
        vb.voices = parsed.voices;
        banks_.push_back(std::move(vb));
    }

    const auto perfsParsed = parseTx81zSysex(
        reinterpret_cast<const uint8_t*>(BinaryData::tx81z_factory_perfs_syx),
        static_cast<size_t>(BinaryData::tx81z_factory_perfs_syxSize));
    for (size_t i = 0; i < std::min<size_t>(24, perfsParsed.perfs.size()); ++i)
        cachedPerfs_[i] = perfsParsed.perfs[i];

    // User and external .syx / .zip banks are scanned in rebuildPatchManagerBanks().
}

void OpenAMTX81ZProcessor::rebuildPatchManagerBanks() {
    const std::string prevBankId = (currentBankIdx_ >= 0 && currentBankIdx_ < static_cast<int>(banks_.size()))
        ? banks_[static_cast<size_t>(currentBankIdx_)].id
        : std::string();
    banks_.erase(std::remove_if(banks_.begin(), banks_.end(), [](const VoiceBank& vb) {
                     return vb.id.rfind("user_", 0) == 0 || vb.id.rfind("ext_", 0) == 0;
                 }),
                 banks_.end());

    std::map<std::string, juce::File> bankPaths;
    auto loadBankFile = [&](const juce::File& f, const juce::String& baseBankId, const juce::String& bankName, bool readOnly) {
        juce::MemoryBlock mb;
        if (!f.loadFileAsData(mb) || mb.getSize() == 0)
            return;
        const auto* raw = static_cast<const uint8_t*>(mb.getData());
        const size_t len = mb.getSize();
        auto parsed = parseTx81zSysex(raw, len);
        std::vector<VoicePatch> voices = std::move(parsed.voices);
        juce::String label = bankName;
        if (voices.empty()) {
            if (!parseAndConvertDx7Bank(raw, len, voices) || voices.empty())
                return;
            label += " (4-OP)";
        }
        juce::String uniqueId = baseBankId;
        for (int suffix = 2; bankPaths.find(uniqueId.toStdString()) != bankPaths.end(); ++suffix)
            uniqueId = baseBankId + "_" + juce::String(suffix);
        VoiceBank vb;
        vb.id = uniqueId.toStdString();
        vb.name = label.toStdString();
        vb.readOnly = readOnly;
        vb.voices = std::move(voices);
        bankPaths[vb.id] = f;
        banks_.push_back(std::move(vb));
    };

    const auto udir = userBanksFolder();
    if (udir.isDirectory()) {
        for (const auto& f : suite::PatchBankManager::collectPatchFiles(
                 udir, ".syx", patchManager_.zipCacheDirectory(), true)) {
            const auto stem = f.getFileNameWithoutExtension();
            loadBankFile(f, "user_" + stem, "User: " + stem, false);
        }
    }
    for (const auto& src : patchManager_.externalSources()) {
        if (!src.enabled) continue;
        const juce::File target(src.path);
        if (!target.exists()) continue;
        const auto files = suite::PatchBankManager::collectPatchFiles(
            target, ".syx", patchManager_.zipCacheDirectory(), true);
        for (size_t i = 0; i < files.size(); ++i) {
            const auto& f = files[i];
            const auto id = "ext_" + src.id + "_" + juce::String(static_cast<int>(i));
            loadBankFile(f, id, f.getFileNameWithoutExtension(), true);
        }
    }

    if (!prevBankId.empty()) {
        const auto it = std::find_if(banks_.begin(), banks_.end(),
                                     [&](const VoiceBank& vb) { return vb.id == prevBankId; });
        if (it != banks_.end())
            currentBankIdx_ = static_cast<int>(it - banks_.begin());
    }
    if (!banks_.empty())
        currentBankIdx_ = std::clamp(currentBankIdx_, 0, static_cast<int>(banks_.size()) - 1);

    std::vector<suite::BankRecord> recs;
    const bool useRom = romLoaded_.load(std::memory_order_relaxed);
    for (size_t bi = 0; bi < banks_.size(); ++bi) {
        const auto& vb = banks_[bi];
        suite::BankRecord br;
        br.id = vb.id;
        br.name = vb.name;
        const bool isHwRomBank = useRom && bi >= 1 && bi <= 5;
        br.kind = vb.readOnly
            ? (isHwRomBank ? suite::BankKind::HardwareRom : suite::BankKind::Factory)
            : suite::BankKind::User;
        br.readOnly = vb.readOnly;
        br.originalIndex = static_cast<int>(bi);
        if (const auto pit = bankPaths.find(vb.id); pit != bankPaths.end())
            br.folderPath = pit->second;
        for (size_t si = 0; si < vb.voices.size(); ++si) {
            suite::PatchRecord pr;
            pr.bankId = br.id;
            pr.bankIndex = static_cast<int>(bi);
            pr.slotIndex = static_cast<int>(si);
            pr.uri = br.id + "::" + juce::String(static_cast<int>(si));
            pr.name = juce::String(vb.voices[si].name()).trimEnd();
            if (pr.name.isEmpty())
                pr.name = "INIT VOICE";
            pr.stdCategory = suite::mapNativeCategoryToStandard({}, pr.name);
            pr.contentHash = hashVoice(vb.voices[si]);
            pr.readOnly = vb.readOnly;
            if (br.folderPath != juce::File())
                pr.sourceFile = br.folderPath;
            br.patches.push_back(std::move(pr));
        }
        recs.push_back(std::move(br));
    }
    patchManager_.setBanks(std::move(recs));
}

bool OpenAMTX81ZProcessor::loadRomBytes(const uint8_t* data, size_t len, const juce::String& label, juce::String& outMsg) {
    const RomMatch match = identifyTx81zRom(data, len);
    if (!match.valid) {
        outMsg = "Not a valid 64 KB TX81Z firmware ROM.";
        return false;
    }
    {
        const juce::SpinLock::ScopedLockType guard(engineLock_);
        for (auto& b : boards_) {
            b->loadRom(data, len);
            b->initializeFactorySram();
            b->setTurboMidi(extSettings_.rt.turboMidi);
            b->powerOn(DiagBoot::None);
            b->finishBootGreeting();
        }
        clearRomVoiceRouting();
        if (currentBankIdx_ >= 0 && currentBankIdx_ < static_cast<int>(banks_.size())) {
            const auto& vb = banks_[static_cast<size_t>(currentBankIdx_)];
            const bool isHwBank = (currentBankIdx_ >= 1 && currentBankIdx_ <= 5 && currentSlotIdx_ < 32);
            if (!isHwBank && currentSlotIdx_ >= 0 && currentSlotIdx_ < static_cast<int>(vb.voices.size()))
                romLoadVoice(vb.voices[static_cast<size_t>(currentSlotIdx_)]);
        }
        romLoaded_.store(true, std::memory_order_relaxed);
    }
    {
        const juce::SpinLock::ScopedLockType sg(snapLock_);
        romVersion_ = match.version;
        romPath_ = label.toStdString();
        romSha256_ = match.sha256;
        romCrcHex_ = formatHex32(match.crc32).toStdString();
        cachedLcd_ = boards_[0]->lcd().snapshot();
        cachedVoice_ = boards_[0]->readVoiceEditBuffer();
        cachedEffects_ = boards_[0]->readEffectSettings();
        for (size_t i = 0; i < 24; ++i)
            cachedPerfs_[i] = unpackPmem76(boards_[0]->saveSram().data() + (0x6E45 - 0x6000) + i * kPmemPerfSize);
    }
    syncApvtsFromVoice(cachedVoice_, cachedEffects_);
    rebuildPatchManagerBanks();
    outMsg = "Loaded " + juce::String(match.version);
    lastSession_.markDirty();
    return true;
}

bool OpenAMTX81ZProcessor::loadRomFile(const juce::File& file, juce::String& outMsg) {
    if (!file.existsAsFile()) {
        outMsg = "File does not exist.";
        return false;
    }
    const auto ext = file.getFileExtension().toLowerCase();
    if (ext == ".zip") {
        juce::ZipFile zip(file);
        for (int i = 0; i < zip.getNumEntries(); ++i) {
            const auto* entry = zip.getEntry(i);
            if (entry == nullptr || entry->uncompressedSize != static_cast<int64_t>(kRomSize))
                continue;
            std::unique_ptr<juce::InputStream> stream(zip.createStreamForEntry(i));
            if (stream == nullptr)
                continue;
            juce::MemoryBlock mb;
            stream->readIntoMemoryBlock(mb, static_cast<int>(kRomSize));
            if (mb.getSize() == kRomSize
                && loadRomBytes(static_cast<const uint8_t*>(mb.getData()), kRomSize, file.getFullPathName(), outMsg))
                return true;
        }
        outMsg = "No valid 64 KB TX81Z ROM found inside ZIP.";
        return false;
    }
    if (file.getSize() != static_cast<int64_t>(kRomSize)) {
        outMsg = "Expected 65,536-byte 27C512 TX81Z ROM.";
        return false;
    }
    juce::MemoryBlock mb;
    if (!file.loadFileAsData(mb)) {
        outMsg = "Could not read ROM file.";
        return false;
    }
    return loadRomBytes(static_cast<const uint8_t*>(mb.getData()), mb.getSize(), file.getFullPathName(), outMsg);
}

bool OpenAMTX81ZProcessor::autoDiscoverAndLoadRom() {
    const auto docs = juce::File::getSpecialLocation(juce::File::userDocumentsDirectory);
    const auto exeDir = juce::File::getSpecialLocation(juce::File::currentExecutableFile).getParentDirectory();
    const auto home = juce::File::getSpecialLocation(juce::File::userHomeDirectory);
    const juce::File dirs[] = {
        docs.getChildFile("OpenAM-TX81Z").getChildFile("ROMs"),
        docs.getChildFile("OpenAM-TX81Z").getChildFile("roms"),
        docs.getChildFile("Alan Marcero").getChildFile("OpenAM-TX81Z").getChildFile("ROMs"),
        home.getChildFile("Downloads"),
        exeDir,
    };
    juce::String msg;
    for (const auto& d : dirs) {
        if (!d.isDirectory())
            continue;
        for (const auto& f : d.findChildFiles(juce::File::findFiles, false, "*.bin;*.rom;*.zip")) {
            if (loadRomFile(f, msg))
                return true;
        }
    }
    return false;
}

bool OpenAMTX81ZProcessor::loadSysexOrDx7File(const juce::File& file, juce::String& outMsg) {
    if (!file.existsAsFile()) {
        outMsg = "File does not exist.";
        return false;
    }
    juce::MemoryBlock mb;
    if (!file.loadFileAsData(mb) || mb.getSize() == 0) {
        outMsg = "Could not read file.";
        return false;
    }
    const auto* raw = static_cast<const uint8_t*>(mb.getData());
    const size_t len = mb.getSize();

    auto tx = parseTx81zSysex(raw, len);
    if (!tx.voices.empty()) {
        if (tx.voices.size() == 1) {
            const auto& v = tx.voices[0];
            const juce::SpinLock::ScopedLockType guard(engineLock_);
            if (romLoaded_.load(std::memory_order_relaxed)) romLoadVoice(v);
            if (!romLoaded_.load(std::memory_order_relaxed)) standalone_.loadVoice(v, "U", 0);
            syncApvtsFromVoice(v, cachedEffects_);
            outMsg = "Loaded voice: " + juce::String(v.name()).trimEnd();
            return true;
        }
        VoiceBank vb;
        vb.id = ("imp_" + file.getFileNameWithoutExtension()).toStdString();
        vb.name = file.getFileNameWithoutExtension().toStdString();
        vb.readOnly = false;
        vb.voices = std::move(tx.voices);
        banks_.push_back(std::move(vb));
        rebuildPatchManagerBanks();
        selectBankPatch(banks_.back().id, 0);
        outMsg = "Imported TX81Z bank (" + juce::String(static_cast<int>(banks_.back().voices.size())) + " voices).";
        return true;
    }

    std::vector<VoicePatch> dxVoices;
    if (parseAndConvertDx7Bank(raw, len, dxVoices)) {
        VoiceBank vb;
        vb.id = ("dx7_" + file.getFileNameWithoutExtension()).toStdString();
        vb.name = (file.getFileNameWithoutExtension() + " (4-OP)").toStdString();
        vb.readOnly = false;
        vb.voices = std::move(dxVoices);
        banks_.push_back(std::move(vb));
        rebuildPatchManagerBanks();
        selectBankPatch(banks_.back().id, 0);
        outMsg = "Converted DX7 bank to 4-OP (" + juce::String(static_cast<int>(banks_.back().voices.size())) + " voices).";
        return true;
    }
    outMsg = "Unrecognized SysEx / DX7 bank file.";
    return false;
}

bool OpenAMTX81ZProcessor::exportCurrentVoiceSysex(const juce::File& dest) {
    const auto snap = readUiSnapshot();
    const auto aced = encodeAcedSysex(snap.voice, 0);
    const auto vced = encodeVcedSysex(snap.voice, 0);
    std::vector<uint8_t> out;
    out.insert(out.end(), aced.begin(), aced.end());
    out.insert(out.end(), vced.begin(), vced.end());
    return dest.replaceWithData(out.data(), out.size());
}

void OpenAMTX81ZProcessor::rebootHardware(DiagBoot diag) {
    const juce::SpinLock::ScopedLockType guard(engineLock_);
    clearHeldNotes();
    clearRomVoiceRouting();
    if (!romLoaded_.load(std::memory_order_relaxed)) {
        standalone_.reset();
        return;
    }
    boards_[0]->powerOn(diag);
    if (diag == DiagBoot::None)
        boards_[0]->finishBootGreeting();
    if (diag != DiagBoot::None)
        boards_[0]->runMilliseconds(600.0);
    for (int b = 1; b < kNumRomBoards; ++b) {
        boards_[static_cast<size_t>(b)]->powerOn(DiagBoot::None);
        boards_[static_cast<size_t>(b)]->finishBootGreeting();
    }
}

void OpenAMTX81ZProcessor::initCurrentVoice() {
    pushUndoSnapshot("init");
    const VoicePatch init = makeInitVoice();
    {
        const juce::SpinLock::ScopedLockType guard(engineLock_);
        if (romLoaded_.load(std::memory_order_relaxed)) romLoadVoice(init);
        if (!romLoaded_.load(std::memory_order_relaxed)) standalone_.loadVoice(init, "I", 0);
    }
    {
        const juce::SpinLock::ScopedLockType sg(snapLock_);
        cachedVoice_ = init;
        cachedLcd_ = romLoaded_.load(std::memory_order_relaxed) ? boards_[0]->lcd().snapshot() : standalone_.lcdSnapshot();
    }
    syncApvtsFromVoice(init, cachedEffects_);
    patchDirty_.store(true, std::memory_order_relaxed);
    lastSession_.markDirty();
}

void OpenAMTX81ZProcessor::enableSysexNow() {
    const juce::SpinLock::ScopedLockType guard(engineLock_);
    if (romLoaded_.load(std::memory_order_relaxed)) {
        for (auto& b : boards_)
            b->writeSram(0x756C, 0x01);
    }
    sysexEnabled_.store(true, std::memory_order_relaxed);
}

bool OpenAMTX81ZProcessor::selectBankPatch(const juce::String& bankId, int slotIndex) {
    for (size_t bi = 0; bi < banks_.size(); ++bi) {
        if (banks_[bi].id != bankId.toStdString())
            continue;
        if (slotIndex < 0 || slotIndex >= static_cast<int>(banks_[bi].voices.size()))
            return false;
        currentBankIdx_ = static_cast<int>(bi);
        currentSlotIdx_ = slotIndex;
        const VoicePatch& v = banks_[bi].voices[static_cast<size_t>(slotIndex)];
        {
            const juce::SpinLock::ScopedLockType guard(engineLock_);
            const bool useRom = romLoaded_.load(std::memory_order_relaxed);
            const bool isHwBank = (bi >= 1 && bi <= 5 && slotIndex < 32);
            if (useRom && isHwBank) {
                for (int b = 0; b < kNumRomBoards; ++b) {
                    boards_[static_cast<size_t>(b)]->selectVoiceDirect(static_cast<int>((bi - 1) * 32) + slotIndex);
                    wakeRomBoard(b, 0.5);
                }
            }
            if (useRom && !isHwBank)
                romLoadVoice(v);
            if (!useRom) {
                static constexpr const char* kPrefix[6] = {"U", "I", "A", "B", "C", "D"};
                const std::string tag = (bi < 6) ? kPrefix[bi] : "X";
                standalone_.loadVoice(v, tag, slotIndex);
            }
        }
        {
            const juce::SpinLock::ScopedLockType sg(snapLock_);
            cachedVoice_ = v;
            cachedLcd_ = romLoaded_.load(std::memory_order_relaxed) ? boards_[0]->lcd().snapshot() : standalone_.lcdSnapshot();
        }
        syncApvtsFromVoice(v, cachedEffects_);
        patchDirty_.store(false, std::memory_order_relaxed);
        lastSession_.markDirty();
        return true;
    }
    return false;
}

bool OpenAMTX81ZProcessor::loadPatchRecord(const suite::PatchRecord& rec) {
    return selectBankPatch(rec.bankId, rec.slotIndex);
}

void OpenAMTX81ZProcessor::stepPatch(int delta) {
    if (banks_.empty() || banks_[static_cast<size_t>(currentBankIdx_)].voices.empty())
        return;
    const int n = static_cast<int>(banks_[static_cast<size_t>(currentBankIdx_)].voices.size());
    const int next = (currentSlotIdx_ + delta + n) % n;
    selectBankPatch(banks_[static_cast<size_t>(currentBankIdx_)].id, next);
}

bool OpenAMTX81ZProcessor::saveUserPatch(const juce::String& name, const juce::String& bankId) {
    auto snap = readUiSnapshot();
    snap.voice.setName(name.substring(0, 10).toStdString());
    int userIdx = -1;
    for (size_t i = 0; i < banks_.size(); ++i) {
        if (!banks_[i].readOnly && (bankId.isEmpty() || banks_[i].id == bankId.toStdString())) {
            userIdx = static_cast<int>(i);
            break;
        }
    }
    if (userIdx < 0) {
        for (size_t i = 0; i < banks_.size(); ++i) {
            if (!banks_[i].readOnly) {
                userIdx = static_cast<int>(i);
                break;
            }
        }
    }
    if (userIdx < 0) {
        VoiceBank vb;
        vb.id = "user_default";
        vb.name = "User Bank";
        vb.readOnly = false;
        vb.voices.assign(32, makeInitVoice());
        banks_.push_back(std::move(vb));
        userIdx = static_cast<int>(banks_.size() - 1);
    }
    auto& userBank = banks_[static_cast<size_t>(userIdx)];
    int slot = (currentBankIdx_ == userIdx && currentSlotIdx_ >= 0 && currentSlotIdx_ < static_cast<int>(userBank.voices.size()))
        ? currentSlotIdx_
        : -1;
    if (slot < 0) {
        for (size_t s = 0; s < userBank.voices.size(); ++s) {
            const auto existing = juce::String(userBank.voices[s].name()).trim();
            if (existing.isEmpty() || existing == "INIT VOICE") {
                slot = static_cast<int>(s);
                break;
            }
        }
        if (slot < 0) {
            if (userBank.voices.size() < 32) {
                slot = static_cast<int>(userBank.voices.size());
                userBank.voices.push_back(snap.voice);
            } else {
                slot = 0;
            }
        }
    }
    userBank.voices[static_cast<size_t>(slot)] = snap.voice;
    userBanksFolder().createDirectory();
    const auto syx = encodeVmemBankSysex(userBank.voices);
    juce::String bankStem = juce::String(userBank.id).startsWith("user_")
        ? juce::String(userBank.id).substring(5)
        : juce::String("Default");
    bankStem = juce::File::createLegalFileName(bankStem.trim());
    if (bankStem.isEmpty()) bankStem = "Default";
    userBanksFolder().getChildFile(bankStem + ".syx").replaceWithData(syx.data(), syx.size());
    currentBankIdx_ = userIdx;
    currentSlotIdx_ = slot;
    rebuildPatchManagerBanks();
    patchDirty_.store(false, std::memory_order_relaxed);
    return true;
}

juce::MemoryBlock OpenAMTX81ZProcessor::capturePatchMemory() const {
    const auto snap = readUiSnapshot();
    juce::MemoryBlock mb;
    mb.append(snap.voice.vced.data(), snap.voice.vced.size());
    mb.append(snap.voice.aced.data(), snap.voice.aced.size());
    mb.append(&snap.voice.opEnableMask, 1);
    mb.append(&snap.effects, sizeof(EffectSettings));
    return mb;
}

void OpenAMTX81ZProcessor::applyPatchMemory(const juce::MemoryBlock& block) {
    if (block.getSize() < kVcedSize + kAcedSize + 1)
        return;
    const auto* p = static_cast<const uint8_t*>(block.getData());
    VoicePatch v = makeInitVoice();
    std::memcpy(v.vced.data(), p, kVcedSize);
    std::memcpy(v.aced.data(), p + kVcedSize, kAcedSize);
    v.opEnableMask = p[kVcedSize + kAcedSize] & 0x0Fu;
    clampVoicePatch(v);
    EffectSettings e = cachedEffects_;
    if (block.getSize() >= kVcedSize + kAcedSize + 1 + sizeof(EffectSettings))
        std::memcpy(&e, p + kVcedSize + kAcedSize + 1, sizeof(EffectSettings));
    {
        const juce::SpinLock::ScopedLockType guard(engineLock_);
        if (romLoaded_.load(std::memory_order_relaxed)) romLoadVoice(v);
        if (!romLoaded_.load(std::memory_order_relaxed)) {
            standalone_.loadVoice(v, "U", currentSlotIdx_);
            standalone_.setEffects(e);
        }
    }
    syncApvtsFromVoice(v, e);
}

void OpenAMTX81ZProcessor::pushUndoSnapshot(const juce::String& tag) {
    undoMgr_.pushSnapshot(capturePatchMemory(), tag);
}

bool OpenAMTX81ZProcessor::performUndo() {
    juce::MemoryBlock mb;
    if (!undoMgr_.undo(mb))
        return false;
    applyPatchMemory(mb);
    return true;
}

bool OpenAMTX81ZProcessor::performRedo() {
    juce::MemoryBlock mb;
    if (!undoMgr_.redo(mb))
        return false;
    applyPatchMemory(mb);
    return true;
}

void OpenAMTX81ZProcessor::selectAbSlot(int slot) {
    abSlots_.selectSlot(slot, [this]() { return capturePatchMemory(); },
                        [this](const juce::MemoryBlock& mb) { applyPatchMemory(mb); });
}

void OpenAMTX81ZProcessor::copyActiveAbToOther() {
    abSlots_.copyActiveToOther([this]() { return capturePatchMemory(); });
}

void OpenAMTX81ZProcessor::setMasterVolumeDb(float db) {
    if (auto* p = apvts_.getParameter("master_vol"))
        p->setValueNotifyingHost(p->convertTo0to1(std::clamp(db, -36.0f, 6.0f)));
}

void OpenAMTX81ZProcessor::setLimiterMode(int mode) {
    const int clamped = std::clamp(mode, 0, 3);
    extSettings_.rt.limiterMode = clamped;
    rtSettings_.publish(extSettings_.rt);
    if (auto* p = apvts_.getParameter("limiter_mode"))
        p->setValueNotifyingHost(p->convertTo0to1(static_cast<float>(clamped)));
    setLatencySamples(suite::SafetyLimiter::latencyForMode(
        suite::SafetyLimiter::effectiveMode(clamped, extSettings_.rt.zeroLatencyMode)));
}

void OpenAMTX81ZProcessor::setMasterLocked(bool locked) {
    masterLocked_.store(locked, std::memory_order_relaxed);
    midiCc_.setLocked("master_vol", locked);
    midiCc_.setLocked("limiter_mode", locked);
}

void OpenAMTX81ZProcessor::setPostFxEnabled(bool on) {
    extSettings_.rt.postFx.enabled = on;
    rtSettings_.publish(extSettings_.rt);
    lastSession_.markDirty();
}

void OpenAMTX81ZProcessor::pollPendingUiSync() {
    const int pc = pendingStandalonePc_.exchange(-1, std::memory_order_acq_rel);
    if (pc >= 0 && !romLoaded_.load(std::memory_order_relaxed))
        setCurrentProgram(pc);
    const int step = pendingStandaloneStep_.exchange(0, std::memory_order_acq_rel);
    if (step != 0 && !romLoaded_.load(std::memory_order_relaxed))
        stepPatch(step);
    if (romLoaded_.load(std::memory_order_relaxed)) {
        VoicePatch liveV;
        EffectSettings liveE;
        {
            const juce::SpinLock::ScopedLockType sg(snapLock_);
            liveV = cachedVoice_;
            liveE = cachedEffects_;
        }
        const uint64_t h = hashVoice(liveV);
        if (h != lastSyncedVoiceHash_)
            syncApvtsFromVoice(liveV, liveE);
    }
}

void OpenAMTX81ZProcessor::applyExtendedSettings(const suite::ExtendedSettings& s) {
    extSettings_ = s;
    rtSettings_.publish(extSettings_.rt);
    setMasterVolumeDb(s.rt.masterVolumeDb);
    setLimiterMode(s.rt.limiterMode);
    if (auto* p = apvts_.getParameter("ym3012_dac"))
        p->setValueNotifyingHost(s.rt.authenticDac ? 1.0f : 0.0f);
    setLatencySamples(suite::SafetyLimiter::latencyForMode(
        suite::SafetyLimiter::effectiveMode(s.rt.limiterMode, s.rt.zeroLatencyMode)));
    lastSession_.markDirty();
}

int OpenAMTX81ZProcessor::getNumPrograms() {
    return 128;
}

void OpenAMTX81ZProcessor::setCurrentProgram(int index) {
    if (index < 0 || index >= 128)
        return;
    currentProgram_.store(index, std::memory_order_relaxed);
    const int bi = index / 32;
    const int si = index % 32;
    if (bi < static_cast<int>(banks_.size()))
        selectBankPatch(banks_[static_cast<size_t>(bi)].id, si);
}

const juce::String OpenAMTX81ZProcessor::getProgramName(int index) {
    const int bi = index / 32;
    const int si = index % 32;
    if (bi >= 0 && bi < static_cast<int>(banks_.size()) && si < static_cast<int>(banks_[static_cast<size_t>(bi)].voices.size()))
        return juce::String(banks_[static_cast<size_t>(bi)].voices[static_cast<size_t>(si)].name()).trimEnd();
    return "INIT VOICE";
}

juce::String OpenAMTX81ZProcessor::currentPatchDisplayName() const {
    if (currentBankIdx_ >= 0 && currentBankIdx_ < static_cast<int>(banks_.size())) {
        const auto& vb = banks_[static_cast<size_t>(currentBankIdx_)];
        static constexpr const char* kPref[6] = {"U", "I", "A", "B", "C", "D"};
        const juce::String pfx = (currentBankIdx_ < 6) ? juce::String(kPref[currentBankIdx_]) : juce::String("P");
        const int num = currentSlotIdx_ + 1;
        const juce::String numStr = (num < 10) ? ("0" + juce::String(num)) : juce::String(num);
        if (currentSlotIdx_ >= 0 && currentSlotIdx_ < static_cast<int>(vb.voices.size()))
            return pfx + numStr + "  " + juce::String(vb.voices[static_cast<size_t>(currentSlotIdx_)].name()).trimEnd();
    }
    return "I01  GrandPiano";
}

void OpenAMTX81ZProcessor::getStateInformation(juce::MemoryBlock& destData) {
    auto state = apvts_.copyState();
    midiCc_.writeState(state);
    auto root = std::make_unique<juce::XmlElement>("OpenAMTX81ZPluginState");
    root->setAttribute("version", 2);
    root->setAttribute("dt81zExpanded", dt81zExpanded_.load(std::memory_order_relaxed));
    root->setAttribute("keyboardVisible", keyboardVisible_.load(std::memory_order_relaxed));
    root->setAttribute("bankIdx", currentBankIdx_);
    root->setAttribute("slotIdx", currentSlotIdx_);
    root->setAttribute("opSelMask", selectedOpMask_.load(std::memory_order_relaxed));
    if (auto apvXml = state.createXml())
        root->addChildElement(apvXml.release());
    if (auto extXml = extSettings_.toXml())
        root->addChildElement(extXml.release());
    if (auto abXml = abSlots_.toXml())
        root->addChildElement(abXml.release());

    std::array<uint8_t, TX81ZBoard::SRAM_SIZE> sram{};
    {
        const juce::SpinLock::ScopedLockType guard(engineLock_);
        sram = boards_[0]->saveSram();
    }
    juce::MemoryBlock sramMb(sram.data(), sram.size());
    root->setAttribute("sram", sramMb.toBase64Encoding());
    const auto patchMb = capturePatchMemory();
    root->setAttribute("editPatch", patchMb.toBase64Encoding());
    copyXmlToBinary(*root, destData);
}

void OpenAMTX81ZProcessor::setStateInformation(const void* data, int sizeInBytes) {
    if (lastSession_.shouldIgnoreIncomingState())
        return;
    std::optional<suite::LastSessionState::ScopedSuppression> suppress(lastSession_.suppressMarkingDirty());
    const auto root = getXmlFromBinary(data, sizeInBytes);
    if (root == nullptr || !root->hasTagName("OpenAMTX81ZPluginState"))
        return;

    const int stateVersion = root->getIntAttribute("version", 1);
    dt81zExpanded_.store(root->getBoolAttribute("dt81zExpanded", true), std::memory_order_relaxed);
    keyboardVisible_.store(root->getBoolAttribute("keyboardVisible", true), std::memory_order_relaxed);
    currentBankIdx_ = std::clamp(root->getIntAttribute("bankIdx", 0), 0, std::max(0, static_cast<int>(banks_.size()) - 1));
    currentSlotIdx_ = std::max(0, root->getIntAttribute("slotIdx", 0));
    selectedOpMask_.store(root->getIntAttribute("opSelMask", 1) & 0x0F, std::memory_order_relaxed);

    if (const auto* apvXml = root->getChildByName(apvts_.state.getType())) {
        auto tree = juce::ValueTree::fromXml(*apvXml);
        if (tree.isValid()) {
            if (stateVersion < 2) {
                auto isOpRr = [](const juce::String& id) {
                    return id == "op1_rr" || id == "op2_rr" || id == "op3_rr" || id == "op4_rr";
                };
                int ci = 0;
                while (ci < tree.getNumChildren()) {
                    auto ch = tree.getChild(ci);
                    if (ch.hasType("PARAM") && isOpRr(ch.getProperty("id").toString()) && ch.hasProperty("value")) {
                        const double v = std::clamp(static_cast<double>(ch.getProperty("value")), 1.0, 15.0);
                        ch.setProperty("value", v, nullptr);
                    }
                    ++ci;
                }
                auto mappings = tree.getChildWithName("MidiCcMappings");
                int mi = 0;
                while (mappings.isValid() && mi < mappings.getNumChildren()) {
                    auto m = mappings.getChild(mi);
                    if (m.hasType("Mapping") && isOpRr(m.getProperty("id").toString())) {
                        const double mn = std::clamp((15.0 * static_cast<double>(m.getProperty("min", 0.0)) - 1.0) / 14.0, 0.0, 1.0);
                        const double mx = std::clamp((15.0 * static_cast<double>(m.getProperty("max", 1.0)) - 1.0) / 14.0, 0.0, 1.0);
                        m.setProperty("min", mn, nullptr);
                        m.setProperty("max", mx, nullptr);
                    }
                    ++mi;
                }
            }
            suppressingParamCb_.store(true, std::memory_order_relaxed);
            apvts_.replaceState(tree);
            // replaceState skips a bool that rounds to the saved value, so a raw host value such as 0.6 stays.
            for (auto* param : getParameters())
                if (auto* boolParam = dynamic_cast<juce::AudioParameterBool*>(param))
                    param->setValue(boolParam->get() ? 1.0f : 0.0f);
            midiCc_.restoreState(tree);
            suppressingParamCb_.store(false, std::memory_order_relaxed);
        }
    }
    if (const auto* extXml = root->getChildByName("OpenAMExtendedSettings")) {
        extSettings_.fromXml(extXml);
        rtSettings_.publish(extSettings_.rt);
    }
    // Hosts read the latency right after a state load.
    timerCallback();
    if (const auto* abXml = root->getChildByName("OpenAMAbCompare"))
        abSlots_.fromXml(abXml);

    const auto sramB64 = root->getStringAttribute("sram");
    if (sramB64.isNotEmpty() && romLoaded_.load(std::memory_order_relaxed)) {
        juce::MemoryBlock mb;
        if (mb.fromBase64Encoding(sramB64) && mb.getSize() == TX81ZBoard::SRAM_SIZE) {
            if (stateVersion < 2) {
                auto* bytes = static_cast<uint8_t*>(mb.getData());
                size_t wire = 0;
                while (wire < 4u) {
                    const size_t off = (0x6A67u - 0x6000u) + wire * 13u + 3u;
                    bytes[off] = std::clamp<uint8_t>(bytes[off], 1u, 15u);
                    ++wire;
                }
            }
            const juce::SpinLock::ScopedLockType guard(engineLock_);
            for (auto& b : boards_) {
                b->loadSram(static_cast<const uint8_t*>(mb.getData()), mb.getSize());
                // The image also holds the firmware's work RAM: boot again, as after a power cycle, so it resets that RAM.
                b->powerOn(DiagBoot::None);
                b->finishBootGreeting();
                b->writeSram(0x756C, 0x01); // Ensure SysEx remains responsive after restore.
            }
            clearRomVoiceRouting();
        }
    }
    const auto editB64 = root->getStringAttribute("editPatch");
    if (editB64.isNotEmpty()) {
        juce::MemoryBlock mb;
        if (mb.fromBase64Encoding(editB64))
            applyPatchMemory(mb);
    }
    suppress.reset();
    lastSession_.onExternalStateRestored();
}

void OpenAMTX81ZProcessor::setSnapshotShowcase(const VoicePatch& v, uint8_t ledMask, uint32_t voiceMask,
                                               int pitchBend14, int modWheel7, const std::vector<int>& heldNotes,
                                               bool freezeScope) {
    freezeScope_.store(freezeScope, std::memory_order_relaxed);
    ledMask_.store(ledMask, std::memory_order_relaxed);
    voiceMask_.store(voiceMask, std::memory_order_relaxed);
    for (int i = 0; i < kTotalVoices; ++i)
        voiceLevels_[static_cast<size_t>(i)].store(((voiceMask & (1u << i)) != 0) ? static_cast<uint8_t>(92 - (i % 8) * 8) : 0u,
                                                   std::memory_order_relaxed);
    const bool anyVoice = (voiceMask != 0);
    peakL_.store(anyVoice ? (heldNotes.empty() ? 0.48f : 0.72f) : 0.0f, std::memory_order_relaxed);
    peakR_.store(anyVoice ? (heldNotes.empty() ? 0.44f : 0.68f) : 0.0f, std::memory_order_relaxed);
    pitchBendNow_.store(pitchBend14, std::memory_order_relaxed);
    modWheelNow_.store(modWheel7, std::memory_order_relaxed);
    clearHeldNotes();
    for (int n : heldNotes)
        recordHeldNote(static_cast<uint8_t>(std::clamp(n, 0, 127)), true);
    if (freezeScope) {
        for (int i = 0; i < 128; ++i) {
            const float ph = static_cast<float>(i) * 0.147f;
            scopeBuf_[static_cast<size_t>(i)] = 0.72f * std::sin(ph + 1.4f * std::sin(ph * 2.0f));
        }
        scopeWritePos_ = 0;
    }
    const juce::SpinLock::ScopedLockType sg(snapLock_);
    cachedVoice_ = v;
    if (romLoaded_.load(std::memory_order_relaxed)) {
        cachedLcd_ = HD44780::fromStrings("PLAY SINGLE     ", "C15  LatelyBass ");
    }
    if (!romLoaded_.load(std::memory_order_relaxed)) {
        cachedLcd_ = HD44780::fromStrings("PLAY (NO ROM)   ", "C15  LatelyBass ");
    }
    syncApvtsFromVoice(v, cachedEffects_);
}

UiSnapshot OpenAMTX81ZProcessor::readUiSnapshot() const {
    UiSnapshot s;
    {
        const juce::SpinLock::ScopedLockType sg(snapLock_);
        s.lcd = cachedLcd_;
        s.voice = cachedVoice_;
        s.effects = cachedEffects_;
        s.perfs = cachedPerfs_;
        s.romVersion = romVersion_;
        s.romPath = romPath_;
    }
    s.ledMask = ledMask_.load(std::memory_order_relaxed);
    s.voiceMask = voiceMask_.load(std::memory_order_relaxed);
    for (size_t i = 0; i < static_cast<size_t>(kTotalVoices); ++i)
        s.voiceLevels[i] = voiceLevels_[i].load(std::memory_order_relaxed);
    const int wp = scopeWritePos_ & 127;
    for (int i = 0; i < 128; ++i)
        s.scope[static_cast<size_t>(i)] = scopeBuf_[static_cast<size_t>((wp + i) & 127)];
    s.peakL = peakL_.load(std::memory_order_relaxed);
    s.peakR = peakR_.load(std::memory_order_relaxed);
    s.grDb = limiter_.gainReductionDb();
    s.clipped = limiter_.clipped();
    s.cpuPct = cpuPct_.load(std::memory_order_relaxed);
    s.pitchBend14 = pitchBendNow_.load(std::memory_order_relaxed);
    s.modWheel7 = modWheelNow_.load(std::memory_order_relaxed);
    s.heldNotesLo = heldNotesLo_.load(std::memory_order_relaxed);
    s.heldNotesHi = heldNotesHi_.load(std::memory_order_relaxed);
    s.romLoaded = romLoaded_.load(std::memory_order_relaxed);
    s.sysexEnabled = sysexEnabled_.load(std::memory_order_relaxed);
    s.midiRcvCh = midiRcvCh_.load(std::memory_order_relaxed);
    s.mode = mode_.load(std::memory_order_relaxed);
    if (s.romLoaded) {
        const juce::String row0(std::string(s.lcd.line0.begin(), s.lcd.line0.end()));
        const juce::String row1(std::string(s.lcd.line1.begin(), s.lcd.line1.end()));
        const juce::String trimmed1 = row1.trim();
        if (row0.startsWithIgnoreCase("PLAY") && trimmed1.isNotEmpty())
            s.patchDisplay = trimmed1.toStdString();
        else {
            const juce::String vName = juce::String(s.voice.name()).trimEnd();
            s.patchDisplay = vName.isNotEmpty() ? vName.toStdString() : currentPatchDisplayName().toStdString();
        }
    } else {
        s.patchDisplay = currentPatchDisplayName().toStdString();
    }
    s.patchDirty = patchDirty_.load(std::memory_order_relaxed);
    return s;
}

suite::HardwareRomInfo OpenAMTX81ZProcessor::buildHardwareRomInfo(std::function<void()> onBrowse) {
    suite::HardwareRomInfo info;
    info.isHardwareEmulator = true;
    info.expectedFiles = "TX81Z-v1.6.bin (65,536 B, 27C512; v1.0-v1.6 supported)";
    {
        const juce::SpinLock::ScopedLockType sg(snapLock_);
        info.loadedPath = romPath_;
        info.sha256 = romSha256_;
        info.crc32Hex = romCrcHex_;
        info.firmwareRevision = romVersion_;
    }
    info.dspTelemetry = "3x HD63B03XP 1.79 MHz | 3x YM2414 OPZ 55.93 kHz (24 Voices)";
    info.onBrowseRom = std::move(onBrowse);
    return info;
}

juce::AudioProcessorEditor* OpenAMTX81ZProcessor::createEditor() {
    return new OpenAMTX81ZEditor(*this);
}

} // namespace tx81z

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() {
    return new tx81z::OpenAMTX81ZProcessor();
}
