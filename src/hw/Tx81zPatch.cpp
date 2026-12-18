// SPDX-License-Identifier: MPL-2.0
#include "Tx81zPatch.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace tx81z {
namespace {

constexpr uint8_t clamp7(uint8_t v, uint8_t hi) {
    return std::min<uint8_t>(v, hi);
}

// 64-entry TX81Z coarse frequency table: bit-packed (dt2 << 4) | mul,
// derived directly from the 4 OPM/OPZ inharmonic detune factors (1.00, 1.41, 1.57, 1.73)
// times 16 multipliers (0.5, 1..15) sorted ascending.
constexpr std::array<uint8_t, 64> kCrsToDt2Mul = {{
    0x00,0x10,0x20,0x30, 0x01,0x11,0x21,0x31,
    0x02,0x12,0x03,0x22, 0x32,0x04,0x13,0x23,
    0x05,0x33,0x14,0x06, 0x24,0x34,0x07,0x15,
    0x25,0x08,0x16,0x35, 0x09,0x26,0x17,0x0A,
    0x36,0x27,0x0B,0x18, 0x0C,0x37,0x28,0x19,
    0x0D,0x38,0x0E,0x29, 0x1A,0x0F,0x39,0x1B,
    0x2A,0x1C,0x2B,0x3A, 0x1D,0x2C,0x3B,0x1E,
    0x2D,0x3C,0x1F,0x2E, 0x3D,0x2F,0x3E,0x3F
}};

constexpr double kDt2Factor[4] = { 1.0, 1.41421356, 1.5700, 1.7320508 };

void unpackCommon78(const uint8_t* src, VoicePatch& v) {
    v.vced.fill(0);
    v.aced.fill(0);
    v.opEnableMask = 0x0F;
    for (int op = 0; op < 4; ++op) {
        const size_t s = static_cast<size_t>(op * 10);
        const size_t d = static_cast<size_t>(op * 13);
        v.vced[d + 0] = src[s + 0] & 0x1F;        // AR
        v.vced[d + 1] = src[s + 1] & 0x1F;        // D1R
        v.vced[d + 2] = src[s + 2] & 0x1F;        // D2R
        v.vced[d + 3] = src[s + 3] & 0x0F;        // RR
        v.vced[d + 4] = src[s + 4] & 0x0F;        // D1L
        v.vced[d + 5] = src[s + 5] & 0x7F;        // LS
        v.vced[d + 6] = (src[s + 9] >> 3) & 0x03; // RS
        v.vced[d + 7] = (src[s + 6] >> 3) & 0x07; // EBS
        v.vced[d + 8] = (src[s + 6] >> 6) & 0x01; // AME
        v.vced[d + 9] = src[s + 6] & 0x07;        // KVS
        v.vced[d + 10] = src[s + 7] & 0x7F;       // OUT
        v.vced[d + 11] = src[s + 8] & 0x3F;       // CRS
        v.vced[d + 12] = src[s + 9] & 0x07;       // DET
    }
    v.vced[52] = src[40] & 0x07;        // ALG
    v.vced[53] = (src[40] >> 3) & 0x07; // FBL
    v.vced[54] = src[41] & 0x7F;        // LFS
    v.vced[55] = src[42] & 0x7F;        // LFD
    v.vced[56] = src[43] & 0x7F;        // PMD
    v.vced[57] = src[44] & 0x7F;        // AMD
    v.vced[58] = (src[40] >> 6) & 0x01; // SYNC
    v.vced[59] = src[45] & 0x03;        // LFW
    v.vced[60] = (src[45] >> 4) & 0x07; // PMS
    v.vced[61] = (src[45] >> 2) & 0x03; // AMS
    v.vced[62] = src[46] & 0x3F;        // TRPS
    v.vced[63] = (src[48] >> 3) & 0x01; // MONO/POLY
    v.vced[64] = src[47] & 0x0F;        // PBR
    v.vced[65] = src[48] & 0x01;        // PORTA MODE
    v.vced[66] = src[49] & 0x7F;        // PORTA TIME
    v.vced[67] = src[50] & 0x7F;        // FC VOL
    v.vced[68] = (src[48] >> 2) & 0x01; // SUSTAIN
    v.vced[69] = (src[48] >> 1) & 0x01; // PORTA ON
    v.vced[70] = (src[48] >> 4) & 0x01; // CHORUS
    v.vced[71] = src[51] & 0x7F;        // MW PITCH
    v.vced[72] = src[52] & 0x7F;        // MW AMP
    v.vced[73] = src[53] & 0x7F;        // BC PITCH
    v.vced[74] = src[54] & 0x7F;        // BC AMP
    v.vced[75] = src[55] & 0x7F;        // BC PITCH BIAS
    v.vced[76] = src[56] & 0x7F;        // BC EG BIAS
    for (size_t i = 0; i < 10; ++i)
        v.vced[77 + i] = src[57 + i] & 0x7F;
    v.vced[87] = 99; v.vced[88] = 99; v.vced[89] = 99;
    v.vced[90] = 50; v.vced[91] = 50; v.vced[92] = 50;
}

void unpackAced11(const uint8_t* src, VoicePatch& v) {
    for (int op = 0; op < 4; ++op) {
        const uint8_t b0 = src[static_cast<size_t>(op * 2)];
        const uint8_t b1 = src[static_cast<size_t>(op * 2 + 1)];
        const size_t d = static_cast<size_t>(op * 5);
        v.aced[d + 0] = (b0 >> 3) & 0x01; // FIX
        v.aced[d + 1] = b0 & 0x07;        // FIXRG
        v.aced[d + 2] = b1 & 0x0F;        // FINE
        v.aced[d + 3] = (b1 >> 4) & 0x07; // OSW
        v.aced[d + 4] = (b0 >> 4) & 0x03; // EGSFT
    }
    v.aced[20] = src[8] & 0x07;  // REV
    v.aced[21] = src[9] & 0x7F;  // FC PITCH
    v.aced[22] = src[10] & 0x7F; // FC AMP
}

void packCommon67(const VoicePatch& v, uint8_t* dst) {
    for (int op = 0; op < 4; ++op) {
        const size_t s = static_cast<size_t>(op * 13);
        const size_t d = static_cast<size_t>(op * 10);
        dst[d + 0] = v.vced[s + 0] & 0x1F;
        dst[d + 1] = v.vced[s + 1] & 0x1F;
        dst[d + 2] = v.vced[s + 2] & 0x1F;
        dst[d + 3] = v.vced[s + 3] & 0x0F;
        dst[d + 4] = v.vced[s + 4] & 0x0F;
        dst[d + 5] = clamp7(v.vced[s + 5], 99);
        dst[d + 6] = static_cast<uint8_t>(((v.vced[s + 8] & 1) << 6)
                                        | ((v.vced[s + 7] & 7) << 3)
                                        | (v.vced[s + 9] & 7));
        dst[d + 7] = clamp7(v.vced[s + 10], 99);
        dst[d + 8] = v.vced[s + 11] & 0x3F;
        dst[d + 9] = static_cast<uint8_t>(((v.vced[s + 6] & 3) << 3)
                                        | clamp7(v.vced[s + 12], 6));
    }
    dst[40] = static_cast<uint8_t>(((v.vced[58] & 1) << 6) | ((v.vced[53] & 7) << 3) | (v.vced[52] & 7));
    dst[41] = clamp7(v.vced[54], 99);
    dst[42] = clamp7(v.vced[55], 99);
    dst[43] = clamp7(v.vced[56], 99);
    dst[44] = clamp7(v.vced[57], 99);
    dst[45] = static_cast<uint8_t>(((v.vced[60] & 7) << 4) | ((v.vced[61] & 3) << 2) | (v.vced[59] & 3));
    dst[46] = clamp7(v.vced[62], 48);
    dst[47] = clamp7(v.vced[64], 12);
    dst[48] = static_cast<uint8_t>(((v.vced[70] & 1) << 4) | ((v.vced[63] & 1) << 3)
                                 | ((v.vced[68] & 1) << 2) | ((v.vced[69] & 1) << 1)
                                 | (v.vced[65] & 1));
    dst[49] = clamp7(v.vced[66], 99);
    dst[50] = clamp7(v.vced[67], 99);
    dst[51] = clamp7(v.vced[71], 99);
    dst[52] = clamp7(v.vced[72], 99);
    dst[53] = clamp7(v.vced[73], 99);
    dst[54] = clamp7(v.vced[74], 99);
    dst[55] = clamp7(v.vced[75], 99);
    dst[56] = clamp7(v.vced[76], 99);
    for (size_t i = 0; i < 10; ++i) {
        const uint8_t c = v.vced[77 + i];
        dst[57 + i] = (c >= 0x20 && c <= 0x7E) ? c : static_cast<uint8_t>(' ');
    }
}

void packAced11(const VoicePatch& v, uint8_t* dst) {
    for (int op = 0; op < 4; ++op) {
        const size_t s = static_cast<size_t>(op * 5);
        dst[static_cast<size_t>(op * 2)] = static_cast<uint8_t>(
            ((v.aced[s + 4] & 3) << 4) | ((v.aced[s + 0] & 1) << 3) | (v.aced[s + 1] & 7));
        dst[static_cast<size_t>(op * 2 + 1)] = static_cast<uint8_t>(
            ((v.aced[s + 3] & 7) << 4) | (v.aced[s + 2] & 0x0F));
    }
    dst[8] = v.aced[20] & 0x07;
    dst[9] = clamp7(v.aced[21], 99);
    dst[10] = clamp7(v.aced[22], 99);
}

void parseSysexFrame(const uint8_t* msg, size_t len, ParsedSysex& out) {
    if (len < 8 || msg[0] != 0xF0 || msg[len - 1] != 0xF7 || msg[1] != 0x43)
        return;
    const uint8_t sub = msg[2] & 0xF0;
    const uint8_t fmt = msg[3];
    if (sub != 0x00)
        return;
    const size_t count = (static_cast<size_t>(msg[4] & 0x7F) << 7) | (msg[5] & 0x7F);
    if (len < 8 + count)
        return;
    const uint8_t* payload = msg + 6;
    if (fmt == 0x03 && count == kVcedSize) {
        VoicePatch v = makeInitVoice();
        std::memcpy(v.vced.data(), payload, kVcedSize);
        if (out.hasSingleAced) {
            v.aced = out.pendingAced;
            out.hasSingleAced = false;
        }
        clampVoicePatch(v);
        out.voices.push_back(v);
        out.hasSingleVced = true;
        return;
    }
    if (fmt == 0x04 && count == kVmemBankVoices * kVmemVoiceSize) {
        for (size_t i = 0; i < kVmemBankVoices; ++i)
            out.voices.push_back(unpackVmem128Voice(payload + i * kVmemVoiceSize));
        return;
    }
    if (fmt != 0x7E || count < 10)
        return;
    if (count == 33 && std::memcmp(payload, "LM  8976AE", 10) == 0) {
        std::memcpy(out.pendingAced.data(), payload + 10, kAcedSize);
        out.hasSingleAced = true;
        return;
    }
    if (count == 10 + 32 * kPmemPerfSize && std::memcmp(payload, "LM  8976PM", 10) == 0) {
        for (size_t i = 0; i < 24; ++i)
            out.perfs.push_back(unpackPmem76(payload + 10 + i * kPmemPerfSize));
        return;
    }
    if (count == 10 + kEfedsSize && std::memcmp(payload, "LM  8976S2", 10) == 0) {
        const uint8_t* e = payload + 10;
        out.efeds.delayTime = clamp7(e[0], 127);
        out.efeds.delayPitch = clamp7(e[1], 48);
        out.efeds.delayFeedback = clamp7(e[2], 7);
        out.efeds.delayLevel = clamp7(e[3], 99);
        out.efeds.panSelect = clamp7(e[4], 2);
        out.efeds.panDirection = e[5] & 1;
        out.efeds.panRange = clamp7(e[6], 99);
        out.hasEfeds = true;
    }
}

} // namespace

