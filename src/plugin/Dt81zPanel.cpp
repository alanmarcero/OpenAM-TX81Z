// SPDX-License-Identifier: MPL-2.0
#include "Dt81zPanel.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace tx81z {
namespace {

constexpr const char* kDtBrand = "OPENAM";
constexpr const char* kDtModel = "DT-81Z";

constexpr float kPotStartAngle = -2.3561945f; // -135 deg from 12 o'clock
constexpr float kPotEndAngle = 2.3561945f;    // +135 deg from 12 o'clock

} // namespace

Dt81zPanel::Dt81zPanel(juce::AudioProcessorValueTreeState& apvts, MidiCcMapping& midiCc, Callbacks cb)
    : apvts_(apvts), midiCc_(midiCc), cb_(std::move(cb)) {
    voice_ = makeInitVoice();
    setOpaque(true);
    setWantsKeyboardFocus(false);
}

Dt81zPanel::~Dt81zPanel() {
    endActiveGestures();
    juce::PopupMenu::dismissAllActiveMenus();
}

void Dt81zPanel::endActiveGestures() {
    for (const auto& id : activeGestureIds_) {
        if (auto* p = apvts_.getParameter(id)) {
            p->endChangeGesture();
            if (cb_.onGestureHook) cb_.onGestureHook(*p, false);
        }
    }
    activeGestureIds_.clear();
    dragIdx_ = -1;
}

void Dt81zPanel::syncFromVoice(const VoicePatch& v, const EffectSettings& e, int opSelMask) {
    const int safeMask = (opSelMask & 0x0F) != 0 ? (opSelMask & 0x0F) : 0x01;
    const uint32_t ccRev = midiCc_.revision();
    const bool changed = (v.vced != voice_.vced) || (v.aced != voice_.aced)
        || (v.opEnableMask != voice_.opEnableMask) || (safeMask != opSelMask_)
        || (ccRev != lastCcRev_)
        || (e.delayTime != effects_.delayTime) || (e.delayPitch != effects_.delayPitch)
        || (e.delayFeedback != effects_.delayFeedback) || (e.delayLevel != effects_.delayLevel)
        || (e.panSelect != effects_.panSelect) || (e.panDirection != effects_.panDirection)
        || (e.panRange != effects_.panRange);
    if (!changed)
        return;
    voice_ = v;
    effects_ = e;
    opSelMask_ = safeMask;
    lastCcRev_ = ccRev;
    if (hoveredIdx_ >= 0)
        updateHoverReadout(hoveredIdx_);
    repaint();
}

void Dt81zPanel::setSelectedOpMask(int mask) {
    const int safe = (mask & 0x0F) != 0 ? (mask & 0x0F) : 0x01;
    if (safe == opSelMask_)
        return;
    opSelMask_ = safe;
    repaint();
}

std::vector<int> Dt81zPanel::selectedOps() const {
    std::vector<int> ops;
    for (int i = 0; i < 4; ++i) {
        if ((opSelMask_ & (1 << i)) != 0)
            ops.push_back(i + 1);
    }
    if (ops.empty())
        ops.push_back(1);
    return ops;
}

std::vector<int> Dt81zPanel::editableOps(const DtControlDef& def) const {
    auto ops = selectedOps();
    // The owner's manual fixes OP1's EG SHIFT at off.
    if (def.target == DtTarget::OpAced && def.paramIndex == 4)
        ops.erase(std::remove(ops.begin(), ops.end(), 1), ops.end());
    return ops;
}

int Dt81zPanel::primarySelectedOp() const {
    for (int i = 0; i < 4; ++i) {
        if ((opSelMask_ & (1 << i)) != 0)
            return i + 1;
    }
    return 1;
}

int Dt81zPanel::readControlValue(const DtControlDef& def, int op1to4) const {
    if (def.target == DtTarget::OpSelect)
        return ((opSelMask_ & (1 << (def.paramIndex & 3))) != 0) ? 1 : 0;
    if (def.target == DtTarget::InitVoice)
        return (hoveredIdx_ >= 0 && kDt81zControls[static_cast<size_t>(hoveredIdx_)].target == DtTarget::InitVoice && dragIdx_ == hoveredIdx_) ? 1 : 0;
    const std::string id = dtParamId(def, op1to4);
    if (const auto* raw = apvts_.getRawParameterValue(id))
        return std::clamp(static_cast<int>(std::lround(midiCc_.valueFor(raw))), static_cast<int>(def.minVal), static_cast<int>(def.maxVal));
    return def.minVal;
}

bool Dt81zPanel::isControlDivergent(const DtControlDef& def) const {
    if (!isPerOpTarget(def.target))
        return false;
    const auto ops = selectedOps();
    if (ops.size() < 2)
        return false;
    const int first = readControlValue(def, ops[0]);
    for (size_t i = 1; i < ops.size(); ++i) {
        if (readControlValue(def, ops[i]) != first)
            return true;
    }
    return false;
}

