// SPDX-License-Identifier: MIT
// Evolved from OpenAM-TX802 HD63B03Y (Copyright (c) 2026 Alan Marcero).
#include "HD63B03XP.h"

#include <algorithm>
#include <cmath>

namespace tx81z {
namespace {

uint32_t timer2Prescaler(uint8_t cks) {
    switch (cks & 0x03) {
        case 0: return 1;
        case 1: return 8;
        case 2: return 128;
        default: return 4;
    }
}

bool isPortRegister(uint8_t reg) {
    return reg <= 0x07 || reg == 0x15 || reg == 0x16 || reg == 0x17 || reg == 0x18;
}

} // namespace

HD63B03XP::HD63B03XP() {
    iram_.fill(0);
    regs_.fill(0);
}

void HD63B03XP::setBusCallbacks(ReadBusFn r, WriteBusFn w) {
    readBus_ = std::move(r);
    writeBus_ = std::move(w);
}

void HD63B03XP::setFastMemory(const uint8_t* rom8000, uint8_t* sram6000) noexcept {
    fastRom8000_ = rom8000;
    fastSram6000_ = sram6000;
}

void HD63B03XP::setPortCallbacks(PortReadFn pr, PortWriteFn pw) {
    portRead_ = std::move(pr);
    portWrite_ = std::move(pw);
}

void HD63B03XP::setSciTxCallback(SciTxFn tx) {
    sciTx_ = std::move(tx);
}

void HD63B03XP::setEClockHz(double hz) {
    eClockHz_ = std::max(100000.0, hz);
}

uint32_t HD63B03XP::sciByteCycles() const {
    return std::max<uint32_t>(1, static_cast<uint32_t>(std::lround((eClockHz_ * 10.0) / 31250.0)));
}

void HD63B03XP::reset() {
    a_ = 0;
    b_ = 0;
    x_ = 0;
    sp_ = IRAM_END;
    ccr_ = FLAG_FIXED | FLAG_I;
    sleeping_ = false;
    waiting_ = false;
    trapped_ = false;
    trapCount_ = 0;
    lastTrapPc_ = 0;
    totalCycles_ = 0;
    irq1Line_ = false;
    irq2Line_ = false;

    regs_.fill(0);
    // RAME defaults enabled on reset in expanded mode so boot can access IRAM.
    regs_[0x14] = 0x40;
    frc_ = 0;
    ocr1_ = 0xFFFF;
    ocr2_ = 0xFFFF;
    icr_ = 0;
    tcsr1_ = 0;
    tcsr2_ = 0;
    tcsrReadWhileOcf1_ = false;
    tcsrReadWhileOcf2_ = false;
    tcsr1ReadWhileTof_ = false;
    frcLowLatch_ = 0;
    frcWriteHighLatch_ = 0;

    tcsr3_ = 0;
    tconr_ = 0xFF;
    t2cnt_ = 0;
    t2PrescaleAccum_ = 0;

    rmcr_ = 0;
    trcsr1_ = 0x20;
    rdr_ = 0;
    tdr_ = 0;
    trcsrReadWhileRdrf_ = false;
    trcsrReadWhileTdre_ = false;
    sciTxCountdown_ = 0;

    pc_ = readWord(0xFFFE);
}

bool HD63B03XP::receiveSciByte(uint8_t byte) {
    if ((trcsr1_ & 0x08) == 0 || (trcsr1_ & 0x80) != 0)
        return false;
    rdr_ = byte;
    trcsr1_ |= 0x80;
    return true;
}

uint8_t HD63B03XP::readInternalReg(uint8_t reg) {
    switch (reg) {
        case 0x08:
            if (tcsr1_ & 0x40) tcsrReadWhileOcf1_ = true;
            if (tcsr1_ & 0x20) tcsr1ReadWhileTof_ = true;
            return tcsr1_;
        case 0x09:
            if (tcsr1ReadWhileTof_) {
                tcsr1_ &= static_cast<uint8_t>(~0x20);
                tcsr1ReadWhileTof_ = false;
            }
            frcLowLatch_ = static_cast<uint8_t>(frc_ & 0xFF);
            return static_cast<uint8_t>((frc_ >> 8) & 0xFF);
        case 0x0A:
            return frcLowLatch_;
        case 0x0B:
            return static_cast<uint8_t>((ocr1_ >> 8) & 0xFF);
        case 0x0C:
            return static_cast<uint8_t>(ocr1_ & 0xFF);
        case 0x0D:
            return static_cast<uint8_t>((icr_ >> 8) & 0xFF);
        case 0x0E:
            return static_cast<uint8_t>(icr_ & 0xFF);
        case 0x0F: {
            // TCSR2 mirrors ICF/OCF1 in bits 7..6 alongside OCF2 in bit 5.
            const uint8_t val = static_cast<uint8_t>((tcsr1_ & 0xC0) | (tcsr2_ & 0x2F));
            if (val & 0x40) tcsrReadWhileOcf1_ = true;
            if (val & 0x20) tcsrReadWhileOcf2_ = true;
            return val;
        }
        case 0x10:
            return rmcr_;
        case 0x11:
            if (trcsr1_ & 0xC0) trcsrReadWhileRdrf_ = true;
            if (trcsr1_ & 0x20) trcsrReadWhileTdre_ = true;
            return trcsr1_;
        case 0x12:
            if (trcsrReadWhileRdrf_) {
                trcsr1_ &= static_cast<uint8_t>(~0xC0);
                trcsrReadWhileRdrf_ = false;
            }
            return rdr_;
        case 0x13:
            return tdr_;
        case 0x14:
            return regs_[0x14];
        case 0x19:
            return static_cast<uint8_t>((ocr2_ >> 8) & 0xFF);
        case 0x1A:
            return static_cast<uint8_t>(ocr2_ & 0xFF);
        case 0x1B:
            return tcsr3_;
        case 0x1C:
            return 0xFF;
        case 0x1D:
            return t2cnt_;
        default:
            if (portRead_ && isPortRegister(reg))
                return portRead_(reg);
            return regs_[reg];
    }
}

void HD63B03XP::writeInternalReg(uint8_t reg, uint8_t val) {
    regs_[reg] = val;
    switch (reg) {
        case 0x08:
            tcsr1_ = static_cast<uint8_t>((tcsr1_ & 0xE0) | (val & 0x1F));
            return;
        case 0x09:
            frcWriteHighLatch_ = val;
            frc_ = static_cast<uint16_t>((val << 8) | (frc_ & 0xFF));
            return;
        case 0x0A:
            frc_ = static_cast<uint16_t>((frcWriteHighLatch_ << 8) | val);
            return;
        case 0x0B:
            ocr1_ = static_cast<uint16_t>((val << 8) | (ocr1_ & 0xFF));
            if (tcsrReadWhileOcf1_) {
                tcsr1_ &= static_cast<uint8_t>(~0x40);
                tcsrReadWhileOcf1_ = false;
            }
            return;
        case 0x0C:
            ocr1_ = static_cast<uint16_t>((ocr1_ & 0xFF00) | val);
            if (tcsrReadWhileOcf1_) {
                tcsr1_ &= static_cast<uint8_t>(~0x40);
                tcsrReadWhileOcf1_ = false;
            }
            return;
        case 0x0F:
            tcsr2_ = static_cast<uint8_t>((tcsr2_ & 0x20) | (val & 0x0F));
            return;
        case 0x10:
            rmcr_ = val;
            return;
        case 0x11:
            trcsr1_ = static_cast<uint8_t>((trcsr1_ & 0xE0) | (val & 0x1F));
            return;
        case 0x13:
            tdr_ = val;
            if (trcsrReadWhileTdre_) {
                trcsr1_ &= static_cast<uint8_t>(~0x20);
                trcsrReadWhileTdre_ = false;
            }
            sciTxCountdown_ = sciByteCycles();
            if (sciTx_) sciTx_(val);
            return;
        case 0x14:
            regs_[0x14] = val;
            return;
        case 0x19:
            ocr2_ = static_cast<uint16_t>((val << 8) | (ocr2_ & 0xFF));
            if (tcsrReadWhileOcf2_) {
                tcsr2_ &= static_cast<uint8_t>(~0x20);
                tcsrReadWhileOcf2_ = false;
            }
            return;
        case 0x1A:
            ocr2_ = static_cast<uint16_t>((ocr2_ & 0xFF00) | val);
            if (tcsrReadWhileOcf2_) {
                tcsr2_ &= static_cast<uint8_t>(~0x20);
                tcsrReadWhileOcf2_ = false;
            }
            return;
        case 0x1B: {
            // CMF (bit 7) is write-0-to-clear without a prior read; writing 1 keeps it.
            const uint8_t cmf = static_cast<uint8_t>(tcsr3_ & val & 0x80);
            tcsr3_ = static_cast<uint8_t>(cmf | (val & 0x7F));
            return;
        }
        case 0x1C:
            tconr_ = val;
            return;
        case 0x1D:
            t2cnt_ = val;
            return;
        default:
            if (portWrite_) portWrite_(reg, val);
            return;
    }
}

uint8_t HD63B03XP::readByte(uint16_t addr) {
    if (addr >= 0x8000 && fastRom8000_ != nullptr)
        return fastRom8000_[addr - 0x8000];
    if (addr < REG_END)
        return readInternalReg(static_cast<uint8_t>(addr));
    if (iramEnabled() && addr >= IRAM_START && addr <= IRAM_END)
        return iram_[addr - IRAM_START];
    if (addr >= 0x6000 && addr < 0x8000 && fastSram6000_ != nullptr)
        return fastSram6000_[addr - 0x6000];
    if (readBus_)
        return readBus_(addr);
    return 0xFF;
}

void HD63B03XP::writeByte(uint16_t addr, uint8_t val) {
    if (addr < REG_END) {
        writeInternalReg(static_cast<uint8_t>(addr), val);
        return;
    }
    if (iramEnabled() && addr >= IRAM_START && addr <= IRAM_END) {
        iram_[addr - IRAM_START] = val;
        return;
    }
    if (addr >= 0x6000 && addr < 0x8000 && fastSram6000_ != nullptr) {
        fastSram6000_[addr - 0x6000] = val;
        return;
    }
    if (addr >= 0x8000 && fastRom8000_ != nullptr)
        return;
    if (writeBus_)
        writeBus_(addr, val);
}

uint16_t HD63B03XP::readWord(uint16_t addr) {
    const uint8_t hi = readByte(addr);
    const uint8_t lo = readByte(static_cast<uint16_t>(addr + 1));
    return static_cast<uint16_t>((hi << 8) | lo);
}

void HD63B03XP::writeWord(uint16_t addr, uint16_t val) {
    writeByte(addr, static_cast<uint8_t>((val >> 8) & 0xFF));
    writeByte(static_cast<uint16_t>(addr + 1), static_cast<uint8_t>(val & 0xFF));
}

void HD63B03XP::pushByte(uint8_t val) {
    writeByte(sp_, val);
    --sp_;
}

uint8_t HD63B03XP::pullByte() {
    ++sp_;
    return readByte(sp_);
}

void HD63B03XP::pushWord(uint16_t val) {
    pushByte(static_cast<uint8_t>(val & 0xFF));
    pushByte(static_cast<uint8_t>((val >> 8) & 0xFF));
}

uint16_t HD63B03XP::pullWord() {
    const uint8_t hi = pullByte();
    const uint8_t lo = pullByte();
    return static_cast<uint16_t>((hi << 8) | lo);
}

void HD63B03XP::serviceInterrupt(uint16_t vector) {
    if (!waiting_) {
        pushWord(pc_);
        pushWord(x_);
        pushByte(a_);
        pushByte(b_);
        pushByte(ccr_);
    }
    waiting_ = false;
    sleeping_ = false;
    ccr_ |= FLAG_I;
    pc_ = readWord(vector);
}

void HD63B03XP::advanceTimer2(uint32_t cycles) {
    if ((tcsr3_ & 0x10) == 0)
        return;
    const uint32_t div = timer2Prescaler(tcsr3_);
    t2PrescaleAccum_ += cycles;
    if (t2PrescaleAccum_ < div)
        return;
    uint32_t ticks = t2PrescaleAccum_ / div;
    t2PrescaleAccum_ %= div;
    while (ticks > 0) {
        --ticks;
        t2cnt_ = static_cast<uint8_t>(t2cnt_ + 1);
        if (t2cnt_ == tconr_) {
            t2cnt_ = 0;
            tcsr3_ |= 0x80;
        }
    }
}

void HD63B03XP::advanceTimersAndSci(uint32_t cycles) {
    totalCycles_ += cycles;

    const uint32_t oldFrc = frc_;
    const uint32_t newFrc = oldFrc + cycles;
    const uint32_t dist1 = (static_cast<uint32_t>(ocr1_) - oldFrc) & 0xFFFF;
    if ((dist1 > 0 && dist1 <= cycles) || (dist1 == 0 && cycles >= 0x10000))
        tcsr1_ |= 0x40;
    const uint32_t dist2 = (static_cast<uint32_t>(ocr2_) - oldFrc) & 0xFFFF;
    if ((dist2 > 0 && dist2 <= cycles) || (dist2 == 0 && cycles >= 0x10000))
        tcsr2_ |= 0x20;
    if (newFrc >= 0x10000)
        tcsr1_ |= 0x20;
    frc_ = static_cast<uint16_t>(newFrc & 0xFFFF);

    advanceTimer2(cycles);

    if (sciTxCountdown_ == 0)
        return;
    if (cycles >= sciTxCountdown_) {
        sciTxCountdown_ = 0;
        trcsr1_ |= 0x20;
        return;
    }
    sciTxCountdown_ -= cycles;
}

bool HD63B03XP::checkInterrupts() {
    if ((ccr_ & FLAG_I) != 0)
        return false;

    // Priority: IRQ1 > ICF > OCF1/2 > TOF > SCI > CMI > IRQ2.
    if (irq1Line_ && (regs_[0x14] & 0x01) != 0) {
        serviceInterrupt(0xFFF8);
        return true;
    }
    if ((tcsr1_ & 0x80) && (tcsr1_ & 0x10)) {
        serviceInterrupt(0xFFF6);
        return true;
    }
    const bool ocf1 = ((tcsr1_ & 0x40) != 0) && ((tcsr1_ & 0x08) != 0);
    const bool ocf2 = ((tcsr2_ & 0x20) != 0) && ((tcsr2_ & 0x08) != 0);
    if (ocf1 || ocf2) {
        serviceInterrupt(0xFFF4);
        return true;
    }
    if ((tcsr1_ & 0x20) && (tcsr1_ & 0x04)) {
        serviceInterrupt(0xFFF2);
        return true;
    }
    const bool sciRx = ((trcsr1_ & 0xC0) != 0) && ((trcsr1_ & 0x10) != 0);
    const bool sciTx = ((trcsr1_ & 0x20) != 0) && ((trcsr1_ & 0x04) != 0);
    if (sciRx || sciTx) {
        serviceInterrupt(0xFFF0);
        return true;
    }
    if ((tcsr3_ & 0x80) && (tcsr3_ & 0x40)) {
        serviceInterrupt(0xFFEC);
        return true;
    }
    if (irq2Line_ && (regs_[0x14] & 0x02) != 0) {
        serviceInterrupt(0xFFEA);
        return true;
    }
    return false;
}

void HD63B03XP::setZFlag(bool isZero) {
    ccr_ = isZero ? static_cast<uint8_t>(ccr_ | FLAG_Z) : static_cast<uint8_t>(ccr_ & ~FLAG_Z);
}

void HD63B03XP::setCFlag(bool isSet) {
    ccr_ = isSet ? static_cast<uint8_t>(ccr_ | FLAG_C) : static_cast<uint8_t>(ccr_ & ~FLAG_C);
}

void HD63B03XP::setNZ8(uint8_t v) {
    ccr_ &= static_cast<uint8_t>(~(FLAG_N | FLAG_Z));
    if (v == 0) ccr_ |= FLAG_Z;
    if (v & 0x80) ccr_ |= FLAG_N;
}

void HD63B03XP::setNZ16(uint16_t v) {
    ccr_ &= static_cast<uint8_t>(~(FLAG_N | FLAG_Z));
    if (v == 0) ccr_ |= FLAG_Z;
    if (v & 0x8000) ccr_ |= FLAG_N;
}

uint8_t HD63B03XP::add8(uint8_t lhs, uint8_t rhs, uint8_t carry) {
    const uint16_t res = static_cast<uint16_t>(lhs) + rhs + carry;
    const uint8_t r8 = static_cast<uint8_t>(res & 0xFF);
    ccr_ &= static_cast<uint8_t>(~(FLAG_H | FLAG_N | FLAG_Z | FLAG_V | FLAG_C));
    if (((lhs & 0x0F) + (rhs & 0x0F) + carry) > 0x0F) ccr_ |= FLAG_H;
    if (r8 == 0) ccr_ |= FLAG_Z;
    if (r8 & 0x80) ccr_ |= FLAG_N;
    if (((~(lhs ^ rhs)) & (lhs ^ r8)) & 0x80) ccr_ |= FLAG_V;
    if (res > 0xFF) ccr_ |= FLAG_C;
    return r8;
}

uint8_t HD63B03XP::sub8(uint8_t lhs, uint8_t rhs, uint8_t borrow) {
    const uint16_t res = static_cast<uint16_t>(lhs) - rhs - borrow;
    const uint8_t r8 = static_cast<uint8_t>(res & 0xFF);
    ccr_ &= static_cast<uint8_t>(~(FLAG_N | FLAG_Z | FLAG_V | FLAG_C));
    if (r8 == 0) ccr_ |= FLAG_Z;
    if (r8 & 0x80) ccr_ |= FLAG_N;
    if (((lhs ^ rhs) & (lhs ^ r8)) & 0x80) ccr_ |= FLAG_V;
    if (res & 0x100) ccr_ |= FLAG_C;
    return r8;
}

uint16_t HD63B03XP::add16(uint16_t lhs, uint16_t rhs) {
    const uint32_t res = static_cast<uint32_t>(lhs) + rhs;
    const uint16_t r16 = static_cast<uint16_t>(res & 0xFFFF);
    ccr_ &= static_cast<uint8_t>(~(FLAG_N | FLAG_Z | FLAG_V | FLAG_C));
    if (r16 == 0) ccr_ |= FLAG_Z;
    if (r16 & 0x8000) ccr_ |= FLAG_N;
    if (((~(lhs ^ rhs)) & (lhs ^ r16)) & 0x8000) ccr_ |= FLAG_V;
    if (res > 0xFFFF) ccr_ |= FLAG_C;
    return r16;
}

uint16_t HD63B03XP::sub16(uint16_t lhs, uint16_t rhs) {
    const uint32_t res = static_cast<uint32_t>(lhs) - rhs;
    const uint16_t r16 = static_cast<uint16_t>(res & 0xFFFF);
    ccr_ &= static_cast<uint8_t>(~(FLAG_N | FLAG_Z | FLAG_V | FLAG_C));
    if (r16 == 0) ccr_ |= FLAG_Z;
    if (r16 & 0x8000) ccr_ |= FLAG_N;
    if (((lhs ^ rhs) & (lhs ^ r16)) & 0x8000) ccr_ |= FLAG_V;
    if (res & 0x10000) ccr_ |= FLAG_C;
    return r16;
}

void HD63B03XP::cmp16(uint16_t lhs, uint16_t rhs) {
    (void)sub16(lhs, rhs);
}

uint64_t HD63B03XP::runCycles(uint64_t cycles) {
    const uint64_t start = totalCycles_;
    const uint64_t target = start + cycles;
    while (totalCycles_ < target)
        step();
    return totalCycles_ - start;
}

uint32_t HD63B03XP::step() {
    if (checkInterrupts()) {
        advanceTimersAndSci(10);
        return 10;
    }
    if (sleeping_ || waiting_) {
        advanceTimersAndSci(4);
        return 4;
    }

    const uint16_t opPc = pc_;
    const uint8_t op = readByte(pc_++);
    uint32_t cyc = 2;

    auto fetch8 = [&]() -> uint8_t { return readByte(pc_++); };
    auto fetch16 = [&]() -> uint16_t {
        const uint8_t hi = readByte(pc_++);
        const uint8_t lo = readByte(pc_++);
        return static_cast<uint16_t>((hi << 8) | lo);
    };
    auto eaDir = [&]() -> uint16_t { return fetch8(); };
    auto eaIdx = [&]() -> uint16_t { return static_cast<uint16_t>(x_ + fetch8()); };
    auto eaExt = [&]() -> uint16_t { return fetch16(); };
    auto branch = [&](bool cond) {
        const int8_t rel = static_cast<int8_t>(fetch8());
        if (cond) pc_ = static_cast<uint16_t>(pc_ + rel);
        cyc = 3;
    };
    auto doNeg = [&](uint8_t v) -> uint8_t {
        const uint8_t r = static_cast<uint8_t>(0 - v);
        ccr_ &= static_cast<uint8_t>(~(FLAG_N | FLAG_Z | FLAG_V | FLAG_C));
        if (r == 0) ccr_ |= FLAG_Z;
        if (r & 0x80) ccr_ |= FLAG_N;
        if (r == 0x80) ccr_ |= FLAG_V;
        if (r != 0) ccr_ |= FLAG_C;
        return r;
    };
    auto doCom = [&](uint8_t v) -> uint8_t {
        const uint8_t r = static_cast<uint8_t>(~v);
        ccr_ &= static_cast<uint8_t>(~(FLAG_N | FLAG_Z | FLAG_V));
        ccr_ |= FLAG_C;
        if (r == 0) ccr_ |= FLAG_Z;
        if (r & 0x80) ccr_ |= FLAG_N;
        return r;
    };
    auto doLsr = [&](uint8_t v) -> uint8_t {
        const uint8_t c = v & 0x01;
        const uint8_t r = static_cast<uint8_t>(v >> 1);
        ccr_ &= static_cast<uint8_t>(~(FLAG_N | FLAG_Z | FLAG_V | FLAG_C));
        if (r == 0) ccr_ |= FLAG_Z;
        if (c) ccr_ |= (FLAG_C | FLAG_V);
        return r;
    };
    auto doRor = [&](uint8_t v) -> uint8_t {
        const uint8_t oldC = (ccr_ & FLAG_C) ? 0x80 : 0x00;
        const uint8_t newC = v & 0x01;
        const uint8_t r = static_cast<uint8_t>((v >> 1) | oldC);
        ccr_ &= static_cast<uint8_t>(~(FLAG_N | FLAG_Z | FLAG_V | FLAG_C));
        if (r == 0) ccr_ |= FLAG_Z;
        if (r & 0x80) ccr_ |= FLAG_N;
        if (newC) ccr_ |= FLAG_C;
        if (((r >> 7) ^ newC) & 1) ccr_ |= FLAG_V;
        return r;
    };
    auto doAsr = [&](uint8_t v) -> uint8_t {
        const uint8_t newC = v & 0x01;
        const uint8_t r = static_cast<uint8_t>((v >> 1) | (v & 0x80));
        ccr_ &= static_cast<uint8_t>(~(FLAG_N | FLAG_Z | FLAG_V | FLAG_C));
        if (r == 0) ccr_ |= FLAG_Z;
        if (r & 0x80) ccr_ |= FLAG_N;
        if (newC) ccr_ |= FLAG_C;
        if (((r >> 7) ^ newC) & 1) ccr_ |= FLAG_V;
        return r;
    };
    auto doAsl = [&](uint8_t v) -> uint8_t {
        const uint8_t newC = (v >> 7) & 0x01;
        const uint8_t r = static_cast<uint8_t>(v << 1);
        ccr_ &= static_cast<uint8_t>(~(FLAG_N | FLAG_Z | FLAG_V | FLAG_C));
        if (r == 0) ccr_ |= FLAG_Z;
        if (r & 0x80) ccr_ |= FLAG_N;
        if (newC) ccr_ |= FLAG_C;
        if (((r >> 7) ^ newC) & 1) ccr_ |= FLAG_V;
        return r;
    };
    auto doRol = [&](uint8_t v) -> uint8_t {
        const uint8_t oldC = (ccr_ & FLAG_C) ? 1 : 0;
        const uint8_t newC = (v >> 7) & 0x01;
        const uint8_t r = static_cast<uint8_t>((v << 1) | oldC);
        ccr_ &= static_cast<uint8_t>(~(FLAG_N | FLAG_Z | FLAG_V | FLAG_C));
        if (r == 0) ccr_ |= FLAG_Z;
        if (r & 0x80) ccr_ |= FLAG_N;
        if (newC) ccr_ |= FLAG_C;
        if (((r >> 7) ^ newC) & 1) ccr_ |= FLAG_V;
        return r;
    };
    auto doDec = [&](uint8_t v) -> uint8_t {
        const uint8_t r = static_cast<uint8_t>(v - 1);
        ccr_ &= static_cast<uint8_t>(~(FLAG_N | FLAG_Z | FLAG_V));
        if (r == 0) ccr_ |= FLAG_Z;
        if (r & 0x80) ccr_ |= FLAG_N;
        if (r == 0x7F) ccr_ |= FLAG_V;
        return r;
    };
    auto doInc = [&](uint8_t v) -> uint8_t {
        const uint8_t r = static_cast<uint8_t>(v + 1);
        ccr_ &= static_cast<uint8_t>(~(FLAG_N | FLAG_Z | FLAG_V));
        if (r == 0) ccr_ |= FLAG_Z;
        if (r & 0x80) ccr_ |= FLAG_N;
        if (r == 0x80) ccr_ |= FLAG_V;
        return r;
    };
    auto doTst = [&](uint8_t v) {
        ccr_ &= static_cast<uint8_t>(~(FLAG_N | FLAG_Z | FLAG_V | FLAG_C));
        if (v == 0) ccr_ |= FLAG_Z;
        if (v & 0x80) ccr_ |= FLAG_N;
    };
    auto doClr = [&]() -> uint8_t {
        ccr_ &= static_cast<uint8_t>(~(FLAG_N | FLAG_V | FLAG_C));
        ccr_ |= FLAG_Z;
        return 0;
    };
    auto doLogic = [&](uint8_t r) -> uint8_t {
        ccr_ &= static_cast<uint8_t>(~(FLAG_N | FLAG_Z | FLAG_V));
        if (r == 0) ccr_ |= FLAG_Z;
        if (r & 0x80) ccr_ |= FLAG_N;
        return r;
    };

    switch (op) {
        case 0x01: cyc = 1; break;
        case 0x04: {
            uint16_t d = D();
            const uint8_t newC = static_cast<uint8_t>(d & 1);
            d >>= 1;
            a_ = static_cast<uint8_t>(d >> 8);
            b_ = static_cast<uint8_t>(d & 0xFF);
            ccr_ &= static_cast<uint8_t>(~(FLAG_N | FLAG_Z | FLAG_V | FLAG_C));
            if (d == 0) ccr_ |= FLAG_Z;
            if (newC) ccr_ |= (FLAG_C | FLAG_V);
            cyc = 1;
            break;
        }
        case 0x05: {
            uint16_t d = D();
            const uint8_t newC = static_cast<uint8_t>((d >> 15) & 1);
            d <<= 1;
            a_ = static_cast<uint8_t>(d >> 8);
            b_ = static_cast<uint8_t>(d & 0xFF);
            ccr_ &= static_cast<uint8_t>(~(FLAG_N | FLAG_Z | FLAG_V | FLAG_C));
            if (d == 0) ccr_ |= FLAG_Z;
            if (d & 0x8000) ccr_ |= FLAG_N;
            if (newC) ccr_ |= FLAG_C;
            if (((d >> 15) ^ newC) & 1) ccr_ |= FLAG_V;
            cyc = 1;
            break;
        }
        case 0x06: ccr_ = static_cast<uint8_t>(a_ | FLAG_FIXED); cyc = 1; break;
        case 0x07: a_ = static_cast<uint8_t>(ccr_ | FLAG_FIXED); cyc = 1; break;
        case 0x08: ++x_; setZFlag(x_ == 0); cyc = 1; break;
        case 0x09: --x_; setZFlag(x_ == 0); cyc = 1; break;
        case 0x0A: ccr_ &= static_cast<uint8_t>(~FLAG_V); cyc = 1; break;
        case 0x0B: ccr_ |= FLAG_V; cyc = 1; break;
        case 0x0C: ccr_ &= static_cast<uint8_t>(~FLAG_C); cyc = 1; break;
        case 0x0D: ccr_ |= FLAG_C; cyc = 1; break;
        case 0x0E: ccr_ &= static_cast<uint8_t>(~FLAG_I); cyc = 1; break;
        case 0x0F: ccr_ |= FLAG_I; cyc = 1; break;
        case 0x10: a_ = sub8(a_, b_, 0); cyc = 1; break;
        case 0x11: (void)sub8(a_, b_, 0); cyc = 1; break;
        case 0x16: b_ = doLogic(a_); cyc = 1; break;
        case 0x17: a_ = doLogic(b_); cyc = 1; break;
        case 0x18: {
            const uint16_t d = D();
            a_ = static_cast<uint8_t>(x_ >> 8);
            b_ = static_cast<uint8_t>(x_ & 0xFF);
            x_ = d;
            cyc = 2;
            break;
        }
        case 0x19: {
            const uint8_t msn = a_ & 0xF0;
            const uint8_t lsn = a_ & 0x0F;
            uint8_t corr = 0;
            if ((ccr_ & FLAG_H) || lsn > 9) corr |= 0x06;
            if ((ccr_ & FLAG_C) || msn > 0x90 || (msn > 0x80 && lsn > 9)) {
                corr |= 0x60;
                ccr_ |= FLAG_C;
            }
            const uint16_t r = static_cast<uint16_t>(a_) + corr;
            if (r > 0xFF) ccr_ |= FLAG_C;
            a_ = static_cast<uint8_t>(r & 0xFF);
            setNZ8(a_);
            cyc = 2;
            break;
        }
        case 0x1A: sleeping_ = true; cyc = 4; break;
        case 0x1B: a_ = add8(a_, b_, 0); cyc = 1; break;

        case 0x20: branch(true); break;
        case 0x21: branch(false); break;
        case 0x22: branch((ccr_ & (FLAG_C | FLAG_Z)) == 0); break;
        case 0x23: branch((ccr_ & (FLAG_C | FLAG_Z)) != 0); break;
        case 0x24: branch((ccr_ & FLAG_C) == 0); break;
        case 0x25: branch((ccr_ & FLAG_C) != 0); break;
        case 0x26: branch((ccr_ & FLAG_Z) == 0); break;
        case 0x27: branch((ccr_ & FLAG_Z) != 0); break;
        case 0x28: branch((ccr_ & FLAG_V) == 0); break;
        case 0x29: branch((ccr_ & FLAG_V) != 0); break;
        case 0x2A: branch((ccr_ & FLAG_N) == 0); break;
        case 0x2B: branch((ccr_ & FLAG_N) != 0); break;
        case 0x2C: branch(((ccr_ & FLAG_N) != 0) == ((ccr_ & FLAG_V) != 0)); break;
        case 0x2D: branch(((ccr_ & FLAG_N) != 0) != ((ccr_ & FLAG_V) != 0)); break;
        case 0x2E: branch((ccr_ & FLAG_Z) == 0 && (((ccr_ & FLAG_N) != 0) == ((ccr_ & FLAG_V) != 0))); break;
        case 0x2F: branch((ccr_ & FLAG_Z) != 0 || (((ccr_ & FLAG_N) != 0) != ((ccr_ & FLAG_V) != 0))); break;

        case 0x30: x_ = static_cast<uint16_t>(sp_ + 1); cyc = 1; break;
        case 0x31: ++sp_; cyc = 1; break;
        case 0x32: a_ = pullByte(); cyc = 3; break;
        case 0x33: b_ = pullByte(); cyc = 3; break;
        case 0x34: --sp_; cyc = 1; break;
        case 0x35: sp_ = static_cast<uint16_t>(x_ - 1); cyc = 1; break;
        case 0x36: pushByte(a_); cyc = 4; break;
        case 0x37: pushByte(b_); cyc = 4; break;
        case 0x38: x_ = pullWord(); cyc = 4; break;
        case 0x39: pc_ = pullWord(); cyc = 5; break;
        case 0x3A: x_ = static_cast<uint16_t>(x_ + b_); cyc = 1; break;
        case 0x3B:
            ccr_ = static_cast<uint8_t>(pullByte() | FLAG_FIXED);
            b_ = pullByte();
            a_ = pullByte();
            x_ = pullWord();
            pc_ = pullWord();
            cyc = 10;
            break;
        case 0x3C: pushWord(x_); cyc = 5; break;
        case 0x3D: {
            const uint16_t prod = static_cast<uint16_t>(a_) * static_cast<uint16_t>(b_);
            a_ = static_cast<uint8_t>(prod >> 8);
            b_ = static_cast<uint8_t>(prod & 0xFF);
            setCFlag((b_ & 0x80) != 0);
            cyc = 7;
            break;
        }
        case 0x3E:
            pushWord(pc_);
            pushWord(x_);
            pushByte(a_);
            pushByte(b_);
            pushByte(ccr_);
            waiting_ = true;
            cyc = 9;
            break;
        case 0x3F: serviceInterrupt(0xFFFA); cyc = 12; break;

        case 0x40: a_ = doNeg(a_); cyc = 1; break;
        case 0x43: a_ = doCom(a_); cyc = 1; break;
        case 0x44: a_ = doLsr(a_); cyc = 1; break;
        case 0x46: a_ = doRor(a_); cyc = 1; break;
        case 0x47: a_ = doAsr(a_); cyc = 1; break;
        case 0x48: a_ = doAsl(a_); cyc = 1; break;
        case 0x49: a_ = doRol(a_); cyc = 1; break;
        case 0x4A: a_ = doDec(a_); cyc = 1; break;
        case 0x4C: a_ = doInc(a_); cyc = 1; break;
        case 0x4D: doTst(a_); cyc = 1; break;
        case 0x4F: a_ = doClr(); cyc = 1; break;

        case 0x50: b_ = doNeg(b_); cyc = 1; break;
        case 0x53: b_ = doCom(b_); cyc = 1; break;
        case 0x54: b_ = doLsr(b_); cyc = 1; break;
        case 0x56: b_ = doRor(b_); cyc = 1; break;
        case 0x57: b_ = doAsr(b_); cyc = 1; break;
        case 0x58: b_ = doAsl(b_); cyc = 1; break;
        case 0x59: b_ = doRol(b_); cyc = 1; break;
        case 0x5A: b_ = doDec(b_); cyc = 1; break;
        case 0x5C: b_ = doInc(b_); cyc = 1; break;
        case 0x5D: doTst(b_); cyc = 1; break;
        case 0x5F: b_ = doClr(); cyc = 1; break;

        case 0x60: { const uint16_t ea = eaIdx(); writeByte(ea, doNeg(readByte(ea))); cyc = 6; break; }
        case 0x61: { const uint8_t m = fetch8(); const uint16_t ea = eaIdx(); writeByte(ea, doLogic(readByte(ea) & m)); cyc = 7; break; }
        case 0x62: { const uint8_t m = fetch8(); const uint16_t ea = eaIdx(); writeByte(ea, doLogic(readByte(ea) | m)); cyc = 7; break; }
        case 0x63: { const uint16_t ea = eaIdx(); writeByte(ea, doCom(readByte(ea))); cyc = 6; break; }
        case 0x64: { const uint16_t ea = eaIdx(); writeByte(ea, doLsr(readByte(ea))); cyc = 6; break; }
        case 0x65: { const uint8_t m = fetch8(); const uint16_t ea = eaIdx(); writeByte(ea, doLogic(readByte(ea) ^ m)); cyc = 7; break; }
        case 0x66: { const uint16_t ea = eaIdx(); writeByte(ea, doRor(readByte(ea))); cyc = 6; break; }
        case 0x67: { const uint16_t ea = eaIdx(); writeByte(ea, doAsr(readByte(ea))); cyc = 6; break; }
        case 0x68: { const uint16_t ea = eaIdx(); writeByte(ea, doAsl(readByte(ea))); cyc = 6; break; }
        case 0x69: { const uint16_t ea = eaIdx(); writeByte(ea, doRol(readByte(ea))); cyc = 6; break; }
        case 0x6A: { const uint16_t ea = eaIdx(); writeByte(ea, doDec(readByte(ea))); cyc = 6; break; }
        case 0x6B: { const uint8_t m = fetch8(); const uint16_t ea = eaIdx(); (void)doLogic(readByte(ea) & m); cyc = 5; break; }
        case 0x6C: { const uint16_t ea = eaIdx(); writeByte(ea, doInc(readByte(ea))); cyc = 6; break; }
        case 0x6D: { doTst(readByte(eaIdx())); cyc = 4; break; }
        case 0x6E: pc_ = eaIdx(); cyc = 3; break;
        case 0x6F: { writeByte(eaIdx(), doClr()); cyc = 5; break; }

        case 0x70: { const uint16_t ea = eaExt(); writeByte(ea, doNeg(readByte(ea))); cyc = 6; break; }
        case 0x71: { const uint8_t m = fetch8(); const uint16_t ea = eaDir(); writeByte(ea, doLogic(readByte(ea) & m)); cyc = 6; break; }
        case 0x72: { const uint8_t m = fetch8(); const uint16_t ea = eaDir(); writeByte(ea, doLogic(readByte(ea) | m)); cyc = 6; break; }
        case 0x73: { const uint16_t ea = eaExt(); writeByte(ea, doCom(readByte(ea))); cyc = 6; break; }
        case 0x74: { const uint16_t ea = eaExt(); writeByte(ea, doLsr(readByte(ea))); cyc = 6; break; }
        case 0x75: { const uint8_t m = fetch8(); const uint16_t ea = eaDir(); writeByte(ea, doLogic(readByte(ea) ^ m)); cyc = 6; break; }
        case 0x76: { const uint16_t ea = eaExt(); writeByte(ea, doRor(readByte(ea))); cyc = 6; break; }
        case 0x77: { const uint16_t ea = eaExt(); writeByte(ea, doAsr(readByte(ea))); cyc = 6; break; }
        case 0x78: { const uint16_t ea = eaExt(); writeByte(ea, doAsl(readByte(ea))); cyc = 6; break; }
        case 0x79: { const uint16_t ea = eaExt(); writeByte(ea, doRol(readByte(ea))); cyc = 6; break; }
        case 0x7A: { const uint16_t ea = eaExt(); writeByte(ea, doDec(readByte(ea))); cyc = 6; break; }
        case 0x7B: { const uint8_t m = fetch8(); const uint16_t ea = eaDir(); (void)doLogic(readByte(ea) & m); cyc = 4; break; }
        case 0x7C: { const uint16_t ea = eaExt(); writeByte(ea, doInc(readByte(ea))); cyc = 6; break; }
        case 0x7D: { doTst(readByte(eaExt())); cyc = 4; break; }
        case 0x7E: pc_ = eaExt(); cyc = 3; break;
        case 0x7F: { writeByte(eaExt(), doClr()); cyc = 5; break; }

        case 0x80: a_ = sub8(a_, fetch8(), 0); cyc = 2; break;
        case 0x81: (void)sub8(a_, fetch8(), 0); cyc = 2; break;
        case 0x82: a_ = sub8(a_, fetch8(), ccr_ & FLAG_C); cyc = 2; break;
        case 0x83: { const uint16_t r = sub16(D(), fetch16()); a_ = static_cast<uint8_t>(r >> 8); b_ = static_cast<uint8_t>(r); cyc = 3; break; }
        case 0x84: a_ = doLogic(a_ & fetch8()); cyc = 2; break;
        case 0x85: (void)doLogic(a_ & fetch8()); cyc = 2; break;
        case 0x86: a_ = doLogic(fetch8()); cyc = 2; break;
        case 0x88: a_ = doLogic(a_ ^ fetch8()); cyc = 2; break;
        case 0x89: a_ = add8(a_, fetch8(), ccr_ & FLAG_C); cyc = 2; break;
        case 0x8A: a_ = doLogic(a_ | fetch8()); cyc = 2; break;
        case 0x8B: a_ = add8(a_, fetch8(), 0); cyc = 2; break;
        case 0x8C: cmp16(x_, fetch16()); cyc = 3; break;
        case 0x8D: { const int8_t rel = static_cast<int8_t>(fetch8()); pushWord(pc_); pc_ = static_cast<uint16_t>(pc_ + rel); cyc = 5; break; }
        case 0x8E: sp_ = fetch16(); setNZ16(sp_); ccr_ &= static_cast<uint8_t>(~FLAG_V); cyc = 3; break;

        case 0x90: a_ = sub8(a_, readByte(eaDir()), 0); cyc = 3; break;
        case 0x91: (void)sub8(a_, readByte(eaDir()), 0); cyc = 3; break;
        case 0x92: a_ = sub8(a_, readByte(eaDir()), ccr_ & FLAG_C); cyc = 3; break;
        case 0x93: { const uint16_t r = sub16(D(), readWord(eaDir())); a_ = static_cast<uint8_t>(r >> 8); b_ = static_cast<uint8_t>(r); cyc = 4; break; }
        case 0x94: a_ = doLogic(a_ & readByte(eaDir())); cyc = 3; break;
        case 0x95: (void)doLogic(a_ & readByte(eaDir())); cyc = 3; break;
        case 0x96: a_ = doLogic(readByte(eaDir())); cyc = 3; break;
        case 0x97: writeByte(eaDir(), doLogic(a_)); cyc = 3; break;
        case 0x98: a_ = doLogic(a_ ^ readByte(eaDir())); cyc = 3; break;
        case 0x99: a_ = add8(a_, readByte(eaDir()), ccr_ & FLAG_C); cyc = 3; break;
        case 0x9A: a_ = doLogic(a_ | readByte(eaDir())); cyc = 3; break;
        case 0x9B: a_ = add8(a_, readByte(eaDir()), 0); cyc = 3; break;
        case 0x9C: cmp16(x_, readWord(eaDir())); cyc = 4; break;
        case 0x9D: { const uint16_t ea = eaDir(); pushWord(pc_); pc_ = ea; cyc = 5; break; }
        case 0x9E: sp_ = readWord(eaDir()); setNZ16(sp_); ccr_ &= static_cast<uint8_t>(~FLAG_V); cyc = 4; break;
        case 0x9F: writeWord(eaDir(), sp_); setNZ16(sp_); ccr_ &= static_cast<uint8_t>(~FLAG_V); cyc = 4; break;

        case 0xA0: a_ = sub8(a_, readByte(eaIdx()), 0); cyc = 4; break;
        case 0xA1: (void)sub8(a_, readByte(eaIdx()), 0); cyc = 4; break;
        case 0xA2: a_ = sub8(a_, readByte(eaIdx()), ccr_ & FLAG_C); cyc = 4; break;
        case 0xA3: { const uint16_t r = sub16(D(), readWord(eaIdx())); a_ = static_cast<uint8_t>(r >> 8); b_ = static_cast<uint8_t>(r); cyc = 5; break; }
        case 0xA4: a_ = doLogic(a_ & readByte(eaIdx())); cyc = 4; break;
        case 0xA5: (void)doLogic(a_ & readByte(eaIdx())); cyc = 4; break;
        case 0xA6: a_ = doLogic(readByte(eaIdx())); cyc = 4; break;
        case 0xA7: writeByte(eaIdx(), doLogic(a_)); cyc = 4; break;
        case 0xA8: a_ = doLogic(a_ ^ readByte(eaIdx())); cyc = 4; break;
        case 0xA9: a_ = add8(a_, readByte(eaIdx()), ccr_ & FLAG_C); cyc = 4; break;
        case 0xAA: a_ = doLogic(a_ | readByte(eaIdx())); cyc = 4; break;
        case 0xAB: a_ = add8(a_, readByte(eaIdx()), 0); cyc = 4; break;
        case 0xAC: cmp16(x_, readWord(eaIdx())); cyc = 5; break;
        case 0xAD: { const uint16_t ea = eaIdx(); pushWord(pc_); pc_ = ea; cyc = 5; break; }
        case 0xAE: sp_ = readWord(eaIdx()); setNZ16(sp_); ccr_ &= static_cast<uint8_t>(~FLAG_V); cyc = 5; break;
        case 0xAF: writeWord(eaIdx(), sp_); setNZ16(sp_); ccr_ &= static_cast<uint8_t>(~FLAG_V); cyc = 5; break;

        case 0xB0: a_ = sub8(a_, readByte(eaExt()), 0); cyc = 4; break;
        case 0xB1: (void)sub8(a_, readByte(eaExt()), 0); cyc = 4; break;
        case 0xB2: a_ = sub8(a_, readByte(eaExt()), ccr_ & FLAG_C); cyc = 4; break;
        case 0xB3: { const uint16_t r = sub16(D(), readWord(eaExt())); a_ = static_cast<uint8_t>(r >> 8); b_ = static_cast<uint8_t>(r); cyc = 5; break; }
        case 0xB4: a_ = doLogic(a_ & readByte(eaExt())); cyc = 4; break;
        case 0xB5: (void)doLogic(a_ & readByte(eaExt())); cyc = 4; break;
        case 0xB6: a_ = doLogic(readByte(eaExt())); cyc = 4; break;
        case 0xB7: writeByte(eaExt(), doLogic(a_)); cyc = 4; break;
        case 0xB8: a_ = doLogic(a_ ^ readByte(eaExt())); cyc = 4; break;
        case 0xB9: a_ = add8(a_, readByte(eaExt()), ccr_ & FLAG_C); cyc = 4; break;
        case 0xBA: a_ = doLogic(a_ | readByte(eaExt())); cyc = 4; break;
        case 0xBB: a_ = add8(a_, readByte(eaExt()), 0); cyc = 4; break;
        case 0xBC: cmp16(x_, readWord(eaExt())); cyc = 5; break;
        case 0xBD: { const uint16_t ea = eaExt(); pushWord(pc_); pc_ = ea; cyc = 6; break; }
        case 0xBE: sp_ = readWord(eaExt()); setNZ16(sp_); ccr_ &= static_cast<uint8_t>(~FLAG_V); cyc = 5; break;
        case 0xBF: writeWord(eaExt(), sp_); setNZ16(sp_); ccr_ &= static_cast<uint8_t>(~FLAG_V); cyc = 5; break;

        case 0xC0: b_ = sub8(b_, fetch8(), 0); cyc = 2; break;
        case 0xC1: (void)sub8(b_, fetch8(), 0); cyc = 2; break;
        case 0xC2: b_ = sub8(b_, fetch8(), ccr_ & FLAG_C); cyc = 2; break;
        case 0xC3: { const uint16_t r = add16(D(), fetch16()); a_ = static_cast<uint8_t>(r >> 8); b_ = static_cast<uint8_t>(r); cyc = 3; break; }
        case 0xC4: b_ = doLogic(b_ & fetch8()); cyc = 2; break;
        case 0xC5: (void)doLogic(b_ & fetch8()); cyc = 2; break;
        case 0xC6: b_ = doLogic(fetch8()); cyc = 2; break;
        case 0xC8: b_ = doLogic(b_ ^ fetch8()); cyc = 2; break;
        case 0xC9: b_ = add8(b_, fetch8(), ccr_ & FLAG_C); cyc = 2; break;
        case 0xCA: b_ = doLogic(b_ | fetch8()); cyc = 2; break;
        case 0xCB: b_ = add8(b_, fetch8(), 0); cyc = 2; break;
        case 0xCC: { const uint16_t v = fetch16(); a_ = static_cast<uint8_t>(v >> 8); b_ = static_cast<uint8_t>(v); setNZ16(v); ccr_ &= static_cast<uint8_t>(~FLAG_V); cyc = 3; break; }
        case 0xCE: x_ = fetch16(); setNZ16(x_); ccr_ &= static_cast<uint8_t>(~FLAG_V); cyc = 3; break;

        case 0xD0: b_ = sub8(b_, readByte(eaDir()), 0); cyc = 3; break;
        case 0xD1: (void)sub8(b_, readByte(eaDir()), 0); cyc = 3; break;
        case 0xD2: b_ = sub8(b_, readByte(eaDir()), ccr_ & FLAG_C); cyc = 3; break;
        case 0xD3: { const uint16_t r = add16(D(), readWord(eaDir())); a_ = static_cast<uint8_t>(r >> 8); b_ = static_cast<uint8_t>(r); cyc = 4; break; }
        case 0xD4: b_ = doLogic(b_ & readByte(eaDir())); cyc = 3; break;
        case 0xD5: (void)doLogic(b_ & readByte(eaDir())); cyc = 3; break;
        case 0xD6: b_ = doLogic(readByte(eaDir())); cyc = 3; break;
        case 0xD7: writeByte(eaDir(), doLogic(b_)); cyc = 3; break;
        case 0xD8: b_ = doLogic(b_ ^ readByte(eaDir())); cyc = 3; break;
        case 0xD9: b_ = add8(b_, readByte(eaDir()), ccr_ & FLAG_C); cyc = 3; break;
        case 0xDA: b_ = doLogic(b_ | readByte(eaDir())); cyc = 3; break;
        case 0xDB: b_ = add8(b_, readByte(eaDir()), 0); cyc = 3; break;
        case 0xDC: { const uint16_t v = readWord(eaDir()); a_ = static_cast<uint8_t>(v >> 8); b_ = static_cast<uint8_t>(v); setNZ16(v); ccr_ &= static_cast<uint8_t>(~FLAG_V); cyc = 4; break; }
        case 0xDD: { const uint16_t v = D(); writeWord(eaDir(), v); setNZ16(v); ccr_ &= static_cast<uint8_t>(~FLAG_V); cyc = 4; break; }
        case 0xDE: x_ = readWord(eaDir()); setNZ16(x_); ccr_ &= static_cast<uint8_t>(~FLAG_V); cyc = 4; break;
        case 0xDF: writeWord(eaDir(), x_); setNZ16(x_); ccr_ &= static_cast<uint8_t>(~FLAG_V); cyc = 4; break;

        case 0xE0: b_ = sub8(b_, readByte(eaIdx()), 0); cyc = 4; break;
        case 0xE1: (void)sub8(b_, readByte(eaIdx()), 0); cyc = 4; break;
        case 0xE2: b_ = sub8(b_, readByte(eaIdx()), ccr_ & FLAG_C); cyc = 4; break;
        case 0xE3: { const uint16_t r = add16(D(), readWord(eaIdx())); a_ = static_cast<uint8_t>(r >> 8); b_ = static_cast<uint8_t>(r); cyc = 5; break; }
        case 0xE4: b_ = doLogic(b_ & readByte(eaIdx())); cyc = 4; break;
        case 0xE5: (void)doLogic(b_ & readByte(eaIdx())); cyc = 4; break;
        case 0xE6: b_ = doLogic(readByte(eaIdx())); cyc = 4; break;
        case 0xE7: writeByte(eaIdx(), doLogic(b_)); cyc = 4; break;
        case 0xE8: b_ = doLogic(b_ ^ readByte(eaIdx())); cyc = 4; break;
        case 0xE9: b_ = add8(b_, readByte(eaIdx()), ccr_ & FLAG_C); cyc = 4; break;
        case 0xEA: b_ = doLogic(b_ | readByte(eaIdx())); cyc = 4; break;
        case 0xEB: b_ = add8(b_, readByte(eaIdx()), 0); cyc = 4; break;
        case 0xEC: { const uint16_t v = readWord(eaIdx()); a_ = static_cast<uint8_t>(v >> 8); b_ = static_cast<uint8_t>(v); setNZ16(v); ccr_ &= static_cast<uint8_t>(~FLAG_V); cyc = 5; break; }
        case 0xED: { const uint16_t v = D(); writeWord(eaIdx(), v); setNZ16(v); ccr_ &= static_cast<uint8_t>(~FLAG_V); cyc = 5; break; }
        case 0xEE: x_ = readWord(eaIdx()); setNZ16(x_); ccr_ &= static_cast<uint8_t>(~FLAG_V); cyc = 5; break;
        case 0xEF: writeWord(eaIdx(), x_); setNZ16(x_); ccr_ &= static_cast<uint8_t>(~FLAG_V); cyc = 5; break;

        case 0xF0: b_ = sub8(b_, readByte(eaExt()), 0); cyc = 4; break;
        case 0xF1: (void)sub8(b_, readByte(eaExt()), 0); cyc = 4; break;
        case 0xF2: b_ = sub8(b_, readByte(eaExt()), ccr_ & FLAG_C); cyc = 4; break;
        case 0xF3: { const uint16_t r = add16(D(), readWord(eaExt())); a_ = static_cast<uint8_t>(r >> 8); b_ = static_cast<uint8_t>(r); cyc = 5; break; }
        case 0xF4: b_ = doLogic(b_ & readByte(eaExt())); cyc = 4; break;
        case 0xF5: (void)doLogic(b_ & readByte(eaExt())); cyc = 4; break;
        case 0xF6: b_ = doLogic(readByte(eaExt())); cyc = 4; break;
        case 0xF7: writeByte(eaExt(), doLogic(b_)); cyc = 4; break;
        case 0xF8: b_ = doLogic(b_ ^ readByte(eaExt())); cyc = 4; break;
        case 0xF9: b_ = add8(b_, readByte(eaExt()), ccr_ & FLAG_C); cyc = 4; break;
        case 0xFA: b_ = doLogic(b_ | readByte(eaExt())); cyc = 4; break;
        case 0xFB: b_ = add8(b_, readByte(eaExt()), 0); cyc = 4; break;
        case 0xFC: { const uint16_t v = readWord(eaExt()); a_ = static_cast<uint8_t>(v >> 8); b_ = static_cast<uint8_t>(v); setNZ16(v); ccr_ &= static_cast<uint8_t>(~FLAG_V); cyc = 5; break; }
        case 0xFD: { const uint16_t v = D(); writeWord(eaExt(), v); setNZ16(v); ccr_ &= static_cast<uint8_t>(~FLAG_V); cyc = 5; break; }
        case 0xFE: x_ = readWord(eaExt()); setNZ16(x_); ccr_ &= static_cast<uint8_t>(~FLAG_V); cyc = 5; break;
        case 0xFF: writeWord(eaExt(), x_); setNZ16(x_); ccr_ &= static_cast<uint8_t>(~FLAG_V); cyc = 5; break;

        default:
            pc_ = opPc;
            trapped_ = true;
            ++trapCount_;
            lastTrapPc_ = opPc;
            serviceInterrupt(0xFFEE);
            cyc = 12;
            break;
    }

    advanceTimersAndSci(cyc);
    return cyc;
}

} // namespace tx81z