std::string VoicePatch::name() const {
    std::string out(10, ' ');
    for (size_t i = 0; i < 10; ++i) {
        const uint8_t c = vced[77 + i];
        out[i] = (c >= 0x20 && c <= 0x7E) ? static_cast<char>(c) : ' ';
    }
    return out;
}

void VoicePatch::setName(const std::string& s) {
    for (size_t i = 0; i < 10; ++i) {
        const char ch = (i < s.size() && s[i] >= 0x20 && s[i] <= 0x7E) ? s[i] : ' ';
        vced[77 + i] = static_cast<uint8_t>(ch);
    }
}

VoicePatch makeInitVoice() {
    static constexpr uint8_t kInitRom78[78] = {
        0x1f,0x1f,0x00,0x0f,0x0f,0x00,0x00,0x00,0x04,0x03,
        0x1f,0x1f,0x00,0x0f,0x0f,0x00,0x00,0x00,0x04,0x03,
        0x1f,0x1f,0x00,0x0f,0x0f,0x00,0x00,0x00,0x04,0x03,
        0x1f,0x1f,0x00,0x0f,0x0f,0x00,0x00,0x5a,0x04,0x03,
        0x00,0x23,0x00,0x00,0x00,0x62,0x18,0x04,0x04,0x00,
        0x28,0x32,0x00,0x00,0x00,0x32,0x00,
        'I','N','I','T',' ','V','O','I','C','E',
        0,0,0,0,0,0,0,0,0,0,0
    };
    return unpackRom78Voice(kInitRom78);
}

