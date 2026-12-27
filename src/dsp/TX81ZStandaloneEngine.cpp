// SPDX-License-Identifier: MPL-2.0
#include "TX81ZStandaloneEngine.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace tx81z {
namespace {

// TX81Z wire slots (0=OP4, 1=OP2, 2=OP3, 3=OP1) map directly to OPZ operator offsets 0, 8, 16, 24.
constexpr uint8_t kWireToOpzOffset[4] = { 0, 8, 16, 24 };

// OPM/OPZ key-code note nibble table (C#=0, D=1, D#=2, E=4, F=5, F#=6, G=8, G#=9, A=10, A#=12, B=13, C=14).
constexpr uint8_t kSemiToKcNibble[12] = { 0, 1, 2, 4, 5, 6, 8, 9, 10, 12, 13, 14 };

constexpr uint8_t kOutToTlLow20[20] = {
    127, 122, 118, 114, 110, 107, 104, 102, 100, 98,
    96,  94,  92,  90,  88,  86,  85,  84,  82,  81,
};

// Carriers by algorithm as wire-slot bits (bit 0 = OP4, 1 = OP2, 2 = OP3, 3 = OP1), and the TL that the v1.0 to v1.6
// firmware adds to each carrier so that the carriers sum to the level of one: 6 dB for 2, 9.75 dB for 3, 12 dB for 4.
constexpr uint8_t kCarrierSlots[8] = { 0x8, 0x8, 0x8, 0x8, 0xC, 0xE, 0xE, 0xF };
constexpr uint8_t kCarrierTl[8] = { 0, 0, 0, 0, 8, 13, 13, 16 };

// The TL that the v1.0 to v1.6 firmware adds for velocity, measured from its TL writes: KVS k (1 to 7) adds
// 7 - k steps, plus k * kTlPerKvsStep[velocity] / 16 steps, rounded. KVS 0 adds none.
constexpr uint8_t kTlPerKvsStep[128] = {
    192, 192, 180, 174, 168, 162, 158, 152, 148, 144, 141, 138, 134, 130, 128, 125,
    122, 119, 116, 114, 112, 109, 107, 104, 103, 101,  99,  96,  96,  93,  92,  90,
     88,  86,  85,  83,  82,  80,  80,  78,  76,  75,  74,  72,  71,  70,  68,  67,
     66,  64,  64,  64,  62,  60,  59,  58,  56,  56,  55,  54,  53,  52,  50,  48,
     48,  48,  46,  45,  44,  43,  42,  40,  40,  39,  38,  37,  36,  35,  34,  32,
     32,  32,  30,  29,  28,  27,  26,  26,  24,  24,  23,  22,  22,  21,  20,  19,
     18,  18,  16,  16,  16,  16,  14,  14,  13,  12,  12,  11,  11,  10,   8,   8,
      8,   7,   7,   6,   6,   5,   5,   4,   4,   3,   3,   2,   2,   0,   0,   0,
};

// TX81Z OUT (0..99) -> OPZ TL (127..0, 0.75 dB/step) matching ROM B1:$9FA8/$9FD9.
uint8_t outLevelToTl(uint8_t out0to99, uint8_t velocity, uint8_t kvs0to7) {
    const uint8_t out = std::min<uint8_t>(out0to99, 99);
    int tl = (out < 20) ? static_cast<int>(kOutToTlLow20[out]) : (99 - static_cast<int>(out));
    if (kvs0to7 > 0)
        tl += 7 - kvs0to7 + ((kvs0to7 * kTlPerKvsStep[std::min<uint8_t>(velocity, 127)] + 8) >> 4);
    return static_cast<uint8_t>(std::clamp(tl, 0, 127));
}

// TX81Z detune (0..6, center 3) -> OPM DT1 (7,6,5,0,1,2,3) per ROM B1:$9DD7.
uint8_t encodeDt1(uint8_t det0to6) {
    const uint8_t d = std::min<uint8_t>(det0to6, 6);
    if (d < 3)
        return static_cast<uint8_t>((~d) & 0x07u);
    return static_cast<uint8_t>(d - 3);
}

// OPZ key-on bits 6:3 correspond to slots 24 (OP1), 16 (OP3), 8 (OP2), 0 (OP4).
uint8_t encodeOpzKeyMask(uint8_t opEnableMask) {
    uint8_t m = 0;
    if ((opEnableMask & 0x01u) != 0) m |= 0x01u; // OP4 -> slot 0
    if ((opEnableMask & 0x04u) != 0) m |= 0x02u; // OP2 -> slot 8
    if ((opEnableMask & 0x02u) != 0) m |= 0x04u; // OP3 -> slot 16
    if ((opEnableMask & 0x08u) != 0) m |= 0x08u; // OP1 -> slot 24
    return m;
}

uint8_t lfsToOpzLfrq(uint8_t lfs0to99) {
    const uint8_t lfs = std::min<uint8_t>(lfs0to99, 99);
    if (lfs == 0)
        return 0;
    // OPZ LFRQ steps 16/octave to 255 (~52.9 Hz); TX81Z LFS follows a quadratic rate curve (~LFS^2).
    const int idx = (static_cast<int>(lfs) * 255) / 99;
    const double lfrq = 255.0 + 32.0 * std::log2(static_cast<double>(idx) / 255.0);
    return static_cast<uint8_t>(std::clamp(static_cast<int>(std::ceil(lfrq)), 0, 255));
}

} // namespace

