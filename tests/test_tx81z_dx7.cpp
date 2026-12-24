// SPDX-License-Identifier: MPL-2.0
#include "DumpPath.h"
#include "dsp/Dx7ToTx81z.h"
#include "dsp/TX81ZStandaloneEngine.h"
#include "hw/Tx81zPatch.h"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

namespace {

int gFails = 0;

void check(bool cond, const char* msg) {
    if (cond)
        return;
    std::fprintf(stderr, "FAIL: %s\n", msg);
    ++gFails;
}

bool isVoiceLegal(const tx81z::VoicePatch& v) {
    tx81z::VoicePatch copy = v;
    tx81z::clampVoicePatch(copy);
    for (uint8_t b : v.vced) {
        if ((b & 0x80u) != 0) return false;
    }
    for (uint8_t b : v.aced) {
        if ((b & 0x80u) != 0) return false;
    }
    return copy.vced == v.vced && copy.aced == v.aced;
}

double estimateFreqHz(const float* buf, size_t n, double sampleRate) {
    const size_t start = n / 3;
    const size_t end = (n * 5) / 6;
    int crossings = 0;
    double first = 0.0;
    double last = 0.0;
    for (size_t i = start + 1; i < end; ++i) {
        if (buf[i - 1] <= 0.0f && buf[i] > 0.0f) {
            const double frac = -static_cast<double>(buf[i - 1]) / static_cast<double>(buf[i] - buf[i - 1]);
            const double pos = static_cast<double>(i - 1) + frac;
            if (crossings == 0)
                first = pos;
            last = pos;
            ++crossings;
        }
    }
    if (crossings < 6 || last <= first)
        return 0.0;
    return sampleRate * static_cast<double>(crossings - 1) / (last - first);
}

void testFixedModeAndLfoAccuracy() {
    // TX81Z-003: factory FIX-mode CRS/FIXRG/FINE examples vs ROM B1:$9DD7.
    struct FixExample {
        uint8_t crs;
        uint8_t rg;
        uint8_t fine;
        double expectedHz;
        const char* label;
    };
    const FixExample examples[] = {
        { 37, 3,  0, 2560.0, "A14 DynoWurlie OP4 FIX 2560 Hz" },
        { 60, 1, 15, 3312.0, "A14 DynoWurlie OP3 FIX 3312 Hz" },
        { 63, 2, 15, 8160.0, "D18 Alarm Call OP1 FIX 8160 Hz" },
        { 17, 6,  0, 2048.0, "D18 Alarm Call OP2 FIX 2048 Hz" },
        { 50, 0,  0,  256.0, "D28 Snare 1 OP4 FIX 256 Hz" },
    };
    for (const auto& ex : examples) {
        const double calcHz = tx81z::tx81zFixedHz(ex.crs, ex.fine, ex.rg);
        std::printf("  tx81zFixedHz(%u,%u,%u) = %.1f Hz (expect %.1f Hz)\n",
                    ex.crs, ex.fine, ex.rg, calcHz, ex.expectedHz);
        check(std::fabs(calcHz - ex.expectedHz) < 0.01, ex.label);

        auto v = tx81z::makeInitVoice();
        v.vced[52] = 7;          // ALG=7 (all carriers)
        v.opEnableMask = 0x08;   // OP1 only
        const size_t d = 3 * 13;
        const size_t a = 3 * 5;
        v.vced[d + 9] = 0;       // KVS=0
        v.vced[d + 10] = 90;     // OUT=90
        v.vced[d + 11] = ex.crs;
        v.aced[a + 0] = 1;       // FIX=1
        v.aced[a + 1] = ex.rg;
        v.aced[a + 2] = ex.fine;
        v.aced[a + 3] = 0;       // sine

        tx81z::TX81ZStandaloneEngine eng;
        eng.setAuthenticDac(false);
        eng.loadVoice(v, "INT", 0);
        eng.noteOn(69, 100);
        constexpr double kSr = 96000.0;
        constexpr int kFrames = 14400; // 150 ms
        std::vector<float> l(kFrames, 0.0f), r(kFrames, 0.0f);
        eng.processAudio(l.data(), r.data(), kFrames, kSr);
        const double hz = estimateFreqHz(l.data(), l.size(), kSr);
        const double cents = (hz > 1.0) ? (1200.0 * std::log2(hz / ex.expectedHz)) : 9999.0;
        std::printf("  Standalone %s -> %.2f Hz (%.2f cents)\n", ex.label, hz, cents);
        check(std::fabs(cents) < 2.0, ex.label);
    }

    // Regression: MUL=0 / FIXFREQ=0 FINE 8..15 must not alias onto FINE 0..7, and ratio step is 1/16.
    check(std::fabs(tx81z::tx81zFrequencyRatio(0, 1) - 0.5625) < 1e-9, "tx81zFrequencyRatio(0, 1) == 0.5625");
    check(std::fabs(tx81z::tx81zFrequencyRatio(0, 7) - 0.9375) < 1e-9, "tx81zFrequencyRatio(0, 7) == 0.9375");
    check(std::fabs(tx81z::tx81zFrequencyRatio(0, 8) - 1.0000) < 1e-9, "tx81zFrequencyRatio(0, 8) == 1.0000");
    check(std::fabs(tx81z::tx81zFixedHz(0, 8, 0) - 16.0) < 1e-9, "tx81zFixedHz(0, 8, 0) == 16 Hz");
    check(std::fabs(tx81z::tx81zFixedHz(0, 15, 0) - 23.0) < 1e-9, "tx81zFixedHz(0, 15, 0) == 23 Hz");
    {
        auto testOp1Freq = [](uint8_t fix, uint8_t rg, uint8_t fine, double expectHz, const char* label) {
            auto v = tx81z::makeInitVoice();
            v.vced[52] = 7;
            v.opEnableMask = 0x08;
            const size_t d = 3 * 13, a = 3 * 5;
            v.vced[d + 9] = 0;
            v.vced[d + 10] = 90;
            v.vced[d + 11] = 0; // CRS=0 -> MUL=0 (0.5x) or FXF=0 (8 Hz base)
            v.aced[a + 0] = fix;
            v.aced[a + 1] = rg;
            v.aced[a + 2] = fine;
            v.aced[a + 3] = 0;
            tx81z::TX81ZStandaloneEngine eng;
            eng.setAuthenticDac(false);
            eng.loadVoice(v, "INT", 0);
            eng.noteOn(69, 100);
            std::vector<float> l(14400, 0.0f), r(14400, 0.0f);
            eng.processAudio(l.data(), r.data(), 14400, 96000.0);
            const double hz = estimateFreqHz(l.data(), l.size(), 96000.0);
            const double cents = (hz > 1.0) ? (1200.0 * std::log2(hz / expectHz)) : 9999.0;
            std::printf("  Standalone %s -> %.2f Hz (expect %.2f Hz, %.2f cents)\n", label, hz, expectHz, cents);
            check(std::fabs(cents) < 3.0, label);
        };
        testOp1Freq(0, 0, 8, 440.0, "MUL=0 FINE=8 plays 1.0x (440 Hz), not 0.5x");
        testOp1Freq(1, 4, 8, 256.0, "FIXFREQ=0 RG=4 FINE=8 plays 256 Hz, not 128 Hz");
    }

    // TX81Z-004: Standalone LFO modulation period at LFS = 10, 35, 50, 99.
    struct LfoCase { uint8_t lfs; double expectedPeriodSec; double renderSec; const char* label; };
    const LfoCase lfoCases[] = {
        { 10, 1.8748, 4.5, "Standalone LFS=10 period ~1.87 s" },
        { 35, 0.1512, 1.0, "Standalone LFS=35 period ~0.151 s" },
        { 50, 0.0756, 0.5, "Standalone LFS=50 period ~0.0756 s" },
        { 99, 0.0189, 0.2, "Standalone LFS=99 period ~0.0189 s" },
    };
    for (const auto& c : lfoCases) {
        auto v = tx81z::makeInitVoice();
        v.vced[52] = 7;          // ALG=7
        v.opEnableMask = 0x08;   // OP1 only
        v.vced[3 * 13 + 8] = 1;  // AME=1
        v.vced[3 * 13 + 9] = 0;  // KVS=0
        v.vced[3 * 13 + 10] = 99;
        v.vced[54] = c.lfs;      // LFS
        v.vced[57] = 99;         // AMD=99
        v.vced[58] = 1;          // LFO sync on key-on
        v.vced[59] = 1;          // square wave
        v.vced[61] = 3;          // AMS=3

        tx81z::TX81ZStandaloneEngine eng;
        eng.setAuthenticDac(false);
        eng.loadVoice(v, "INT", 0);
        eng.noteOn(93, 127);     // A6 = 1760 Hz carrier
        constexpr double kSr = 48000.0;
        const int frames = static_cast<int>(kSr * c.renderSec);
        std::vector<float> l(static_cast<size_t>(frames), 0.0f), r(static_cast<size_t>(frames), 0.0f);
        eng.processAudio(l.data(), r.data(), frames, kSr);

        // Measure rising transitions of 1.5 ms RMS envelope.
        constexpr size_t kWin = 72; // 1.5 ms at 48 kHz
        std::vector<double> env;
        env.reserve(l.size() / kWin);
        double maxEnv = 0.0;
        for (size_t i = 0; i + kWin <= l.size(); i += kWin) {
            double acc = 0.0;
            for (size_t j = 0; j < kWin; ++j)
                acc += static_cast<double>(l[i + j]) * static_cast<double>(l[i + j]);
            const double rms = std::sqrt(acc / static_cast<double>(kWin));
            env.push_back(rms);
            maxEnv = std::max(maxEnv, rms);
        }
        const double thresh = maxEnv * 0.5;
        std::vector<double> rises;
        for (size_t w = 2; w < env.size(); ++w) {
            if (env[w - 1] < thresh && env[w] >= thresh)
                rises.push_back(static_cast<double>(w) * static_cast<double>(kWin) / kSr);
        }
        double period = 0.0;
        if (rises.size() >= 2)
            period = (rises.back() - rises.front()) / static_cast<double>(rises.size() - 1);
        const double relErr = std::fabs(period - c.expectedPeriodSec) / c.expectedPeriodSec;
        std::printf("  %s -> %.4f s (expect %.4f s, err=%.1f%%, edges=%zu)\n",
                    c.label, period, c.expectedPeriodSec, relErr * 100.0, rises.size());
        check(rises.size() >= 2 && relErr < 0.08, c.label);
    }
}

} // namespace