juce::String Dt81zPanel::formatControlValue(const DtControlDef& def, int val, bool fixedMode,
                                            uint8_t fine0to15, uint8_t fixRange0to7) {
    if (def.target == DtTarget::GlobalVced && def.paramIndex == 52) return "ALG " + juce::String(val + 1);
    if (def.target == DtTarget::GlobalVced && def.paramIndex == 59) {
        static constexpr const char* kLfw[4] = {"SAW UP", "SQUARE", "TRIANGLE", "S&H"};
        return kLfw[std::clamp(val, 0, 3)];
    }
    if (def.target == DtTarget::GlobalVced && def.paramIndex == 62) {
        const int st = val - 24;
        return (st >= 0 ? "+" : "") + juce::String(st) + " ST";
    }
    if (def.target == DtTarget::GlobalVced && def.paramIndex == 63) return (val != 0) ? "MONO" : "POLY";
    if (def.target == DtTarget::GlobalVced && def.paramIndex == 65) return (val != 0) ? "FINGERED" : "FULL TIME";
    if (def.target == DtTarget::GlobalEfeds && def.paramIndex == 0) {
        char buf[16]{};
        std::snprintf(buf, sizeof(buf), "%.2f s", static_cast<double>(val + 1) * 0.01);
        return juce::String(buf);
    }
    if (def.target == DtTarget::GlobalEfeds && def.paramIndex == 1) {
        const int st = val - 24;
        return (st >= 0 ? "+" : "") + juce::String(st) + " ST";
    }
    if (def.target == DtTarget::GlobalEfeds && def.paramIndex == 4) {
        static constexpr const char* kSrc[3] = {"LFO", "VELOCITY", "NOTE"};
        return kSrc[std::clamp(val, 0, 2)];
    }
    if (def.target == DtTarget::GlobalEfeds && def.paramIndex == 5) return (val != 0) ? "II -> I" : "I -> II";
    if (def.target == DtTarget::OpAced && def.paramIndex == 3) return "W" + juce::String(val + 1);
    if (def.target == DtTarget::OpAced && def.paramIndex == 4) {
        static constexpr const char* kShift[4] = {"OFF", "48", "24", "12"};
        return kShift[std::clamp(val, 0, 3)];
    }
    if (def.target == DtTarget::GlobalAced && def.paramIndex == 20 && val == 0) return "OFF";
    if (def.target == DtTarget::OpAced && def.paramIndex == 0) return (val != 0) ? "FIXED" : "RATIO";
    if (def.target == DtTarget::OpAced && def.paramIndex == 1) {
        return juce::String(255 << std::clamp(val, 0, 7)) + " Hz";
    }
    if (def.target == DtTarget::OpVced && def.paramIndex == 11) {
        char buf[24]{};
        if (fixedMode) {
            std::snprintf(buf, sizeof(buf), "%.0f Hz",
                          tx81zFixedHz(static_cast<uint8_t>(val), fine0to15, fixRange0to7));
            return juce::String(buf);
        }
        std::snprintf(buf, sizeof(buf), "x%.2f", tx81zFrequencyRatio(static_cast<uint8_t>(val), fine0to15));
        return juce::String(buf);
    }
    if (def.target == DtTarget::OpVced && def.paramIndex == 12) {
        const int d = val - 3;
        return (d >= 0 ? "+" : "") + juce::String(d);
    }
    if (def.kind == DtControlKind::Switch) return (val != 0) ? "ON" : "OFF";
    return juce::String(val);
}

juce::Colour Dt81zPanel::switchGlowColour(const DtControlDef& def, int val) const {
    if (def.target == DtTarget::OpSelect)
        return (val != 0) ? juce::Colour(0xfff03228) : juce::Colour(0xff52555c);
    if (def.target == DtTarget::OpEnable)
        return (val != 0) ? juce::Colour(0xff30d45e) : juce::Colour(0xff4a4d54);
    if (def.target == DtTarget::InitVoice)
        return (val != 0) ? juce::Colour(0xffff9a3c) : juce::Colour(0xff52555c);
    if (def.target == DtTarget::GlobalVced && def.paramIndex == 63)
        return (val != 0) ? juce::Colour(0xffff8428) : juce::Colour(0xff52555c);
    return (val != 0) ? juce::Colour(0xfff03228) : juce::Colour(0xff52555c);
}

juce::Rectangle<float> Dt81zPanel::controlBoundsLocal(size_t index) const {
    const float w = static_cast<float>(getWidth());
    const float h = static_cast<float>(getHeight());
    const auto& d = kDt81zControls[index];
    const float cx = d.nx * w;
    const float cy = d.ny * h;
    if (d.kind == DtControlKind::Pot) {
        const float r = kDt81zPotRadiusNormW * w * 1.45f;
        return {cx - r, cy - r, r * 2.0f, r * 2.0f};
    }
    const float sw = kDt81zSwWidthNorm * w;
    const float sh = kDt81zSwHeightNorm * h;
    return {cx - sw * 0.5f, cy - sh * 0.5f, sw, sh};
}

int Dt81zPanel::hitTestControl(juce::Point<float> p) const {
    for (size_t i = 0; i < kDt81zControls.size(); ++i) {
        if (controlBoundsLocal(i).expanded(2.0f).contains(p))
            return static_cast<int>(i);
    }
    return -1;
}

