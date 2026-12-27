// SPDX-License-Identifier: MPL-2.0
#include "DumpPath.h"
#include "dsp/TX81ZStandaloneEngine.h"
#include "hw/HD63B03XP.h"
#include "hw/TX81ZBoard.h"
#include "suite/SafetyLimiter.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <numeric>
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
    return tx81z_test::readZipMember(zp, "TX81Z-v1.6.bin");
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

void testOpzFixedFreqAndEgShift() {
    constexpr double kNative = tx81z::Ym2414Synth::NATIVE_RATE_HZ;
    auto configureMonoAlg7 = [](tx81z::Ym2414Synth& opz) {
        opz.reset();
        opz.setAuthenticDac(false);
        opz.writeAddress(0x0A); opz.writeData(0x04); // mono/pan mode
        opz.writeAddress(0x15); opz.writeData(0x01); // enable $30 latch
        opz.writeAddress(0x30); opz.writeData(0x01); // mono centered (L+R)
        opz.writeAddress(0x15); opz.writeData(0x00);
        opz.writeAddress(0x20); opz.writeData(0x07); // ALG=7 (all carriers)
    };

    // TX81Z-001: fixed-frequency phase step (10.10 fixed-point, >> 2 not >> 12).
    struct FixCase { uint8_t reg40; double expectedHz; const char* label; };
    const FixCase fixCases[] = {
        { 0x0F, 240.0, "YM2414 FIX 240 Hz (rg=0 fxf=15 fine=0)" },
        { 0x2F, 960.0, "YM2414 FIX 960 Hz (rg=2 fxf=15 fine=0)" },
    };
    for (const auto& c : fixCases) {
        tx81z::Ym2414Synth opz;
        configureMonoAlg7(opz);
        opz.writeAddress(0x40 + 24); opz.writeData(c.reg40);
        opz.writeAddress(0x40 + 24); opz.writeData(0x80); // sine, fine=0
        opz.writeAddress(0x60 + 24); opz.writeData(0x08); // TL=8
        opz.writeAddress(0x80 + 24); opz.writeData(0x3F); // FIX=1, AR=31
        opz.writeAddress(0xA0 + 24); opz.writeData(0x00); // D1R=0
        opz.writeAddress(0xE0 + 24); opz.writeData(0x0F); // RR=15
        opz.writeAddress(0x08); opz.writeData(0x40);      // key-on OP1 (slot 24)
        std::vector<float> buf(static_cast<size_t>(kNative * 0.25), 0.0f);
        for (float& s : buf) {
            float l = 0.0f, r = 0.0f;
            opz.generateNative(l, r);
            s = l;
        }
        const double hz = estimateFreqHz(buf.data(), buf.size(), kNative);
        const double cents = (hz > 1.0) ? (1200.0 * std::log2(hz / c.expectedHz)) : 9999.0;
        std::printf("  %s -> %.3f Hz (%.2f cents)\n", c.label, hz, cents);
        check(std::fabs(cents) < 1.0, c.label);
    }

    // TX81Z-002: eg_shift is fixed off on TX81Z OP1 (slot 24), active on OP4 (slot 0).
    auto renderEgsTailPeak = [&](uint8_t slot, uint8_t keyMask) -> float {
        tx81z::Ym2414Synth opz;
        configureMonoAlg7(opz);
        opz.writeAddress(static_cast<uint8_t>(0x40 + slot)); opz.writeData(0x01); // MUL=1
        opz.writeAddress(static_cast<uint8_t>(0x40 + slot)); opz.writeData(0x80); // sine
        opz.writeAddress(static_cast<uint8_t>(0x60 + slot)); opz.writeData(0x00); // TL=0
        opz.writeAddress(static_cast<uint8_t>(0x80 + slot)); opz.writeData(0x1F); // AR=31
        opz.writeAddress(static_cast<uint8_t>(0xA0 + slot)); opz.writeData(0x18); // D1R=24
        opz.writeAddress(static_cast<uint8_t>(0xC0 + slot)); opz.writeData(0x00); // D2R=0
        opz.writeAddress(static_cast<uint8_t>(0xC0 + slot)); opz.writeData(0xE0); // EGS=3, rev=0
        opz.writeAddress(static_cast<uint8_t>(0xE0 + slot)); opz.writeData(0xFF); // D1L=15, RR=15
        opz.writeAddress(0x28); opz.writeData(0x4A);                              // A4 KC
        opz.writeAddress(0x08); opz.writeData(keyMask);
        const size_t total = static_cast<size_t>(kNative * 0.25);
        float tailPeak = 0.0f;
        for (size_t i = 0; i < total; ++i) {
            float l = 0.0f, r = 0.0f;
            opz.generateNative(l, r);
            if (i + 1024 >= total)
                tailPeak = std::max(tailPeak, std::fabs(l));
        }
        return tailPeak;
    };
    const float op4Tail = renderEgsTailPeak(0, 0x08);  // slot 0 = TX81Z OP4
    const float op1Tail = renderEgsTailPeak(24, 0x40); // slot 24 = TX81Z OP1
    std::printf("  YM2414 EGS=3 tail peak: OP4(slot 0)=%.4f OP1(slot 24)=%.4f\n", op4Tail, op1Tail);
    // Full-scale single carrier peak is 0.25; sustain 0x3E0 shifted by EGS=3 (0x7C = -11.6 dB) -> ~0.065.
    check(op4Tail > 0.05f && op4Tail < 0.08f, "YM2414 EGS=3 active (~-11.6 dB) on OP4 (slot 0)");
    check(op1Tail < 0.001f, "YM2414 EGS=3 masked off on OP1 (slot 24)");

    // Smooth release tail & post-release voice allocation in TX81ZStandaloneEngine + YM2414 EGS release clocking.
    tx81z::TX81ZStandaloneEngine eng;
    eng.setAuthenticDac(false);
    tx81z::VoicePatch patch = eng.currentVoice();
    patch.opEnableMask = 0x0Fu;
    patch.vced[52] = 7; // ALG 8 (all 4 carriers)
    patch.vced[0 + 10] = 99;
    patch.vced[0 + 0] = 31;
    patch.vced[0 + 1] = 0;
    patch.vced[0 + 2] = 0;
    patch.vced[0 + 3] = 8; // Smooth release RR=8 on OP4
    patch.vced[13 + 10] = 0;
    patch.vced[26 + 10] = 0;
    patch.vced[39 + 10] = 0;
    eng.loadVoice(patch);

    constexpr int kWin = 480; // 10 ms @ 48 kHz
    std::vector<float> winL(kWin), winR(kWin);
    eng.noteOn(60, 110);
    std::vector<float> holdL(kWin * 10), holdR(kWin * 10);
    eng.processAudio(holdL.data(), holdR.data(), kWin * 10, 48000.0);
    eng.noteOff(60);

    std::vector<double> windowsDb(85);
    std::generate(windowsDb.begin(), windowsDb.end(), [&] {
        eng.processAudio(winL.data(), winR.data(), kWin, 48000.0);
        const double sumSq = std::inner_product(winL.begin(), winL.end(), winL.begin(), 0.0)
                           + std::inner_product(winR.begin(), winR.end(), winR.begin(), 0.0);
        const double rms = std::sqrt(sumSq / static_cast<double>(2 * kWin));
        return 20.0 * std::log10(std::max(rms, 1.0e-9));
    });
    const auto cliffIt = std::adjacent_find(windowsDb.begin(), windowsDb.end(), [](double prev, double next) {
        return prev > -78.0 && (prev - next) > 12.0;
    });
    const auto spikeIt = std::adjacent_find(windowsDb.begin(), windowsDb.end(), [](double prev, double next) {
        return next > -85.0 && (next - prev) > 2.5;
    });
    const auto tailCount = std::count_if(windowsDb.begin(), windowsDb.end(), [](double db) {
        return db < -60.0 && db > -85.0;
    });
    check(windowsDb.front() > -30.0 && windowsDb.back() < -85.0,
          "TX81Z release decays from audible sustain to silence");
    check(cliffIt == windowsDb.end() && spikeIt == windowsDb.end() && tailCount >= 4,
          "TX81Z release tail fades smoothly through <-60 dB with zero abrupt cliff");

    // Verify allocateVoice prefers truly finished channels over a ringing release tail.
    const std::array<uint8_t, 8> setupNotes{{ 48, 50, 52, 53, 55, 57, 59, 60 }};
    std::for_each(setupNotes.begin(), setupNotes.end(), [&](uint8_t n) {
        eng.noteOn(n, 100);
        eng.processAudio(winL.data(), winR.data(), kWin, 48000.0);
        eng.noteOff(n);
    });
    std::vector<float> drainL(kWin * 80), drainR(kWin * 80);
    eng.processAudio(drainL.data(), drainR.data(), kWin * 80, 48000.0);

    eng.noteOn(64, 115);
    eng.processAudio(holdL.data(), holdR.data(), kWin * 5, 48000.0);
    eng.noteOff(64);
    eng.processAudio(winL.data(), winR.data(), kWin, 48000.0);
    const uint32_t preMask = eng.activeChannelMask();
    eng.noteOn(72, 100); // Must allocate one of the silent channels, keeping the releasing channel alive
    eng.processAudio(winL.data(), winR.data(), kWin, 48000.0);
    const uint32_t postMask = eng.activeChannelMask();
    check(preMask != 0u && (postMask & preMask) == preMask && postMask != preMask,
          "TX81ZStandaloneEngine allocateVoice preserves ringing release tail when silent channels exist");
}