int main() {
    // Also verify standalone engine plays INIT VOICE cleanly at 440 Hz.
    {
        tx81z::TX81ZStandaloneEngine eng;
        eng.noteOn(69, 100);
        std::vector<float> l(4800, 0.0f), r(4800, 0.0f);
        eng.processAudio(l.data(), r.data(), 4800, 48000.0);
        float peak = 0.0f;
        for (size_t i = 0; i < l.size(); ++i)
            peak = std::max(peak, std::max(std::fabs(l[i]), std::fabs(r[i])));
        check(peak > 0.05f && peak <= 1.0f, "Standalone engine plays INIT VOICE");
        eng.applyParamChange(0x12, 52, 4);
        eng.applyParamChange(0x13, 3, 2);
        eng.applyParamChange(0x11, 52, 7);
        check(eng.currentVoice().algorithm() == 4 && eng.currentVoice().aced[3] == 2,
              "Standalone engine accepts 0x12/0x13 and ignores 0x11");
        const uint8_t panDirection[8] = {0xF0, 0x43, 0x10, 0x10, 0x7C, 4, 1, 0xF7};
        const uint8_t panSelect[8] = {0xF0, 0x43, 0x10, 0x10, 0x7C, 5, 2, 0xF7};
        eng.handleMidiMessage(panDirection, sizeof(panDirection));
        eng.handleMidiMessage(panSelect, sizeof(panSelect));
        std::printf("  Standalone SysEx effect 4 = 1, 5 = 2: pan direction %d, pan select %d\n",
                    eng.currentEffects().panDirection, eng.currentEffects().panSelect);
        check(eng.currentEffects().panDirection == 1 && eng.currentEffects().panSelect == 2,
              "Standalone engine reads SysEx effect parameter 4 as pan direction and 5 as pan select");
    }
    testFixedModeAndLfoAccuracy();
    // As with the ROM, 4 carriers in ALG 8 play at the level of 1 carrier in ALG 1.
    {
        const auto rmsDb = [](uint8_t alg, uint8_t kvs, uint8_t velocity) {
            auto v = tx81z::makeInitVoice();
            v.vced[52] = alg;
            v.vced[53] = 0;
            for (size_t d = 0; d < 52; d += 13) {
                v.vced[d + 9] = kvs;
                v.vced[d + 10] = 90;
            }
            tx81z::TX81ZStandaloneEngine eng;
            eng.setAuthenticDac(false);
            eng.loadVoice(v, "INT", 0);
            eng.noteOn(60, velocity);
            std::vector<float> l(24000, 0.0f), r(24000, 0.0f);
            eng.processAudio(l.data(), r.data(), 24000, 48000.0);
            double sumSq = 0.0;
            for (size_t i = 12000; i < l.size(); ++i)
                sumSq += static_cast<double>(l[i]) * l[i];
            return 10.0 * std::log10(sumSq / 12000.0 + 1.0e-30);
        };
        const double alg1Db = rmsDb(0, 0, 127);
        const double alg8Db = rmsDb(7, 0, 127);
        std::printf("  Standalone OUT 90 at velocity 127: ALG 1 %.2f dB, ALG 8 %.2f dB\n", alg1Db, alg8Db);
        check(std::fabs(alg8Db - alg1Db) < 1.5, "4 carriers play at the level of 1 carrier, as with the ROM");

        // As with the ROM, velocity adds TL steps of 0.75 dB. Each case is {KVS, velocity, steps}.
        const int velocityCases[3][3] = {{1, 127, 6}, {4, 64, 15}, {7, 32, 39}};
        for (const auto& c : velocityCases) {
            const double drop = alg8Db - rmsDb(7, static_cast<uint8_t>(c[0]), static_cast<uint8_t>(c[1]));
            std::printf("  Standalone KVS %d at velocity %d: %.2f dB below KVS 0, firmware %.2f dB\n", c[0], c[1], drop,
                        c[2] * 0.75);
            check(std::fabs(drop - c[2] * 0.75) < 0.5, "Velocity attenuates as the firmware does");
        }
    }

    const std::string dumpDir = tx81z_test::findDumpDir();
    const std::string zp = dumpDir.empty() ? std::string{} : (dumpDir + "/yamaha_dx7_voice-rom-cartridges.zip");
    if (!std::filesystem::exists(zp)) {
        std::printf("SKIP: DX7 ROM cartridge archive not present\n");
        return (gFails == 0) ? 0 : 1;
    }

    const char* members[4] = {
        "yamaha_dx7_voicerom_cartridges/yamaha_dx7_voicerom1_bank-a.bin",
        "yamaha_dx7_voicerom_cartridges/yamaha_dx7_voicerom1_bank-b.bin",
        "yamaha_dx7_voicerom_cartridges/yamaha_dx7_voicerom2_bank-a.bin",
        "yamaha_dx7_voicerom_cartridges/yamaha_dx7_voicerom2_bank-b.bin",
    };

    tx81z::TX81ZStandaloneEngine eng;
    int total = 0;
    int audible = 0;
    bool anyBad = false;
    for (int b = 0; b < 4; ++b) {
        const auto raw = tx81z_test::readZipMember(zp, members[b]);
        check(raw.size() == tx81z::kDx7RawBankBytes, members[b]);
        if (raw.size() != tx81z::kDx7RawBankBytes)
            continue;
        bool anyHi = false;
        for (uint8_t x : raw) {
            if ((x & 0x80u) != 0) anyHi = true;
        }
        check(!anyHi, "DX7 ROM bank has 0 bytes >= 0x80");

        std::vector<tx81z::VoicePatch> converted;
        check(tx81z::parseAndConvertDx7Bank(raw.data(), raw.size(), converted), "DX7 raw bank parse");
        check(converted.size() == 32, "DX7 converted count == 32");

        // Wrap in 4,104 B DX7 VMEM .syx and verify runtime .syx import matches.
        std::vector<uint8_t> dxSyx{0xF0, 0x43, 0x00, 0x09, 0x20, 0x00};
        dxSyx.insert(dxSyx.end(), raw.begin(), raw.end());
        dxSyx.push_back(tx81z::sysexChecksum(raw.data(), raw.size()));
        dxSyx.push_back(0xF7);
        std::vector<tx81z::VoicePatch> fromSyx;
        check(tx81z::parseAndConvertDx7Bank(dxSyx.data(), dxSyx.size(), fromSyx), "DX7 .syx import");
        check(fromSyx.size() == 32 && fromSyx[0].name() == converted[0].name(), "DX7 .syx matches raw");

        // Round-trip converted TX81Z bank through VMEM .syx.
        const auto txSyx = tx81z::encodeVmemBankSysex(converted);
        const auto parsed = tx81z::parseTx81zSysex(txSyx.data(), txSyx.size());
        check(parsed.voices.size() == 32, "TX81Z VMEM round-trip size");

        for (size_t i = 0; i < converted.size(); ++i) {
            ++total;
            check(isVoiceLegal(converted[i]), "Converted voice legal");
            eng.reset();
            eng.loadVoice(converted[i], "DX", static_cast<int>(i));
            eng.noteOn(60, 110);
            std::vector<float> l(9600, 0.0f), r(9600, 0.0f);
            eng.processAudio(l.data(), r.data(), 9600, 48000.0);
            float vp = 0.0f;
            for (size_t s = 0; s < l.size(); ++s) {
                if (!std::isfinite(l[s]) || !std::isfinite(r[s]))
                    anyBad = true;
                vp = std::max(vp, std::max(std::fabs(l[s]), std::fabs(r[s])));
            }
            if (vp <= 1e-3f) {
                std::vector<float> l2(48000, 0.0f), r2(48000, 0.0f);
                eng.processAudio(l2.data(), r2.data(), 48000, 48000.0);
                for (size_t s = 0; s < l2.size(); ++s)
                    vp = std::max(vp, std::max(std::fabs(l2[s]), std::fabs(r2[s])));
            }
            if (vp > 1e-3f)
                ++audible;
        }
        std::printf("Bank %d: [0]=%s [10]=%s [31]=%s\n", b,
                    converted[0].name().c_str(), converted[10].name().c_str(), converted[31].name().c_str());
    }
    std::printf("DX7 total=%d audible=%d bad=%d\n", total, audible, anyBad ? 1 : 0);
    check(total == 128 && audible == 128 && !anyBad, "All 128 converted DX7 voices audible and finite");
    std::printf("test_tx81z_dx7: %d failures\n", gFails);
    return (gFails == 0) ? 0 : 1;
}
