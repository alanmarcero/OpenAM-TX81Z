// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <ymfm_opz.h>

#include <array>
#include <cstdint>
#include <functional>

namespace tx81z {

class Ym2414Synth final : public ymfm::ymfm_interface {
public:
    static constexpr double CHIP_CLOCK_HZ = 3579545.0;
    static constexpr double NATIVE_RATE_HZ = CHIP_CLOCK_HZ / 64.0;

    using IrqCallback = std::function<void(bool asserted)>;

    Ym2414Synth();

    void setIrqCallback(IrqCallback cb) { irqCb_ = std::move(cb); }
    void setAuthenticDac(bool enabled) { authenticDac_ = enabled; }
    bool authenticDac() const { return authenticDac_; }
    void setSwapStereo(bool swap) { swapStereo_ = swap; }

    void reset();
    void writeAddress(uint8_t addr);
    void writeData(uint8_t data);
    uint8_t readStatus();

    // Advance OPZ timers and generate one native stereo sample pair (-1..+1 nominal).
    void generateNative(float& outL, float& outR);
    void advanceNativeOnly(uint32_t samples);
    void pollEnvIrqs() { chip_.poll_env_irqs(); }

    // Advance busy/timer clocks by a number of chip master cycles (3.579545 MHz).
    void advanceChipClocks(uint32_t clocks);

    bool irqAsserted() const { return irqAsserted_; }
    uint8_t activeChannelMask() const { return chip_.active_channel_mask(); }
    uint8_t channelLevel(uint32_t ch) const { return chip_.channel_level(ch); }

    // Zero-alloc cubic Hermite resampled frame at host sample rate.
    template <typename Fn>
    void renderHostFrame(double hostRateHz, float& outL, float& outR, Fn&& onNativeStep) {
        const double safeRate = (hostRateHz > 8000.0) ? hostRateHz : 8000.0;
        resampFrac_ += NATIVE_RATE_HZ / safeRate;
        while (resampFrac_ >= 1.0) {
            resampFrac_ -= 1.0;
            onNativeStep();
            float nl = 0.0f;
            float nr = 0.0f;
            generateNative(nl, nr);
            histL_[0] = histL_[1]; histL_[1] = histL_[2]; histL_[2] = histL_[3]; histL_[3] = nl;
            histR_[0] = histR_[1]; histR_[1] = histR_[2]; histR_[2] = histR_[3]; histR_[3] = nr;
        }
        const float t = static_cast<float>(resampFrac_);
        outL = hermite(histL_[0], histL_[1], histL_[2], histL_[3], t);
        outR = hermite(histR_[0], histR_[1], histR_[2], histR_[3], t);
    }

private:
    void ymfm_sync_mode_write(uint8_t data) override;
    void ymfm_sync_check_interrupts() override;
    void ymfm_set_timer(uint32_t tnum, int32_t duration_in_clocks) override;
    void ymfm_set_busy_end(uint32_t clocks) override;
    bool ymfm_is_busy() override;
    void ymfm_update_irq(bool asserted) override;

    static float hermite(float xm1, float x0, float x1, float x2, float t);

    ymfm::ym2414 chip_;
    IrqCallback irqCb_;
    bool authenticDac_ = true;
    bool swapStereo_ = true; // TX81Z schematic crosses SH1/SH2 between YM2414 and YM3012.
    bool irqAsserted_ = false;
    uint32_t busyClocks_ = 0;
    std::array<int64_t, 2> timerRemain_{{-1, -1}};

    std::array<float, 4> histL_{};
    std::array<float, 4> histR_{};
    double resampFrac_ = 0.0;
};

} // namespace tx81z
