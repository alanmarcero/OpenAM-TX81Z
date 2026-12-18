// SPDX-License-Identifier: MPL-2.0
#include "Dx7ToTx81z.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace tx81z {
namespace {

struct Dx7Op {
    uint8_t r[4]{};
    uint8_t l[4]{};
    uint8_t rs = 0;
    uint8_t det = 7;
    uint8_t ams = 0;
    uint8_t kvs = 0;
    uint8_t ol = 0;
    uint8_t fixed = 0;
    uint8_t fc = 1;
    uint8_t ff = 0;
    uint8_t ls = 0;
};

struct Dx7Voice {
    Dx7Op op[6]{}; // indexed 0=OP1 .. 5=OP6
    uint8_t alg = 0;
    uint8_t fb = 0;
    uint8_t lfs = 35;
    uint8_t lfd = 0;
    uint8_t lpmd = 0;
    uint8_t lamd = 0;
    uint8_t lks = 0;
    uint8_t lfw = 0;
    uint8_t lpms = 3;
    uint8_t trps = 24;
    char name[10]{};
};

Dx7Voice unpackDx7Vmem(const uint8_t* raw) {
    Dx7Voice d;
    for (int wire = 0; wire < 6; ++wire) {
        const uint8_t* p = raw + wire * 17;
        auto& o = d.op[5 - wire]; // DX7 VMEM stores OP6 first, OP1 last.
        o.r[0] = p[0] & 0x7F; o.r[1] = p[1] & 0x7F; o.r[2] = p[2] & 0x7F; o.r[3] = p[3] & 0x7F;
        o.l[0] = p[4] & 0x7F; o.l[1] = p[5] & 0x7F; o.l[2] = p[6] & 0x7F; o.l[3] = p[7] & 0x7F;
        o.ls = std::min<uint8_t>(std::max<uint8_t>(p[9] & 0x7F, p[10] & 0x7F), 99);
        o.rs = p[12] & 0x07;
        o.det = std::min<uint8_t>((p[12] >> 3) & 0x0F, 14);
        o.ams = p[13] & 0x03;
        o.kvs = (p[13] >> 2) & 0x07;
        o.ol = std::min<uint8_t>(p[14] & 0x7F, 99);
        o.fixed = p[15] & 0x01;
        o.fc = (p[15] >> 1) & 0x1F;
        o.ff = std::min<uint8_t>(p[16] & 0x7F, 99);
    }
    d.alg = raw[110] & 0x1F;
    d.fb = raw[111] & 0x07;
    d.lfs = std::min<uint8_t>(raw[112] & 0x7F, 99);
    d.lfd = std::min<uint8_t>(raw[113] & 0x7F, 99);
    d.lpmd = std::min<uint8_t>(raw[114] & 0x7F, 99);
    d.lamd = std::min<uint8_t>(raw[115] & 0x7F, 99);
    d.lks = raw[116] & 0x01;
    d.lfw = std::min<uint8_t>((raw[116] >> 1) & 0x07, 5);
    d.lpms = (raw[116] >> 4) & 0x07;
    d.trps = std::min<uint8_t>(raw[117] & 0x3F, 48);
    for (int i = 0; i < 10; ++i) {
        const uint8_t c = raw[118 + i] & 0x7F;
        d.name[i] = (c >= 0x20 && c <= 0x7E) ? static_cast<char>(c) : ' ';
    }
    return d;
}

Dx7Voice unpackDx7Vced(const uint8_t* raw) {
    Dx7Voice d;
    for (int wire = 0; wire < 6; ++wire) {
        const uint8_t* p = raw + wire * 21;
        auto& o = d.op[5 - wire];
        o.r[0] = p[0] & 0x7F; o.r[1] = p[1] & 0x7F; o.r[2] = p[2] & 0x7F; o.r[3] = p[3] & 0x7F;
        o.l[0] = p[4] & 0x7F; o.l[1] = p[5] & 0x7F; o.l[2] = p[6] & 0x7F; o.l[3] = p[7] & 0x7F;
        o.ls = std::min<uint8_t>(std::max<uint8_t>(p[9] & 0x7F, p[10] & 0x7F), 99);
        o.rs = p[13] & 0x07;
        o.ams = p[14] & 0x03;
        o.kvs = p[15] & 0x07;
        o.ol = std::min<uint8_t>(p[16] & 0x7F, 99);
        o.fixed = p[17] & 0x01;
        o.fc = p[18] & 0x1F;
        o.ff = std::min<uint8_t>(p[19] & 0x7F, 99);
        o.det = std::min<uint8_t>(p[20] & 0x0F, 14);
    }
    d.alg = raw[134] & 0x1F;
    d.fb = raw[135] & 0x07;
    d.lfs = std::min<uint8_t>(raw[137] & 0x7F, 99);
    d.lfd = std::min<uint8_t>(raw[138] & 0x7F, 99);
    d.lpmd = std::min<uint8_t>(raw[139] & 0x7F, 99);
    d.lamd = std::min<uint8_t>(raw[140] & 0x7F, 99);
    d.lks = raw[141] & 0x01;
    d.lfw = std::min<uint8_t>(raw[142] & 0x07, 5);
    d.lpms = raw[143] & 0x07;
    d.trps = std::min<uint8_t>(raw[144] & 0x3F, 48);
    for (int i = 0; i < 10; ++i) {
        const uint8_t c = raw[145 + i] & 0x7F;
        d.name[i] = (c >= 0x20 && c <= 0x7E) ? static_cast<char>(c) : ' ';
    }
    return d;
}

// TX81Z 8 algorithm carrier bitmasks (bit 0=OP1 .. bit 3=OP4).
constexpr uint8_t kTxCarrierMask[8] = {
    0x01, // Alg 1: 4->3->2->1
    0x01, // Alg 2: (4+3)->2->1
    0x01, // Alg 3: 4+(3->2)->1
    0x01, // Alg 4: (4->3)+2->1
    0x05, // Alg 5: (4->3) + (2->1)
    0x07, // Alg 6: 4->(3+2+1)
    0x07, // Alg 7: (4->3) + 2 + 1
    0x0F  // Alg 8: 4 + 3 + 2 + 1
};

struct AlgProjection {
    uint8_t txAlg;
    int8_t dxOp[4]; // 0-based DX7 op index for TX81Z OP1, OP2, OP3, OP4 (-1 if unused)
};

// Best structural 6-op -> 4-op projection for each of DX7's 32 algorithms (1-based alg in comment).
// Two candidates per DX7 algorithm let the scorer pick the louder active carrier/modulator branch.
constexpr AlgProjection kProjA[32] = {
    {4, {0,1,2,3}}, {4, {0,1,2,3}}, {4, {0,1,3,4}}, {4, {0,1,3,4}}, // 1..4
    {4, {0,1,2,3}}, {4, {0,1,2,3}}, {3, {0,1,2,3}}, {3, {0,1,2,3}}, // 5..8
    {3, {0,1,2,3}}, {1, {3,4,5,2}}, {1, {3,4,5,2}}, {1, {2,3,4,5}}, // 9..12
    {1, {2,3,4,5}}, {4, {0,1,2,3}}, {4, {0,1,2,3}}, {1, {0,1,2,4}}, // 13..16
    {1, {0,1,2,4}}, {2, {0,1,3,4}}, {5, {0,3,4,5}}, {5, {0,1,3,2}}, // 17..20
    {4, {0,2,3,5}}, {5, {0,2,3,5}}, {5, {1,3,4,5}}, {6, {0,1,2,5}}, // 21..24
    {6, {0,1,3,5}}, {4, {0,1,3,4}}, {4, {0,1,3,4}}, {4, {2,3,5,4}}, // 25..28
    {6, {0,1,4,5}}, {4, {0,2,3,4}}, {6, {0,1,2,5}}, {7, {0,1,2,3}}, // 29..32
};

constexpr AlgProjection kProjB[32] = {
    {0, {2,3,4,5}}, {0, {2,3,4,5}}, {4, {0,2,3,5}}, {4, {0,2,3,5}}, // 1..4
    {4, {2,3,4,5}}, {4, {2,3,4,5}}, {4, {0,1,2,4}}, {4, {0,1,2,4}}, // 5..8
    {4, {0,1,2,4}}, {0, {0,1,2,5}}, {0, {0,1,2,5}}, {4, {0,1,2,4}}, // 9..12
    {4, {0,1,2,4}}, {2, {2,3,4,5}}, {2, {2,3,4,5}}, {4, {0,1,2,3}}, // 13..16
    {4, {0,1,2,3}}, {0, {0,3,4,5}}, {6, {0,3,4,1}}, {6, {0,1,3,5}}, // 17..20
    {5, {0,1,3,5}}, {6, {0,2,3,5}}, {6, {0,1,3,4}}, {7, {0,1,2,3}}, // 21..24
    {7, {0,1,2,3}}, {6, {0,1,3,4}}, {6, {0,1,3,4}}, {6, {0,2,5,3}}, // 25..28
    {7, {0,1,2,4}}, {6, {0,1,2,5}}, {7, {0,1,2,3}}, {7, {0,2,4,5}}, // 29..32
};

// DX7 carrier bitmasks (bit 0=OP1 .. bit 5=OP6) per Yamaha DX7 Owner's Manual.
constexpr uint8_t kDx7CarrierMask[32] = {
    0x05,0x05,0x09,0x09, 0x15,0x15,0x05,0x05,
    0x05,0x09,0x09,0x05, 0x05,0x05,0x05,0x01,
    0x01,0x01,0x19,0x0B, 0x1B,0x1D,0x1B,0x1F,
    0x1F,0x0B,0x0B,0x25, 0x17,0x27,0x1F,0x3F
};

int scoreProjection(const Dx7Voice& d, const AlgProjection& p) {
    int score = 0;
    const uint8_t dxC = kDx7CarrierMask[d.alg];
    const uint8_t txC = kTxCarrierMask[p.txAlg];
    for (int i = 0; i < 4; ++i) {
        const int idx = p.dxOp[i];
        if (idx < 0 || idx >= 6)
            continue;
        const int ol = d.op[idx].ol;
        const bool isDxCarrier = (dxC & (1u << idx)) != 0;
        const bool isTxCarrier = (txC & (1u << i)) != 0;
        score += ol * (isTxCarrier ? 3 : 2);
        if (isDxCarrier && isTxCarrier)
            score += ol * 2;
        if (idx == 5 && i == 3 && d.fb > 0)
            score += d.fb * 12;
    }
    return score;
}

void findClosestRatio(double targetRatio, uint8_t& outCrs, uint8_t& outFine) {
    const double clamped = std::clamp(targetRatio, 0.5, 27.6);
    double bestErr = 1e9;
    outCrs = 4;
    outFine = 0;
    for (uint8_t crs = 0; crs < 64; ++crs) {
        for (uint8_t fine = 0; fine < 16; ++fine) {
            const double r = tx81zFrequencyRatio(crs, fine);
            const double err = std::fabs(std::log(r / clamped));
            if (err < bestErr) {
                bestErr = err;
                outCrs = crs;
                outFine = fine;
            }
        }
    }
}

void findClosestFixed(double targetHz, uint8_t& outCrs, uint8_t& outFine, uint8_t& outRange) {
    const double clamped = std::clamp(targetHz, 8.0, 32000.0);
    double bestErr = 1e9;
    outCrs = 0;
    outFine = 0;
    outRange = 0;
    for (uint8_t rg = 0; rg < 8; ++rg) {
        for (uint8_t crs = 0; crs < 64; crs += 4) {
            for (uint8_t fine = 0; fine < 16; ++fine) {
                const double hz = tx81zFixedHz(crs, fine, rg);
                const double err = std::fabs(std::log(hz / clamped));
                if (err < bestErr) {
                    bestErr = err;
                    outCrs = crs;
                    outFine = fine;
                    outRange = rg;
                }
            }
        }
    }
}

uint8_t mapDx7Lfw(uint8_t dxLfw) {
    switch (dxLfw) {
        case 0: return 2; // triangle
        case 1: return 0; // saw down
        case 2: return 0; // saw up
        case 3: return 1; // square
        case 4: return 2; // sine -> triangle
        default: return 3; // S&H
    }
}

uint8_t mapRate(uint8_t r99, int maxOut, int minOut) {
    const int v = static_cast<int>(std::lround((static_cast<double>(std::min<uint8_t>(r99, 99)) * maxOut) / 99.0));
    return static_cast<uint8_t>(std::clamp(v, minOut, maxOut));
}

VoicePatch convertVoiceStruct(const Dx7Voice& d) {
    VoicePatch v = makeInitVoice();
    AlgProjection proj = (scoreProjection(d, kProjB[d.alg]) > scoreProjection(d, kProjA[d.alg]))
        ? kProjB[d.alg] : kProjA[d.alg];

    // Measure energy of dropped active operators to optionally substitute richer TX81Z waveforms.
    bool used[6]{};
    for (int i = 0; i < 4; ++i) {
        if (proj.dxOp[i] >= 0 && proj.dxOp[i] < 6)
            used[proj.dxOp[i]] = true;
    }
    int droppedModOl = 0;
    for (int i = 0; i < 6; ++i) {
        if (!used[i] && (kDx7CarrierMask[d.alg] & (1u << i)) == 0)
            droppedModOl = std::max(droppedModOl, static_cast<int>(d.op[i].ol));
    }

    // Guarantee at least one audible carrier if the source DX7 voice has any active operator.
    const uint8_t txC = kTxCarrierMask[proj.txAlg];
    int maxKeptCarrierOl = 0;
    for (int i = 0; i < 4; ++i) {
        if ((txC & (1u << i)) != 0 && proj.dxOp[i] >= 0)
            maxKeptCarrierOl = std::max(maxKeptCarrierOl, static_cast<int>(d.op[proj.dxOp[i]].ol));
    }
    if (maxKeptCarrierOl == 0) {
        int loudest = -1;
        int bestOl = 0;
        for (int i = 0; i < 6; ++i) {
            if (d.op[i].ol > bestOl) {
                bestOl = d.op[i].ol;
                loudest = i;
            }
        }
        if (loudest >= 0)
            proj.dxOp[0] = static_cast<int8_t>(loudest);
    }

    for (int op1to4 = 1; op1to4 <= 4; ++op1to4) {
        const int wire = opNumToWireSlot(op1to4);
        const size_t vd = static_cast<size_t>(wire * 13);
        const size_t ad = static_cast<size_t>(wire * 5);
        const int idx = proj.dxOp[op1to4 - 1];
        if (idx < 0 || idx >= 6) {
            v.vced[vd + 10] = 0;
            continue;
        }
        const auto& src = d.op[idx];
        const bool isCarrier = (txC & (1u << (op1to4 - 1))) != 0;
        const bool silent = (src.ol == 0 || (src.l[0] == 0 && src.l[1] == 0 && src.l[2] == 0));

        const uint8_t ar = silent ? 31u : mapRate(src.r[0], 31, 1);
        const int sustain = (src.l[2] * 7 + src.l[1] * 3) / 10;
        const uint8_t d1l = static_cast<uint8_t>(std::clamp((sustain * 15) / 99, 0, 15));
        const uint8_t d1r = (src.l[2] >= 94 && src.l[1] >= 94) ? 0u : mapRate(src.r[1], 31, 1);
        const uint8_t d2r = (src.l[2] + 4 < src.l[1] && src.l[2] < 90) ? mapRate(src.r[2], 20, 0) : 0u;
        const uint8_t rr = mapRate(src.r[3], 15, 1);

        int ol = silent ? 0 : static_cast<int>(src.ol);
        uint8_t osw = 0; // W1 pure sine
        if (!silent && !isCarrier && droppedModOl >= 70 && op1to4 == 4) {
            osw = (droppedModOl >= 88) ? 2u : 1u; // W3/W2 enriches folded 2-op stacks
            ol = std::min(99, ol + 4);
        }
        if (!silent && isCarrier && ol > 70)
            ol = std::min(99, ol);

        uint8_t crs = 4;
        uint8_t fine = 0;
        uint8_t fixRg = 0;
        if (src.fixed == 0) {
            const double base = (src.fc == 0) ? 0.5 : static_cast<double>(src.fc);
            const double ratio = base * (1.0 + static_cast<double>(src.ff) * 0.01);
            findClosestRatio(ratio, crs, fine);
        }
        if (src.fixed != 0) {
            const double hz = std::pow(10.0, static_cast<double>(src.fc & 0x03) + static_cast<double>(src.ff) * 0.01);
            findClosestFixed(hz, crs, fine, fixRg);
        }

        v.vced[vd + 0] = ar;
        v.vced[vd + 1] = d1r;
        v.vced[vd + 2] = d2r;
        v.vced[vd + 3] = rr;
        v.vced[vd + 4] = d1l;
        v.vced[vd + 5] = static_cast<uint8_t>(std::min<int>(src.ls, 99));
        v.vced[vd + 6] = static_cast<uint8_t>((src.rs * 3) / 7);
        v.vced[vd + 7] = 0;
        v.vced[vd + 8] = (src.ams > 0) ? 1u : 0u;
        v.vced[vd + 9] = std::min<uint8_t>(src.kvs, 7);
        v.vced[vd + 10] = static_cast<uint8_t>(std::clamp(ol, 0, 99));
        v.vced[vd + 11] = crs;
        v.vced[vd + 12] = static_cast<uint8_t>((src.det * 6) / 14);

        v.aced[ad + 0] = src.fixed & 1u;
        v.aced[ad + 1] = fixRg;
        v.aced[ad + 2] = fine;
        v.aced[ad + 3] = osw;
        v.aced[ad + 4] = 0;
    }

    v.vced[52] = proj.txAlg & 0x07u;
    v.vced[53] = d.fb & 0x07u;
    v.vced[54] = d.lfs;
    v.vced[55] = d.lfd;
    v.vced[56] = d.lpmd;
    v.vced[57] = d.lamd;
    v.vced[58] = d.lks;
    v.vced[59] = mapDx7Lfw(d.lfw);
    v.vced[60] = d.lpms;
    v.vced[61] = 2;
    v.vced[62] = d.trps;
    v.vced[63] = 0; // poly
    v.vced[64] = 2; // +/- 2 semitones default pitch bend
    v.vced[68] = 1; // sustain enabled
    v.vced[71] = 35; // MW pitch sensitivity
    v.setName(std::string(d.name, 10));
    clampVoicePatch(v);
    return v;
}

} // namespace

