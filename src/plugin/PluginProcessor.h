// SPDX-License-Identifier: MPL-2.0
#pragma once

#include "Dt81zSpec.h"
#include "../dsp/Dx7ToTx81z.h"
#include "../dsp/TX81ZStandaloneEngine.h"
#include "../hw/TX81ZBoard.h"
#include "../suite/AbSlots.h"
#include "../suite/ExtendedSettings.h"
#include "../suite/ExtendedSettingsDialog.h"
#include "../suite/LastSessionState.h"
#include "../suite/LockFreeQueue.h"
#include "../suite/MidiCcMapping.h"
#include "../suite/ParameterUndo.h"
#include "../suite/PatchBankManager.h"
#include "../suite/PostFxRack.h"
#include "../suite/SafetyLimiter.h"
#include "../suite/StandaloneAudioBridge.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace tx81z {

struct VoiceBank {
    std::string id;
    std::string name;
    bool readOnly = true;
    std::vector<VoicePatch> voices;
};

struct UiSnapshot {
    HD44780::Snapshot lcd{};
    VoicePatch voice{};
    EffectSettings effects{};
    std::array<PerformancePatch, 24> perfs{};
    uint8_t ledMask = 0x04;
    uint32_t voiceMask = 0;
    std::array<uint8_t, 24> voiceLevels{};
    std::array<float, 128> scope{};
    float peakL = 0.0f;
    float peakR = 0.0f;
    float grDb = 0.0f;
    bool clipped = false;
    float cpuPct = 0.0f;
    int pitchBend14 = 8192;
    int modWheel7 = 0;
    uint64_t heldNotesLo = 0;
    uint64_t heldNotesHi = 0;
    bool romLoaded = false;
    bool sysexEnabled = true;
    uint8_t midiRcvCh = 0x10;
    uint8_t mode = 2;
    std::string romVersion;
    std::string romPath;
    std::string patchDisplay;
    bool patchDirty = false;
};

