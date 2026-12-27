// SPDX-License-Identifier: MPL-2.0
#include "SideBay.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace tx81z {
namespace {

constexpr float kTwoPi = 6.28318530718f;
constexpr uint8_t kCarrierMask[8] = {0x01, 0x01, 0x01, 0x01, 0x05, 0x07, 0x07, 0x0F};

} // namespace

SideBay::SideBay(Callbacks cb) : cb_(std::move(cb)) {
    voice_ = makeInitVoice();
    setOpaque(true);
    setWantsKeyboardFocus(false);
}

void SideBay::setTab(Tab t) {
    if (tab_ == t)
        return;
    tab_ = t;
    repaint();
}

void SideBay::setHoverReadout(const juce::String& label, const juce::String& value) {
    if (hoverLabel_ == label && hoverValue_ == value)
        return;
    hoverLabel_ = label;
    hoverValue_ = value;
    repaint();
}

void SideBay::updateState(const VoicePatch& voice, const EffectSettings& effects,
                          const std::array<PerformancePatch, 24>& perfs, int selectedOpMask,
                          uint32_t voiceMask, const std::array<uint8_t, 24>& voiceLevels,
                          const std::array<float, 128>& scope) {
    const int safeMask = (selectedOpMask & 0x0F) != 0 ? (selectedOpMask & 0x0F) : 0x01;
    bool changed = (voice.vced != voice_.vced) || (voice.aced != voice_.aced)
        || (voice.opEnableMask != voice_.opEnableMask)
        || (safeMask != selMask_)
        || (voiceMask != voiceMask_)
        || (voiceLevels != voiceLevels_)
        || (effects.delayTime != effects_.delayTime) || (effects.delayPitch != effects_.delayPitch)
        || (effects.delayFeedback != effects_.delayFeedback) || (effects.delayLevel != effects_.delayLevel)
        || (effects.panSelect != effects_.panSelect) || (effects.panDirection != effects_.panDirection)
        || (effects.panRange != effects_.panRange);
    if (!changed && tab_ == Tab::Perform) {
        const auto& a = perfs_[static_cast<size_t>(std::clamp(perfIdx_, 0, 23))];
        const auto& b = perfs[static_cast<size_t>(std::clamp(perfIdx_, 0, 23))];
        if (a != b)
            changed = true;
    }
    if (!changed && tab_ == Tab::Voice) {
        for (size_t i = 0; i < scope.size(); i += 4) {
            if (std::fabs(scope[i] - scope_[i]) > 0.002f) {
                changed = true;
                break;
            }
        }
    }
    if (!changed)
        return;
    voice_ = voice;
    effects_ = effects;
    perfs_ = perfs;
    selMask_ = safeMask;
    voiceMask_ = voiceMask;
    voiceLevels_ = voiceLevels;
    scope_ = scope;
    repaint();
}

// Authentic YM2414 OPZ 8 waveforms (W1..W8, phase in [0, 1)).
float SideBay::evalOpzWave(int w, float p) {
    const float q = p - std::floor(p);
    switch (w & 7) {
        case 0: return std::sin(q * kTwoPi); // W1: pure sine
        case 1: { // W2: cosine-squared-like half-pinched alternating (OPZ W2)
            const float s = std::sin(q * kTwoPi);
            return (s >= 0.0f) ? (s * s) : -(s * s);
        }
        case 2: return (q < 0.5f) ? std::sin(q * kTwoPi) : 0.0f; // W3: positive half-sine
        case 3: { // W4: positive half pinched
            if (q >= 0.5f) return 0.0f;
            const float s = std::sin(q * kTwoPi);
            return s * s;
        }
        case 4: return (q < 0.5f) ? std::sin(q * 2.0f * kTwoPi) : 0.0f; // W5: double-speed sine in first half
        case 5: { // W6: double-speed pinched in first half
            if (q >= 0.5f) return 0.0f;
            const float s = std::sin(q * 2.0f * kTwoPi);
            return (s >= 0.0f) ? (s * s) : -(s * s);
        }
        case 6: return (q < 0.5f) ? std::fabs(std::sin(q * 2.0f * kTwoPi)) : 0.0f; // W7: two positive arches
        default: { // W8: two positive pinched arches
            if (q >= 0.5f) return 0.0f;
            const float s = std::fabs(std::sin(q * 2.0f * kTwoPi));
            return s * s;
        }
    }
}

void SideBay::drawTabs(juce::Graphics& g, juce::Rectangle<float> bar) const {
    auto& fonts = Tx81zFonts::instance();
    static constexpr const char* kNames[3] = {"VOICE", "PERFORM", "REF CARD"};
    const float tw = (bar.getWidth() - 8.0f) / 3.0f;
    for (int i = 0; i < 3; ++i) {
        const juce::Rectangle<float> r(bar.getX() + static_cast<float>(i) * (tw + 4.0f),
                                       bar.getY(), tw, bar.getHeight());
        const bool active = (static_cast<int>(tab_) == i);
        g.setColour(active ? juce::Colour(0xffb73235) : juce::Colour(0xff1e2024));
        g.fillRoundedRectangle(r, 2.5f);
        g.setColour(active ? juce::Colour(0xffe05a5c) : juce::Colour(0xff343840));
        g.drawRoundedRectangle(r, 2.5f, 1.0f);
        g.setColour(active ? juce::Colours::white : juce::Colour(0xffb8bdc6));
        g.setFont(fonts.semiCondBold(11.0f).withExtraKerningFactor(0.05f));
        g.drawText(kNames[i], r, juce::Justification::centred);
    }
}