VoicePatch convertDx7VmemToTx81z(const uint8_t* dx7Vmem128) {
    if (dx7Vmem128 == nullptr)
        return makeInitVoice();
    return convertVoiceStruct(unpackDx7Vmem(dx7Vmem128));
}

bool parseAndConvertDx7Bank(const uint8_t* data, size_t len, std::vector<VoicePatch>& outVoices) {
    outVoices.clear();
    if (data == nullptr || len == 0)
        return false;
    if (len == kDx7RawBankBytes) {
        for (size_t i = 0; i < len; ++i) {
            if ((data[i] & 0x80u) != 0)
                return false;
        }
        outVoices.reserve(kDx7BankVoices);
        for (size_t i = 0; i < kDx7BankVoices; ++i)
            outVoices.push_back(convertDx7VmemToTx81z(data + i * kDx7VmemSize));
        return true;
    }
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
        const size_t flen = end - i + 1;
        const uint8_t* m = data + i;
        if (flen >= 4104 && m[1] == 0x43 && (m[2] & 0xF0) == 0x00 && m[3] == 0x09 && m[4] == 0x20 && m[5] == 0x00) {
            for (size_t v = 0; v < kDx7BankVoices; ++v)
                outVoices.push_back(convertDx7VmemToTx81z(m + 6 + v * kDx7VmemSize));
        }
        if (flen >= 163 && m[1] == 0x43 && (m[2] & 0xF0) == 0x00 && m[3] == 0x00 && m[4] == 0x01 && m[5] == 0x1B) {
            outVoices.push_back(convertVoiceStruct(unpackDx7Vced(m + 6)));
        }
        i = end + 1;
    }
    return !outVoices.empty();
}

} // namespace tx81z