class OpenAMTX81ZProcessor final : public juce::AudioProcessor,
                                   private juce::AudioProcessorValueTreeState::Listener,
                                   private juce::Timer {
public:
    OpenAMTX81ZProcessor();
    ~OpenAMTX81ZProcessor() override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    void reset() override;
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlockBypassed(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "OpenAM-TX81Z"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    // RR 1 falls 60 dB in 47 s (640 EG steps at rate 3, 55930 Hz) + 92 s Post-FX delay ring to -60 dB.
    double getTailLengthSeconds() const override { return 139.0; }

    int getNumPrograms() override;
    int getCurrentProgram() override { return currentProgram_.load(std::memory_order_relaxed); }
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    juce::AudioProcessorValueTreeState& apvts() { return apvts_; }
    MidiCcMapping& midiCc() { return midiCc_; }
    const MidiCcMapping& midiCc() const { return midiCc_; }
    suite::PatchBankManager& patchManager() { return patchManager_; }
    suite::StateUndoManager& undoManager() { return undoMgr_; }
    suite::AbCompareSlots& abCompare() { return abSlots_; }
    const suite::ExtendedSettings& extendedSettings() const { return extSettings_; }
    const suite::MtsEspClient& mtsClient() const { return mtsClient_; }
    void applyExtendedSettings(const suite::ExtendedSettings& s);

    // RT-safe UI command dispatch.
    void sendUiNote(int midiNote, bool isOn, int velocity = 108);
    void sendUiPitchBend(int value14);
    void sendUiModWheel(int value7);
    void sendUiAftertouch(int value7);
    void sendPanelSwitch(PanelSwitch sw, bool down, bool momentary = false);
    void sendDtParamSysex(uint8_t group, uint8_t param, uint8_t value, bool isEffect = false);
    void uiPanic();
    void triggerTestChord();
    void stopTestChord();

    // Non-RT hardware, ROM, and bank actions.
    bool autoDiscoverAndLoadRom();
    bool loadRomFile(const juce::File& file, juce::String& outMsg);
    bool loadSysexOrDx7File(const juce::File& file, juce::String& outMsg);
    bool exportCurrentVoiceSysex(const juce::File& dest);
    void rebootHardware(DiagBoot diag = DiagBoot::None);
    void initCurrentVoice();
    void enableSysexNow();
    bool selectBankPatch(const juce::String& bankId, int slotIndex);
    bool loadPatchRecord(const suite::PatchRecord& rec);
    void rebuildPatchManagerBanks();
    void stepPatch(int delta);
    bool saveUserPatch(const juce::String& name, const juce::String& category);
    void pushUndoSnapshot(const juce::String& tag = {});
    bool performUndo();
    bool performRedo();
    void selectAbSlot(int slot);
    void copyActiveAbToOther();
    void setMasterVolumeDb(float db);
    void setLimiterMode(int mode);
    void setMasterLocked(bool locked);
    void setPostFxEnabled(bool on);
    void pollPendingUiSync();
    void setDt81zExpanded(bool expanded) { dt81zExpanded_.store(expanded, std::memory_order_relaxed); }
    bool isDt81zExpanded() const { return dt81zExpanded_.load(std::memory_order_relaxed); }
    void setKeyboardVisible(bool visible) { keyboardVisible_.store(visible, std::memory_order_relaxed); }
    bool isKeyboardVisible() const { return keyboardVisible_.load(std::memory_order_relaxed); }

    // Headless snapshot helper for deterministic visual verification.
    void setSnapshotShowcase(const VoicePatch& v, uint8_t ledMask, uint32_t voiceMask,
                             int pitchBend14, int modWheel7, const std::vector<int>& heldNotes,
                             bool freezeScope);

    UiSnapshot readUiSnapshot() const;
    juce::SpinLock& engineLockForTest() { return engineLock_; }
    suite::LastSessionState& lastSessionForTest() { return lastSession_; }
    suite::HardwareRomInfo buildHardwareRomInfo(std::function<void()> onBrowse);
    bool isRomLoaded() const { return romLoaded_.load(std::memory_order_relaxed); }
    int currentBankIndex() const { return currentBankIdx_; }
    int currentSlotIndex() const { return currentSlotIdx_; }
    const std::vector<VoiceBank>& banks() const { return banks_; }
    juce::String currentPatchDisplayName() const;
    int lastSelectedOpMask() const { return selectedOpMask_.load(std::memory_order_relaxed); }
    void setSelectedOpMask(int mask) { selectedOpMask_.store(mask & 0x0F, std::memory_order_relaxed); }

private:
    enum class CmdType : uint8_t {
        NoteOn = 0,
        NoteOff,
        PitchBend,
        ModWheel,
        Aftertouch,
        SwitchDown,
        SwitchUp,
        SwitchPress,
        ParamChange,
        EffectChange,
        Panic,
        Chord,
        StopChord
    };

    struct UiCmd {
        CmdType type = CmdType::Panic;
        uint8_t a = 0;
        uint8_t b = 0;
        uint8_t c = 0;
        int16_t i16 = 0;
    };

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
    void parameterChanged(const juce::String& paramId, float newValue) override;
    void timerCallback() override;
    void pushCmd(const UiCmd& cmd);
    void drainCmdsOnAudioThread(double sampleRate);
    void recordHeldNote(uint8_t note, bool isOn) noexcept;
    void clearHeldNotes() noexcept;
    void loadBundledPresets();
    void syncApvtsFromVoice(const VoicePatch& v, const EffectSettings& e);
    bool loadRomBytes(const uint8_t* data, size_t len, const juce::String& label, juce::String& outMsg);
    void publishAudioSnapshot(float peakL, float peakR, float cpuPct, const float* scopeL, int numSamples);
    juce::MemoryBlock capturePatchMemory() const;
    void applyPatchMemory(const juce::MemoryBlock& block);

    struct DtCcBinding {
        const MidiCcMapping::Entry* entry = nullptr;
        uint8_t group = 0;
        uint8_t param = 0;
        bool isEffect = false;
        bool isOpEnable = false;
        uint8_t opBit = 0;
        int lastVal = -1;
    };

    juce::AudioProcessorValueTreeState apvts_;
    MidiCcMapping midiCc_;
    suite::ExtendedSettings extSettings_;
    mutable suite::TripleBuffer<suite::RtSettings> rtSettings_;
    suite::MtsEspClient mtsClient_;
    suite::PatchBankManager patchManager_{"OpenAM-TX81Z"};
    suite::StateUndoManager undoMgr_;
    suite::AbCompareSlots abSlots_;
    suite::PostFxRack postFx_;
    suite::SafetyLimiter limiter_;
    // One-pole 5 Hz high-pass per channel, because the hardware output is AC coupled.
    struct DcBlocker {
        float coeff = 0.0f;
        float lastIn = 0.0f;
        float lastOut = 0.0f;
        float process(float x) {
            lastOut = x - lastIn + coeff * lastOut;
            lastIn = x;
            return lastOut;
        }
    };
    DcBlocker dcL_;
    DcBlocker dcR_;

    const MidiCcMapping::Entry* ccMasterVol_ = nullptr;
    const MidiCcMapping::Entry* ccStereoWidth_ = nullptr;
    const MidiCcMapping::Entry* ccYm3012Dac_ = nullptr;
    const MidiCcMapping::Entry* ccLimiterMode_ = nullptr;
    std::vector<DtCcBinding> dtCcBindings_;
    uint8_t lastOpEnableMask_ = 0x0Fu;
    std::array<int, 16> swHoldSamples_{};
    std::array<bool, 16> swPendingUp_{};
    std::atomic<int> pendingStandalonePc_{-1};
    std::atomic<int> pendingStandaloneStep_{0};
    uint64_t lastSyncedVoiceHash_ = 0;

    static constexpr int kNumRomBoards = 3;
    static constexpr int kTotalVoices = 24;

    void clearRomVoiceRouting();
    void wakeRomBoard(int boardIdx, double seconds = 0.25);
    void romLoadVoice(const VoicePatch& v);
    void romRouteNoteOn(uint8_t ch, uint8_t note, uint8_t vel);
    void romRouteNoteOff(uint8_t ch, uint8_t note);
    void romBroadcastMidi(const uint8_t* data, size_t len);
    void romBroadcastCc(uint8_t ch, uint8_t cc, uint8_t val);
    void romBroadcastParam(uint8_t group, uint8_t param, uint8_t value);

    mutable juce::SpinLock engineLock_;
    std::array<std::unique_ptr<TX81ZBoard>, kNumRomBoards> boards_;
    TX81ZStandaloneEngine standalone_;
    double sampleRate_ = 48000.0;
    std::vector<float> scratchL_;
    std::vector<float> scratchR_;
    std::vector<float> boardScratchL_;
    std::vector<float> boardScratchR_;
    std::array<std::array<int8_t, 128>, 16> romNoteBoard_{};
    std::array<std::array<uint8_t, 128>, 16> romNoteState_{};
    std::array<bool, 16> romSustainDown_{};
    std::array<int, kNumRomBoards> romBoardHeld_{};
    std::array<int, kNumRomBoards> romBoardSustained_{};
    std::array<int, kNumRomBoards> romBoardWakeSamples_{};
    int nextRomBoard_ = 0;
    juce::MidiBuffer deferredMidi_;
    bool bypassReleaseQueued_ = false;

    static constexpr int kCmdCap = 512;
    static constexpr int kReleaseReserve = 128;
    juce::AbstractFifo cmdFifo_{kCmdCap};
    std::array<UiCmd, kCmdCap> cmdBuf_{};

    std::atomic<int> pitchBendNow_{8192};
    std::atomic<int> modWheelNow_{0};
    std::atomic<uint64_t> heldNotesLo_{0};
    std::atomic<uint64_t> heldNotesHi_{0};
    std::atomic<uint8_t> ledMask_{0x04};
    std::atomic<uint32_t> voiceMask_{0};
    std::array<std::atomic<uint8_t>, kTotalVoices> voiceLevels_{};
    std::atomic<float> peakL_{0.0f};
    std::atomic<float> peakR_{0.0f};
    std::atomic<float> cpuPct_{0.0f};
    std::atomic<bool> sysexEnabled_{true};
    std::atomic<uint8_t> midiRcvCh_{0x10};
    std::atomic<uint8_t> mode_{2};
    std::atomic<bool> romLoaded_{false};
    std::atomic<bool> patchDirty_{false};
    std::atomic<bool> masterLocked_{false};
    std::atomic<bool> dt81zExpanded_{true};
    std::atomic<bool> keyboardVisible_{true};
    std::atomic<bool> suppressingParamCb_{false};
    std::atomic<bool> freezeScope_{false};
    std::atomic<int> selectedOpMask_{0x01};
    std::atomic<int> chordReleaseSamples_{0};
    std::array<uint8_t, 4> chordNotes_{{60, 64, 67, 71}};
    std::array<float, 128> scopeBuf_{};
    int scopeWritePos_ = 0;

    mutable juce::SpinLock snapLock_;
    HD44780::Snapshot cachedLcd_;
    VoicePatch cachedVoice_;
    EffectSettings cachedEffects_;
    std::array<PerformancePatch, 24> cachedPerfs_{};
    std::string romVersion_;
    std::string romPath_;
    std::string romSha256_;
    std::string romCrcHex_;

    std::vector<VoiceBank> banks_;
    int currentBankIdx_ = 0;
    int currentSlotIdx_ = 0;
    std::atomic<int> currentProgram_{0};

    // LastSessionState MUST be declared last so it tears down first.
    suite::LastSessionState lastSession_{*this, "OpenAM-TX81Z"};
};

} // namespace tx81z