uint8_t yamahaChecksum(const uint8_t* data, size_t len) {
    uint32_t sum = 0;
    for (size_t i = 0; i < len; ++i)
        sum += data[i];
    return static_cast<uint8_t>((0u - sum) & 0x7Fu);
}

void clampVoicePatch(VoicePatch& v) {
    for (int op = 0; op < 4; ++op) {
        const size_t d = static_cast<size_t>(op * 13);
        v.vced[d + 0] = clamp7(v.vced[d + 0], 31);
        v.vced[d + 1] = clamp7(v.vced[d + 1], 31);
        v.vced[d + 2] = clamp7(v.vced[d + 2], 31);
        v.vced[d + 3] = clamp7(v.vced[d + 3], 15);
        v.vced[d + 4] = clamp7(v.vced[d + 4], 15);
        v.vced[d + 5] = clamp7(v.vced[d + 5], 99);
        v.vced[d + 6] = clamp7(v.vced[d + 6], 3);
        v.vced[d + 7] = clamp7(v.vced[d + 7], 7);
        v.vced[d + 8] = clamp7(v.vced[d + 8], 1);
        v.vced[d + 9] = clamp7(v.vced[d + 9], 7);
        v.vced[d + 10] = clamp7(v.vced[d + 10], 99);
        v.vced[d + 11] = clamp7(v.vced[d + 11], 63);
        v.vced[d + 12] = clamp7(v.vced[d + 12], 6);
        const size_t a = static_cast<size_t>(op * 5);
        v.aced[a + 0] = clamp7(v.aced[a + 0], 1);
        v.aced[a + 1] = clamp7(v.aced[a + 1], 7);
        v.aced[a + 2] = clamp7(v.aced[a + 2], 15);
        v.aced[a + 3] = clamp7(v.aced[a + 3], 7);
        v.aced[a + 4] = (op == 3) ? 0 : clamp7(v.aced[a + 4], 3);
    }
    v.vced[52] = clamp7(v.vced[52], 7);
    v.vced[53] = clamp7(v.vced[53], 7);
    v.vced[54] = clamp7(v.vced[54], 99);
    v.vced[55] = clamp7(v.vced[55], 99);
    v.vced[56] = clamp7(v.vced[56], 99);
    v.vced[57] = clamp7(v.vced[57], 99);
    v.vced[58] = clamp7(v.vced[58], 1);
    v.vced[59] = clamp7(v.vced[59], 3);
    v.vced[60] = clamp7(v.vced[60], 7);
    v.vced[61] = clamp7(v.vced[61], 3);
    v.vced[62] = clamp7(v.vced[62], 48);
    v.vced[63] = clamp7(v.vced[63], 1);
    v.vced[64] = clamp7(v.vced[64], 12);
    v.vced[65] = clamp7(v.vced[65], 1);
    v.vced[66] = clamp7(v.vced[66], 99);
    v.vced[67] = clamp7(v.vced[67], 99);
    v.vced[68] = clamp7(v.vced[68], 1);
    v.vced[69] = clamp7(v.vced[69], 1);
    v.vced[70] = clamp7(v.vced[70], 1);
    v.vced[71] = clamp7(v.vced[71], 99);
    v.vced[72] = clamp7(v.vced[72], 99);
    v.vced[73] = clamp7(v.vced[73], 99);
    v.vced[74] = clamp7(v.vced[74], 99);
    v.vced[75] = clamp7(v.vced[75], 99);
    v.vced[76] = clamp7(v.vced[76], 99);
    for (size_t i = 77; i < 87; ++i)
        v.vced[i] = (v.vced[i] >= 0x20 && v.vced[i] <= 0x7E) ? v.vced[i] : static_cast<uint8_t>(' ');
    v.vced[87] = 99; v.vced[88] = 99; v.vced[89] = 99;
    v.vced[90] = 50; v.vced[91] = 50; v.vced[92] = 50;
    v.aced[20] = clamp7(v.aced[20], 7);
    v.aced[21] = clamp7(v.aced[21], 99);
    v.aced[22] = clamp7(v.aced[22], 99);
    v.opEnableMask &= 0x0F;
}

