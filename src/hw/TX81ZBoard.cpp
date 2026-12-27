// SPDX-License-Identifier: MPL-2.0
#include "TX81ZBoard.h"

#include <algorithm>
#include <cstring>

namespace tx81z {
namespace {

constexpr uint16_t kSramInternalVoices = 0x6001;
constexpr uint16_t kSramVcedEdit = 0x6A67;
constexpr uint16_t kSramAcedEdit = 0x6ABE;
constexpr uint16_t kSramPcedEdit = 0x6DD7;
constexpr uint16_t kSramPerfs = 0x6E45;
constexpr uint16_t kSramSysBlock = 0x7565;
constexpr uint16_t kSramPcTable = 0x7571;
constexpr uint16_t kSramEfeds = 0x75F1;
constexpr uint16_t kSramOctMicro = 0x7628;
constexpr uint16_t kSramFullMicro = 0x7640;
constexpr uint16_t kSramGreeting = 0x7740;
constexpr uint16_t kSramOpOn = 0x776E; // OP1..OP4 at 776E..7771 (ROM B1:$DB46)
constexpr uint64_t kMidiByteCycles = 573; // 1.7897725 MHz / 3125 B/s
constexpr double kCpuCyclesPerNative = 32.0; // (7.15909/4) / (3.579545/64)
// queuedParams_ index of parameter 0 in group 0x10 (effects), 0x12 (VCED) and 0x13 (ACED).
constexpr size_t kQueuedEffects = 0;
constexpr size_t kQueuedVced = 2 * 128;
constexpr size_t kQueuedAced = 3 * 128;
// The firmware stores a parameter change at most 0.16 s after the send. Queued values show for 0.5 s after it.
constexpr auto kQueuedParamShowCycles = static_cast<uint64_t>(0.5 * HD63B03XP::DEFAULT_E_CLOCK_HZ);

constexpr uint32_t swBit(PanelSwitch sw) {
    return 1u << static_cast<uint8_t>(sw);
}

std::string cleanName10(const uint8_t* p) {
    std::string out(10, ' ');
    for (size_t i = 0; i < 10; ++i) {
        const uint8_t c = p[i];
        out[i] = (c >= 0x20 && c <= 0x7E) ? static_cast<char>(c) : ' ';
    }
    return out;
}

} // namespace

TX81ZBoard::TX81ZBoard() {
    cpu_.setEClockHz(CPU_E_CLOCK_HZ);
    cpu_.setBusCallbacks(
        [this](uint16_t addr) { return busRead(addr); },
        [this](uint16_t addr, uint8_t val) { busWrite(addr, val); });
    cpu_.setFastMemory(rom_.data() + 0x8000u, sram_.data());
    cpu_.setPortCallbacks(
        [this](uint8_t reg) { return portRead(reg); },
        [this](uint8_t reg, uint8_t val) { portWrite(reg, val); });
    cpu_.setSciTxCallback([this](uint8_t b) {
        if (midiOutCb_)
            midiOutCb_(b);
    });
    synth_.setIrqCallback([this](bool asserted) {
        cpu_.setIrq1Line(asserted);
    });
}

RomMatch TX81ZBoard::loadRom(const uint8_t* data, size_t len) {
    const RomMatch match = identifyTx81zRom(data, len);
    if (!match.valid)
        return match;
    std::memcpy(rom_.data(), data, kRomSize);
    romInfo_ = match;
    romLoaded_ = true;
    return match;
}

void TX81ZBoard::initMicrotuneTables() {
    for (int i = 0; i < 12; ++i) {
        writeSram(static_cast<uint16_t>(kSramOctMicro + i * 2), static_cast<uint8_t>(i));
        writeSram(static_cast<uint16_t>(kSramOctMicro + i * 2 + 1), 0);
    }
    for (int i = 0; i < 128; ++i) {
        writeSram(static_cast<uint16_t>(kSramFullMicro + i * 2), static_cast<uint8_t>(i));
        writeSram(static_cast<uint16_t>(kSramFullMicro + i * 2 + 1), 0);
    }
}

void TX81ZBoard::initializeFactorySram() {
    sram_.fill(0);
    if (romLoaded_) {
        const auto indices = extractInternalVoiceIndices(rom_.data());
        for (size_t i = 0; i < 32; ++i) {
            const uint8_t* src = rom_.data() + kRomVoicesOffset + indices[i] * kRomVoiceStride;
            uint8_t* dst = sram_.data() + (kSramInternalVoices - SRAM_BASE) + i * kRomVoiceStride;
            std::memcpy(dst, src, kRomVoiceStride);
        }
        std::memcpy(sram_.data() + (kSramPerfs - SRAM_BASE),
                    rom_.data() + kRomPerfsOffset,
                    kRomPerfCount * kRomPerfStride);
        std::memcpy(sram_.data() + (kSramEfeds - SRAM_BASE),
                    rom_.data() + kRomEffectsDefaultOffset,
                    kEfedsSize);
        std::memcpy(sram_.data() + (kSramGreeting - SRAM_BASE),
                    rom_.data() + kRomGreetingOffset,
                    16);
    }
    if (!romLoaded_) {
        const VoicePatch init = makeInitVoice();
        for (size_t i = 0; i < 32; ++i)
            packRom78Voice(init, sram_.data() + (kSramInternalVoices - SRAM_BASE) + i * kRomVoiceStride);
        const char* greet = "<Good morning!!>";
        std::memcpy(sram_.data() + (kSramGreeting - SRAM_BASE), greet, 16);
    }

    // Matches ROM B0:$96CA factory reset so SysEx ($756C) is enabled and MIDI is OMNI ($7566=0x10).
    static constexpr uint8_t kSysDefaults[12] = {
        0x40, 0x10, 0x00, 0x01, 0x01, 0x01, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00
    };
    std::memcpy(sram_.data() + (kSramSysBlock - SRAM_BASE), kSysDefaults, sizeof(kSysDefaults));
    for (uint16_t i = 0; i < 128; ++i)
        writeSram(static_cast<uint16_t>(kSramPcTable + i), static_cast<uint8_t>(i));
    initMicrotuneTables();

    writeSram(0x776C, 0x01);
    writeSram(0x776D, 0x00); // Master volume: 0x00=max, 0xB1=min.
    for (uint16_t i = 0; i < 4; ++i)
        writeSram(static_cast<uint16_t>(kSramOpOn + i), 0x01);
    writeSram(0x7772, 0x02); // Play Single (0=Utility, 1=Edit, 2=Play)
    writeSram(0x7773, 0x00); // I01
    writeSram(0x7779, 0x00); // PF01

    const VoicePatch first = unpackRom78Voice(sram_.data() + (kSramInternalVoices - SRAM_BASE));
    std::memcpy(sram_.data() + (kSramVcedEdit - SRAM_BASE), first.vced.data(), 87);
    std::memcpy(sram_.data() + (kSramAcedEdit - SRAM_BASE), first.aced.data(), kAcedSize);

    // Seed the live PCED edit buffer ($6DD7..$6E44) from PF01 so PLAY PERFORM works on fresh boot.
    const PerformancePatch pf0 = unpackPmem76(sram_.data() + (kSramPerfs - SRAM_BASE));
    uint8_t* pced = sram_.data() + (kSramPcedEdit - SRAM_BASE);
    for (size_t i = 0; i < 8; ++i) {
        const auto& in = pf0.inst[i];
        uint8_t* d = pced + i * 12;
        d[0] = in.maxNotes;
        d[1] = in.voiceMsb;
        d[2] = in.voiceLsb;
        d[3] = in.rcvCh;
        d[4] = in.limitLow;
        d[5] = in.limitHigh;
        d[6] = in.detune;
        d[7] = in.noteShift;
        d[8] = in.volume;
        d[9] = in.outAssign;
        d[10] = in.lfoSelect;
        d[11] = in.microTune;
    }
    pced[96] = pf0.microTable;
    pced[97] = pf0.assignMode;
    pced[98] = pf0.effectSelect;
    pced[99] = pf0.microKey;
    std::memcpy(pced + 100, pf0.name.data(), 10);
}

void TX81ZBoard::powerOn(DiagBoot diag) {
    if (!romLoaded_)
        return;
    p2Ddr_ = 0;
    p2Latch_ = 0;
    p6Ddr_ = 0;
    p6Latch_ = 0x08;
    romBank_ = 1;
    cpu_.setFastMemory(rom_.data() + 0x8000u, sram_.data());
    midiHead_ = 0;
    midiTail_ = 0;
    nextMidiRxCycle_ = 0;
    queuedParams_.fill(0);
    paramsToSend_.reset();
    showParamsUntilCycle_ = 0;
    cpuPerNativeAccum_ = 0.0;
    switchDownMask_ = 0;
    releaseCycle_.fill(0);

    if (diag == DiagBoot::Test1)
        switchDownMask_ = swBit(PanelSwitch::MasterVolLeft) | swBit(PanelSwitch::Cursor);
    if (diag == DiagBoot::Test5)
        switchDownMask_ = swBit(PanelSwitch::MasterVolLeft) | swBit(PanelSwitch::MasterVolRight);
    if (diag == DiagBoot::ResetGreet)
        switchDownMask_ = swBit(PanelSwitch::StoreEgCopy);

    lcd_.reset();
    synth_.reset();
    cpu_.setIrq1Line(false);
    cpu_.reset();

    if (diag != DiagBoot::None) {
        // Hold diagnostic switches past B1:$C499 boot poll (~220 ms after LCD init), then release.
        const uint64_t releaseAt = static_cast<uint64_t>(CPU_E_CLOCK_HZ * 0.35);
        for (size_t i = 0; i < static_cast<size_t>(PanelSwitch::Count); ++i) {
            if ((switchDownMask_ & (1u << i)) != 0)
                releaseCycle_[i] = releaseAt;
        }
    }
}

void TX81ZBoard::finishBootGreeting() {
    if (!romLoaded_)
        return;
    // Fast-forward past B1:$C4F2 greeting scroll (~6.5 s emulated) so audio & MIDI respond immediately.
    for (int i = 0; i < 40; ++i) {
        const std::string l0 = lcd_.lineString(0);
        if (l0.rfind("PLAY", 0) == 0 || l0.rfind("UTILITY", 0) == 0 || l0.rfind("P.UT", 0) == 0)
            return;
        runMilliseconds(200.0);
    }
}

void TX81ZBoard::runMilliseconds(double ms) {
    if (!romLoaded_ || ms <= 0.0)
        return;
    const uint64_t target = cpu_.totalCycles() + static_cast<uint64_t>((ms * 0.001) * CPU_E_CLOCK_HZ);
    while (cpu_.totalCycles() < target) {
        stepOneNativeSample();
        float l = 0.0f;
        float r = 0.0f;
        synth_.generateNative(l, r);
        synth_.pollEnvIrqs();
    }
}

void TX81ZBoard::processAudio(float* outL, float* outR, int numSamples, double sampleRate) {
    if (numSamples <= 0)
        return;
    if (!romLoaded_) {
        std::memset(outL, 0, static_cast<size_t>(numSamples) * sizeof(float));
        std::memset(outR, 0, static_cast<size_t>(numSamples) * sizeof(float));
        return;
    }
    for (int i = 0; i < numSamples; ++i) {
        synth_.renderHostFrame(sampleRate, outL[i], outR[i], [this]() {
            stepOneNativeSample();
        });
    }
}

void TX81ZBoard::stepOneNativeSample() {
    if (midiHead_ == midiTail_ && paramsToSend_.any())
        sendNextParamChange();
    cpuPerNativeAccum_ += kCpuCyclesPerNative;
    const uint32_t budget = static_cast<uint32_t>(cpuPerNativeAccum_);
    cpuPerNativeAccum_ -= static_cast<double>(budget);

    const uint64_t endCycle = cpu_.totalCycles() + budget;
    while (cpu_.totalCycles() < endCycle) {
        drainMidiRx();
        updateScheduledReleases();
        const uint32_t stepped = cpu_.step();
        synth_.advanceChipClocks(stepped * 2u);
    }
    synth_.pollEnvIrqs();
}

void TX81ZBoard::drainMidiRx() {
    if (midiHead_ == midiTail_)
        return;
    if (cpu_.totalCycles() < nextMidiRxCycle_)
        return;
    if (!cpu_.isSciRxReady())
        return;
    const uint8_t b = midiRx_[midiTail_];
    midiTail_ = (midiTail_ + 1u) % kMidiRingCap;
    cpu_.receiveSciByte(b);
    // Keep turboMidi comfortably under firmware's 64-byte SCI RX ring ($7DCC) fill rate.
    nextMidiRxCycle_ = cpu_.totalCycles() + (turboMidi_ ? 320u : kMidiByteCycles);
}

// Each v1.0 to v1.6 ROM keeps the read address of its receive ring at $B6 and the write address at $BA.
void TX81ZBoard::sendNextParamChange() {
    const int readAddr = (cpu_.readInternalRam(0xB6) << 8) | cpu_.readInternalRam(0xB7);
    const int writeAddr = (cpu_.readInternalRam(0xBA) << 8) | cpu_.readInternalRam(0xBB);
    if (readAddr != writeAddr)
        return;
    for (size_t n = 0; n < queuedParams_.size(); ++n) {
        const size_t slot = (nextParamSlot_ + n) % queuedParams_.size();
        if (!paramsToSend_.test(slot))
            continue;
        paramsToSend_.reset(slot);
        nextParamSlot_ = slot + 1;
        showParamsUntilCycle_ = cpu_.totalCycles() + kQueuedParamShowCycles;
        const auto ch = static_cast<uint8_t>(0x10u | midiTxChannelForSysex());
        const auto group = static_cast<uint8_t>(0x10u | (slot >> 7));
        const auto param = static_cast<uint8_t>(slot & 0x7Fu);
        const auto value = static_cast<uint8_t>(queuedParams_[slot] & 0x7Fu);
        // The firmware takes pan direction as effect parameter 4 and pan select as 5, the reverse of their EFEDS order.
        const auto effectParam = static_cast<uint8_t>((param == 4 || param == 5) ? (param ^ 1u) : param);
        const uint8_t effectMsg[8] = {0xF0, 0x43, ch, 0x10, 0x7C, effectParam, value, 0xF7};
        const uint8_t voiceMsg[7] = {0xF0, 0x43, ch, group, param, value, 0xF7};
        if (group == 0x10) sendMidiBytes(effectMsg, sizeof(effectMsg));
        if (group != 0x10) sendMidiBytes(voiceMsg, sizeof(voiceMsg));
        return;
    }
}

void TX81ZBoard::updateScheduledReleases() {
    const uint64_t now = cpu_.totalCycles();
    for (size_t i = 0; i < static_cast<size_t>(PanelSwitch::Count); ++i) {
        if (releaseCycle_[i] != 0 && now >= releaseCycle_[i]) {
            releaseCycle_[i] = 0;
            switchDownMask_ &= ~(1u << i);
        }
    }
}

uint8_t TX81ZBoard::busRead(uint16_t addr) {
    if (addr >= 0x8000) {
        const size_t base = (romBank_ != 0) ? 0x8000u : 0x0000u;
        return rom_[base + (addr - 0x8000u)];
    }
    if (addr >= SRAM_BASE && addr < SRAM_BASE + SRAM_SIZE)
        return sram_[addr - SRAM_BASE];
    if (addr >= 0x4000 && addr < 0x6000)
        return ((addr & 1u) == 0) ? lcd_.readStatus() : lcd_.readData();
    if (addr >= 0x2000 && addr < 0x4000)
        return synth_.readStatus();
    return 0xFF;
}

void TX81ZBoard::busWrite(uint16_t addr, uint8_t val) {
    if (addr >= SRAM_BASE && addr < SRAM_BASE + SRAM_SIZE) {
        sram_[addr - SRAM_BASE] = val;
        return;
    }
    if (addr >= 0x4000 && addr < 0x6000) {
        if ((addr & 1u) == 0) {
            lcd_.writeCommand(val);
            return;
        }
        lcd_.writeData(val);
        return;
    }
    if (addr >= 0x2000 && addr < 0x4000) {
        if ((addr & 1u) == 0) {
            synth_.writeAddress(val);
            return;
        }
        synth_.writeData(val);
    }
}

uint8_t TX81ZBoard::switchBitsP2() const {
    uint8_t v = 0xFF;
    if (isSwitchDown(PanelSwitch::MasterVolLeft))  v &= static_cast<uint8_t>(~0x80u);
    if (isSwitchDown(PanelSwitch::MasterVolRight)) v &= static_cast<uint8_t>(~0x40u);
    if (isSwitchDown(PanelSwitch::Cursor))         v &= static_cast<uint8_t>(~0x20u);
    return v;
}

uint8_t TX81ZBoard::switchBitsP5() const {
    uint8_t v = 0xFF;
    if (isSwitchDown(PanelSwitch::ParamLeft))   v &= static_cast<uint8_t>(~0x80u);
    if (isSwitchDown(PanelSwitch::ParamRight))  v &= static_cast<uint8_t>(~0x40u);
    if (isSwitchDown(PanelSwitch::Dec))         v &= static_cast<uint8_t>(~0x20u);
    if (isSwitchDown(PanelSwitch::Inc))         v &= static_cast<uint8_t>(~0x10u);
    if (isSwitchDown(PanelSwitch::StoreEgCopy)) v &= static_cast<uint8_t>(~0x02u);
    return v;
}

uint8_t TX81ZBoard::switchBitsP6() const {
    uint8_t v = 0xFF;
    if (isSwitchDown(PanelSwitch::Utility))     v &= static_cast<uint8_t>(~0x04u);
    if (isSwitchDown(PanelSwitch::EditCompare)) v &= static_cast<uint8_t>(~0x02u);
    if (isSwitchDown(PanelSwitch::PlayPerform)) v &= static_cast<uint8_t>(~0x01u);
    return v;
}

uint8_t TX81ZBoard::portRead(uint8_t reg) {
    if (reg == 0x03)
        return static_cast<uint8_t>((p2Latch_ & p2Ddr_) | (switchBitsP2() & ~p2Ddr_));
    if (reg == 0x15)
        return switchBitsP5();
    if (reg == 0x17) {
        // Merge latched output bits (LEDs + ROM bank) with active-low switches for OIM/AIM safety.
        return static_cast<uint8_t>((p6Latch_ & p6Ddr_) | (switchBitsP6() & ~p6Ddr_));
    }
    return 0xFF;
}

void TX81ZBoard::portWrite(uint8_t reg, uint8_t val) {
    if (reg == 0x01) {
        p2Ddr_ = val;
        return;
    }
    if (reg == 0x03) {
        p2Latch_ = val;
        return;
    }
    if (reg == 0x16) {
        p6Ddr_ = val;
        const uint8_t effective = static_cast<uint8_t>((p6Latch_ & p6Ddr_) | (0x08u & ~p6Ddr_));
        romBank_ = (effective >> 3) & 0x01u;
        const size_t bankOff = romBank_ != 0 ? 0x8000u : 0x0000u;
        cpu_.setFastMemory(rom_.data() + bankOff, sram_.data());
        return;
    }
    if (reg == 0x17) {
        p6Latch_ = val;
        const uint8_t effective = static_cast<uint8_t>((p6Latch_ & p6Ddr_) | (0x08u & ~p6Ddr_));
        romBank_ = (effective >> 3) & 0x01u;
        const size_t bankOff = romBank_ != 0 ? 0x8000u : 0x0000u;
        cpu_.setFastMemory(rom_.data() + bankOff, sram_.data());
    }
}

void TX81ZBoard::setSwitchDown(PanelSwitch sw, bool down) {
    const size_t idx = static_cast<size_t>(sw);
    if (idx >= static_cast<size_t>(PanelSwitch::Count))
        return;
    releaseCycle_[idx] = 0;
    if (down) {
        switchDownMask_ |= (1u << idx);
        return;
    }
    switchDownMask_ &= ~(1u << idx);
}

void TX81ZBoard::pressSwitch(PanelSwitch sw, int holdMs) {
    const size_t idx = static_cast<size_t>(sw);
    if (idx >= static_cast<size_t>(PanelSwitch::Count))
        return;
    switchDownMask_ |= (1u << idx);
    const uint64_t ticks = static_cast<uint64_t>(std::max(1, holdMs) * 0.001 * CPU_E_CLOCK_HZ);
    releaseCycle_[idx] = cpu_.totalCycles() + ticks;
}

bool TX81ZBoard::isSwitchDown(PanelSwitch sw) const {
    const size_t idx = static_cast<size_t>(sw);
    if (idx >= static_cast<size_t>(PanelSwitch::Count))
        return false;
    return (switchDownMask_ & (1u << idx)) != 0;
}

void TX81ZBoard::releaseAllSwitches() {
    switchDownMask_ = 0;
    releaseCycle_.fill(0);
}

uint8_t TX81ZBoard::ledMask() const {
    const uint8_t out = static_cast<uint8_t>(p6Latch_ & p6Ddr_);
    uint8_t mask = 0;
    if ((out & 0x80u) != 0) mask |= 0x01u; // UTILITY (P6.7, mode 0/4)
    if ((out & 0x40u) != 0) mask |= 0x02u; // EDIT/COMPARE (P6.6, mode 1/5)
    if ((out & 0x20u) != 0) mask |= 0x04u; // PLAY/PERFORM (P6.5, mode 2/6)
    if ((out & 0x10u) != 0) mask |= 0x08u; // CURSOR (P6.4)
    return mask;
}

void TX81ZBoard::sendMidiBytes(const uint8_t* data, size_t len) {
    if (data == nullptr || len == 0)
        return;
    for (size_t i = 0; i < len; ++i) {
        const size_t next = (midiHead_ + 1u) % kMidiRingCap;
        if (next == midiTail_)
            break;
        midiRx_[midiHead_] = data[i];
        midiHead_ = next;
    }
}

void TX81ZBoard::sendMidiNoteOn(uint8_t ch, uint8_t note, uint8_t vel) {
    const uint8_t msg[3] = {
        static_cast<uint8_t>(0x90u | (ch & 0x0Fu)),
        static_cast<uint8_t>(note & 0x7Fu),
        static_cast<uint8_t>(vel & 0x7Fu)
    };
    sendMidiBytes(msg, 3);
}

void TX81ZBoard::sendMidiNoteOff(uint8_t ch, uint8_t note) {
    const uint8_t msg[3] = {
        static_cast<uint8_t>(0x80u | (ch & 0x0Fu)),
        static_cast<uint8_t>(note & 0x7Fu),
        0
    };
    sendMidiBytes(msg, 3);
}

void TX81ZBoard::sendMidiCc(uint8_t ch, uint8_t cc, uint8_t val) {
    const uint8_t msg[3] = {
        static_cast<uint8_t>(0xB0u | (ch & 0x0Fu)),
        static_cast<uint8_t>(cc & 0x7Fu),
        static_cast<uint8_t>(val & 0x7Fu)
    };
    sendMidiBytes(msg, 3);
}

void TX81ZBoard::sendMidiPitchBend(uint8_t ch, int value14) {
    const int clamped = std::clamp(value14, 0, 16383);
    const uint8_t msg[3] = {
        static_cast<uint8_t>(0xE0u | (ch & 0x0Fu)),
        static_cast<uint8_t>(clamped & 0x7F),
        static_cast<uint8_t>((clamped >> 7) & 0x7F)
    };
    sendMidiBytes(msg, 3);
}

void TX81ZBoard::sendMidiProgramChange(uint8_t ch, uint8_t prog) {
    const uint8_t msg[2] = {
        static_cast<uint8_t>(0xC0u | (ch & 0x0Fu)),
        static_cast<uint8_t>(prog & 0x7Fu)
    };
    sendMidiBytes(msg, 2);
}

void TX81ZBoard::queueParamChange(uint8_t group, uint8_t param, uint8_t value) {
    // The firmware has stored all values of an earlier burst.
    if (paramsToSend_.none() && cpu_.totalCycles() >= showParamsUntilCycle_)
        queuedParams_.fill(0);
    const size_t slot = static_cast<size_t>(group & 0x03u) * 128u + (param & 0x7Fu);
    queuedParams_[slot] = static_cast<uint8_t>(0x80u | (value & 0x7Fu));
    paramsToSend_.set(slot);
}

bool TX81ZBoard::loadSram(const uint8_t* data, size_t len) {
    if (data == nullptr || len != SRAM_SIZE)
        return false;
    std::memcpy(sram_.data(), data, SRAM_SIZE);
    return true;
}

uint8_t TX81ZBoard::readSram(uint16_t addr) const {
    if (addr < SRAM_BASE || addr >= SRAM_BASE + SRAM_SIZE)
        return 0;
    return sram_[addr - SRAM_BASE];
}

void TX81ZBoard::writeSram(uint16_t addr, uint8_t val) {
    if (addr < SRAM_BASE || addr >= SRAM_BASE + SRAM_SIZE)
        return;
    sram_[addr - SRAM_BASE] = val;
}

uint8_t TX81ZBoard::midiTxChannelForSysex() const {
    const uint8_t rcv = midiRcvChannel();
    return (rcv < 16u) ? rcv : 0u;
}

bool TX81ZBoard::isSingleMonoMode() const {
    if ((currentMode() & 0x04u) != 0u)
        return false;
    return (shownEditByte(kQueuedVced + 63u, readSram(static_cast<uint16_t>(kSramVcedEdit + 63u))) & 1u) != 0u;
}

bool TX81ZBoard::hasPendingWork() const {
    if (!romLoaded_)
        return false;
    if (midiHead_ != midiTail_ || paramsToSend_.any() || switchDownMask_ != 0u)
        return true;
    const int readAddr = (cpu_.readInternalRam(0xB6) << 8) | cpu_.readInternalRam(0xB7);
    const int writeAddr = (cpu_.readInternalRam(0xBA) << 8) | cpu_.readInternalRam(0xBB);
    return readAddr != writeAddr;
}

VoicePatch TX81ZBoard::readVoiceEditBuffer() const {
    VoicePatch v = makeInitVoice();
    std::memcpy(v.vced.data(), sram_.data() + (kSramVcedEdit - SRAM_BASE), 87);
    std::memcpy(v.aced.data(), sram_.data() + (kSramAcedEdit - SRAM_BASE), kAcedSize);
    uint8_t mask = 0;
    if (readSram(kSramOpOn + 0) != 0) mask |= 0x08u; // OP1
    if (readSram(kSramOpOn + 1) != 0) mask |= 0x04u; // OP2
    if (readSram(kSramOpOn + 2) != 0) mask |= 0x02u; // OP3
    if (readSram(kSramOpOn + 3) != 0) mask |= 0x01u; // OP4
    v.opEnableMask = static_cast<uint8_t>(shownEditByte(kQueuedVced + 93, mask) & 0x0Fu);
    for (size_t p = 0; p < 87; ++p)
        v.vced[p] = shownEditByte(kQueuedVced + p, v.vced[p]);
    for (size_t p = 0; p < kAcedSize; ++p)
        v.aced[p] = shownEditByte(kQueuedAced + p, v.aced[p]);
    clampVoicePatch(v);
    return v;
}

// The edit buffer shows a queued value until the firmware has had the time to store it.
uint8_t TX81ZBoard::shownEditByte(size_t slot, uint8_t sramValue) const {
    const bool isQueued = (queuedParams_[slot] & 0x80u) != 0;
    const bool mayBeUnstored = paramsToSend_.any() || cpu_.totalCycles() < showParamsUntilCycle_;
    if (!isQueued || !mayBeUnstored)
        return sramValue;
    return static_cast<uint8_t>(queuedParams_[slot] & 0x7Fu);
}

EffectSettings TX81ZBoard::readEffectSettings() const {
    EffectSettings e;
    e.delayTime = std::min<uint8_t>(shownEditByte(kQueuedEffects + 0, readSram(kSramEfeds + 0)), 127);
    e.delayPitch = std::min<uint8_t>(shownEditByte(kQueuedEffects + 1, readSram(kSramEfeds + 1)), 48);
    e.delayFeedback = std::min<uint8_t>(shownEditByte(kQueuedEffects + 2, readSram(kSramEfeds + 2)), 7);
    e.delayLevel = std::min<uint8_t>(shownEditByte(kQueuedEffects + 3, readSram(kSramEfeds + 3)), 99);
    e.panSelect = std::min<uint8_t>(shownEditByte(kQueuedEffects + 4, readSram(kSramEfeds + 4)), 2);
    e.panDirection = shownEditByte(kQueuedEffects + 5, readSram(kSramEfeds + 5)) & 1u;
    e.panRange = std::min<uint8_t>(shownEditByte(kQueuedEffects + 6, readSram(kSramEfeds + 6)), 99);
    e.chorus = (shownEditByte(kQueuedVced + 70, readSram(static_cast<uint16_t>(kSramVcedEdit + 70))) & 1u) != 0;
    return e;
}

std::string TX81ZBoard::voiceName(int index0to159) const {
    if (index0to159 < 0 || index0to159 >= 160)
        return "          ";
    if (index0to159 < 32) {
        const size_t off = (kSramInternalVoices - SRAM_BASE) + static_cast<size_t>(index0to159) * kRomVoiceStride + 57;
        return cleanName10(sram_.data() + off);
    }
    if (!romLoaded_)
        return "          ";
    return extractRomVoiceName(rom_.data(), static_cast<size_t>(index0to159 - 32));
}

std::string TX81ZBoard::perfName(int index0to23) const {
    if (index0to23 < 0 || index0to23 >= 24)
        return "          ";
    const size_t off = (kSramPerfs - SRAM_BASE) + static_cast<size_t>(index0to23) * kRomPerfStride + 66;
    return cleanName10(sram_.data() + off);
}

void TX81ZBoard::loadVoiceIntoEditBuffer(const VoicePatch& v) {
    if (!romLoaded_)
        return;
    queuedParams_.fill(0);
    paramsToSend_.reset();
    const uint8_t prevSysex = readSram(0x756C);
    writeSram(0x756C, 0x01);
    const uint8_t ch = midiTxChannelForSysex();
    const auto aced = encodeAcedSysex(v, ch);
    const auto vced = encodeVcedSysex(v, ch);
    const auto opMsg = encodeParamChange(ch, 0x12, 93, v.opEnableMask & 0x0Fu);
    const bool prevTurbo = turboMidi_;
    turboMidi_ = true;
    sendMidiBytes(aced.data(), aced.size());
    sendMidiBytes(vced.data(), vced.size());
    sendMidiBytes(opMsg.data(), opMsg.size());
    runMilliseconds(65.0);
    turboMidi_ = prevTurbo;
    writeSram(0x756C, prevSysex);
}

void TX81ZBoard::selectVoiceDirect(int index0to159) {
    if (!romLoaded_ || index0to159 < 0 || index0to159 >= 160)
        return;
    VoicePatch v = makeInitVoice();
    if (index0to159 < 32) {
        const size_t off = (kSramInternalVoices - SRAM_BASE) + static_cast<size_t>(index0to159) * kRomVoiceStride;
        v = unpackRom78Voice(sram_.data() + off);
    }
    if (index0to159 >= 32) {
        const size_t off = kRomVoicesOffset + static_cast<size_t>(index0to159 - 32) * kRomVoiceStride;
        v = unpackRom78Voice(rom_.data() + off);
    }
    writeSram(0x7773, static_cast<uint8_t>(index0to159));
    loadVoiceIntoEditBuffer(v);
}

} // namespace tx81z