void testStandalone24VoicePolyphony() {
    tx81z::TX81ZStandaloneEngine eng;
    eng.setAuthenticDac(false);
    eng.loadVoice(tx81z::makeInitVoice(), "INT", 0);

    for (uint8_t n = 48; n < 72; ++n)
        eng.noteOn(n, 100);
    std::vector<float> outL(1024, 0.0f), outR(1024, 0.0f);
    eng.processAudio(outL.data(), outR.data(), 1024, 48000.0);

    float peak = 0.0f;
    bool allFinite = true;
    for (size_t i = 0; i < outL.size(); ++i) {
        if (!std::isfinite(outL[i]) || !std::isfinite(outR[i]))
            allFinite = false;
        peak = std::max(peak, std::max(std::fabs(outL[i]), std::fabs(outR[i])));
    }
    check(eng.heldNoteCount() == 24, "TX81ZStandaloneEngine holds 24 simultaneous notes without stealing");
    check(eng.activeChannelMask() == 0x00FFFFFFu, "All 24 standalone OPZ voices are active simultaneously");
    check(allFinite && peak > 0.1f, "24 simultaneous standalone notes produce finite non-silent audio");

    for (uint8_t n = 48; n < 72; ++n)
        eng.noteOff(n);
    std::vector<float> drainL(48000, 0.0f), drainR(48000, 0.0f);
    eng.processAudio(drainL.data(), drainR.data(), 48000, 48000.0);
    check(eng.heldNoteCount() == 0 && eng.activeChannelMask() == 0u,
          "Releasing all 24 standalone notes silences every voice");
}