VoicePatch unpackRom78Voice(const uint8_t* rom78) {
    VoicePatch v;
    unpackCommon78(rom78, v);
    unpackAced11(rom78 + 67, v);
    clampVoicePatch(v);
    return v;
}

void packRom78Voice(const VoicePatch& v, uint8_t* out78) {
    std::memset(out78, 0, 78);
    packCommon67(v, out78);
    packAced11(v, out78 + 67);
}

VoicePatch unpackVmem128Voice(const uint8_t* vmem128) {
    VoicePatch v;
    unpackCommon78(vmem128, v);
    unpackAced11(vmem128 + 73, v);
    clampVoicePatch(v);
    return v;
}

void packVmem128Voice(const VoicePatch& v, uint8_t* out128) {
    std::memset(out128, 0, 128);
    packCommon67(v, out128);
    out128[67] = 99; out128[68] = 99; out128[69] = 99;
    out128[70] = 50; out128[71] = 50; out128[72] = 50;
    packAced11(v, out128 + 73);
}

PerformancePatch unpackPmem76(const uint8_t* pmem76) {
    PerformancePatch p;
    for (size_t i = 0; i < 8; ++i) {
        const uint8_t* s = pmem76 + i * 8;
        auto& in = p.inst[i];
        in.maxNotes = s[0] & 0x0F;
        in.voiceMsb = (s[0] >> 4) & 0x01;
        in.outAssign = (s[0] >> 5) & 0x03;
        in.voiceLsb = s[1] & 0x7F;
        in.rcvCh = std::min<uint8_t>(s[2] & 0x1F, 16);
        in.lfoSelect = (s[2] >> 5) & 0x03;
        in.limitLow = s[3] & 0x7F;
        in.limitHigh = s[4] & 0x7F;
        in.detune = std::min<uint8_t>(s[5] & 0x0F, 14);
        in.noteShift = std::min<uint8_t>(s[6] & 0x3F, 48);
        in.microTune = (s[6] >> 6) & 0x01;
        in.volume = std::min<uint8_t>(s[7] & 0x7F, 99);
    }
    p.microTable = std::min<uint8_t>(pmem76[64] & 0x0F, 12);
    p.assignMode = pmem76[65] & 0x01;
    p.effectSelect = (pmem76[65] >> 1) & 0x03;
    p.microKey = std::min<uint8_t>((pmem76[65] >> 3) & 0x0F, 11);
    p.name.assign(10, ' ');
    for (size_t i = 0; i < 10; ++i) {
        const uint8_t c = pmem76[66 + i];
        p.name[i] = (c >= 0x20 && c <= 0x7E) ? static_cast<char>(c) : ' ';
    }
    return p;
}

