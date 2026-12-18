// SPDX-License-Identifier: MPL-2.0
#include "BloomPass.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace tx81z {

juce::Image& BloomPass::prepareEmissive(int targetW, int targetH) {
    const int safeW = std::max(1, targetW);
    const int safeH = std::max(1, targetH);
    const float down = (safeW > kMaxWidthPx) ? (static_cast<float>(kMaxWidthPx) / static_cast<float>(safeW)) : 1.0f;
    const int w = std::max(1, static_cast<int>(std::lround(static_cast<float>(safeW) * down)));
    const int h = std::max(1, static_cast<int>(std::lround(static_cast<float>(safeH) * down)));
    sx_ = static_cast<float>(w) / static_cast<float>(safeW);
    sy_ = static_cast<float>(h) / static_cast<float>(safeH);

    if (w != bw_ || h != bh_ || !emissive_.isValid()) {
        bw_ = w;
        bh_ = h;
        emissive_ = juce::Image(juce::Image::ARGB, bw_, bh_, true, juce::SoftwareImageType());
        const size_t n = static_cast<size_t>(bw_) * static_cast<size_t>(bh_) * 3u;
        bufA_.assign(n, 0.0f);
        bufB_.assign(n, 0.0f);
        return emissive_;
    }
    emissive_.clear({0, 0, bw_, bh_});
    return emissive_;
}

void BloomPass::kawaseStep(const std::vector<float>& src, std::vector<float>& dst, int w, int h, int offset) {
    for (int y = 0; y < h; ++y) {
        const int y0 = std::max(0, y - offset);
        const int y1 = std::min(h - 1, y + offset);
        const float* r0 = src.data() + static_cast<size_t>(y0) * static_cast<size_t>(w) * 3u;
        const float* r1 = src.data() + static_cast<size_t>(y1) * static_cast<size_t>(w) * 3u;
        float* out = dst.data() + static_cast<size_t>(y) * static_cast<size_t>(w) * 3u;
        for (int x = 0; x < w; ++x) {
            const int x0 = std::max(0, x - offset) * 3;
            const int x1 = std::min(w - 1, x + offset) * 3;
            const int xo = x * 3;
            out[xo + 0] = 0.25f * (r0[x0 + 0] + r0[x1 + 0] + r1[x0 + 0] + r1[x1 + 0]);
            out[xo + 1] = 0.25f * (r0[x0 + 1] + r0[x1 + 1] + r1[x0 + 1] + r1[x1 + 1]);
            out[xo + 2] = 0.25f * (r0[x0 + 2] + r0[x1 + 2] + r1[x0 + 2] + r1[x1 + 2]);
        }
    }
}

void BloomPass::compositeAdditive(juce::Image& dstFrame, float gain) {
    if (bw_ <= 0 || bh_ <= 0 || !emissive_.isValid() || !dstFrame.isValid())
        return;

    bool anyLit = false;
    {
        const juce::Image::BitmapData src(emissive_, juce::Image::BitmapData::readOnly);
        for (int y = 0; y < bh_; ++y) {
            float* row = bufA_.data() + static_cast<size_t>(y) * static_cast<size_t>(bw_) * 3u;
            for (int x = 0; x < bw_; ++x) {
                const auto* px = reinterpret_cast<const juce::PixelARGB*>(src.getPixelPointer(x, y));
                const uint8_t a = px->getAlpha();
                if (a == 0) {
                    row[x * 3 + 0] = 0.0f;
                    row[x * 3 + 1] = 0.0f;
                    row[x * 3 + 2] = 0.0f;
                    continue;
                }
                anyLit = true;
                // PixelARGB is premultiplied in JUCE SoftwareImageType.
                row[x * 3 + 0] = static_cast<float>(px->getRed());
                row[x * 3 + 1] = static_cast<float>(px->getGreen());
                row[x * 3 + 2] = static_cast<float>(px->getBlue());
            }
        }
    }
    if (!anyLit)
        return;

    for (int off : kKawaseOffset) {
        kawaseStep(bufA_, bufB_, bw_, bh_, off);
        bufA_.swap(bufB_);
    }

    // Smooth bilinear upsampling prevents blocky grid banding at 2x macro magnification.
    juce::Image::BitmapData dst(dstFrame, juce::Image::BitmapData::readWrite);
    const int dw = dst.width;
    const int dh = dst.height;
    const float invSx = static_cast<float>(bw_) / static_cast<float>(std::max(1, dw));
    const float invSy = static_cast<float>(bh_) / static_cast<float>(std::max(1, dh));
    const size_t stride = static_cast<size_t>(bw_) * 3u;
    for (int y = 0; y < dh; ++y) {
        const float fy = std::clamp((static_cast<float>(y) + 0.5f) * invSy - 0.5f, 0.0f, static_cast<float>(bh_ - 1));
        const int y0 = static_cast<int>(fy);
        const int y1 = std::min(bh_ - 1, y0 + 1);
        const float wy = fy - static_cast<float>(y0);
        const float* r0 = bufA_.data() + static_cast<size_t>(y0) * stride;
        const float* r1 = bufA_.data() + static_cast<size_t>(y1) * stride;
        for (int x = 0; x < dw; ++x) {
            const float fx = std::clamp((static_cast<float>(x) + 0.5f) * invSx - 0.5f, 0.0f, static_cast<float>(bw_ - 1));
            const int x0 = static_cast<int>(fx) * 3;
            const int x1 = std::min(bw_ - 1, static_cast<int>(fx) + 1) * 3;
            const float wx = fx - std::floor(fx);
            const float iwx = 1.0f - wx;
            const float iwy = 1.0f - wy;
            const float w00 = iwx * iwy;
            const float w10 = wx * iwy;
            const float w01 = iwx * wy;
            const float w11 = wx * wy;
            const int ar = static_cast<int>((r0[x0 + 0] * w00 + r0[x1 + 0] * w10 + r1[x0 + 0] * w01 + r1[x1 + 0] * w11) * gain);
            const int ag = static_cast<int>((r0[x0 + 1] * w00 + r0[x1 + 1] * w10 + r1[x0 + 1] * w01 + r1[x1 + 1] * w11) * gain);
            const int ab = static_cast<int>((r0[x0 + 2] * w00 + r0[x1 + 2] * w10 + r1[x0 + 2] * w01 + r1[x1 + 2] * w11) * gain);
            if ((ar | ag | ab) == 0)
                continue;
            auto* px = reinterpret_cast<juce::PixelARGB*>(dst.getPixelPointer(x, y));
            const uint8_t r = static_cast<uint8_t>(std::min(255, static_cast<int>(px->getRed()) + ar));
            const uint8_t g = static_cast<uint8_t>(std::min(255, static_cast<int>(px->getGreen()) + ag));
            const uint8_t b = static_cast<uint8_t>(std::min(255, static_cast<int>(px->getBlue()) + ab));
            px->setARGB(255, r, g, b);
        }
    }
}

} // namespace tx81z