void testSafetyLimiterSoftClipKnee() {
    suite::SafetyLimiter lim;
    lim.prepare(48000.0);
    std::vector<float> sine(4800);
    for (size_t i = 0; i < sine.size(); ++i)
        sine[i] = 0.5f * static_cast<float>(std::sin(2.0 * 3.14159265358979 * 1000.0 * static_cast<double>(i) / 48000.0));
    auto quiet = sine;
    lim.process(quiet.data(), nullptr, static_cast<int>(quiet.size()));
    check(quiet == sine, "SoftClip passes a -6 dBFS sine unchanged");

    std::vector<float> loud(sine.size());
    std::transform(sine.begin(), sine.end(), loud.begin(), [](float x) { return 4.0f * x; });
    lim.process(loud.data(), nullptr, static_cast<int>(loud.size()));
    const auto loudPeak = std::accumulate(loud.begin(), loud.end(), 0.0f, [](float m, float x) { return std::max(m, std::fabs(x)); });
    check(loudPeak <= 0.96605088f, "SoftClip keeps a +6 dBFS sine under the -0.3 dB ceiling");
}

} // namespace

int main() {
    testCpuPrimitives();
    testOpzFixedFreqAndEgShift();
    testStandalone24VoicePolyphony();
    testSafetyLimiterSoftClipKnee();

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

    // TX81Z-004: Standalone vs ROM carrier RMS level across OUT = 99..5 (max velocity, KVS=0).
    {
        auto rmsSteady = [](const std::vector<float>& buf) -> double {
            const size_t s0 = buf.size() / 4;
            const size_t s1 = (buf.size() * 3) / 4;
            double acc = 0.0;
            for (size_t i = s0; i < s1; ++i)
                acc += static_cast<double>(buf[i]) * static_cast<double>(buf[i]);
            return std::sqrt(acc / static_cast<double>(s1 - s0));
        };
        tx81z::TX81ZStandaloneEngine sa;
        const uint8_t outLevels[] = {99, 90, 70, 50, 30, 20, 10, 5};
        for (uint8_t out : outLevels) {
            auto v = tx81z::makeInitVoice();
            v.vced[3 * 13 + 9] = 0;   // OP1 KVS = 0
            v.vced[3 * 13 + 10] = out; // OP1 OUT
            board.loadVoiceIntoEditBuffer(v);
            board.sendMidiNoteOn(0, 69, 127);
            std::vector<float> rl(9600, 0.0f), rr(9600, 0.0f);
            board.processAudio(rl.data(), rr.data(), 9600, 48000.0);
            board.sendMidiNoteOff(0, 69);
            board.runMilliseconds(80.0);

            sa.reset();
            sa.loadVoice(v, "INT", 0);
            sa.noteOn(69, 127);
            std::vector<float> sl(9600, 0.0f), sr(9600, 0.0f);
            sa.processAudio(sl.data(), sr.data(), 9600, 48000.0);

            const double romRms = rmsSteady(rl);
            const double saRms = rmsSteady(sl);
            if (romRms < 1e-5 && saRms < 1e-5) {
                std::printf("  OUT=%2u ROM_rms=%.5f SA_rms=%.5f (both at quantization floor)\n", out, romRms, saRms);
                continue;
            }
            const double diffDb = (romRms > 1e-6 && saRms > 1e-6)
                ? (20.0 * std::log10(saRms / romRms)) : 999.0;
            std::printf("  OUT=%2u ROM_rms=%.5f SA_rms=%.5f diff=%.2f dB\n", out, romRms, saRms, diffDb);
            check(std::fabs(diffDb) <= 0.75, "Standalone vs ROM OUT->TL within 0.75 dB");
        }
        board.loadVoiceIntoEditBuffer(init);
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

    // Fresh boot PLAY PERFORM must recall PF01 AcustcGuit from PCED edit buffer ($6DD7) and sound.
    {
        tx81z::TX81ZBoard pfBoard;
        pfBoard.loadRom(rom.data(), rom.size());
        pfBoard.initializeFactorySram();
        pfBoard.powerOn();
        pfBoard.finishBootGreeting();
        pfBoard.pressSwitch(tx81z::PanelSwitch::PlayPerform, 60);
        pfBoard.runMilliseconds(250.0);
        const std::string pfL0 = pfBoard.lcd().lineString(0);
        pfBoard.sendMidiNoteOn(0, 60, 115);
        std::vector<float> pl(14400, 0.0f), pr(14400, 0.0f);
        pfBoard.processAudio(pl.data(), pr.data(), 14400, 48000.0);
        float pfPeak = 0.0f;
        for (size_t s = 0; s < pl.size(); ++s)
            pfPeak = std::max(pfPeak, std::max(std::fabs(pl[s]), std::fabs(pr[s])));
        std::printf("Fresh PF01 LCD: [%s] peak=%.4f\n", pfL0.c_str(), pfPeak);
        check(pfL0.find("AcustcGuit") != std::string::npos && pfPeak > 0.01f,
              "Fresh boot PLAY PERFORM recalls PF01 AcustcGuit and produces audio");
    }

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