void packPmem76(const PerformancePatch& p, uint8_t* out76) {
    std::memset(out76, 0, kPmemPerfSize);
    for (size_t i = 0; i < 8; ++i) {
        const auto& in = p.inst[i];
        uint8_t* d = out76 + i * 8;
        d[0] = static_cast<uint8_t>(((in.outAssign & 3) << 5) | ((in.voiceMsb & 1) << 4) | (in.maxNotes & 0x0F));
        d[1] = in.voiceLsb & 0x7F;
        d[2] = static_cast<uint8_t>(((in.lfoSelect & 3) << 5) | (std::min<uint8_t>(in.rcvCh, 16) & 0x1F));
        d[3] = in.limitLow & 0x7F;
        d[4] = in.limitHigh & 0x7F;
        d[5] = std::min<uint8_t>(in.detune, 14);
        d[6] = static_cast<uint8_t>(((in.microTune & 1) << 6) | (std::min<uint8_t>(in.noteShift, 48) & 0x3F));
        d[7] = std::min<uint8_t>(in.volume, 99);
    }
    out76[64] = std::min<uint8_t>(p.microTable, 12);
    out76[65] = static_cast<uint8_t>(((std::min<uint8_t>(p.microKey, 11) & 0x0F) << 3)
                                   | ((p.effectSelect & 3) << 1) | (p.assignMode & 1));
    for (size_t i = 0; i < 10; ++i) {
        const char ch = (i < p.name.size() && p.name[i] >= 0x20 && p.name[i] <= 0x7E) ? p.name[i] : ' ';
        out76[66 + i] = static_cast<uint8_t>(ch);
    }
}