void Dt81zPanel::drawProgrammerWordmark(juce::Graphics& g, float w, float h) const {
    auto& fonts = Tx81zFonts::instance();
    auto drawBoldTech = [&](const juce::String& text, float fontH, float kern,
                            juce::Rectangle<float> box, juce::Justification just,
                            float strokePx, juce::Colour col) {
        juce::GlyphArrangement ga;
        ga.addFittedText(fonts.tech(fontH).withExtraKerningFactor(kern), text,
                         box.getX(), box.getY(), box.getWidth(), box.getHeight(), just, 1, 0.85f);
        juce::Path p;
        ga.createPath(p);
        g.setColour(col);
        g.fillPath(p);
        g.strokePath(p, juce::PathStrokeType(strokePx, juce::PathStrokeType::mitered, juce::PathStrokeType::butt));
    };

    // Heavy bold geometric squared wordmarks matching dt81z-photo-05.jpg silkscreen.
    drawBoldTech(kDtBrand, h * 0.058f, 0.06f,
                 {kDtFrameL * w, h * 0.028f, w * 0.42f, h * 0.066f},
                 juce::Justification::centredLeft, h * 0.0046f, juce::Colour(0xfff1f0f0));

    drawBoldTech("SYNTHESIZER PROGRAMMER", h * 0.020f, 0.06f,
                 {w * 0.50f, h * 0.056f, (kDtFrameR - 0.50f) * w, h * 0.032f},
                 juce::Justification::centredRight, h * 0.0014f, juce::Colour(0xffe8e6e6));

    drawBoldTech(kDtModel, h * 0.072f, 0.04f,
                 {w * 0.625f, h * 0.412f, (kDtFrameR - 0.625f) * w, h * 0.090f},
                 juce::Justification::centredRight, h * 0.0058f, juce::Colour(0xfff2f1f1));
}

void Dt81zPanel::ensureChassisCache(int pw, int ph) {
    if (chassisCache_.isValid() && chassisCache_.getWidth() == pw && chassisCache_.getHeight() == ph)
        return;
    chassisCache_ = juce::Image(juce::Image::ARGB, pw, ph, true, juce::SoftwareImageType());
    const float w = static_cast<float>(pw);
    const float h = static_cast<float>(ph);
    // Match studio desk tone in outer corner pixels outside the rounded steel case.
    {
        juce::Graphics g(chassisCache_);
        g.fillAll(juce::Colour(0xff0e0f12));
        // Powder-coated matte dark charcoal-black steel enclosure (#221E1F) matching dt81z-photo-05.jpg.
        juce::ColourGradient body(juce::Colour(0xff2c2829), 0.0f, 0.0f,
                                  juce::Colour(0xff191617), 0.0f, h, false);
        body.addColour(0.04, juce::Colour(0xff252122));
        body.addColour(0.55, juce::Colour(0xff201c1d));
        g.setGradientFill(body);
        g.fillRoundedRectangle(0.0f, 0.0f, w, h, w * 0.008f);

        // Softer overhead specular bevel along the folded top edge of the bent-steel case.
        juce::ColourGradient topBevel(juce::Colours::white.withAlpha(0.18f), 0.0f, 0.0f,
                                      juce::Colours::transparentWhite, 0.0f, h * 0.016f, false);
        g.setGradientFill(topBevel);
        g.fillRoundedRectangle(w * 0.004f, 0.0f, w * 0.992f, h * 0.016f, w * 0.006f);
        g.setColour(juce::Colours::white.withAlpha(0.24f));
        g.fillRect(w * 0.012f, h * 0.002f, w * 0.976f, std::max(1.0f, h * 0.0022f));
        g.setColour(juce::Colours::white.withAlpha(0.07f));
        g.drawRoundedRectangle(1.0f, 1.0f, w - 2.0f, h - 2.0f, w * 0.007f, 1.1f);
        g.setColour(juce::Colours::black.withAlpha(0.75f));
        g.fillRect(0.0f, h - h * 0.010f, w, h * 0.010f);

        // Side vertical seam shading for bent steel wings.
        juce::ColourGradient leftShade(juce::Colours::black.withAlpha(0.28f), 0.0f, 0.0f,
                                       juce::Colours::transparentBlack, w * 0.018f, 0.0f, false);
        g.setGradientFill(leftShade);
        g.fillRect(0.0f, 0.0f, w * 0.018f, h);
        juce::ColourGradient rightShade(juce::Colours::transparentBlack, w * 0.982f, 0.0f,
                                        juce::Colours::black.withAlpha(0.30f), w, 0.0f, false);
        g.setGradientFill(rightShade);
        g.fillRect(w * 0.982f, 0.0f, w * 0.018f, h);

        // 10 solid crimson header bars (#B73235) and thin matching outer perimeter border.
        const juce::Colour crimson(0xffb73235);
        const juce::Colour borderRed(0xff9f2c2f);
        auto& fonts = Tx81zFonts::instance();
        for (const auto& bar : kDt81zBars) {
            const juce::Rectangle<float> br(bar.x0 * w, bar.y * h, (bar.x1 - bar.x0) * w, bar.h * h);
            g.setColour(crimson);
            g.fillRect(br);
            if (bar.title != nullptr && bar.title[0] != '\0') {
                g.setColour(juce::Colour(0xfff5f3f3));
                g.setFont(fonts.semiCondBold(h * 0.0195f).withExtraKerningFactor(0.04f));
                g.drawText(bar.title, br, juce::Justification::centred, false);
            }
        }

        // Thin crimson outer outline & right OPERATORS divider matching dt81z-photo-05.jpg.
        const float lw = std::max(1.0f, w * 0.0014f);
        g.setColour(borderRed);
        g.drawRect(kDtFrameL * w, kDtFrameT * h, (kDtFrameR - kDtFrameL) * w, (kDtFrameB - kDtFrameT) * h, lw);
        // Divider between left OPERATORS and right OPERATORS SEL/ON-OFF bay.
        g.drawLine(0.7475f * w, 0.5170f * h, 0.7475f * w, kDtFrameB * h, lw);

        // Right OPERATORS column sub-headers ("SEL", "ON/OFF") and operator numerals 1..4.
        g.setColour(juce::Colour(0xffeceaea));
        g.setFont(fonts.semiCondBold(h * 0.019f));
        g.drawText("SEL", static_cast<int>((kDtCol[9] - 0.032f) * w), static_cast<int>(0.548f * h),
                   static_cast<int>(0.064f * w), static_cast<int>(0.026f * h), juce::Justification::centred);
        g.drawText("ON/OFF", static_cast<int>((kDtCol[10] - 0.036f) * w), static_cast<int>(0.548f * h),
                   static_cast<int>(0.072f * w), static_cast<int>(0.026f * h), juce::Justification::centred);
        g.setFont(fonts.semiCondBold(h * 0.022f));
        const float midX = 0.5f * (kDtCol[9] + kDtCol[10]) * w;
        for (int i = 0; i < 4; ++i) {
            g.drawText(juce::String(i + 1), static_cast<int>(midX - 0.012f * w),
                       static_cast<int>((kDtOpRow[i] - 0.015f) * h),
                       static_cast<int>(0.024f * w), static_cast<int>(0.030f * h),
                       juce::Justification::centred);
        }

        // Control verbatim 1- or 2-line silkscreen legends underneath each control.
        g.setFont(fonts.semiCondBold(h * 0.0166f));
        g.setColour(juce::Colour(0xffeceaeb));
        for (const auto& d : kDt81zControls) {
            if (d.label1 == nullptr || d.label1[0] == '\0')
                continue;
            const float cx = d.nx * w;
            const float topY = (d.ny + 0.0325f) * h;
            const float boxW = 0.071f * w;
            const float lineH = 0.0185f * h;
            g.drawText(d.label1, static_cast<int>(cx - boxW * 0.5f), static_cast<int>(topY),
                       static_cast<int>(boxW), static_cast<int>(lineH), juce::Justification::centred, false);
            if (d.label2 != nullptr && d.label2[0] != '\0') {
                g.drawText(d.label2, static_cast<int>(cx - boxW * 0.5f), static_cast<int>(topY + lineH * 0.95f),
                           static_cast<int>(boxW), static_cast<int>(lineH), juce::Justification::centred, false);
            }
        }

        // Subtle brand wordmarks.
        drawProgrammerWordmark(g, w, h);
    }

    // Subtle fixed-seed powder-coat texture grain.
    juce::Image::BitmapData bd(chassisCache_, juce::Image::BitmapData::readWrite);
    juce::Random rng(8102026);
    for (int y = 0; y < bd.height; ++y) {
        for (int x = 0; x < bd.width; ++x) {
            const int d = rng.nextInt(7) - 3;
            if (d == 0)
                continue;
            auto* px = reinterpret_cast<juce::PixelARGB*>(bd.getPixelPointer(x, y));
            px->setARGB(255,
                        static_cast<uint8_t>(std::clamp(static_cast<int>(px->getRed()) + d, 0, 255)),
                        static_cast<uint8_t>(std::clamp(static_cast<int>(px->getGreen()) + d, 0, 255)),
                        static_cast<uint8_t>(std::clamp(static_cast<int>(px->getBlue()) + d, 0, 255)));
        }
    }
}

