// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace tx81z {

constexpr size_t kVcedSize = 93;
constexpr size_t kAcedSize = 23;
constexpr size_t kVmemVoiceSize = 128;
constexpr size_t kVmemBankVoices = 32;
constexpr size_t kPcedSize = 110;
constexpr size_t kPmemPerfSize = 76;
constexpr size_t kEfedsSize = 55;

// Single 4-op voice in unpacked VCED (93 B) + ACED (23 B) form.
// Operator wire order in VCED/ACED/VMEM/ROM: slot 0=OP4, 1=OP2, 2=OP3, 3=OP1.
struct VoicePatch {
    std::array<uint8_t, kVcedSize> vced{};
    std::array<uint8_t, kAcedSize> aced{};
    uint8_t opEnableMask = 0x0F; // bit 3=OP1, 2=OP2, 1=OP3, 0=OP4 (ROM B1:$DB46).

    std::string name() const;
    void setName(const std::string& s);
    uint8_t algorithm() const { return vced[52] & 0x07; }
    uint8_t feedback() const { return vced[53] & 0x07; }
};

struct EffectSettings {
    uint8_t delayTime = 8;      // 0..127 (0.01..1.28 s)
    uint8_t delayPitch = 24;    // 0..48 (center 24)
    uint8_t delayFeedback = 0;  // 0..7
    uint8_t delayLevel = 73;    // 0..99
    uint8_t panDirection = 0;   // 0..1 (I->II, II->I)
    uint8_t panSelect = 0;      // 0..2 (LFO, vel, note)
    uint8_t panRange = 25;      // 0..99
    bool chorus = false;
};

struct PerfInst {
    uint8_t maxNotes = 8;
    uint8_t voiceMsb = 0;
    uint8_t voiceLsb = 0;
    uint8_t rcvCh = 16;      // 0..15, 16=OMNI
    uint8_t limitLow = 0;
    uint8_t limitHigh = 127;
    uint8_t detune = 7;      // 0..14 (center 7)
    uint8_t noteShift = 24;  // 0..48 (center 24)
    uint8_t volume = 99;     // 0..99
    uint8_t outAssign = 3;   // 0=off, 1=I, 2=II, 3=I+II
    uint8_t lfoSelect = 1;   // 0=off, 1=inst1, 2=inst2, 3=vib
    uint8_t microTune = 0;

    bool operator==(const PerfInst&) const = default;
};

struct PerformancePatch {
    std::array<PerfInst, 8> inst{};
    uint8_t microTable = 0;
    uint8_t assignMode = 0;
    uint8_t effectSelect = 0;
    uint8_t microKey = 0;
    std::string name = "INIT PERF ";

    bool operator==(const PerformancePatch&) const = default;
};

// Map user-facing operator number (1..4) to VCED/ACED/VMEM wire slot (0=OP4, 1=OP2, 2=OP3, 3=OP1).
// Note: verified against TX81Z v1.6 ROM B1:DA3F and B1:D93E and Service Manual p.23-24.
constexpr int opNumToWireSlot(int op1to4) {
    switch (op1to4) {
        case 4: return 0;
        case 2: return 1;
        case 3: return 2;
        default: return 3;
    }
}

VoicePatch makeInitVoice();
uint8_t yamahaChecksum(const uint8_t* data, size_t len);
VoicePatch unpackRom78Voice(const uint8_t* rom78);
void packRom78Voice(const VoicePatch& v, uint8_t* out78);
VoicePatch unpackVmem128Voice(const uint8_t* vmem128);
void packVmem128Voice(const VoicePatch& v, uint8_t* out128);
void clampVoicePatch(VoicePatch& v);

PerformancePatch unpackPmem76(const uint8_t* pmem76);
void packPmem76(const PerformancePatch& p, uint8_t* out76);

std::vector<uint8_t> encodeVcedSysex(const VoicePatch& v, uint8_t ch0to15 = 0);
std::vector<uint8_t> encodeAcedSysex(const VoicePatch& v, uint8_t ch0to15 = 0);
std::vector<uint8_t> encodeVmemBankSysex(const std::vector<VoicePatch>& voices32, uint8_t ch0to15 = 0);
std::vector<uint8_t> encodePmemBankSysex(const std::vector<PerformancePatch>& perfs24, uint8_t ch0to15 = 0);
std::vector<uint8_t> encodeParamChange(uint8_t ch0to15, uint8_t group, uint8_t param, uint8_t value);
std::vector<uint8_t> encodeEffectParamChange(uint8_t ch0to15, uint8_t subparam, uint8_t value);

struct ParsedSysex {
    std::vector<VoicePatch> voices;
    std::vector<PerformancePatch> perfs;
    bool hasSingleAced = false;
    bool hasSingleVced = false;
    std::array<uint8_t, kAcedSize> pendingAced{};
    bool hasEfeds = false;
    EffectSettings efeds{};
};

ParsedSysex parseTx81zSysex(const uint8_t* data, size_t len);

// 64-entry TX81Z coarse frequency table (ratios and fixed Hz base per ROM B1:$9E18).
uint8_t crsToDt2Mul(uint8_t crs0to63);
double tx81zFrequencyRatio(uint8_t crs0to63, uint8_t fine0to15);
double tx81zFixedHz(uint8_t crs0to63, uint8_t fine0to15, uint8_t fixRange0to7);

} // namespace tx81z
