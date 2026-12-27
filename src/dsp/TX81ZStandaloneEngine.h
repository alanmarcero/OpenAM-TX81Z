// SPDX-License-Identifier: MPL-2.0
#pragma once

#include "Ym2414Synth.h"
#include "../hw/HD44780.h"
#include "../hw/Tx81zPatch.h"

#include <array>
#include <cstdint>
#include <string>

namespace tx81z {

// Pure-C++ 4-op YM2414 voice driver used before a user supplies a TX81Z ROM.
class TX81ZStandaloneEngine {
public:
    static constexpr int kNumChips = 3;
    static constexpr int kVoicesPerChip = 8;
    static constexpr int kNumVoices = kNumChips * kVoicesPerChip;

    TX81ZStandaloneEngine();

    void reset();
    void loadVoice(const VoicePatch& v, const std::string& bankLabel = "INT", int patchIndex = 0);
    const VoicePatch& currentVoice() const { return voice_; }
    const EffectSettings& currentEffects() const { return effects_; }
    void setEffects(const EffectSettings& e) { effects_ = e; }
    void setAuthenticDac(bool on);

    void noteOn(uint8_t note, uint8_t velocity);
    void noteOff(uint8_t note);
    void setPitchBend(int value14);
    void setModWheel(uint8_t value7);
    void setSustain(bool down);
    void setChannelAftertouch(uint8_t value7);
    void resetAllControllers();
    void allNotesOff();
    void allSoundOff();

    // Handles TX81Z Parameter Change groups 0x10 (0x7C effects), 0x12 (VCED), 0x13 (ACED).
    void applyParamChange(uint8_t group, uint8_t param, uint8_t value);
    void applyEffectParamChange(uint8_t subparam, uint8_t value);
    void handleMidiMessage(const uint8_t* data, size_t len);

    void processAudio(float* outL, float* outR, int numSamples, double sampleRate);

    HD44780::Snapshot lcdSnapshot() const;
    uint32_t activeChannelMask() const;
    uint8_t channelLevel(uint32_t ch) const;
    uint16_t heldNoteCount() const;

private:
    struct VoiceSlot {
        bool active = false;
        bool sustained = false;
        uint8_t note = 60;
        uint8_t velocity = 100;
        uint64_t age = 0;
        float currentSemi = 60.0f;
    };

    void uploadGlobalLfo();
    void uploadChannelPatch(int ch, uint8_t velocity);
    void uploadChannelPitch(int ch, float midiSemi);
    void keyOnChannel(int ch);
    void keyOffChannel(int ch);
    int allocateVoice(uint8_t note);
    void stepControl();

    std::array<Ym2414Synth, kNumChips> synths_;
    std::array<float, 4> histL_{};
    std::array<float, 4> histR_{};
    double resampFrac_ = 0.0;
    VoicePatch voice_;
    EffectSettings effects_;
    std::string bankLabel_ = "INT";
    int patchIndex_ = 0;
    std::string lastEditLine_;
    int editFlashTicks_ = 0;

    std::array<VoiceSlot, kNumVoices> voices_{};
    uint64_t ageCounter_ = 0;
    int pitchBend14_ = 8192;
    uint8_t modWheel_ = 0;
    uint8_t aftertouch_ = 0;
    bool sustainDown_ = false;
    float lastMonoSemi_ = 60.0f;
    uint32_t ctrlDivider_ = 0;
};

} // namespace tx81z