void Dt81zPanel::drawPot(juce::Graphics& g, float cx, float cy, float r, float norm, bool hovered, bool divergent) const {
    // Drilled panel bushing hole shadow + soft downward drop shadow.
    g.setColour(juce::Colours::black.withAlpha(0.82f));
    g.fillEllipse(cx - r * 1.18f, cy - r * 1.00f, r * 2.36f, r * 2.46f);
    g.setColour(juce::Colour(0xff08090a));
    g.fillEllipse(cx - r * 1.09f, cy - r * 1.09f, r * 2.18f, r * 2.18f);

    // Subtle dark-anodized collar & knurled cylindrical T18 skirt (no tick rings on DT-81Z).
    juce::ColourGradient nut(juce::Colour(0xff3e4046), cx - r * 0.8f, cy - r * 0.9f,
                             juce::Colour(0xff141518), cx + r * 0.8f, cy + r * 0.9f, false);
    g.setGradientFill(nut);
    g.fillEllipse(cx - r * 1.02f, cy - r * 1.02f, r * 2.04f, r * 2.04f);

    // Delicate 18-tooth micro-knurling ridges around the outer skirt.
    const float cr = r * 0.78f;
    g.setColour(juce::Colours::black.withAlpha(0.42f));
    for (int k = 0; k < 18; ++k) {
        const float ka = static_cast<float>(k) * (6.2831853f / 18.0f);
        g.drawLine(cx + std::cos(ka) * (cr * 1.02f), cy + std::sin(ka) * (cr * 1.02f),
                   cx + std::cos(ka) * (r * 0.99f), cy + std::sin(ka) * (r * 0.99f),
                   std::max(0.7f, r * 0.06f));
    }

    // Flat matte-black T18 shaft top cap with tight directional sheen.
    juce::ColourGradient cap(juce::Colour(hovered ? 0xff34373e : 0xff222428), cx - cr * 0.40f, cy - cr * 0.65f,
                             juce::Colour(0xff090a0c), cx + cr * 0.55f, cy + cr * 0.75f, true);
    g.setGradientFill(cap);
    g.fillEllipse(cx - cr, cy - cr, cr * 2.0f, cr * 2.0f);

    // Subtle top rim (amber highlight when multiple selected ops diverge).
    g.setColour(hovered ? juce::Colour(0x99f05648) : (divergent ? juce::Colour(0x99f2b441) : juce::Colours::white.withAlpha(0.18f)));
    g.drawEllipse(cx - cr + 0.45f, cy - cr + 0.45f, (cr - 0.45f) * 2.0f, (cr - 0.45f) * 2.0f, hovered ? 1.35f : 0.85f);

    // Crisp pure-white radial pointer indicator stripe.
    const float ang = kPotStartAngle + std::clamp(norm, 0.0f, 1.0f) * (kPotEndAngle - kPotStartAngle);
    const float dx = std::sin(ang);
    const float dy = -std::cos(ang);
    g.setColour(juce::Colour(0xfff6f6f4));
    g.drawLine(cx + dx * (cr * 0.08f), cy + dy * (cr * 0.08f),
               cx + dx * (cr * 0.90f), cy + dy * (cr * 0.90f),
               std::max(1.5f, r * 0.16f));
}