TX81ZStandaloneEngine::TX81ZStandaloneEngine() {
    voice_ = makeInitVoice();
    reset();
}

void TX81ZStandaloneEngine::setAuthenticDac(bool on) {
    for (auto& synth : synths_)
        synth.setAuthenticDac(on);
}

void TX81ZStandaloneEngine::reset() {
    histL_.fill(0.0f);
    histR_.fill(0.0f);
    resampFrac_ = 0.0;
    for (auto& synth : synths_) {
        synth.reset();
        // Enable $30.0 mono routing (both L+R active) so standalone patches play centered.
        synth.writeAddress(0x0A);
        synth.writeData(0x04);
        synth.writeAddress(0x15);
        synth.writeData(0x01);
        for (int ch = 0; ch < kVoicesPerChip; ++ch) {
            synth.writeAddress(static_cast<uint8_t>(0x30 + ch));
            synth.writeData(0x01);
        }
        synth.writeAddress(0x15);
        synth.writeData(0x00);
    }

    for (auto& v : voices_)
        v = VoiceSlot{};
    ageCounter_ = 0;
    pitchBend14_ = 8192;
    modWheel_ = 0;
    aftertouch_ = 0;
    sustainDown_ = false;
    ctrlDivider_ = 0;

    uploadGlobalLfo();
    for (int ch = 0; ch < kNumVoices; ++ch)
        uploadChannelPatch(ch, 100);
}

void TX81ZStandaloneEngine::loadVoice(const VoicePatch& v, const std::string& bankLabel, int patchIndex) {
    voice_ = v;
    clampVoicePatch(voice_);
    bankLabel_ = bankLabel.empty() ? "INT" : bankLabel;
    patchIndex_ = std::max(0, patchIndex);
    lastEditLine_.clear();
    editFlashTicks_ = 0;
    uploadGlobalLfo();
    for (int ch = 0; ch < kNumVoices; ++ch)
        uploadChannelPatch(ch, voices_[static_cast<size_t>(ch)].velocity);
}

void TX81ZStandaloneEngine::uploadGlobalLfo() {
    const uint8_t lfrq = lfsToOpzLfrq(voice_.vced[54]);
    const int mod = std::max<int>(modWheel_, aftertouch_);
    const int amd = std::clamp(static_cast<int>(voice_.vced[57])
                             + (mod * static_cast<int>(voice_.vced[72])) / 127, 0, 99);
    const int pmd = std::clamp(static_cast<int>(voice_.vced[56])
                             + (mod * static_cast<int>(voice_.vced[71])) / 127, 0, 99);
    const uint8_t amReg = static_cast<uint8_t>((amd * 127) / 99);
    const uint8_t pmReg = static_cast<uint8_t>(0x80 | ((pmd * 127) / 99));
    const uint8_t waveReg = voice_.vced[59] & 0x03u;
    for (auto& synth : synths_) {
        synth.writeAddress(0x18);
        synth.writeData(lfrq);
        synth.writeAddress(0x19);
        synth.writeData(amReg);
        synth.writeAddress(0x19);
        synth.writeData(pmReg);
        synth.writeAddress(0x1B);
        synth.writeData(waveReg);
    }
}

