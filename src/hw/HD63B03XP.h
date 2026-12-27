// SPDX-License-Identifier: MIT
// Evolved from OpenAM-TX802 HD63B03Y (Copyright (c) 2026 Alan Marcero).
#pragma once

#include <array>
#include <cstdint>
#include <functional>

namespace tx81z {

class HD63B03XP {
public:
    using ReadBusFn = std::function<uint8_t(uint16_t addr)>;
    using WriteBusFn = std::function<void(uint16_t addr, uint8_t val)>;
    using PortWriteFn = std::function<void(uint8_t reg, uint8_t val)>;
    using PortReadFn = std::function<uint8_t(uint8_t reg)>;
    using SciTxFn = std::function<void(uint8_t byte)>;

    static constexpr uint8_t FLAG_C = 0x01;
    static constexpr uint8_t FLAG_V = 0x02;
    static constexpr uint8_t FLAG_Z = 0x04;
    static constexpr uint8_t FLAG_N = 0x08;
    static constexpr uint8_t FLAG_I = 0x10;
    static constexpr uint8_t FLAG_H = 0x20;
    static constexpr uint8_t FLAG_FIXED = 0xC0;

    static constexpr uint16_t REG_END = 0x0020;
    static constexpr uint16_t IRAM_START = 0x0040;
    static constexpr uint16_t IRAM_END = 0x00FF;
    static constexpr size_t IRAM_SIZE = 192;
    static constexpr double DEFAULT_E_CLOCK_HZ = 7159090.0 / 4.0;

    HD63B03XP();

    void setBusCallbacks(ReadBusFn r, WriteBusFn w);
    void setFastMemory(const uint8_t* rom8000, uint8_t* sram6000) noexcept;
    void setPortCallbacks(PortReadFn pr, PortWriteFn pw);
    void setSciTxCallback(SciTxFn tx);
    void setEClockHz(double hz);
    double eClockHz() const { return eClockHz_; }

    void reset();
    uint32_t step();
    uint64_t runCycles(uint64_t cycles);

    bool receiveSciByte(uint8_t byte);
    bool isSciRxReady() const { return (trcsr1_ & 0x80) == 0; }
    void setIrq1Line(bool asserted) { irq1Line_ = asserted; }
    void setIrq2Line(bool asserted) { irq2Line_ = asserted; }
    bool irq1Line() const { return irq1Line_; }

    uint8_t A() const { return a_; }
    uint8_t B() const { return b_; }
    uint16_t D() const { return static_cast<uint16_t>((a_ << 8) | b_); }
    uint16_t X() const { return x_; }
    uint16_t SP() const { return sp_; }
    uint16_t PC() const { return pc_; }
    uint8_t CCR() const { return ccr_; }
    uint64_t totalCycles() const { return totalCycles_; }
    bool trapped() const { return trapped_; }
    uint64_t trapCount() const { return trapCount_; }
    uint16_t lastTrapPc() const { return lastTrapPc_; }

    bool iramEnabled() const { return (regs_[0x14] & 0x40) != 0; }
    uint8_t readInternalRam(uint16_t addr) const {
        if (!iramEnabled() || addr < IRAM_START || addr > IRAM_END)
            return 0;
        return iram_[addr - IRAM_START];
    }

    uint8_t readRegRaw(uint8_t reg) const { return (reg < REG_END) ? regs_[reg] : 0; }
    uint8_t readByte(uint16_t addr);
    void writeByte(uint16_t addr, uint8_t val);

private:
    uint16_t readWord(uint16_t addr);
    void writeWord(uint16_t addr, uint16_t val);
    uint8_t readInternalReg(uint8_t reg);
    void writeInternalReg(uint8_t reg, uint8_t val);

    void pushByte(uint8_t val);
    uint8_t pullByte();
    void pushWord(uint16_t val);
    uint16_t pullWord();

    void serviceInterrupt(uint16_t vector);
    void advanceTimersAndSci(uint32_t cycles);
    void advanceTimer2(uint32_t cycles);
    bool checkInterrupts();

    void setNZ8(uint8_t v);
    void setNZ16(uint16_t v);
    void setZFlag(bool isZero);
    void setCFlag(bool isSet);
    uint8_t add8(uint8_t a, uint8_t b, uint8_t carry);
    uint8_t sub8(uint8_t a, uint8_t b, uint8_t borrow);
    uint16_t add16(uint16_t a, uint16_t b);
    uint16_t sub16(uint16_t a, uint16_t b);
    void cmp16(uint16_t a, uint16_t b);
    uint32_t sciByteCycles() const;

    double eClockHz_ = DEFAULT_E_CLOCK_HZ;
    uint8_t a_ = 0;
    uint8_t b_ = 0;
    uint16_t x_ = 0;
    uint16_t sp_ = IRAM_END;
    uint16_t pc_ = 0;
    uint8_t ccr_ = FLAG_FIXED | FLAG_I;
    bool sleeping_ = false;
    bool waiting_ = false;
    bool trapped_ = false;
    uint64_t trapCount_ = 0;
    uint16_t lastTrapPc_ = 0;
    uint64_t totalCycles_ = 0;
    bool irq1Line_ = false;
    bool irq2Line_ = false;

    std::array<uint8_t, IRAM_SIZE> iram_{};
    std::array<uint8_t, REG_END> regs_{};

    // Timer 1 state
    uint16_t frc_ = 0;
    uint16_t ocr1_ = 0xFFFF;
    uint16_t ocr2_ = 0xFFFF;
    uint16_t icr_ = 0;
    uint8_t tcsr1_ = 0;
    uint8_t tcsr2_ = 0;
    bool tcsrReadWhileOcf1_ = false;
    bool tcsrReadWhileOcf2_ = false;
    bool tcsr1ReadWhileTof_ = false;
    uint8_t frcLowLatch_ = 0;
    uint8_t frcWriteHighLatch_ = 0;

    // Timer 2 state ($1B=TCSR3, $1C=TCONR, $1D=T2CNT)
    uint8_t tcsr3_ = 0;
    uint8_t tconr_ = 0xFF;
    uint8_t t2cnt_ = 0;
    uint32_t t2PrescaleAccum_ = 0;

    // SCI state ($10-$13)
    uint8_t rmcr_ = 0;
    uint8_t trcsr1_ = 0x20;
    uint8_t rdr_ = 0;
    uint8_t tdr_ = 0;
    bool trcsrReadWhileRdrf_ = false;
    bool trcsrReadWhileTdre_ = false;
    uint32_t sciTxCountdown_ = 0;

    const uint8_t* fastRom8000_ = nullptr;
    uint8_t* fastSram6000_ = nullptr;
    ReadBusFn readBus_;
    WriteBusFn writeBus_;
    PortReadFn portRead_;
    PortWriteFn portWrite_;
    SciTxFn sciTx_;
};

} // namespace tx81z