void Dt81zPanel::drawSwitch(juce::Graphics& g, juce::Rectangle<float> r, juce::Colour litCol,
                            bool isOn, bool hovered, bool divergent) const {
    // Dark rectangular bezel well.
    g.setColour(juce::Colours::black.withAlpha(0.88f));
    g.fillRoundedRectangle(r.expanded(1.7f), 2.8f);
    g.setColour(hovered ? juce::Colour(0xff9a9ea6) : juce::Colour(0xff42444a));
    g.drawRoundedRectangle(r.expanded(0.8f), 2.6f, 0.95f);

    // Frosted translucent polycarbonate tactile switch diffuser.
    const auto cap = r.reduced(1.3f);
    if (isOn) {
        // Saturated outer diffuser body with soft feathered radial LED hotspot (no hard pink rectangle).
        juce::ColourGradient outer(litCol.darker(0.12f), cap.getCentreX(), cap.getCentreY(),
                                   litCol.darker(0.62f), cap.getX(), cap.getY(), true);
        g.setGradientFill(outer);
        g.fillRoundedRectangle(cap, 2.2f);

        juce::ColourGradient hot(litCol.interpolatedWith(juce::Colours::white, 0.58f).withAlpha(0.92f),
                                 cap.getCentreX(), cap.getCentreY(),
                                 litCol.withAlpha(0.0f),
                                 cap.getCentreX() + cap.getWidth() * 0.42f,
                                 cap.getCentreY() + cap.getHeight() * 0.42f, true);
        g.setGradientFill(hot);
        g.fillRoundedRectangle(cap, 2.2f);

        // Delicate translucent internal tactile housing silhouette + frosted top-lip catchlight.
        g.setColour(juce::Colours::black.withAlpha(0.18f));
        g.drawRoundedRectangle(cap.reduced(cap.getWidth() * 0.24f, cap.getHeight() * 0.18f), 1.2f, 0.85f);
        g.setColour(juce::Colours::white.withAlpha(0.42f));
        g.drawLine(cap.getX() + 1.8f, cap.getY() + 1.0f, cap.getRight() - 1.8f, cap.getY() + 1.0f, 0.95f);
        // Subtle frosted acrylic corner sheen.
        juce::ColourGradient sheen(juce::Colours::white.withAlpha(0.18f), cap.getX(), cap.getY(),
                                   juce::Colours::transparentWhite, cap.getCentreX(), cap.getCentreY(), false);
        g.setGradientFill(sheen);
        g.fillRoundedRectangle(cap.withHeight(cap.getHeight() * 0.45f), 2.0f);
        g.setColour(litCol.brighter(0.55f).withAlpha(0.70f));
        g.drawRoundedRectangle(cap, 2.2f, 0.9f);
        return;
    }
    juce::ColourGradient off(juce::Colour(hovered ? 0xff9699a0 : 0xff7e8188), cap.getX(), cap.getY(),
                             juce::Colour(0xff4a4d54), cap.getX(), cap.getBottom(), false);
    g.setGradientFill(off);
    g.fillRoundedRectangle(cap, 2.2f);
    // Faint internal square diffuser housing visible through real frosted switches.
    g.setColour(juce::Colours::black.withAlpha(0.24f));
    g.drawRoundedRectangle(cap.reduced(cap.getWidth() * 0.24f, cap.getHeight() * 0.17f), 1.2f, 0.85f);
    g.setColour(juce::Colours::white.withAlpha(0.28f));
    g.drawLine(cap.getX() + 1.5f, cap.getY() + 1.0f, cap.getRight() - 1.5f, cap.getY() + 1.0f, 0.9f);
    if (divergent) {
        g.setColour(juce::Colour(0xccf2b441));
        g.drawRoundedRectangle(cap, 2.2f, 1.2f);
    }
}

void Dt81zPanel::ensureFrameBuffer(int pw, int ph) {
    if (frame_.isValid() && frame_.getWidth() == pw && frame_.getHeight() == ph)
        return;
    frame_ = juce::Image(juce::Image::ARGB, pw, ph, true, juce::SoftwareImageType());
}