void SideBay::drawAlgorithmDiagram(juce::Graphics& g, juce::Rectangle<float> box, int alg,
                                   uint8_t opEnableMask, int selMask, int feedback, bool mini) const {
    struct Pos { float x; float y; }; // normalized in [0,1] for OP1..OP4
    struct Edge { int from; int to; }; // 1..4
    // Classic TX81Z algorithms 1..8 (OP4 top modulator with feedback, OP1.. carriers on bottom).
    static constexpr Pos kPos[8][4] = {
        {{0.50f,0.82f},{0.50f,0.60f},{0.50f,0.38f},{0.50f,0.16f}}, // 1: 4->3->2->1
        {{0.50f,0.82f},{0.50f,0.52f},{0.32f,0.22f},{0.68f,0.22f}}, // 2: (4+3)->2->1
        {{0.50f,0.82f},{0.32f,0.54f},{0.32f,0.24f},{0.68f,0.38f}}, // 3: (3->2)+4->1
        {{0.50f,0.82f},{0.32f,0.38f},{0.68f,0.54f},{0.68f,0.24f}}, // 4: (4->3)+2->1
        {{0.30f,0.74f},{0.30f,0.28f},{0.70f,0.74f},{0.70f,0.28f}}, // 5: (4->3)+(2->1)
        {{0.22f,0.74f},{0.50f,0.74f},{0.78f,0.74f},{0.50f,0.26f}}, // 6: 4->(3+2+1)
        {{0.22f,0.74f},{0.50f,0.74f},{0.78f,0.74f},{0.78f,0.26f}}, // 7: (4->3)+2+1
        {{0.14f,0.58f},{0.38f,0.58f},{0.62f,0.58f},{0.86f,0.58f}}, // 8: 4+3+2+1
    };
    static constexpr Edge kEdges[8][4] = {
        {{4,3},{3,2},{2,1},{0,0}},
        {{4,2},{3,2},{2,1},{0,0}},
        {{3,2},{2,1},{4,1},{0,0}},
        {{4,3},{3,1},{2,1},{0,0}},
        {{4,3},{2,1},{0,0},{0,0}},
        {{4,1},{4,2},{4,3},{0,0}},
        {{4,3},{0,0},{0,0},{0,0}},
        {{0,0},{0,0},{0,0},{0,0}},
    };
    const int a = std::clamp(alg, 0, 7);
    const float nw = mini ? 17.0f : 32.0f;
    const float nh = mini ? 12.0f : 24.0f;
    const auto inner = box.reduced(mini ? 8.0f : 18.0f, mini ? 12.0f : 20.0f);
    auto center = [&](int op1to4) -> juce::Point<float> {
        const auto& p = kPos[a][op1to4 - 1];
        return {inner.getX() + p.x * inner.getWidth(), inner.getY() + p.y * inner.getHeight()};
    };

    // Routing wires.
    g.setColour(juce::Colour(mini ? 0xff707682 : 0xff8d94a0));
    const float stroke = mini ? 1.1f : 1.7f;
    for (const auto& e : kEdges[a]) {
        if (e.from == 0)
            break;
        const auto c1 = center(e.from);
        const auto c2 = center(e.to);
        const float midY = 0.5f * (c1.y + c2.y);
        juce::Path p;
        p.startNewSubPath(c1.x, c1.y + nh * 0.5f);
        p.lineTo(c1.x, midY);
        p.lineTo(c2.x, midY);
        p.lineTo(c2.x, c2.y - nh * 0.5f);
        g.strokePath(p, juce::PathStrokeType(stroke));
    }

    // Output bus line & carrier stems.
    const float busY = box.getBottom() - (mini ? 5.0f : 10.0f);
    float minCx = box.getRight();
    float maxCx = box.getX();
    for (int op = 1; op <= 4; ++op) {
        if ((kCarrierMask[a] & (1u << (op - 1))) == 0)
            continue;
        const auto c = center(op);
        minCx = std::min(minCx, c.x);
        maxCx = std::max(maxCx, c.x);
        g.setColour(juce::Colour(mini ? 0xffb73235 : 0xffd9483b));
        g.drawLine(c.x, c.y + nh * 0.5f, c.x, busY, stroke);
    }
    if (maxCx > minCx) {
        g.setColour(juce::Colour(mini ? 0xffb73235 : 0xffd9483b));
        g.drawLine(minCx, busY, maxCx, busY, stroke);
    }

    // OP4 self-feedback loop.
    {
        const auto c4 = center(4);
        const float loopW = mini ? 8.0f : 13.0f;
        const float loopH = mini ? 7.0f : 11.0f;
        juce::Path fb;
        fb.startNewSubPath(c4.x + nw * 0.5f, c4.y);
        fb.lineTo(c4.x + nw * 0.5f + loopW, c4.y);
        fb.lineTo(c4.x + nw * 0.5f + loopW, c4.y - nh * 0.5f - loopH);
        fb.lineTo(c4.x, c4.y - nh * 0.5f - loopH);
        fb.lineTo(c4.x, c4.y - nh * 0.5f);
        g.setColour((feedback > 0 || mini) ? juce::Colour(0xffe0604a) : juce::Colour(0xff4a4f59));
        g.strokePath(fb, juce::PathStrokeType(mini ? 1.0f : 1.4f));
    }

    // Operator boxes.
    auto& fonts = Tx81zFonts::instance();
    for (int op = 1; op <= 4; ++op) {
        const auto c = center(op);
        const juce::Rectangle<float> nr(c.x - nw * 0.5f, c.y - nh * 0.5f, nw, nh);
        const bool isCarrier = (kCarrierMask[a] & (1u << (op - 1))) != 0;
        const bool enabled = ((opEnableMask & (1u << (4 - op))) != 0);
        const bool selected = ((selMask & (1 << (op - 1))) != 0);

        juce::Colour fill = isCarrier ? juce::Colour(0xff2c1c1e) : juce::Colour(0xff1d2026);
        if (!enabled) fill = juce::Colour(0xff141518);
        g.setColour(fill);
        g.fillRoundedRectangle(nr, 2.5f);
        const juce::Colour border = selected ? juce::Colour(0xffc9d858)
                                  : isCarrier ? juce::Colour(0xffd9483b) : juce::Colour(0xff5a606c);
        g.setColour(enabled ? border : juce::Colour(0xff2e3138));
        g.drawRoundedRectangle(nr, 2.5f, selected ? 1.8f : 1.2f);
        g.setColour(enabled ? juce::Colour(0xfff0f2f5) : juce::Colour(0xff555962));
        g.setFont(fonts.semiCondBold(mini ? 9.5f : 12.5f));
        g.drawText(juce::String(op), nr, juce::Justification::centred);
    }
}