void TX81ZStandaloneEngine::uploadChannelPatch(int ch, uint8_t velocity) {
    auto& synth = synths_[static_cast<size_t>(ch / kVoicesPerChip)];
    const int localCh = ch % kVoicesPerChip;
    const uint8_t alg = voice_.vced[52] & 0x07u;
    const uint8_t fbl = voice_.vced[53] & 0x07u;
    synth.writeAddress(static_cast<uint8_t>(0x20 + localCh));
    synth.writeData(static_cast<uint8_t>((fbl << 3) | alg));

    const uint8_t pms = voice_.vced[60] & 0x07u;
    const uint8_t ams = voice_.vced[61] & 0x03u;
    synth.writeAddress(static_cast<uint8_t>(0x38 + localCh));
    synth.writeData(static_cast<uint8_t>((pms << 4) | ams));

    for (int op = 0; op < 4; ++op) {
        const size_t d = static_cast<size_t>(op * 13);
        const size_t a = static_cast<size_t>(op * 5);
        const uint8_t slot = static_cast<uint8_t>(kWireToOpzOffset[op] + localCh);
        const uint8_t ar = voice_.vced[d + 0] & 0x1Fu;
        const uint8_t d1r = voice_.vced[d + 1] & 0x1Fu;
        const uint8_t d2r = voice_.vced[d + 2] & 0x1Fu;
        const uint8_t rr = voice_.vced[d + 3] & 0x0Fu;
        const uint8_t d1l = voice_.vced[d + 4] & 0x0Fu;
        const uint8_t rs = voice_.vced[d + 6] & 0x03u;
        const uint8_t ame = voice_.vced[d + 8] & 0x01u;
        const uint8_t kvs = voice_.vced[d + 9] & 0x07u;
        const uint8_t out = voice_.vced[d + 10];
        const uint8_t crs = voice_.vced[d + 11] & 0x3Fu;
        const uint8_t det = voice_.vced[d + 12];

        const uint8_t fix = voice_.aced[a + 0] & 0x01u;
        const uint8_t fixrg = voice_.aced[a + 1] & 0x07u;
        const uint8_t fine = voice_.aced[a + 2] & 0x0Fu;
        const uint8_t osw = voice_.aced[a + 3] & 0x07u;
        const uint8_t egsft = voice_.aced[a + 4] & 0x03u;
        const uint8_t rev = voice_.aced[20] & 0x07u;

        const uint8_t dt2Mul = crsToDt2Mul(crs);
        const uint8_t dt2 = (fix != 0) ? 0u : ((dt2Mul >> 4) & 0x03u);
        const uint8_t reg40 = (fix != 0)
            ? static_cast<uint8_t>(((fixrg << 4) + crs) & 0x7Fu)
            : static_cast<uint8_t>(((encodeDt1(det) & 0x07u) << 4) | (dt2Mul & 0x0Fu));

        synth.writeAddress(static_cast<uint8_t>(0x40 + slot));
        synth.writeData(reg40);
        synth.writeAddress(static_cast<uint8_t>(0x40 + slot));
        synth.writeData(static_cast<uint8_t>(0x80u | (osw << 4) | fine));

        const int carrierTl = ((kCarrierSlots[alg] >> op) & 1u) != 0 ? kCarrierTl[alg] : 0;
        synth.writeAddress(static_cast<uint8_t>(0x60 + slot));
        synth.writeData(static_cast<uint8_t>(std::min(outLevelToTl(out, velocity, kvs) + carrierTl, 127)));

        synth.writeAddress(static_cast<uint8_t>(0x80 + slot));
        synth.writeData(static_cast<uint8_t>((rs << 6) | (fix << 5) | ar));

        synth.writeAddress(static_cast<uint8_t>(0xA0 + slot));
        synth.writeData(static_cast<uint8_t>((ame << 7) | d1r));

        synth.writeAddress(static_cast<uint8_t>(0xC0 + slot));
        synth.writeData(static_cast<uint8_t>((dt2 << 6) | d2r));
        synth.writeAddress(static_cast<uint8_t>(0xC0 + slot));
        synth.writeData(static_cast<uint8_t>(0x20u | (egsft << 6) | rev));

        synth.writeAddress(static_cast<uint8_t>(0xE0 + slot));
        synth.writeData(static_cast<uint8_t>(((15u - d1l) << 4) | rr));
    }
}