void Dt81zPanel::paint(juce::Graphics& g) {
    const float phys = static_cast<float>(g.getInternalContext().getPhysicalPixelScaleFactor());
    const int pw = std::max(1, static_cast<int>(std::lround(static_cast<float>(getWidth()) * phys)));
    const int ph = std::max(1, static_cast<int>(std::lround(static_cast<float>(getHeight()) * phys)));
    ensureChassisCache(pw, ph);
    ensureFrameBuffer(pw, ph);

    const float w = static_cast<float>(getWidth());
    const float h = static_cast<float>(getHeight());
    const float sx = static_cast<float>(pw) / std::max(1.0f, w);
    const float sy = static_cast<float>(ph) / std::max(1.0f, h);
    const int op = primarySelectedOp();

    // 1. Chassis + controls.
    {
        juce::Graphics fg(frame_);
        fg.drawImageAt(chassisCache_, 0, 0);
        fg.addTransform(juce::AffineTransform::scale(sx, sy));
        const float potR = kDt81zPotRadiusNormW * w;
        for (size_t i = 0; i < kDt81zControls.size(); ++i) {
            const auto& d = kDt81zControls[i];
            const int val = readControlValue(d, op);
            const bool hov = (static_cast<int>(i) == hoveredIdx_);
            const bool div = isControlDivergent(d);
            if (d.kind == DtControlKind::Pot) {
                const float span = std::max(1.0f, static_cast<float>(d.maxVal - d.minVal));
                const float norm = static_cast<float>(val - d.minVal) / span;
                drawPot(fg, d.nx * w, d.ny * h, potR, norm, hov, div);
                if (editableOps(d).empty()) {
                    fg.setColour(juce::Colours::black.withAlpha(0.6f));
                    fg.fillEllipse(d.nx * w - potR, d.ny * h - potR, potR * 2.0f, potR * 2.0f);
                }
                continue;
            }
            const bool isOn = (d.target == DtTarget::GlobalVced && d.paramIndex == 63) ? (val != 0) : (val != 0);
            drawSwitch(fg, controlBoundsLocal(i), switchGlowColour(d, val), isOn, hov, div);
        }
    }

    // 2. Additive Kawase bloom around lit frosted switches.
    {
        auto& em = bloom_.prepareEmissive(pw, ph);
        {
            juce::Graphics eg(em);
            eg.addTransform(juce::AffineTransform::scale(sx * bloom_.scaleX(), sy * bloom_.scaleY()));
            for (size_t i = 0; i < kDt81zControls.size(); ++i) {
                const auto& d = kDt81zControls[i];
                if (d.kind != DtControlKind::Switch)
                    continue;
                const int val = readControlValue(d, op);
                if (val == 0)
                    continue;
                const auto r = controlBoundsLocal(i);
                const float emAlpha = (d.target == DtTarget::OpEnable) ? 0.50f : 0.86f;
                eg.setColour(switchGlowColour(d, val).withAlpha(emAlpha));
                eg.fillRoundedRectangle(r.reduced(0.8f), 2.5f);
            }
        }
        bloom_.compositeAdditive(frame_, 0.62f);
    }

    // 3. Redraw crisp lit switch cores after bloom.
    {
        juce::Graphics fg(frame_);
        fg.addTransform(juce::AffineTransform::scale(sx, sy));
        for (size_t i = 0; i < kDt81zControls.size(); ++i) {
            const auto& d = kDt81zControls[i];
            if (d.kind != DtControlKind::Switch)
                continue;
            const int val = readControlValue(d, op);
            if (val == 0)
                continue;
            drawSwitch(fg, controlBoundsLocal(i), switchGlowColour(d, val), true,
                       static_cast<int>(i) == hoveredIdx_, isControlDivergent(d));
        }
    }

    g.drawImage(frame_, getLocalBounds().toFloat());
}

void Dt81zPanel::setParamWithGesture(const juce::String& id, int val, bool wrapGesture) {
    if (id.isEmpty())
        return;
    midiCc_.clearOverride(id);
    auto* p = apvts_.getParameter(id);
    if (p == nullptr)
        return;
    const float norm = p->convertTo0to1(static_cast<float>(val));
    if (wrapGesture) {
        p->beginChangeGesture();
        if (cb_.onGestureHook) cb_.onGestureHook(*p, true);
        p->setValueNotifyingHost(norm);
        p->endChangeGesture();
        if (cb_.onGestureHook) cb_.onGestureHook(*p, false);
        return;
    }
    p->setValueNotifyingHost(norm);
}

void Dt81zPanel::applyPotValue(size_t index, int value) {
    if (index >= kDt81zControls.size())
        return;
    const auto& d = kDt81zControls[index];
    const int clamped = std::clamp(value, static_cast<int>(d.minVal), static_cast<int>(d.maxVal));
    const bool wrapping = activeGestureIds_.empty();
    if (isPerOpTarget(d.target)) {
        for (int op : editableOps(d))
            setParamWithGesture(dtParamId(d, op), clamped, wrapping);
    }
    if (!isPerOpTarget(d.target))
        setParamWithGesture(dtParamId(d, 1), clamped, wrapping);
    repaint();
    updateHoverReadout(static_cast<int>(index));
}