std::vector<uint8_t> encodeVcedSysex(const VoicePatch& v, uint8_t ch0to15) {
    VoicePatch clean = v;
    clampVoicePatch(clean);
    std::vector<uint8_t> out{0xF0, 0x43, static_cast<uint8_t>(ch0to15 & 0x0F), 0x03, 0x00, 0x5D};
    out.insert(out.end(), clean.vced.begin(), clean.vced.end());
    out.push_back(yamahaChecksum(clean.vced.data(), clean.vced.size()));
    out.push_back(0xF7);
    return out;
}

std::vector<uint8_t> encodeAcedSysex(const VoicePatch& v, uint8_t ch0to15) {
    VoicePatch clean = v;
    clampVoicePatch(clean);
    std::vector<uint8_t> payload{'L','M',' ',' ','8','9','7','6','A','E'};
    payload.insert(payload.end(), clean.aced.begin(), clean.aced.end());
    std::vector<uint8_t> out{0xF0, 0x43, static_cast<uint8_t>(ch0to15 & 0x0F), 0x7E, 0x00, 0x21};
    out.insert(out.end(), payload.begin(), payload.end());
    out.push_back(yamahaChecksum(payload.data(), payload.size()));
    out.push_back(0xF7);
    return out;
}

std::vector<uint8_t> encodeVmemBankSysex(const std::vector<VoicePatch>& voices32, uint8_t ch0to15) {
    std::vector<uint8_t> body(kVmemBankVoices * kVmemVoiceSize, 0);
    const VoicePatch init = makeInitVoice();
    for (size_t i = 0; i < kVmemBankVoices; ++i) {
        const VoicePatch& v = (i < voices32.size()) ? voices32[i] : init;
        packVmem128Voice(v, body.data() + i * kVmemVoiceSize);
    }
    std::vector<uint8_t> out{0xF0, 0x43, static_cast<uint8_t>(ch0to15 & 0x0F), 0x04, 0x20, 0x00};
    out.insert(out.end(), body.begin(), body.end());
    out.push_back(yamahaChecksum(body.data(), body.size()));
    out.push_back(0xF7);
    return out;
}