void TX81ZStandaloneEngine::uploadChannelPitch(int ch, float midiSemi) {
    auto& synth = synths_[static_cast<size_t>(ch / kVoicesPerChip)];
    const int localCh = ch % kVoicesPerChip;
    const float trps = static_cast<float>(static_cast<int>(voice_.vced[62]) - 24);
    const float pbr = static_cast<float>(voice_.vced[64]);
    const float bend = (static_cast<float>(pitchBend14_ - 8192) / 8192.0f) * pbr;
    const float shifted = std::clamp(midiSemi + trps + bend - 1.0f, 12.0f, 107.9f);
    const int whole = static_cast<int>(std::floor(shifted));
    const float frac = shifted - static_cast<float>(whole);
    const int oct = std::clamp((whole - 12) / 12, 0, 7);
    const int semi = whole - 12 - oct * 12;
    const uint8_t kc = static_cast<uint8_t>((oct << 4) | kSemiToKcNibble[std::clamp(semi, 0, 11)]);
    const uint8_t kf = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(frac * 64.0f)), 0, 63) << 2);

    synth.writeAddress(static_cast<uint8_t>(0x28 + localCh));
    synth.writeData(kc);
    synth.writeAddress(static_cast<uint8_t>(0x30 + localCh));
    synth.writeData(kf);
}

void TX81ZStandaloneEngine::keyOnChannel(int ch) {
    auto& synth = synths_[static_cast<size_t>(ch / kVoicesPerChip)];
    const uint8_t localCh = static_cast<uint8_t>(ch % kVoicesPerChip);
    const uint8_t mask = encodeOpzKeyMask(voice_.opEnableMask);
    synth.writeAddress(0x08);
    synth.writeData(localCh);
    synth.writeAddress(0x08);
    synth.writeData(static_cast<uint8_t>((mask << 3) | localCh));
}

void TX81ZStandaloneEngine::keyOffChannel(int ch) {
    auto& synth = synths_[static_cast<size_t>(ch / kVoicesPerChip)];
    synth.writeAddress(0x08);
    synth.writeData(static_cast<uint8_t>(ch % kVoicesPerChip));
}

int TX81ZStandaloneEngine::allocateVoice(uint8_t note) {
    if ((voice_.vced[63] & 1u) != 0)
        return 0;
    for (int i = 0; i < kNumVoices; ++i) {
        if (voices_[static_cast<size_t>(i)].active && voices_[static_cast<size_t>(i)].note == note)
            return i;
    }
    int best = -1;
    uint8_t bestLevel = UINT8_MAX;
    uint64_t bestAge = UINT64_MAX;
    for (int i = 0; i < kNumVoices; ++i) {
        const auto& v = voices_[static_cast<size_t>(i)];
        if (v.active || v.sustained)
            continue;
        const uint8_t level = channelLevel(static_cast<uint32_t>(i));
        if (level < bestLevel || (level == bestLevel && v.age < bestAge)) {
            bestLevel = level;
            bestAge = v.age;
            best = i;
        }
    }
    if (best >= 0)
        return best;
    for (int i = 0; i < kNumVoices; ++i) {
        const auto& v = voices_[static_cast<size_t>(i)];
        if (v.age < bestAge) {
            bestAge = v.age;
            best = i;
        }
    }
    return std::max(0, best);
}