void SideBay::drawWaveformGallery(juce::Graphics& g, juce::Rectangle<float> box, int activeWave) const {
    auto& fonts = Tx81zFonts::instance();
    const float cw = (box.getWidth() - 12.0f) / 4.0f;
    const float ch = (box.getHeight() - 6.0f) / 2.0f;
    for (int i = 0; i < 8; ++i) {
        const int col = i % 4;
        const int row = i / 4;
        const juce::Rectangle<float> cell(box.getX() + static_cast<float>(col) * (cw + 4.0f),
                                          box.getY() + static_cast<float>(row) * (ch + 6.0f), cw, ch);
        const bool active = (activeWave >= 0) && (i == (activeWave & 7));
        g.setColour(active ? juce::Colour(0xff232a17) : juce::Colour(0xff14161a));
        g.fillRoundedRectangle(cell, 2.0f);
        g.setColour(active ? juce::Colour(0xffc5d452) : juce::Colour(0xff2c3038));
        g.drawRoundedRectangle(cell, 2.0f, active ? 1.4f : 0.9f);

        const auto wb = cell.reduced(6.0f, 12.0f).translated(0.0f, 5.0f);
        const float midY = wb.getCentreY();
        g.setColour(juce::Colours::white.withAlpha(0.10f));
        g.drawHorizontalLine(static_cast<int>(midY), wb.getX(), wb.getRight());
        juce::Path p;
        for (int s = 0; s <= 40; ++s) {
            const float t = static_cast<float>(s) / 40.0f;
            const float x = wb.getX() + t * wb.getWidth();
            const float y = midY - evalOpzWave(i, t) * (wb.getHeight() * 0.48f);
            if (s == 0) p.startNewSubPath(x, y);
            if (s > 0) p.lineTo(x, y);
        }
        if (active) {
            g.setColour(juce::Colour(0x40c8dc44));
            g.strokePath(p, juce::PathStrokeType(3.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        g.setColour(active ? juce::Colour(0xffd8ea5e) : juce::Colour(0xff8c94a2));
        g.strokePath(p, juce::PathStrokeType(active ? 1.65f : 1.1f));

        g.setColour(active ? juce::Colour(0xffd4e45a) : juce::Colour(0xff8a909c));
        g.setFont(fonts.mono(8.5f));
        g.drawText("W" + juce::String(i + 1), cell.reduced(3.0f, 1.0f), juce::Justification::topLeft);
    }
}

void SideBay::drawOperatorStrips(juce::Graphics& g, juce::Rectangle<float> box) const {
    auto& fonts = Tx81zFonts::instance();
    const float sw = (box.getWidth() - 12.0f) / 4.0f;
    const uint8_t cMask = kCarrierMask[voice_.algorithm()];
    for (int op = 1; op <= 4; ++op) {
        const juce::Rectangle<float> r(box.getX() + static_cast<float>(op - 1) * (sw + 4.0f),
                                       box.getY(), sw, box.getHeight());
        const int wire = opNumToWireSlot(op);
        const size_t vd = static_cast<size_t>(wire * 13);
        const size_t ad = static_cast<size_t>(wire * 5);
        const bool sel = ((selMask_ & (1 << (op - 1))) != 0);
        const bool on = ((voice_.opEnableMask & (1u << (4 - op))) != 0);
        const bool car = ((cMask & (1u << (op - 1))) != 0);
        const int out = voice_.vced[vd + 10];
        const int wave = voice_.aced[ad + 3] + 1;
        const bool fix = (voice_.aced[ad + 0] & 1u) != 0;

        g.setColour(sel ? juce::Colour(0xff23251e) : juce::Colour(0xff14161a));
        g.fillRoundedRectangle(r, 2.5f);
        g.setColour(sel ? juce::Colour(0xffc5d452) : (car ? juce::Colour(0xff7e2d30) : juce::Colour(0xff2c3038)));
        g.drawRoundedRectangle(r, 2.5f, sel ? 1.4f : 1.0f);

        g.setColour(on ? juce::Colour(0xfff0f2f5) : juce::Colour(0xff5a5e66));
        g.setFont(fonts.semiCondBold(11.0f));
        g.drawText("OP" + juce::String(op) + (car ? " CAR" : " MOD"), r.reduced(6.0f, 4.0f), juce::Justification::topLeft);

        g.setColour(juce::Colour(0xffc5d452).withAlpha(on ? 0.9f : 0.35f));
        g.setFont(fonts.mono(9.5f));
        g.drawText("W" + juce::String(wave), r.reduced(6.0f, 4.0f), juce::Justification::topRight);

        char fbuf[20]{};
        if (fix) std::snprintf(fbuf, sizeof(fbuf), "%.0f Hz",
                               tx81zFixedHz(voice_.vced[vd + 11], voice_.aced[ad + 2], voice_.aced[ad + 1]));
        if (!fix) std::snprintf(fbuf, sizeof(fbuf), "x%.2f", tx81zFrequencyRatio(voice_.vced[vd + 11], voice_.aced[ad + 2]));
        g.setColour(juce::Colour(0xffc6ccd6));
        g.setFont(fonts.mono(10.2f));
        g.drawText(juce::String(fbuf), r.reduced(6.0f, 19.0f).withHeight(13.0f), juce::Justification::centredLeft);
        g.drawText("OL " + juce::String(out), r.reduced(6.0f, 33.0f).withHeight(13.0f), juce::Justification::centredLeft);

        // Mini operator EG sparkline (AR -> D1R -> D1L -> D2R -> RR) in bottom-right of card.
        const juce::Rectangle<float> eg(r.getRight() - 48.0f, r.getY() + 20.0f, 42.0f, 22.0f);
        g.setColour(juce::Colour(0xff0b0d0a));
        g.fillRoundedRectangle(eg, 1.5f);
        const float arT = std::clamp((31.0f - static_cast<float>(voice_.vced[vd + 0])) / 31.0f, 0.04f, 0.36f);
        const float d1T = arT + std::clamp((31.0f - static_cast<float>(voice_.vced[vd + 1])) / 31.0f, 0.08f, 0.30f);
        const float d1Y = 1.0f - (static_cast<float>(voice_.vced[vd + 4]) / 15.0f);
        const float d2Drop = (voice_.vced[vd + 2] > 0) ? std::min(1.0f - d1Y, static_cast<float>(voice_.vced[vd + 2]) / 40.0f) : 0.0f;
        const float susY = std::min(1.0f, d1Y + d2Drop);
        const float rrEnd = std::clamp(0.76f + (15.0f - static_cast<float>(std::max<uint8_t>(1u, voice_.vced[vd + 3]))) / 14.0f * 0.22f, 0.80f, 0.98f);
        juce::Path ep;
        ep.startNewSubPath(eg.getX() + 1.0f, eg.getBottom() - 2.0f);
        ep.lineTo(eg.getX() + 1.0f + arT * (eg.getWidth() - 2.0f), eg.getY() + 2.0f);
        ep.lineTo(eg.getX() + 1.0f + d1T * (eg.getWidth() - 2.0f), eg.getY() + 2.0f + d1Y * (eg.getHeight() - 4.0f));
        ep.lineTo(eg.getX() + 1.0f + 0.76f * (eg.getWidth() - 2.0f), eg.getY() + 2.0f + susY * (eg.getHeight() - 4.0f));
        ep.lineTo(eg.getX() + 1.0f + rrEnd * (eg.getWidth() - 2.0f), eg.getBottom() - 2.0f);
        juce::Path ef(ep);
        ef.lineTo(eg.getX() + 1.0f, eg.getBottom() - 2.0f);
        ef.closeSubPath();
        const juce::Colour egCol = car ? juce::Colour(0xffe05448) : juce::Colour(0xffb8cf48);
        g.setColour(egCol.withAlpha(on ? 0.18f : 0.06f));
        g.fillPath(ef);
        g.setColour(egCol.withAlpha(on ? 0.95f : 0.30f));
        g.strokePath(ep, juce::PathStrokeType(1.25f));

        // Output level bar.
        const juce::Rectangle<float> bar(r.getX() + 6.0f, r.getBottom() - 12.0f, r.getWidth() - 12.0f, 5.5f);
        g.setColour(juce::Colour(0xff0a0b0d));
        g.fillRoundedRectangle(bar, 1.5f);
        g.setColour(car ? juce::Colour(0xffd9483b) : juce::Colour(0xff9ab840));
        g.fillRoundedRectangle(bar.withWidth(bar.getWidth() * (static_cast<float>(out) / 99.0f)), 1.5f);
    }
}

void SideBay::drawTelemetry(juce::Graphics& g, juce::Rectangle<float> box) const {
    auto& fonts = Tx81zFonts::instance();
    g.setColour(juce::Colour(0xff0c0e10));
    g.fillRoundedRectangle(box, 3.0f);
    g.setColour(juce::Colour(0xff2c3038));
    g.drawRoundedRectangle(box, 3.0f, 1.0f);

    // Left half: 24-voice (3x8) YM2414 12-segment LED ladder meters.
    const auto left = box.withWidth(box.getWidth() * 0.48f).reduced(8.0f, 6.0f);
    g.setColour(juce::Colour(0xff8e95a2));
    g.setFont(fonts.semiCondBold(9.5f));
    g.drawText("YM2414 24-VOICE TELEMETRY", left.withHeight(12.0f), juce::Justification::centredLeft);
    const auto bars = left.withTrimmedTop(16.0f).withTrimmedBottom(12.0f);
    constexpr float kColGap = 1.5f;
    constexpr float kGroupGap = 4.5f;
    const float bw = (bars.getWidth() - 21.0f * kColGap - 2.0f * kGroupGap) / 24.0f;
    constexpr int kSegs = 12;
    const float segGap = 1.6f;
    const float segH = (bars.getHeight() - segGap * static_cast<float>(kSegs - 1)) / static_cast<float>(kSegs);
    for (int i = 0; i < 24; ++i) {
        const int grp = i / 8;
        const float cx = bars.getX() + static_cast<float>(i) * (bw + kColGap) + static_cast<float>(grp) * (kGroupGap - kColGap);
        const bool act = (voiceMask_ & (1u << i)) != 0u;
        const float lvl = std::clamp(static_cast<float>(voiceLevels_[static_cast<size_t>(i)]) / 127.0f, 0.0f, 1.0f);
        const int litSegs = act ? static_cast<int>(std::ceil(lvl * static_cast<float>(kSegs))) : 0;
        for (int s = 0; s < kSegs; ++s) {
            const float sy = bars.getBottom() - static_cast<float>(s + 1) * segH - static_cast<float>(s) * segGap;
            const bool lit = (s < litSegs);
            const juce::Colour onCol = (s >= 10) ? juce::Colour(0xffe64434)
                                     : (s >= 8)  ? juce::Colour(0xffe8a832)
                                                 : juce::Colour(0xffc2d64c);
            g.setColour(lit ? onCol : juce::Colour(0xff181b19));
            g.fillRoundedRectangle(cx, sy, bw, segH, 0.8f);
        }
    }
    static constexpr const char* kGroupLabels[3] = {"1-8", "9-16", "17-24"};
    const float grpW = 8.0f * bw + 7.0f * kColGap;
    g.setFont(fonts.mono(8.5f));
    for (int grp = 0; grp < 3; ++grp) {
        const float gx = bars.getX() + static_cast<float>(grp) * (grpW + kGroupGap);
        const bool grpAct = ((voiceMask_ >> (grp * 8)) & 0xFFu) != 0u;
        g.setColour(grpAct ? juce::Colour(0xffd9e468) : juce::Colour(0xff5a606c));
        g.drawText(kGroupLabels[grp], static_cast<int>(gx), static_cast<int>(bars.getBottom() + 1.0f),
                   static_cast<int>(grpW), 11, juce::Justification::centred);
    }

    // Right half: phosphor oscilloscope with graticule & dual-stroke glow trace.
    const auto right = box.withTrimmedLeft(box.getWidth() * 0.49f).reduced(8.0f, 6.0f);
    juce::ColourGradient crt(juce::Colour(0xff0d120a), right.getCentreX(), right.getCentreY(),
                             juce::Colour(0xff080a07), right.getX(), right.getY(), true);
    g.setGradientFill(crt);
    g.fillRoundedRectangle(right, 2.5f);
    g.setColour(juce::Colour(0xff1e2716));
    for (int gx = 1; gx < 8; ++gx)
        g.drawVerticalLine(static_cast<int>(right.getX() + right.getWidth() * (static_cast<float>(gx) / 8.0f)),
                           right.getY() + 2.0f, right.getBottom() - 2.0f);
    for (int gy = 1; gy < 4; ++gy)
        g.drawHorizontalLine(static_cast<int>(right.getY() + right.getHeight() * (static_cast<float>(gy) / 4.0f)),
                             right.getX() + 2.0f, right.getRight() - 2.0f);
    g.setColour(juce::Colour(0xff2c3820));
    g.drawHorizontalLine(static_cast<int>(right.getCentreY()), right.getX() + 2.0f, right.getRight() - 2.0f);
    juce::Path p;
    for (size_t i = 0; i < scope_.size(); ++i) {
        const float x = right.getX() + 3.0f + (static_cast<float>(i) / 127.0f) * (right.getWidth() - 6.0f);
        const float y = right.getCentreY() - std::clamp(scope_[i], -1.0f, 1.0f) * (right.getHeight() * 0.40f);
        if (i == 0) p.startNewSubPath(x, y);
        if (i > 0) p.lineTo(x, y);
    }
    g.setColour(juce::Colour(0x44c2dc40));
    g.strokePath(p, juce::PathStrokeType(4.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour(juce::Colour(0xffdaec66));
    g.strokePath(p, juce::PathStrokeType(1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour(juce::Colour(0xff28321e));
    g.drawRoundedRectangle(right, 2.5f, 0.9f);
    g.setColour(juce::Colour(0xff7f8a68));
    g.setFont(fonts.mono(8.5f));
    g.drawText("SCOPE", right.reduced(4.0f, 2.0f), juce::Justification::topRight);
}

void SideBay::drawPerformView(juce::Graphics& g, juce::Rectangle<float> area) const {
    auto& fonts = Tx81zFonts::instance();
    const auto& perf = perfs_[static_cast<size_t>(std::clamp(perfIdx_, 0, 23))];
    const auto hdr = area.withHeight(22.0f);
    g.setColour(juce::Colour(0xffb73235));
    g.fillRoundedRectangle(hdr, 2.0f);
    perfPrevRect_ = {hdr.getX() + 4.0f, hdr.getY() + 2.0f, 22.0f, hdr.getHeight() - 4.0f};
    perfNextRect_ = {hdr.getRight() - 26.0f, hdr.getY() + 2.0f, 22.0f, hdr.getHeight() - 4.0f};
    g.setColour(juce::Colours::black.withAlpha(0.28f));
    g.fillRoundedRectangle(perfPrevRect_, 2.0f);
    g.fillRoundedRectangle(perfNextRect_, 2.0f);
    g.setColour(juce::Colours::white);
    g.setFont(fonts.semiCondBold(11.0f));
    g.drawText("<", perfPrevRect_, juce::Justification::centred);
    g.drawText(">", perfNextRect_, juce::Justification::centred);
    const juce::String pfNum = (perfIdx_ + 1 < 10 ? "PF0" : "PF") + juce::String(perfIdx_ + 1);
    g.drawText(pfNum + "  " + juce::String(perf.name).trimEnd() + "   (8-PART MULTITIMBRAL)",
               hdr.reduced(30.0f, 0.0f), juce::Justification::centred);

    const auto tbl = area.withTrimmedTop(28.0f).withHeight(278.0f);
    g.setColour(juce::Colour(0xff111317));
    g.fillRoundedRectangle(tbl, 3.0f);
    g.setColour(juce::Colour(0xff2a2e36));
    g.drawRoundedRectangle(tbl, 3.0f, 1.0f);

    static constexpr const char* kNoteNames[12] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
    auto fmtNote = [](uint8_t n) -> juce::String {
        return juce::String(kNoteNames[n % 12]) + juce::String(static_cast<int>(n / 12) - 2);
    };
    auto fmtVoice = [](uint8_t msb, uint8_t lsb) -> juce::String {
        const int idx = ((msb & 1) << 7) | (lsb & 0x7F);
        static constexpr const char kBank[5] = {'I','A','B','C','D'};
        const int b = std::clamp(idx / 32, 0, 4);
        const int s = (idx % 32) + 1;
        return juce::String::charToString(kBank[b]) + (s < 10 ? "0" : "") + juce::String(s);
    };

    const float w = tbl.getWidth() - 12.0f;
    const float x0 = tbl.getX() + 6.0f;
    const float colX[9] = {0.00f, 0.09f, 0.21f, 0.31f, 0.42f, 0.64f, 0.74f, 0.83f, 0.91f};
    const float colW[9] = {0.09f, 0.12f, 0.10f, 0.11f, 0.22f, 0.10f, 0.09f, 0.08f, 0.09f};
    static constexpr const char* kCols[9] = {"INST","VOICE","MAX","CH","RANGE","DET","SHFT","VOL","OUT"};
    const float rowH = tbl.getHeight() / 9.0f;
    g.setColour(juce::Colour(0xff191c22));
    g.fillRect(tbl.withHeight(rowH).reduced(1.0f, 1.0f));
    g.setFont(fonts.semiCondBold(10.0f));
    g.setColour(juce::Colour(0xff9aa2b0));
    for (int c = 0; c < 9; ++c)
        g.drawText(kCols[c], juce::Rectangle<float>(x0 + colX[c] * w, tbl.getY(), colW[c] * w, rowH), juce::Justification::centred);

    static constexpr const char* kOut[4] = {"OFF", "I", "II", "I+II"};
    g.setFont(fonts.mono(10.2f));
    for (int i = 0; i < 8; ++i) {
        const auto& in = perf.inst[static_cast<size_t>(i)];
        const auto rr = tbl.withY(tbl.getY() + static_cast<float>(i + 1) * rowH).withHeight(rowH);
        if ((i & 1) == 0) {
            g.setColour(juce::Colours::white.withAlpha(0.025f));
            g.fillRect(rr.reduced(1.0f, 0.0f));
        }
        const bool active = (in.maxNotes > 0);
        const int det = static_cast<int>(in.detune) - 7;
        const int shf = static_cast<int>(in.noteShift) - 24;
        const juce::String cells[9] = {
            juce::String(i + 1),
            fmtVoice(in.voiceMsb, in.voiceLsb),
            juce::String(in.maxNotes),
            (in.rcvCh >= 16) ? juce::String("OMNI") : juce::String(in.rcvCh + 1),
            fmtNote(in.limitLow) + ".." + fmtNote(in.limitHigh),
            (det >= 0 ? "+" : "") + juce::String(det),
            (shf >= 0 ? "+" : "") + juce::String(shf),
            juce::String(in.volume),
            juce::String(kOut[in.outAssign & 3]),
        };
        g.setColour(active ? juce::Colour(0xffe6e9ef) : juce::Colour(0xff525864));
        for (int c = 0; c < 9; ++c) {
            if (c == 1 && active) g.setColour(juce::Colour(0xffc9d858));
            if (c == 2 && active) g.setColour(juce::Colour(0xffe6e9ef));
            g.drawText(cells[c], juce::Rectangle<float>(x0 + colX[c] * w, rr.getY(), colW[c] * w, rowH), juce::Justification::centred);
        }
    }

    // 3 structured EFEDS summary cards flush-aligned with bottom of side bay.
    const auto effRow = area.withTrimmedTop(316.0f);
    const float cw = (effRow.getWidth() - 12.0f) / 3.0f;
    static constexpr const char* kSrc[3] = {"LFO", "VEL", "NOTE"};
    auto drawCard = [&](int idx, const char* title, const juce::String& l1, const juce::String& l2,
                        const juce::String& l3, float barNorm, juce::Colour accent) {
        const juce::Rectangle<float> cr(effRow.getX() + static_cast<float>(idx) * (cw + 6.0f),
                                        effRow.getY(), cw, effRow.getHeight());
        g.setColour(juce::Colour(0xff131519));
        g.fillRoundedRectangle(cr, 3.0f);
        g.setColour(juce::Colour(0xff2c3038));
        g.drawRoundedRectangle(cr, 3.0f, 1.0f);
        g.setColour(accent.withAlpha(0.85f));
        g.fillRect(cr.withHeight(18.0f));
        g.setColour(juce::Colours::white);
        g.setFont(fonts.semiCondBold(10.0f));
        g.drawText(title, cr.withHeight(18.0f), juce::Justification::centred);
        g.setColour(juce::Colour(0xffdce0e6));
        g.setFont(fonts.mono(10.2f));
        g.drawText(l1, cr.reduced(8.0f, 0.0f).withY(cr.getY() + 30.0f).withHeight(18.0f), juce::Justification::centredLeft);
        g.drawText(l2, cr.reduced(8.0f, 0.0f).withY(cr.getY() + 52.0f).withHeight(18.0f), juce::Justification::centredLeft);
        g.drawText(l3, cr.reduced(8.0f, 0.0f).withY(cr.getY() + 74.0f).withHeight(18.0f), juce::Justification::centredLeft);
        const juce::Rectangle<float> bar(cr.getX() + 8.0f, cr.getBottom() - 20.0f, cr.getWidth() - 16.0f, 6.0f);
        g.setColour(juce::Colour(0xff0a0b0d));
        g.fillRoundedRectangle(bar, 1.5f);
        g.setColour(accent);
        g.fillRoundedRectangle(bar.withWidth(bar.getWidth() * std::clamp(barNorm, 0.0f, 1.0f)), 1.5f);
    };
    char tbuf[24]{};
    std::snprintf(tbuf, sizeof(tbuf), "TIME  %.2f s", (effects_.delayTime + 1) * 0.01);
    const int dp = static_cast<int>(effects_.delayPitch) - 24;
    drawCard(0, "EFFECT 1: DELAY",
             juce::String(tbuf),
             "PITCH " + juce::String(dp >= 0 ? "+" : "") + juce::String(dp) + " ST",
             "FB " + juce::String(effects_.delayFeedback) + "   LVL " + juce::String(effects_.delayLevel),
             static_cast<float>(effects_.delayLevel) / 99.0f, juce::Colour(0xffb73235));
    drawCard(1, "EFFECT 2: PAN",
             "SRC   " + juce::String(kSrc[std::min<uint8_t>(effects_.panSelect, 2)]),
             "DIR   " + juce::String(effects_.panDirection ? "II -> I" : "I -> II"),
             "RANGE " + juce::String(effects_.panRange),
             static_cast<float>(effects_.panRange) / 99.0f, juce::Colour(0xff9ab840));
    drawCard(2, "CHORUS / REVERB",
             "CHORUS " + juce::String(effects_.chorus ? "ON" : "OFF"),
             "REVERB " + juce::String(voice_.aced[20]),
             "ASSIGN " + juce::String(perf.assignMode ? "ALT" : "NORM"),
             static_cast<float>(voice_.aced[20]) / 7.0f, juce::Colour(0xffd0842c));
}

void SideBay::drawRefCardView(juce::Graphics& g, juce::Rectangle<float> area) const {
    auto& fonts = Tx81zFonts::instance();
    g.setColour(juce::Colour(0xffb73235));
    g.fillRect(area.withHeight(18.0f));
    g.setColour(juce::Colours::white);
    g.setFont(fonts.semiCondBold(10.5f));
    g.drawText("TX81Z PULL-OUT OPERATION GUIDE", area.withHeight(18.0f).reduced(6.0f, 0.0f),
               juce::Justification::centred);

    const auto grid = area.withTrimmedTop(24.0f).withHeight(250.0f);
    const float cw = (grid.getWidth() - 12.0f) / 4.0f;
    const float ch = (grid.getHeight() - 8.0f) / 2.0f;
    for (int a = 0; a < 8; ++a) {
        const juce::Rectangle<float> cell(grid.getX() + static_cast<float>(a % 4) * (cw + 4.0f),
                                          grid.getY() + static_cast<float>(a / 4) * (ch + 8.0f), cw, ch);
        const bool cur = (a == voice_.algorithm());
        g.setColour(cur ? juce::Colour(0xff232a17) : juce::Colour(0xff14161a));
        g.fillRoundedRectangle(cell, 2.5f);
        g.setColour(cur ? juce::Colour(0xffc5d452) : juce::Colour(0xff2c3038));
        g.drawRoundedRectangle(cell, 2.5f, 1.0f);
        g.setColour(cur ? juce::Colour(0xffc5d452) : juce::Colour(0xff9aa2b0));
        g.setFont(fonts.mono(9.0f));
        g.drawText("ALG " + juce::String(a + 1), cell.reduced(4.0f, 2.0f), juce::Justification::topLeft);
        drawAlgorithmDiagram(g, cell.withTrimmedTop(12.0f), a, 0x0F, 0, 7, true);
    }

    drawWaveformGallery(g, area.withTrimmedTop(284.0f).withHeight(96.0f), -1);

    const auto foot = area.withTrimmedTop(390.0f);
    g.setColour(juce::Colour(0xffa8b0bc));
    g.setFont(fonts.mono(9.5f));
    g.drawMultiLineText(
        "DIAG TEST 1: Hold MASTER VOL < + CURSOR on boot\n"
        "DIAG TEST 5: Hold MASTER VOL < + > on boot\n"
        "RESET GREET: Hold STORE/EG COPY on boot\n"
        "PANEL LATCH: Right-click any TX81Z key\n"
        "SYSEX GROUPS: 0x10 (PCED/EFEDS), 0x12 (VCED), 0x13 (ACED)",
        static_cast<int>(foot.getX() + 4.0f), static_cast<int>(foot.getY() + 12.0f),
        static_cast<int>(foot.getWidth() - 8.0f));
}

void SideBay::paint(juce::Graphics& g) {
    const auto full = getLocalBounds().toFloat();
    juce::ColourGradient bg(juce::Colour(0xff1b1d21), 0.0f, 0.0f,
                            juce::Colour(0xff121316), 0.0f, full.getHeight(), false);
    g.setGradientFill(bg);
    g.fillRoundedRectangle(full, 5.0f);
    g.setColour(juce::Colour(0xff30343c));
    g.drawRoundedRectangle(full.reduced(0.5f), 5.0f, 1.0f);

    auto area = full.reduced(12.0f);
    auto& fonts = Tx81zFonts::instance();

    // Tab strip.
    const auto tabBar = area.removeFromTop(24.0f);
    const float tw = (tabBar.getWidth() - 8.0f) / 3.0f;
    for (int i = 0; i < 3; ++i)
        tabRects_[static_cast<size_t>(i)] = {tabBar.getX() + static_cast<float>(i) * (tw + 4.0f), tabBar.getY(), tw, tabBar.getHeight()};
    drawTabs(g, tabBar);
    area.removeFromTop(8.0f);

    if (tab_ == Tab::Perform) { drawPerformView(g, area); return; }
    if (tab_ == Tab::RefCard) { drawRefCardView(g, area); return; }

    // Live hover / readout bar.
    const auto readBar = area.removeFromTop(30.0f);
    g.setColour(juce::Colour(0xff0d0f0c));
    g.fillRoundedRectangle(readBar, 2.5f);
    g.setColour(juce::Colour(0xff2c3322));
    g.drawRoundedRectangle(readBar, 2.5f, 1.0f);
    const juce::String lbl = hoverLabel_.isNotEmpty() ? hoverLabel_
        : ("VOICE: " + juce::String(voice_.name()).trimEnd() + "  |  ALG " + juce::String(voice_.algorithm() + 1));
    const juce::String val = hoverValue_.isNotEmpty() ? hoverValue_ : ("FB " + juce::String(voice_.feedback()));
    g.setColour(juce::Colour(0xffa4b092));
    g.setFont(fonts.semiCondBold(11.0f));
    g.drawText(lbl, readBar.reduced(8.0f, 0.0f), juce::Justification::centredLeft);
    g.setColour(juce::Colour(0xffd2e258));
    g.setFont(fonts.mono(11.5f));
    g.drawText(val, readBar.reduced(8.0f, 0.0f), juce::Justification::centredRight);
    area.removeFromTop(8.0f);

    // Algorithm & Waveform row.
    const auto topRow = area.removeFromTop(196.0f);
    const auto algBox = topRow.withWidth(topRow.getWidth() * 0.48f);
    g.setColour(juce::Colour(0xff131519));
    g.fillRoundedRectangle(algBox, 3.0f);
    g.setColour(juce::Colour(0xff2b2f37));
    g.drawRoundedRectangle(algBox, 3.0f, 1.0f);
    g.setColour(juce::Colour(0xffb73235));
    g.fillRect(algBox.withHeight(17.0f));
    g.setColour(juce::Colours::white);
    g.setFont(fonts.semiCondBold(10.0f));
    g.drawText("ALGORITHM " + juce::String(voice_.algorithm() + 1), algBox.withHeight(17.0f), juce::Justification::centred);
    drawAlgorithmDiagram(g, algBox.withTrimmedTop(18.0f), voice_.algorithm(), voice_.opEnableMask, selMask_, voice_.feedback(), false);

    const auto waveBox = topRow.withTrimmedLeft(topRow.getWidth() * 0.50f);
    g.setColour(juce::Colour(0xff131519));
    g.fillRoundedRectangle(waveBox, 3.0f);
    g.setColour(juce::Colour(0xff2b2f37));
    g.drawRoundedRectangle(waveBox, 3.0f, 1.0f);
    g.setColour(juce::Colour(0xffb73235));
    g.fillRect(waveBox.withHeight(17.0f));
    g.setColour(juce::Colours::white);
    g.drawText("OPZ WAVEFORMS (W1-W8)", waveBox.withHeight(17.0f), juce::Justification::centred);
    int primOp = 1;
    for (int i = 0; i < 4; ++i) {
        if ((selMask_ & (1 << i)) != 0) { primOp = i + 1; break; }
    }
    const int activeWave = voice_.aced[static_cast<size_t>(opNumToWireSlot(primOp) * 5 + 3)];
    drawWaveformGallery(g, waveBox.withTrimmedTop(22.0f).reduced(6.0f, 8.0f), activeWave);
    area.removeFromTop(10.0f);

    // 4-operator summary strip (clickable to select op).
    const auto opBox = area.removeFromTop(74.0f);
    const float sw = (opBox.getWidth() - 12.0f) / 4.0f;
    for (int i = 0; i < 4; ++i)
        opRects_[static_cast<size_t>(i)] = {opBox.getX() + static_cast<float>(i) * (sw + 4.0f), opBox.getY(), sw, opBox.getHeight()};
    drawOperatorStrips(g, opBox);
    area.removeFromTop(10.0f);

    // 24-voice telemetry + oscilloscope.
    drawTelemetry(g, area);
}

void SideBay::mouseDown(const juce::MouseEvent& e) {
    if (e.mods.isPopupMenu() || e.mods.isAltDown() || e.mods.isMiddleButtonDown())
        return;
    for (int i = 0; i < 3; ++i) {
        if (tabRects_[static_cast<size_t>(i)].contains(e.position)) {
            setTab(static_cast<Tab>(i));
            return;
        }
    }
    if (tab_ == Tab::Perform) {
        if (perfPrevRect_.contains(e.position)) { perfIdx_ = (perfIdx_ + 23) % 24; repaint(); return; }
        if (perfNextRect_.contains(e.position)) { perfIdx_ = (perfIdx_ + 1) % 24; repaint(); return; }
    }
    if (tab_ == Tab::Voice) {
        for (int i = 0; i < 4; ++i) {
            if (opRects_[static_cast<size_t>(i)].contains(e.position) && cb_.onSelectOperator) {
                cb_.onSelectOperator(i + 1);
                return;
            }
        }
    }
}

} // namespace tx81z