std::vector<uint8_t> encodePmemBankSysex(const std::vector<PerformancePatch>& perfs24, uint8_t ch0to15) {
    // ROM B1:$E2B8 emits 32 * 76 + 10 = 2442 bytes (0x13 0x0A); slots 24..31 are blank padding.
    std::vector<uint8_t> payload{'L','M',' ',' ','8','9','7','6','P','M'};
    payload.resize(10 + 32 * kPmemPerfSize, 0);
    PerformancePatch blank;
    for (size_t i = 0; i < 32; ++i) {
        const PerformancePatch& p = (i < perfs24.size()) ? perfs24[i] : blank;
        packPmem76(p, payload.data() + 10 + i * kPmemPerfSize);
    }
    std::vector<uint8_t> out{0xF0, 0x43, static_cast<uint8_t>(ch0to15 & 0x0F), 0x7E, 0x13, 0x0A};
    out.insert(out.end(), payload.begin(), payload.end());
    out.push_back(yamahaChecksum(payload.data(), payload.size()));
    out.push_back(0xF7);
    return out;
}

std::vector<uint8_t> encodeParamChange(uint8_t ch0to15, uint8_t group, uint8_t param, uint8_t value) {
    return {
        0xF0, 0x43, static_cast<uint8_t>(0x10u | (ch0to15 & 0x0Fu)),
        static_cast<uint8_t>(group & 0x7Fu),
        static_cast<uint8_t>(param & 0x7Fu),
        static_cast<uint8_t>(value & 0x7Fu),
        0xF7
    };
}

std::vector<uint8_t> encodeEffectParamChange(uint8_t ch0to15, uint8_t subparam, uint8_t value) {
    return {
        0xF0, 0x43, static_cast<uint8_t>(0x10u | (ch0to15 & 0x0Fu)),
        0x10, 0x7C,
        static_cast<uint8_t>(subparam & 0x7Fu),
        static_cast<uint8_t>(value & 0x7Fu),
        0xF7
    };
}

ParsedSysex parseTx81zSysex(const uint8_t* data, size_t len) {
    ParsedSysex out;
    if (data == nullptr || len == 0)
        return out;
    size_t i = 0;
    while (i < len) {
        if (data[i] != 0xF0) {
            ++i;
            continue;
        }
        size_t end = i + 1;
        while (end < len && data[end] != 0xF7)
            ++end;
        if (end >= len)
            break;
        parseSysexFrame(data + i, end - i + 1, out);
        i = end + 1;
    }
    return out;
}

uint8_t crsToDt2Mul(uint8_t crs0to63) {
    return kCrsToDt2Mul[crs0to63 & 0x3F];
}

double tx81zFrequencyRatio(uint8_t crs0to63, uint8_t fine0to15) {
    const uint8_t packed = kCrsToDt2Mul[crs0to63 & 0x3F];
    const uint8_t mul = packed & 0x0F;
    const uint8_t dt2 = (packed >> 4) & 0x03;
    const double base = (mul == 0) ? 0.5 : static_cast<double>(mul);
    const double step = (mul == 0) ? (0.5 / 16.0) : (1.0 / 16.0);
    return (base + static_cast<double>(fine0to15 & 0x0F) * step) * kDt2Factor[dt2];
}

double tx81zFixedHz(uint8_t crs0to63, uint8_t fine0to15, uint8_t fixRange0to7) {
    const uint8_t packed = static_cast<uint8_t>((((fixRange0to7 & 0x07u) << 4) + (crs0to63 & 0x3Fu)) & 0x7Fu);
    const uint8_t rg = (packed >> 4) & 0x07u;
    const uint8_t fxf = packed & 0x0Fu;
    const uint32_t base = (fxf == 0) ? 8u : (static_cast<uint32_t>(fxf) << 4);
    return static_cast<double>((base | (fine0to15 & 0x0Fu)) << rg);
}

} // namespace tx81z