void TX81ZStandaloneEngine::noteOn(uint8_t note, uint8_t velocity) {
    if (velocity == 0) {
        noteOff(note);
        return;
    }
    if ((voice_.vced[58] & 1u) != 0) {
        for (auto& synth : synths_) {
            synth.writeAddress(0x01);
            synth.writeData(0x02);
            synth.writeAddress(0x01);
            synth.writeData(0x00);
        }
    }
    const int ch = allocateVoice(note);
    auto& slot = voices_[static_cast<size_t>(ch)];
    const bool porta = (voice_.vced[69] != 0 || voice_.vced[66] > 0) && (slot.active || (voice_.vced[63] & 1u) != 0);
    slot.currentSemi = porta ? lastMonoSemi_ : static_cast<float>(note);
    slot.active = true;
    slot.sustained = false;
    slot.note = note;
    slot.velocity = velocity;
    slot.age = ++ageCounter_;
    lastMonoSemi_ = static_cast<float>(note);

    uploadChannelPatch(ch, velocity);
    uploadChannelPitch(ch, slot.currentSemi);
    keyOnChannel(ch);
}

void TX81ZStandaloneEngine::noteOff(uint8_t note) {
    for (int i = 0; i < kNumVoices; ++i) {
        auto& slot = voices_[static_cast<size_t>(i)];
        if (!slot.active || slot.note != note)
            continue;
        if (sustainDown_ && (voice_.vced[68] & 1u) != 0) {
            slot.sustained = true;
            slot.active = false;
            continue;
        }
        slot.active = false;
        slot.sustained = false;
        keyOffChannel(i);
    }
}

void TX81ZStandaloneEngine::setPitchBend(int value14) {
    pitchBend14_ = std::clamp(value14, 0, 16383);
    for (int ch = 0; ch < kNumVoices; ++ch)
        uploadChannelPitch(ch, voices_[static_cast<size_t>(ch)].currentSemi);
}

void TX81ZStandaloneEngine::setModWheel(uint8_t value7) {
    modWheel_ = value7 & 0x7Fu;
    uploadGlobalLfo();
}

void TX81ZStandaloneEngine::setChannelAftertouch(uint8_t value7) {
    aftertouch_ = value7 & 0x7Fu;
    uploadGlobalLfo();
}

void TX81ZStandaloneEngine::setSustain(bool down) {
    sustainDown_ = down;
    if (down)
        return;
    for (int i = 0; i < kNumVoices; ++i) {
        if (voices_[static_cast<size_t>(i)].sustained) {
            voices_[static_cast<size_t>(i)].sustained = false;
            keyOffChannel(i);
        }
    }
}

void TX81ZStandaloneEngine::resetAllControllers() {
    pitchBend14_ = 8192;
    modWheel_ = 0;
    aftertouch_ = 0;
    setSustain(false);
    uploadGlobalLfo();
    for (int ch = 0; ch < kNumVoices; ++ch)
        uploadChannelPitch(ch, voices_[static_cast<size_t>(ch)].currentSemi);
}

void TX81ZStandaloneEngine::allNotesOff() {
    sustainDown_ = false;
    for (int i = 0; i < kNumVoices; ++i) {
        voices_[static_cast<size_t>(i)].active = false;
        voices_[static_cast<size_t>(i)].sustained = false;
        keyOffChannel(i);
    }
}

void TX81ZStandaloneEngine::allSoundOff() {
    allNotesOff();
    reset();
}