void Dt81zPanel::openContextMenuForControl(size_t index) {
    if (index >= kDt81zControls.size())
        return;
    const auto& d = kDt81zControls[index];
    const auto ops = editableOps(d);
    if (d.idStem == nullptr || d.idStem[0] == '\0' || ops.empty())
        return;
    const juce::String id = dtParamId(d, ops.front());
    juce::PopupMenu menu;
    midiCc_.addLockMenuItem(menu, id, 1);
    const bool learning = midiCc_.isLearning(id);
    const int assigned = midiCc_.assignment(id);
    menu.addItem(6, learning ? "Cancel MIDI Learn" : "MIDI Learn", true, learning);
    if (assigned >= 0)
        menu.addItem(7, "MIDI Unlearn (CC " + juce::String(assigned) + ")");
    juce::PopupMenu ccSub;
    midiCc_.addMenuItems(ccSub, id, 10000);
    menu.addSubMenu("CC Assignment", ccSub);
    juce::PopupMenu valSub;
    std::vector<float> vals;
    midiCc_.addValueMenuItems(valSub, id, vals, 20000);
    menu.addSubMenu("Value", valSub);
    menu.addSeparator();
    menu.addItem(2, "Reset to Default");
    menu.addItem(3, "Enter Value...");
    menu.addItem(4, "Copy Value");
    menu.addItem(5, "Paste Value", midiCc_.hasCopiedValue());

    const auto screenArea = localAreaToGlobal(controlBoundsLocal(index).toNearestInt());
    if (cb_.onMenuOpened)
        cb_.onMenuOpened();
    juce::Component::SafePointer<Dt81zPanel> safe(this);
    menu.showMenuAsync(
        juce::PopupMenu::Options().withTargetScreenArea(screenArea).withDeletionCheck(*this),
        [safe, id, menuVals = std::move(vals), d](int selection) {
            if (safe == nullptr || selection == 0)
                return;
            if (safe->midiCc_.applyLockMenuItem(id, selection, 1)) {
                safe->repaint();
                return;
            }
            if (selection == 6) {
                if (safe->midiCc_.isLearning(id)) {
                    safe->midiCc_.cancelLearn();
                    safe->repaint();
                    return;
                }
                safe->midiCc_.startLearn(id, safe.getComponent());
                safe->repaint();
                return;
            }
            if (selection == 7) {
                if (safe->midiCc_.assignment(id) != -1) {
                    safe->midiCc_.assignCc(id, -1);
                    safe->apvts_.processor.updateHostDisplay(
                        juce::AudioProcessor::ChangeDetails{}.withNonParameterStateChanged(true));
                }
                safe->repaint();
                return;
            }
            if (selection == 3) {
                safe->midiCc_.promptDirectValueEntry(id, *safe);
                return;
            }
            if (selection == 4) {
                safe->midiCc_.copyParamValue(id);
                return;
            }
            if (safe->midiCc_.applyMenuItem(id, selection, 10000, safe.getComponent())) {
                safe->repaint();
                return;
            }
            if (selection == 2)
                safe->midiCc_.resetParamToDefault(id);
            if (selection == 5)
                safe->midiCc_.pasteParamValue(id);
            if (selection != 2 && selection != 5)
                safe->midiCc_.applyValueMenuItem(id, selection, menuVals, 20000);
            if (isPerOpTarget(d.target)) {
                if (const auto* raw = safe->apvts_.getRawParameterValue(id)) {
                    const int v = static_cast<int>(std::lround(raw->load()));
                    for (int opN : safe->editableOps(d)) {
                        const juce::String other = dtParamId(d, opN);
                        if (other != id)
                            safe->setParamWithGesture(other, v, true);
                    }
                }
            }
            safe->repaint();
        });
}

void Dt81zPanel::updateHoverReadout(int idx) {
    if (!cb_.onHoverReadout)
        return;
    if (idx < 0 || idx >= static_cast<int>(kDt81zControls.size())) {
        cb_.onHoverReadout({}, {});
        return;
    }
    const auto& d = kDt81zControls[static_cast<size_t>(idx)];
    const int op = primarySelectedOp();
    const int val = readControlValue(d, op);
    const auto readOpParam = [&](const char* stem, uint8_t fallback, uint8_t hi) -> uint8_t {
        const auto id = "op" + std::to_string(op) + "_" + stem;
        if (const auto* raw = apvts_.getRawParameterValue(id))
            return static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(midiCc_.valueFor(raw))), 0, static_cast<int>(hi)));
        return fallback;
    };
    const int wire = opNumToWireSlot(op);
    const bool fixed = readOpParam("fix", voice_.aced[static_cast<size_t>(wire * 5)] & 1u, 1u) != 0;
    const uint8_t fixRg = readOpParam("fixrg", voice_.aced[static_cast<size_t>(wire * 5 + 1)] & 7u, 7u);
    const uint8_t fine = readOpParam("fine", voice_.aced[static_cast<size_t>(wire * 5 + 2)] & 15u, 15u);
    juce::String name = d.readoutName;
    if (isPerOpTarget(d.target)) {
        const auto ops = selectedOps();
        name = (ops.size() == 1 ? ("OP" + juce::String(op)) : juce::String("OP*")) + " " + name;
    }
    juce::String valStr = formatControlValue(d, val, fixed, fine, fixRg);
    if (isControlDivergent(d))
        valStr += " (MIXED)";
    cb_.onHoverReadout(name, valStr);
}

