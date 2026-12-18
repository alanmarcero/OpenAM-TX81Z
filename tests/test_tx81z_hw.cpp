// SPDX-License-Identifier: MPL-2.0
#include "DumpPath.h"
#include "hw/HD63B03XP.h"
#include "hw/TX81ZBoard.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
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

std::vector<uint8_t> loadV16Rom() {
    const std::string dumpDir = tx81z_test::findDumpDir();
    const std::string zp = dumpDir.empty() ? std::string{} : (dumpDir + "/yamaha_tx81z_v1.6.zip");
    if (!std::filesystem::exists(zp))
        return {};
    const std::string tmp = "/tmp/tx81z_v16_hw.bin";
    const std::string cmd = "unzip -p \"" + zp + "\" \"TX81Z-v1.6.bin\" > \"" + tmp + "\" 2>/dev/null";
    if (std::system(cmd.c_str()) != 0)
        return {};
    std::ifstream in(tmp, std::ios::binary);
    std::vector<uint8_t> out((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::remove(tmp.c_str());
    return out;
}

double estimateFreqHz(const float* buf, size_t n, double sampleRate) {
    // Sub-sample interpolated zero-crossing estimator over steady-state portion.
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

void testCpuPrimitives() {
    tx81z::HD63B03XP cpu;
    std::array<uint8_t, 65536> mem{};
    mem.fill(0x01); // NOP
    uint8_t p6Ddr = 0xF8;
    uint8_t p6Latch = 0x08;
    uint8_t romBank = 1;
    std::array<uint8_t, 0x8000> bank0{};
    bank0.fill(0x01);

    // Vectors: RESET=$8000, CMI=$8100, IRQ1=$8200.
    mem[0xFFFE] = 0x80; mem[0xFFFF] = 0x00;
    mem[0xFFEC] = 0x81; mem[0xFFED] = 0x00;
    mem[0xFFF8] = 0x82; mem[0xFFF9] = 0x00;

    // Main: CLI; BRA $8001
    mem[0x8000] = 0x0E;
    mem[0x8001] = 0x20; mem[0x8002] = 0xFE;
    // CMI ISR: INC $0040; LDAA #$12; STAA $1B (write-0-clear CMF without prior read); RTI
    mem[0x8100] = 0x7C; mem[0x8101] = 0x00; mem[0x8102] = 0x40;
    mem[0x8103] = 0x86; mem[0x8104] = 0x12;
    mem[0x8105] = 0x97; mem[0x8106] = 0x1B;
    mem[0x8107] = 0x3B;
    // IRQ1 ISR: INC $0041; AIM #$FE,$14 (disable IRQ1E); RTI
    mem[0x8200] = 0x7C; mem[0x8201] = 0x00; mem[0x8202] = 0x41;
    mem[0x8203] = 0x71; mem[0x8204] = 0xFE; mem[0x8205] = 0x14;
    mem[0x8206] = 0x3B;

    cpu.setBusCallbacks(
        [&](uint16_t a) -> uint8_t {
            if (a >= 0x8000 && romBank == 0)
                return bank0[a - 0x8000];
            return mem[a];
        },
        [&](uint16_t a, uint8_t v) { mem[a] = v; });
    cpu.setPortCallbacks(
        [&](uint8_t r) -> uint8_t {
            if (r == 0x17)
                return static_cast<uint8_t>((p6Latch & p6Ddr) | (0x05u & ~p6Ddr));
            return 0xFF;
        },
        [&](uint8_t r, uint8_t v) {
            if (r == 0x16) p6Ddr = v;
            if (r == 0x17) { p6Latch = v; romBank = (v >> 3) & 1u; }
        });

    cpu.reset();
    check(cpu.SP() == 0x00FF, "reset SP == 0x00FF");

    // 192 B IRAM ($0040..$00FF) gated by RP5CR.6 ($14 bit 6).
    cpu.writeByte(0x0014, 0x40);
    cpu.writeByte(0x0040, 0x5A);
    check(cpu.readInternalRam(0x0040) == 0x5A, "IRAM read when enabled");
    cpu.writeByte(0x0014, 0x00);
    check(cpu.readInternalRam(0x0040) == 0x00, "IRAM disabled when RAME=0");
    cpu.writeByte(0x0014, 0x40);
    cpu.writeByte(0x0040, 0x00);

    // $0020..$003F goes to external bus (32 B reg window, not 40 B).
    cpu.writeByte(0x0024, 0xAB);
    check(mem[0x0024] == 0xAB, "0x0024 is external bus");

    // Timer 2: $1D=T2CNT, $1C=TCONR, $1B=TCSR3, CMI -> $FFEC.
    cpu.writeByte(0x001D, 0x00);
    cpu.writeByte(0x001C, 0x04);
    cpu.writeByte(0x001B, 0x51); // ECMI=1, T2E=1, CKS=1 (E/8)
    cpu.runCycles(200);
    check(cpu.readInternalRam(0x0040) == 1, "Timer 2 CMI fired and write-0 cleared CMF");

    // IRQ1 gated by RP5CR.0 ($14 bit 0).
    cpu.setIrq1Line(true);
    cpu.runCycles(40);
    check(cpu.readInternalRam(0x0041) == 0, "IRQ1 masked when RP5CR.0=0");
    cpu.writeByte(0x0014, 0x41);
    cpu.runCycles(40);
    check(cpu.readInternalRam(0x0041) == 1, "IRQ1 fired once and disabled RP5CR.0");
    check((cpu.readRegRaw(0x14) & 0x01) == 0, "RP5CR.0 cleared by AIM");
    cpu.setIrq1Line(false);

    // P6DR RMW preserves latched outputs (0x88) while reading switch bits (0x05).
    p6Latch = 0x88;
    mem[0x8010] = 0x72; mem[0x8011] = 0x10; mem[0x8012] = 0x17; // OIM #$10, $17
    cpu.writeByte(0x0017, 0x88);
    check((cpu.readByte(0x0017)) == 0x8D, "P6DR merges latch & switch bits");
}

} // namespace

int main() {
    testCpuPrimitives();

    const auto rom = loadV16Rom();
    if (rom.empty()) {
        std::printf("SKIP: local TX81Z v1.6 ROM not present\n");
        return (gFails == 0) ? 0 : 1;
    }

    tx81z::TX81ZBoard board;
    const auto match = board.loadRom(rom.data(), rom.size());
    check(match.valid && match.knownHash, "Load TX81Z v1.6 ROM");
    board.initializeFactorySram();
    check(board.sysexEnabled(), "Factory SRAM SysEx enabled ($756C=1)");
    check(board.midiRcvChannel() == 0x10, "Factory SRAM OMNI ($7566=0x10)");

    board.powerOn();
    board.runMilliseconds(2900.0);
    std::printf("LCD @2900ms: [%s] / [%s] leds=0x%X traps=%llu\n",
                board.lcd().lineString(0).c_str(),
                board.lcd().lineString(1).c_str(),
                board.ledMask(),
                static_cast<unsigned long long>(board.cpu().trapCount()));
    // Wait for B1:$C4F2 greeting scroll to finish (~6.5 s total).
    board.runMilliseconds(4500.0);
    const std::string l0 = board.lcd().lineString(0);
    const std::string l1 = board.lcd().lineString(1);
    std::printf("LCD @7400ms: [%s] / [%s] leds=0x%X voice=%d\n",
                l0.c_str(), l1.c_str(), board.ledMask(), board.currentVoiceIndex());
    check(board.cpu().trapCount() == 0, "Zero CPU traps during cold boot");

    // Render MIDI Note-On (A4 = 69) and verify bounded non-silent audio.
    board.selectVoiceDirect(0); // I01 GrandPiano
    board.sendMidiNoteOn(0, 69, 100);
    std::vector<float> bufL(4800, 0.0f), bufR(4800, 0.0f);
    board.processAudio(bufL.data(), bufR.data(), 4800, 48000.0);
    float peak = 0.0f;
    bool bad = false;
    for (size_t i = 0; i < bufL.size(); ++i) {
        if (!std::isfinite(bufL[i]) || !std::isfinite(bufR[i]))
            bad = true;
        peak = std::max(peak, std::max(std::fabs(bufL[i]), std::fabs(bufR[i])));
    }
    std::printf("A4 note peak=%.4f\n", peak);
    check(!bad, "No NaN/Inf on note-on");
    check(peak > 0.01f && peak <= 1.0f, "A4 note audible and bounded");
    board.sendMidiNoteOff(0, 69);

    // Pitch accuracy check with pure sine INIT VOICE across 44.1 / 48 / 96 kHz.
    const auto init = tx81z::makeInitVoice();
    board.loadVoiceIntoEditBuffer(init);
    for (double sr : {44100.0, 48000.0, 96000.0}) {
        const int n = static_cast<int>(sr * 0.25);
        std::vector<float> pl(static_cast<size_t>(n), 0.0f), pr(static_cast<size_t>(n), 0.0f);
        board.sendMidiNoteOn(0, 69, 100);
        board.processAudio(pl.data(), pr.data(), n, sr);
        board.sendMidiNoteOff(0, 69);
        board.runMilliseconds(80.0);
        const double hz = estimateFreqHz(pl.data(), pl.size(), sr);
        const double cents = (hz > 1.0) ? (1200.0 * std::log2(hz / 440.0)) : 9999.0;
        std::printf("SR=%.0f A4=%.3f Hz (%.2f cents)\n", sr, hz, cents);
        check(std::fabs(cents) < 0.5, "A4 tuning within 0.5 cents");
    }

    // 10-voice stealing test exercising OPZ envelope-end IRQ.
    for (uint8_t k = 0; k < 10; ++k) {
        board.sendMidiNoteOn(0, static_cast<uint8_t>(48 + k * 2), 100);
        board.runMilliseconds(15.0);
    }
    std::vector<float> sl(2400, 0.0f), sr(2400, 0.0f);
    board.processAudio(sl.data(), sr.data(), 2400, 48000.0);
    float stealPeak = 0.0f;
    for (size_t i = 0; i < sl.size(); ++i)
        stealPeak = std::max(stealPeak, std::fabs(sl[i]));
    std::printf("10-voice steal peak=%.4f activeMask=0x%02X traps=%llu\n",
                stealPeak, board.synth().activeChannelMask(),
                static_cast<unsigned long long>(board.cpu().trapCount()));
    check(stealPeak > 0.01f && stealPeak <= 1.0f, "10-voice stealing produces bounded audio");
    check(board.cpu().trapCount() == 0, "Zero traps during 10-voice stealing");
    for (uint8_t k = 0; k < 10; ++k)
        board.sendMidiNoteOff(0, static_cast<uint8_t>(48 + k * 2));
    board.runMilliseconds(100.0);

    // DT-81Z SysEx 0x12 (VCED ALG=5), 0x13 (ACED OP4 OSW=3), 0x10 (EFEDS), and 0x11 (ignored).
    const auto before = board.readVoiceEditBuffer();
    const auto mAlg = tx81z::encodeParamChange(0, 0x12, 52, 5);
    const auto mOsw = tx81z::encodeParamChange(0, 0x13, 3, 3);
    const auto mBad = tx81z::encodeParamChange(0, 0x11, 52, 2);
    const auto mEff = tx81z::encodeEffectParamChange(0, 0, 42);
    board.sendMidiBytes(mAlg.data(), mAlg.size());
    board.runMilliseconds(30.0);
    board.sendMidiBytes(mOsw.data(), mOsw.size());
    board.runMilliseconds(30.0);
    board.sendMidiBytes(mBad.data(), mBad.size());
    board.runMilliseconds(30.0);
    board.writeSram(0x756D, 0);
    board.sendMidiBytes(mEff.data(), mEff.size());
    board.runMilliseconds(120.0);
    std::printf("  after 120ms LCD=[%s]/[%s] 7788=%d 7774=0x%02X 75F1=%d\n",
                board.lcd().lineString(0).c_str(), board.lcd().lineString(1).c_str(),
                board.readSram(0x7788), board.readSram(0x7774), board.readSram(0x75F1));
    const auto after = board.readVoiceEditBuffer();
    std::printf("SysEx ALG %d->%d OSW %d->%d effDelay=%d\n",
                before.algorithm(), after.algorithm(),
                before.aced[3], after.aced[3], board.readEffectSettings().delayTime);
    check(after.algorithm() == 5, "SysEx 0x12 mutated ALG and 0x11 was ignored");
    check(after.aced[3] == 3, "SysEx 0x13 mutated ACED OSW");
    check(board.readEffectSettings().delayTime == 42, "SysEx 0x10 0x7C mutated EFEDS delay");

    // Verify YM2414 stereo routing (Issue #80) and attack re-key drop directly on chip wrapper.
    {
        tx81z::Ym2414Synth opz;
        opz.setAuthenticDac(false);
        // Set up ch0 op3 (slot 24) as sine carrier, alg 7 (all carriers), pan=L vs R.
        opz.writeAddress(0x0A); opz.writeData(0x04); // mono/pan mode bit 2
        opz.writeAddress(0x15); opz.writeData(0x01); // enable $30 latch
        opz.writeAddress(0x30); opz.writeData(0x00); // stereo (bit 0=0)
        opz.writeAddress(0x15); opz.writeData(0x00);
        opz.writeAddress(0x20); opz.writeData(0x07); // RL=0 (ch0=L or R), alg=7
        opz.writeAddress(0x40 + 24); opz.writeData(0x01); // MUL=1
        opz.writeAddress(0x60 + 24); opz.writeData(0x08); // TL=8 (loud)
        opz.writeAddress(0x80 + 24); opz.writeData(0x1F); // AR=31
        opz.writeAddress(0xA0 + 24); opz.writeData(0x00); // D1R=0
        opz.writeAddress(0xE0 + 24); opz.writeData(0x0F); // RR=15
        opz.writeAddress(0x28); opz.writeData(0x4A); // A4 KC
        opz.writeAddress(0x08); opz.writeData(0x40); // key-on op4/slot24 ch0
        float sumL = 0.0f, sumR = 0.0f;
        for (int i = 0; i < 256; ++i) {
            float l = 0.0f, r = 0.0f;
            opz.generateNative(l, r);
            sumL += std::fabs(l); sumR += std::fabs(r);
        }
        check((sumL > 1.0f && sumR < 0.01f) || (sumR > 1.0f && sumL < 0.01f),
              "YM2414 stereo channel routing isolates L/R");

        // Attack re-key check (EG_RESET_ON_KEYON): slow AR re-key drops level back down briefly.
        opz.writeAddress(0x80 + 24); opz.writeData(0x0A); // slow AR=10
        opz.writeAddress(0x08); opz.writeData(0x00);      // key-off
        opz.writeAddress(0x08); opz.writeData(0x40);      // re-key immediately
        float earlyPeak = 0.0f;
        for (int i = 0; i < 32; ++i) {
            float l = 0.0f, r = 0.0f;
            opz.generateNative(l, r);
            earlyPeak = std::max(earlyPeak, std::max(std::fabs(l), std::fabs(r)));
        }
        check(earlyPeak < 0.25f, "YM2414 EG_RESET_ON_KEYON resets attenuation on slow re-key");
    }

    // SRAM persistence round-trip.
    const auto sram = board.saveSram();
    tx81z::TX81ZBoard board2;
    board2.loadRom(rom.data(), rom.size());
    check(board2.loadSram(sram.data(), sram.size()), "SRAM load");
    check(board2.sysexEnabled() && board2.midiRcvChannel() == 0x10, "SRAM round-trip sys flags");

    // Diagnostic boot Test 1.
    board2.powerOn(tx81z::DiagBoot::Test1);
    board2.runMilliseconds(500.0);
    std::printf("Diag Test1 LCD: [%s] / [%s]\n",
                board2.lcd().lineString(0).c_str(),
                board2.lcd().lineString(1).c_str());

    // Return to Play Single mode and render all 128 ROM voices: zero NaN/Inf, peak <= 1.0.
    board.pressSwitch(tx81z::PanelSwitch::PlayPerform, 40);
    board.runMilliseconds(120.0);
    float maxAll = 0.0f;
    bool anyBad = false;
    int silentCount = 0;
    for (int i = 0; i < 128; ++i) {
        board.selectVoiceDirect(32 + i);
        board.sendMidiNoteOn(0, 60, 110);
        std::vector<float> vl(14400, 0.0f), vr(14400, 0.0f);
        board.processAudio(vl.data(), vr.data(), 14400, 48000.0);
        float vp = 0.0f;
        for (size_t s = 0; s < vl.size(); ++s) {
            if (!std::isfinite(vl[s]) || !std::isfinite(vr[s]))
                anyBad = true;
            vp = std::max(vp, std::max(std::fabs(vl[s]), std::fabs(vr[s])));
        }
        if (vp < 1e-4f) {
            // Allow extra time for slow-attack or LFO-gated SFX voices (e.g. D10 Gurgle).
            std::vector<float> vl2(48000, 0.0f), vr2(48000, 0.0f);
            board.processAudio(vl2.data(), vr2.data(), 48000, 48000.0);
            for (size_t s = 0; s < vl2.size(); ++s)
                vp = std::max(vp, std::max(std::fabs(vl2[s]), std::fabs(vr2[s])));
        }
        board.sendMidiNoteOff(0, 60);
        board.runMilliseconds(25.0);
        maxAll = std::max(maxAll, vp);
        if (vp < 1e-4f) {
            std::printf("  silent voice %d (%s)\n", i, board.voiceName(32 + i).c_str());
            ++silentCount;
        }
    }
    std::printf("All 128 ROM voices: maxPeak=%.4f silent=%d bad=%d\n", maxAll, silentCount, anyBad ? 1 : 0);
    check(!anyBad && maxAll <= 1.0f, "All 128 ROM voices finite and <= 0 dBFS");
    check(silentCount == 0, "All 128 ROM voices produce audio");

    std::printf("test_tx81z_hw: %d failures\n", gFails);
    return (gFails == 0) ? 0 : 1;
}