void TX81ZStandaloneEngine::applyParamChange(uint8_t group, uint8_t param, uint8_t value) {
    const uint8_t v = value & 0x7Fu;
    if (group == 0x12) {
        if (param == 93) {
            voice_.opEnableMask = v & 0x0Fu;
            for (int ch = 0; ch < kNumVoices; ++ch) {
                if (voices_[static_cast<size_t>(ch)].active) {
                    const uint8_t mask = encodeOpzKeyMask(voice_.opEnableMask);
                    auto& synth = synths_[static_cast<size_t>(ch / kVoicesPerChip)];
                    synth.writeAddress(0x08);
                    synth.writeData(static_cast<uint8_t>((mask << 3) | (ch % kVoicesPerChip)));
                }
            }
            return;
        }
        if (param >= 87)
            return;
        voice_.vced[param] = v;
        if (param == 70)
            effects_.chorus = (v & 1u) != 0;
        clampVoicePatch(voice_);
        uploadGlobalLfo();
        for (int ch = 0; ch < kNumVoices; ++ch) {
            uploadChannelPatch(ch, voices_[static_cast<size_t>(ch)].velocity);
            uploadChannelPitch(ch, voices_[static_cast<size_t>(ch)].currentSemi);
        }
        char buf[24]{};
        std::snprintf(buf, sizeof(buf), "VCED P%02u = %3u  ", param, voice_.vced[param]);
        lastEditLine_ = buf;
        editFlashTicks_ = 120;
        return;
    }
    if (group == 0x13 && param < kAcedSize) {
        voice_.aced[param] = v;
        clampVoicePatch(voice_);
        for (int ch = 0; ch < kNumVoices; ++ch)
            uploadChannelPatch(ch, voices_[static_cast<size_t>(ch)].velocity);
        char buf[24]{};
        std::snprintf(buf, sizeof(buf), "ACED P%02u = %3u  ", param, voice_.aced[param]);
        lastEditLine_ = buf;
        editFlashTicks_ = 120;
    }
}

void TX81ZStandaloneEngine::applyEffectParamChange(uint8_t subparam, uint8_t value) {
    const uint8_t v = value & 0x7Fu;
    if (subparam == 0) effects_.delayTime = std::min<uint8_t>(v, 127);
    if (subparam == 1) effects_.delayPitch = std::min<uint8_t>(v, 48);
    if (subparam == 2) effects_.delayFeedback = std::min<uint8_t>(v, 7);
    if (subparam == 3) effects_.delayLevel = std::min<uint8_t>(v, 99);
    if (subparam == 4) effects_.panSelect = std::min<uint8_t>(v, 2);
    if (subparam == 5) effects_.panDirection = v & 1u;
    if (subparam == 6) effects_.panRange = std::min<uint8_t>(v, 99);
}

void TX81ZStandaloneEngine::handleMidiMessage(const uint8_t* data, size_t len) {
    if (data == nullptr || len == 0)
        return;
    const uint8_t status = data[0];
    if (status == 0xF0 && len >= 7 && data[1] == 0x43 && (data[2] & 0xF0) == 0x10) {
        const uint8_t group = data[3];
        if (group == 0x10 && len >= 8 && data[4] == 0x7C) {
            // In TX81Z SysEx, effect parameter 4 is pan direction and 5 is pan select, the reverse of their EFEDS order.
            const uint8_t param = data[5];
            applyEffectParamChange((param == 4 || param == 5) ? static_cast<uint8_t>(param ^ 1u) : param, data[6]);
            return;
        }
        applyParamChange(group, data[4], data[5]);
        return;
    }
    const uint8_t hi = status & 0xF0u;
    if (hi == 0x90 && len >= 3) { noteOn(data[1] & 0x7Fu, data[2] & 0x7Fu); return; }
    if (hi == 0x80 && len >= 3) { noteOff(data[1] & 0x7Fu); return; }
    if (hi == 0xE0 && len >= 3) { setPitchBend((data[2] << 7) | (data[1] & 0x7F)); return; }
    if (hi == 0xD0 && len >= 2) { setChannelAftertouch(data[1] & 0x7Fu); return; }
    if (hi == 0xB0 && len >= 3) {
        const uint8_t cc = data[1] & 0x7Fu;
        const uint8_t val = data[2] & 0x7Fu;
        if (cc == 1) { setModWheel(val); return; }
        if (cc == 64) { setSustain(val >= 64); return; }
        if (cc == 120) { allSoundOff(); return; }
        if (cc == 121) { resetAllControllers(); return; }
        if (cc == 123) { allNotesOff(); }
    }
}