void Dt81zPanel::mouseMove(const juce::MouseEvent& e) {
    const int idx = hitTestControl(e.position);
    if (idx != hoveredIdx_) {
        hoveredIdx_ = idx;
        repaint();
        updateHoverReadout(idx);
    }
}

void Dt81zPanel::mouseExit(const juce::MouseEvent&) {
    if (hoveredIdx_ >= 0) {
        hoveredIdx_ = -1;
        repaint();
    }
    if (cb_.onHoverReadout)
        cb_.onHoverReadout({}, {});
}

void Dt81zPanel::mouseDown(const juce::MouseEvent& e) {
    const int idx = hitTestControl(e.position);
    if (idx < 0)
        return;
    const auto& d = kDt81zControls[static_cast<size_t>(idx)];
    if (e.mods.isPopupMenu() || e.mods.isAltDown()) {
        openContextMenuForControl(static_cast<size_t>(idx));
        return;
    }
    if (e.mods.isRightButtonDown() || e.mods.isMiddleButtonDown())
        return;
    endActiveGestures();
    if (d.target == DtTarget::InitVoice) {
        dragIdx_ = idx;
        repaint();
        if (cb_.onInitVoice)
            cb_.onInitVoice();
        return;
    }
    if (d.target == DtTarget::OpSelect) {
        const int bit = 1 << (d.paramIndex & 3);
        const int next = opSelMask_ ^ bit;
        // Real DT-81Z always keeps at least one operator selected.
        opSelMask_ = (next != 0) ? next : bit;
        if (cb_.onOpSelChanged)
            cb_.onOpSelChanged(opSelMask_);
        repaint();
        updateHoverReadout(idx);
        return;
    }
    if (d.kind == DtControlKind::Switch) {
        if (cb_.onPushUndo) cb_.onPushUndo("dt_sw");
        const int cur = readControlValue(d, primarySelectedOp());
        applyPotValue(static_cast<size_t>(idx), (cur == 0) ? 1 : 0);
        return;
    }

    if (isPerOpTarget(d.target) && editableOps(d).empty())
        return;

    // Pot drag: begin 1:1 JUCE change gestures for every target parameter.
    if (cb_.onPushUndo) cb_.onPushUndo("dt_" + juce::String(d.idStem));
    dragIdx_ = idx;
    dragStartY_ = e.position.y;
    dragStartVal_ = readControlValue(d, primarySelectedOp());
    activeGestureIds_.clear();
    if (isPerOpTarget(d.target)) {
        for (int op : editableOps(d))
            activeGestureIds_.push_back(dtParamId(d, op));
    }
    if (!isPerOpTarget(d.target))
        activeGestureIds_.push_back(dtParamId(d, 1));
    for (const auto& id : activeGestureIds_) {
        if (auto* p = apvts_.getParameter(id)) {
            p->beginChangeGesture();
            if (cb_.onGestureHook) cb_.onGestureHook(*p, true);
        }
    }
}

void Dt81zPanel::mouseDrag(const juce::MouseEvent& e) {
    if (dragIdx_ < 0 || kDt81zControls[static_cast<size_t>(dragIdx_)].kind != DtControlKind::Pot)
        return;
    const auto& d = kDt81zControls[static_cast<size_t>(dragIdx_)];
    const float span = static_cast<float>(std::max(1, d.maxVal - d.minVal));
    const float pxFull = e.mods.isShiftDown() ? 420.0f : std::clamp(80.0f + span * 1.4f, 90.0f, 210.0f);
    const float delta = (dragStartY_ - e.position.y) / pxFull * span;
    applyPotValue(static_cast<size_t>(dragIdx_), dragStartVal_ + static_cast<int>(std::lround(delta)));
}

void Dt81zPanel::mouseUp(const juce::MouseEvent& e) {
    if (e.mods.isRightButtonDown() && !e.mods.isLeftButtonDown())
        return;
    const bool hadDrag = (dragIdx_ >= 0) || !activeGestureIds_.empty();
    endActiveGestures();
    if (hadDrag)
        repaint();
}

void Dt81zPanel::mouseDoubleClick(const juce::MouseEvent& e) {
    if (e.mods.isRightButtonDown() || e.mods.isMiddleButtonDown())
        return;
    endActiveGestures();
    const int idx = hitTestControl(e.position);
    if (idx < 0 || kDt81zControls[static_cast<size_t>(idx)].kind != DtControlKind::Pot)
        return;
    const auto& d = kDt81zControls[static_cast<size_t>(idx)];
    const std::string id = dtParamId(d, primarySelectedOp());
    if (auto* p = apvts_.getParameter(id)) {
        const int defVal = static_cast<int>(std::lround(p->convertFrom0to1(p->getDefaultValue())));
        applyPotValue(static_cast<size_t>(idx), defVal);
    }
}

void Dt81zPanel::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) {
    if (!scrollWheelEnabled_ || dragIdx_ >= 0)
        return;
    const int idx = hitTestControl(e.position);
    if (idx < 0 || kDt81zControls[static_cast<size_t>(idx)].kind != DtControlKind::Pot)
        return;
    const int step = (wheel.deltaY > 0.0f) ? 1 : ((wheel.deltaY < 0.0f) ? -1 : 0);
    if (step == 0)
        return;
    const auto& d = kDt81zControls[static_cast<size_t>(idx)];
    applyPotValue(static_cast<size_t>(idx), readControlValue(d, primarySelectedOp()) + step);
}

} // namespace tx81z
