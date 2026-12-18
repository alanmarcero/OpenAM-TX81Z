// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <juce_graphics/juce_graphics.h>
#include <array>
#include <vector>

namespace tx81z {

// Single-resolution 4-pass additive Kawase bloom with reusable buffers and SoftwareImageType safety.
class BloomPass final {
public:
    static constexpr std::array<int, 4> kKawaseOffset = {1, 2, 5, 12};
    static constexpr int kMaxWidthPx = 960;

    // Ensures reusable software-backed emissive buffer exists and is cleared to transparent black.
    juce::Image& prepareEmissive(int targetW, int targetH);

    // Blurs the prepared emissive image and additively composites it onto dstFrame (must be software-backed).
    void compositeAdditive(juce::Image& dstFrame, float gain = 0.85f);

    int bloomWidth() const noexcept { return bw_; }
    int bloomHeight() const noexcept { return bh_; }
    float scaleX() const noexcept { return sx_; }
    float scaleY() const noexcept { return sy_; }

private:
    static void kawaseStep(const std::vector<float>& src, std::vector<float>& dst, int w, int h, int offset);

    int bw_ = 0;
    int bh_ = 0;
    float sx_ = 1.0f;
    float sy_ = 1.0f;
    juce::Image emissive_;
    std::vector<float> bufA_;
    std::vector<float> bufB_;
};

} // namespace tx81z