void TX81ZStandaloneEngine::stepControl() {
    ++ctrlDivider_;
    if (ctrlDivider_ < 64)
        return;
    ctrlDivider_ = 0;
    if (editFlashTicks_ > 0)
        --editFlashTicks_;
    const uint8_t pt = voice_.vced[66];
    if (pt == 0)
        return;
    const float rate = std::max(0.02f, (100.0f - static_cast<float>(pt)) * 0.04f);
    for (int ch = 0; ch < kNumVoices; ++ch) {
        auto& s = voices_[static_cast<size_t>(ch)];
        const float target = static_cast<float>(s.note);
        const float diff = target - s.currentSemi;
        if (std::fabs(diff) < 0.005f)
            continue;
        s.currentSemi += std::clamp(diff, -rate, rate);
        uploadChannelPitch(ch, s.currentSemi);
    }
}

void TX81ZStandaloneEngine::processAudio(float* outL, float* outR, int numSamples, double sampleRate) {
    const double safeRate = (sampleRate > 8000.0) ? sampleRate : 8000.0;
    const double step = Ym2414Synth::NATIVE_RATE_HZ / safeRate;
    for (int i = 0; i < numSamples; ++i) {
        resampFrac_ += step;
        while (resampFrac_ >= 1.0) {
            resampFrac_ -= 1.0;
            stepControl();
            float nl = 0.0f;
            float nr = 0.0f;
            for (int c = 0; c < kNumChips; ++c) {
                bool active = (c == 0) || (synths_[static_cast<size_t>(c)].activeChannelMask() != 0u);
                for (int v = 0; !active && v < kVoicesPerChip; ++v) {
                    const auto& slot = voices_[static_cast<size_t>(c * kVoicesPerChip + v)];
                    active = slot.active || slot.sustained;
                }
                if (!active)
                    continue;
                float cl = 0.0f;
                float cr = 0.0f;
                synths_[static_cast<size_t>(c)].generateNative(cl, cr);
                nl += cl;
                nr += cr;
            }
            histL_[0] = histL_[1]; histL_[1] = histL_[2]; histL_[2] = histL_[3]; histL_[3] = nl;
            histR_[0] = histR_[1]; histR_[1] = histR_[2]; histR_[2] = histR_[3]; histR_[3] = nr;
        }
        const float t = static_cast<float>(resampFrac_);
        outL[i] = Ym2414Synth::hermite(histL_[0], histL_[1], histL_[2], histL_[3], t);
        outR[i] = Ym2414Synth::hermite(histR_[0], histR_[1], histR_[2], histR_[3], t);
    }
}

uint32_t TX81ZStandaloneEngine::activeChannelMask() const {
    uint32_t mask = 0;
    for (int c = 0; c < kNumChips; ++c)
        mask |= static_cast<uint32_t>(synths_[static_cast<size_t>(c)].activeChannelMask()) << (c * kVoicesPerChip);
    return mask;
}

uint8_t TX81ZStandaloneEngine::channelLevel(uint32_t ch) const {
    if (ch >= static_cast<uint32_t>(kNumVoices))
        return 0;
    return synths_[ch / kVoicesPerChip].channelLevel(ch % kVoicesPerChip);
}

HD44780::Snapshot TX81ZStandaloneEngine::lcdSnapshot() const {
    if (editFlashTicks_ > 0 && !lastEditLine_.empty())
        return HD44780::fromStrings("EDIT (NO ROM)   ", lastEditLine_);
    char row1[24]{};
    const char prefix = bankLabel_.empty() ? 'I' : bankLabel_[0];
    const int num = (patchIndex_ % 32) + 1;
    std::snprintf(row1, sizeof(row1), "%c%02d  %-10.10s ", prefix, num, voice_.name().c_str());
    return HD44780::fromStrings("PLAY (NO ROM)   ", row1);
}

uint16_t TX81ZStandaloneEngine::heldNoteCount() const {
    uint16_t n = 0;
    for (const auto& v : voices_) {
        if (v.active)
            ++n;
    }
    return n;
}

} // namespace tx81z
