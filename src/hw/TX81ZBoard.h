// SPDX-License-Identifier: MPL-2.0
#pragma once

#include "HD44780.h"
#include "HD63B03XP.h"
#include "Tx81zPatch.h"
#include "Tx81zRom.h"
#include "../dsp/Ym2414Synth.h"

#include <array>
#include <bitset>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace tx81z {

// 11 direct active-low front-panel switches (Service Manual p. 29 order).
enum class PanelSwitch : uint8_t {
    StoreEgCopy = 0, // P5.1
    Utility,         // P6.2
    EditCompare,     // P6.1
    PlayPerform,     // P6.0
    ParamLeft,       // P5.7
    ParamRight,      // P5.6
    Dec,             // P5.5
    Inc,             // P5.4
    MasterVolLeft,   // P2.7
    MasterVolRight,  // P2.6
    Cursor,          // P2.5
    Count = 11
};

enum class DiagBoot : uint8_t {
    None = 0,
    Test1,      // Hold MASTER VOLUME <- + CURSOR
    Test5,      // Hold MASTER VOLUME <- + ->
    ResetGreet  // Hold STORE/EG COPY
};

class TX81ZBoard {
public:
    static constexpr size_t SRAM_SIZE = 8192;
    static constexpr uint16_t SRAM_BASE = 0x6000;
    static constexpr double CPU_E_CLOCK_HZ = HD63B03XP::DEFAULT_E_CLOCK_HZ;

    TX81ZBoard();

    RomMatch loadRom(const uint8_t* data, size_t len);
    bool isRomLoaded() const { return romLoaded_; }
    const RomMatch& romInfo() const { return romInfo_; }

    void initializeFactorySram();
    void powerOn(DiagBoot diag = DiagBoot::None);
    void finishBootGreeting();
    void runMilliseconds(double ms);
    void processAudio(float* outL, float* outR, int numSamples, double sampleRate);

    void setSwitchDown(PanelSwitch sw, bool down);
    void pressSwitch(PanelSwitch sw, int holdMs = 50);
    bool isSwitchDown(PanelSwitch sw) const;
    void releaseAllSwitches();

    // P6DR[7:4] active-HIGH LED bits: bit 0=UTILITY(P6.5), 1=EDIT(P6.6), 2=PLAY(P6.7), 3=CURSOR(P6.4).
    uint8_t ledMask() const;
    bool isLedOn(int index0to3) const { return (ledMask() & (1u << index0to3)) != 0; }

    void sendMidiBytes(const uint8_t* data, size_t len);
    void sendMidiNoteOn(uint8_t ch, uint8_t note, uint8_t vel);
    void sendMidiNoteOff(uint8_t ch, uint8_t note);
    void sendMidiCc(uint8_t ch, uint8_t cc, uint8_t val);
    void sendMidiPitchBend(uint8_t ch, int value14);
    void sendMidiProgramChange(uint8_t ch, uint8_t prog);
    // Sends the latest value of each parameter (group 0x10 effects, 0x12 VCED, 0x13 ACED) as one message after the
    // firmware reads all earlier bytes. A full receive ring makes the firmware delete all bytes in it.
    void queueParamChange(uint8_t group, uint8_t param, uint8_t value);
    void setMidiOutCallback(std::function<void(uint8_t)> cb) { midiOutCb_ = std::move(cb); }
    void setTurboMidi(bool on) { turboMidi_ = on; }

    std::array<uint8_t, SRAM_SIZE> saveSram() const { return sram_; }
    bool loadSram(const uint8_t* data, size_t len);
    uint8_t readSram(uint16_t addr) const;
    void writeSram(uint16_t addr, uint8_t val);

    bool sysexEnabled() const { return readSram(0x756C) != 0; }
    uint8_t midiRcvChannel() const { return readSram(0x7566); } // 0..15, 16=OMNI
    uint8_t midiTxChannelForSysex() const;
    uint8_t currentMode() const { return readSram(0x7772) & 0x07; }
    uint8_t currentVoiceIndex() const { return readSram(0x7773); }
    uint8_t currentPerfIndex() const { return readSram(0x7779); }
    bool isSingleMonoMode() const;
    bool hasPendingWork() const;

    VoicePatch readVoiceEditBuffer() const;
    EffectSettings readEffectSettings() const;
    std::string voiceName(int index0to159) const;
    std::string perfName(int index0to23) const;
    void selectVoiceDirect(int index0to159);
    void loadVoiceIntoEditBuffer(const VoicePatch& v);

    HD63B03XP& cpu() { return cpu_; }
    const HD63B03XP& cpu() const { return cpu_; }
    const HD44780& lcd() const { return lcd_; }
    Ym2414Synth& synth() { return synth_; }
    const Ym2414Synth& synth() const { return synth_; }

private:
    static constexpr size_t kMidiRingCap = 16384;

    uint8_t busRead(uint16_t addr);
    void busWrite(uint16_t addr, uint8_t val);
    uint8_t portRead(uint8_t reg);
    void portWrite(uint8_t reg, uint8_t val);
    uint8_t switchBitsP2() const;
    uint8_t switchBitsP5() const;
    uint8_t switchBitsP6() const;
    void stepOneNativeSample();
    void drainMidiRx();
    void sendNextParamChange();
    uint8_t shownEditByte(size_t slot, uint8_t sramValue) const;
    void updateScheduledReleases();
    void initMicrotuneTables();

    HD63B03XP cpu_;
    HD44780 lcd_;
    Ym2414Synth synth_;

    std::array<uint8_t, kRomSize> rom_{};
    std::array<uint8_t, SRAM_SIZE> sram_{};
    bool romLoaded_ = false;
    RomMatch romInfo_{};

    uint8_t p2Ddr_ = 0;
    uint8_t p2Latch_ = 0;
    uint8_t p6Ddr_ = 0;
    uint8_t p6Latch_ = 0x08;
    uint8_t romBank_ = 1;
    uint32_t switchDownMask_ = 0;
    std::array<uint64_t, static_cast<size_t>(PanelSwitch::Count)> releaseCycle_{};

    // Fixed-size circular MIDI RX queue so processBlock never allocates.
    std::array<uint8_t, kMidiRingCap> midiRx_{};
    size_t midiHead_ = 0;
    size_t midiTail_ = 0;
    uint64_t nextMidiRxCycle_ = 0;
    bool turboMidi_ = false;
    double cpuPerNativeAccum_ = 0.0;

    // queueParamChange values at (group & 3) * 128 + param, with bit 7 set.
    std::array<uint8_t, 512> queuedParams_{};
    std::bitset<512> paramsToSend_;
    size_t nextParamSlot_ = 0;
    uint64_t showParamsUntilCycle_ = 0;

    std::function<void(uint8_t)> midiOutCb_;
};

} // namespace tx81z
