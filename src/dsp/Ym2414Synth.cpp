// SPDX-License-Identifier: MPL-2.0
#include "Ym2414Synth.h"

#include <algorithm>

namespace tx81z {

Ym2414Synth::Ym2414Synth() : chip_(*this) {
    reset();
}

void Ym2414Synth::reset() {
    busyClocks_ = 0;
    timerRemain_ = {-1, -1};
    irqAsserted_ = false;
    histL_.fill(0.0f);
    histR_.fill(0.0f);
    resampFrac_ = 0.0;
    chip_.reset();
}

void Ym2414Synth::writeAddress(uint8_t addr) {
    chip_.write_address(addr);
}

void Ym2414Synth::writeData(uint8_t data) {
    chip_.write_data(data);
}

uint8_t Ym2414Synth::readStatus() {
    return chip_.read_status();
}

void Ym2414Synth::advanceChipClocks(uint32_t clocks) {
    busyClocks_ = (clocks >= busyClocks_) ? 0u : (busyClocks_ - clocks);
    for (uint32_t t = 0; t < 2; ++t) {
        if (timerRemain_[t] < 0)
            continue;
        timerRemain_[t] -= static_cast<int64_t>(clocks);
        if (timerRemain_[t] <= 0) {
            timerRemain_[t] = -1;
            m_engine->engine_timer_expired(t);
        }
    }
}

void Ym2414Synth::generateNative(float& outL, float& outR) {
    ymfm::ym2414::output_data raw{};
    chip_.generate_ex(&raw, 1, authenticDac_);
    constexpr float kScale = 1.0f / 32768.0f;
    const float ch0 = static_cast<float>(raw.data[0]) * kScale;
    const float ch1 = static_cast<float>(raw.data[1]) * kScale;
    outL = swapStereo_ ? ch1 : ch0;
    outR = swapStereo_ ? ch0 : ch1;
}

void Ym2414Synth::advanceNativeOnly(uint32_t samples) {
    for (uint32_t i = 0; i < samples; ++i) {
        float l = 0.0f;
        float r = 0.0f;
        generateNative(l, r);
    }
}

float Ym2414Synth::hermite(float xm1, float x0, float x1, float x2, float t) {
    const float c = (x1 - xm1) * 0.5f;
    const float v = x0 - x1;
    const float w = c + v;
    const float a = w + v + (x2 - x0) * 0.5f;
    const float bNeg = w + a;
    return (((a * t) - bNeg) * t + c) * t + x0;
}

void Ym2414Synth::ymfm_sync_mode_write(uint8_t data) {
    m_engine->engine_mode_write(data);
}

void Ym2414Synth::ymfm_sync_check_interrupts() {
    m_engine->engine_check_interrupts();
}

void Ym2414Synth::ymfm_set_timer(uint32_t tnum, int32_t duration_in_clocks) {
    if (tnum >= 2)
        return;
    timerRemain_[tnum] = (duration_in_clocks < 0) ? -1 : static_cast<int64_t>(duration_in_clocks);
}

void Ym2414Synth::ymfm_set_busy_end(uint32_t clocks) {
    busyClocks_ = clocks;
}

bool Ym2414Synth::ymfm_is_busy() {
    return busyClocks_ > 0;
}

void Ym2414Synth::ymfm_update_irq(bool asserted) {
    irqAsserted_ = asserted;
    if (irqCb_)
        irqCb_(asserted);
}

} // namespace tx81z
