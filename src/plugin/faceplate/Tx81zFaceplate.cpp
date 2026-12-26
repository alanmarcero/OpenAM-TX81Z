// SPDX-License-Identifier: MPL-2.0
#include "Tx81zFaceplate.h"

#include <algorithm>
#include <cmath>

namespace tx81z {
namespace {

constexpr float kEarW = 56.0f;
const juce::Rectangle<float> kPowerRect{116.0f, 40.0f, 48.0f, 48.0f};
const juce::Rectangle<float> kWindowBezel{208.0f, 20.0f, 412.0f, 94.0f};
const juce::Rectangle<float> kBrandBox{220.0f, 27.0f, 148.0f, 80.0f};
const juce::Rectangle<float> kLcdGlass{384.0f, 38.0f, 218.0f, 56.0f};
const juce::Rectangle<float> kTrayTab{356.0f, 129.0f, 76.0f, 7.0f};

constexpr const char* kBrandTop = "OPENAM";
constexpr const char* kBrandModel = "TX81Z";

} // namespace

Tx81zFaceplate::Tx81zFaceplate(Callbacks cb)
    : cb_(std::move(cb)),
      buttons_{{
          {PanelSwitch::StoreEgCopy,    {652.0f, 42.0f, 52.0f, 50.0f}, false, -1, "STORE/", "EG COPY", "",   "",       0},
          {PanelSwitch::Utility,        {706.0f, 42.0f, 52.0f, 50.0f}, true,   0, "UTILITY", "",       "",   "",       0},
          {PanelSwitch::EditCompare,    {760.0f, 42.0f, 52.0f, 50.0f}, true,   1, "EDIT/",  "COMPARE", "",   "",       0},
          {PanelSwitch::PlayPerform,    {814.0f, 42.0f, 52.0f, 50.0f}, true,   2, "PLAY/",  "PERFORM", "",   "",       0},
          {PanelSwitch::ParamLeft,      {890.0f, 42.0f, 52.0f, 50.0f}, false, -1, "",       "",        "",   "",      -1},
          {PanelSwitch::ParamRight,     {944.0f, 42.0f, 52.0f, 50.0f}, false, -1, "",       "",        "",   "",      +1},
          {PanelSwitch::Dec,            {1020.0f,42.0f, 52.0f, 50.0f}, false, -1, "DEC",    "",        "-1", "NO/OFF", 0},
          {PanelSwitch::Inc,            {1074.0f,42.0f, 52.0f, 50.0f}, false, -1, "INC",    "",        "+1", "YES/ON", 0},
          {PanelSwitch::MasterVolLeft,  {1150.0f,42.0f, 52.0f, 50.0f}, false, -1, "",       "",        "",   "",      -1},
          {PanelSwitch::MasterVolRight, {1204.0f,42.0f, 52.0f, 50.0f}, false, -1, "",       "",        "",   "",      +1},
          {PanelSwitch::Cursor,         {1280.0f,42.0f, 52.0f, 50.0f}, true,   3, "CURSOR", "",        "",   "",       0},
      }} {
    lcd_ = HD44780::fromStrings("PLAY SINGLE     ", "I01  GrandPiano ");
    setOpaque(true);
    setWantsKeyboardFocus(false);
}

void Tx81zFaceplate::setState(const HD44780::Snapshot& lcd, uint8_t ledMask, bool powerOn) {
    if (lcd == lcd_ && ledMask == ledMask_ && powerOn == powerOn_)
        return;
    lcd_ = lcd;
    ledMask_ = ledMask;
    powerOn_ = powerOn;
    repaint();
}

void Tx81zFaceplate::clearLatchedSwitches() {
    if (latchMask_ == 0)
        return;
    for (size_t i = 0; i < buttons_.size(); ++i) {
        if ((latchMask_ & (1u << i)) != 0 && cb_.onSwitchChanged)
            cb_.onSwitchChanged(buttons_[i].sw, false);
    }
    latchMask_ = 0;
    repaint();
}

void Tx81zFaceplate::ensureChassisCache(float scale) {
    const float clamped = std::clamp(scale, 0.5f, 3.0f);
    const int pw = std::max(1, static_cast<int>(std::lround(static_cast<float>(kLogicalW) * clamped)));
    const int ph = std::max(1, static_cast<int>(std::lround(static_cast<float>(kLogicalH) * clamped)));
    if (chassisCache_.isValid() && chassisCache_.getWidth() == pw && chassisCache_.getHeight() == ph)
        return;
    cachedScale_ = clamped;
    chassisCache_ = juce::Image(juce::Image::ARGB, pw, ph, true, juce::SoftwareImageType());
    {
        juce::Graphics g(chassisCache_);
        g.addTransform(juce::AffineTransform::scale(static_cast<float>(pw) / static_cast<float>(kLogicalW),
                                                    static_cast<float>(ph) / static_cast<float>(kLogicalH)));
        const juce::Rectangle<float> full(0.0f, 0.0f, static_cast<float>(kLogicalW), static_cast<float>(kLogicalH));

        // 2.5D matte-black steel faceplate with overhead studio key light.
        juce::ColourGradient bg(juce::Colour(0xff202226), 0.0f, 0.0f,
                                juce::Colour(0xff0d0e11), 0.0f, static_cast<float>(kLogicalH), false);
        bg.addColour(0.14, juce::Colour(0xff191b1f));
        bg.addColour(0.55, juce::Colour(0xff121417));
        g.setGradientFill(bg);
        g.fillRect(full);

        // Top chamfer highlight & bottom grounding edge.
        g.setColour(juce::Colours::white.withAlpha(0.14f));
        g.fillRect(0.0f, 0.0f, static_cast<float>(kLogicalW), 1.5f);
        g.setColour(juce::Colours::black.withAlpha(0.85f));
        g.fillRect(0.0f, static_cast<float>(kLogicalH) - 2.0f, static_cast<float>(kLogicalW), 2.0f);

        // Rack ears & anisotropic stainless mounting screws.
        drawRackEar(g, true);
        drawRackEar(g, false);

        // Subtle ear crease seams separating front plate from integral ears.
        g.setColour(juce::Colours::black.withAlpha(0.55f));
        g.fillRect(kEarW, 2.0f, 1.0f, static_cast<float>(kLogicalH) - 4.0f);
        g.fillRect(static_cast<float>(kLogicalW) - kEarW - 1.0f, 2.0f, 1.0f, static_cast<float>(kLogicalH) - 4.0f);
        g.setColour(juce::Colours::white.withAlpha(0.06f));
        g.fillRect(kEarW + 1.0f, 2.0f, 1.0f, static_cast<float>(kLogicalH) - 4.0f);
        g.fillRect(static_cast<float>(kLogicalW) - kEarW - 2.0f, 2.0f, 1.0f, static_cast<float>(kLogicalH) - 4.0f);

        // Recessed central window frame housing brand badge and 16x2 LCD.
        g.setColour(juce::Colour(0xff08090b));
        g.fillRoundedRectangle(kWindowBezel.expanded(2.0f), 2.5f);
        juce::ColourGradient winBg(juce::Colour(0xff141618), kWindowBezel.getX(), kWindowBezel.getY(),
                                   juce::Colour(0xff0d0f11), kWindowBezel.getX(), kWindowBezel.getBottom(), false);
        g.setGradientFill(winBg);
        g.fillRoundedRectangle(kWindowBezel, 1.5f);
        g.setColour(juce::Colour(0xff42464d));
        g.drawRoundedRectangle(kWindowBezel, 1.5f, 1.1f);
        g.setColour(juce::Colours::black.withAlpha(0.75f));
        g.drawRoundedRectangle(kWindowBezel.reduced(1.4f), 1.0f, 1.0f);

        // Recessed button well channels for the 5 grouped clusters.
        const juce::Rectangle<float> wells[5] = {
            {649.0f, 39.0f, 220.0f, 56.0f},  // MODE SELECT (4)
            {887.0f, 39.0f, 112.0f, 56.0f},  // PARAMETER (2)
            {1017.0f,39.0f, 112.0f, 56.0f},  // DATA ENTRY (2)
            {1147.0f,39.0f, 112.0f, 56.0f},  // MASTER VOLUME (2)
            {1277.0f,39.0f,  58.0f, 56.0f},  // CURSOR (1)
        };
        for (const auto& w : wells) {
            g.setColour(juce::Colour(0xff060708));
            g.fillRoundedRectangle(w, 2.0f);
            g.setColour(juce::Colours::white.withAlpha(0.10f));
            g.drawLine(w.getX(), w.getBottom() + 0.5f, w.getRight(), w.getBottom() + 0.5f, 1.0f);
        }

        // Static silkscreen legends (drawn crisp at physical resolution).
        auto& fonts = Tx81zFonts::instance();
        g.setColour(juce::Colour(0xffe6e8ec));
        g.setFont(fonts.semiCondBold(11.5f));
        g.drawText("POWER", 104, 21, 72, 14, juce::Justification::centred);
        g.drawText("MODE SELECT", 649, 21, 220, 14, juce::Justification::centred);
        g.drawText("PARAMETER", 887, 21, 112, 14, juce::Justification::centred);
        g.drawText("DATA ENTRY", 1017, 21, 112, 14, juce::Justification::centred);
        g.drawText("MASTER VOLUME", 1147, 21, 112, 14, juce::Justification::centred);
        g.drawText("PHONES", 1324, 21, 64, 14, juce::Justification::centred);

        // POWER ON/OFF plunger icons under power switch (matching tx81z-front-2.jpg).
        g.setFont(fonts.semiCondBold(10.5f));
        g.fillRect(108.0f, 102.5f, 9.0f, 1.8f);
        g.fillRect(110.5f, 100.0f, 4.0f, 2.5f);
        g.drawText("ON/", 118, 95, 22, 12, juce::Justification::centredLeft);
        g.fillRect(139.0f, 102.5f, 9.0f, 1.8f);
        g.fillRect(141.0f, 97.5f, 5.0f, 5.0f);
        g.drawText("OFF", 149, 95, 24, 12, juce::Justification::centredLeft);

        // DATA ENTRY sub-labels (-1 / NO/OFF, +1 / YES/ON).
        g.setFont(fonts.condensedBold(10.5f));
        g.drawText("-1", 1020, 97, 52, 12, juce::Justification::centred);
        g.drawText("NO/OFF", 1016, 108, 60, 12, juce::Justification::centred);
        g.drawText("+1", 1074, 97, 52, 12, juce::Justification::centred);
        g.drawText("YES/ON", 1070, 108, 60, 12, juce::Justification::centred);

        // MASTER VOLUME dual-function CURSOR + white L-bracket rule to CURSOR button.
        g.drawText("CURSOR", 1170, 103, 56, 13, juce::Justification::centred);
        g.setColour(juce::Colour(0xffdfe2e6));
        g.drawLine(1224.0f, 109.5f, 1306.0f, 109.5f, 1.2f);
        g.drawLine(1306.0f, 109.5f, 1306.0f, 96.5f, 1.2f);

        // Subtle diagonal smoked-Lexan acrylic sheen across the central window.
        g.saveState();
        g.reduceClipRegion(kWindowBezel.reduced(2.0f).toNearestInt());
        juce::Path gloss;
        gloss.startNewSubPath(kWindowBezel.getX() + 18.0f, kWindowBezel.getY());
        gloss.lineTo(kWindowBezel.getX() + 148.0f, kWindowBezel.getY());
        gloss.lineTo(kWindowBezel.getX() + 86.0f, kWindowBezel.getBottom());
        gloss.lineTo(kWindowBezel.getX() - 24.0f, kWindowBezel.getBottom());
        gloss.closeSubPath();
        juce::ColourGradient gg(juce::Colours::white.withAlpha(0.034f), kWindowBezel.getX(), kWindowBezel.getY(),
                                juce::Colours::transparentWhite, kWindowBezel.getX() + 140.0f, kWindowBezel.getBottom(), false);
        g.setGradientFill(gg);
        g.fillPath(gloss);
        g.restoreState();

        // Brand badge (OPENAM / FM TONE GENERATOR / vermilion striped TX81Z).
        drawBrandWordmark(g, kBrandBox);

        // Pull-out OPERATION GUIDE tray tab at bottom edge.
        g.setColour(juce::Colour(0xff07080a));
        g.fillRect(kTrayTab.expanded(2.0f, 0.0f));
        g.setColour(juce::Colour(0xff26292e));
        g.fillRoundedRectangle(kTrayTab.reduced(0.0f, 1.0f), 1.5f);
        g.setColour(juce::Colours::white.withAlpha(0.16f));
        g.fillRect(kTrayTab.getX() + 4.0f, kTrayTab.getY() + 1.5f, kTrayTab.getWidth() - 8.0f, 1.0f);

        // 1/4" TRS PHONES jack.
        drawPhonesJack(g, 1356.0f, 67.0f, 16.0f);
    }

    // Subtle fixed-seed matte powder-coat micro-grain.
    juce::Image::BitmapData bd(chassisCache_, juce::Image::BitmapData::readWrite);
    juce::Random rng(19870203);
    for (int y = 0; y < bd.height; ++y) {
        for (int x = 0; x < bd.width; ++x) {
            const int d = rng.nextInt(5) - 2;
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

void Tx81zFaceplate::drawRackEar(juce::Graphics& g, bool left) const {
    const float cx = left ? 28.0f : (static_cast<float>(kLogicalW) - 28.0f);
    const float ys[2] = {30.0f, 106.0f};
    const float angles[2] = {left ? 0.42f : 0.19f, left ? -0.28f : -0.56f};
    for (int idx = 0; idx < 2; ++idx) {
        const float cy = ys[idx];
        // Horizontal slotted rack-mount oval cutout.
        const juce::Rectangle<float> slot(cx - 17.0f, cy - 8.5f, 34.0f, 17.0f);
        g.setColour(juce::Colour(0xff050608));
        g.fillRoundedRectangle(slot, 8.5f);
        g.setColour(juce::Colours::white.withAlpha(0.14f));
        g.drawRoundedRectangle(slot, 8.5f, 1.0f);

        // Dark-nickel rack screw with nylon washer and distinct rotational orientation.
        const float sr = 9.0f;
        g.setColour(juce::Colours::black.withAlpha(0.78f));
        g.fillEllipse(cx - sr - 1.5f, cy - sr - 0.5f, (sr + 1.5f) * 2.0f, (sr + 1.5f) * 2.0f);
        juce::ColourGradient metal(juce::Colour(0xff727882), cx - sr, cy - sr,
                                   juce::Colour(0xff202328), cx + sr, cy + sr, true);
        metal.addColour(0.45, juce::Colour(0xff42464d));
        g.setGradientFill(metal);
        g.fillEllipse(cx - sr, cy - sr, sr * 2.0f, sr * 2.0f);
        g.setColour(juce::Colours::white.withAlpha(0.24f));
        g.drawEllipse(cx - sr + 0.6f, cy - sr + 0.6f, (sr - 0.6f) * 2.0f, (sr - 0.6f) * 2.0f, 0.9f);
        // Rotated Phillips cross recess.
        const float ca = std::cos(angles[idx]) * 4.5f;
        const float sa = std::sin(angles[idx]) * 4.5f;
        g.setColour(juce::Colour(0xff0f1114));
        g.drawLine(cx - ca, cy - sa, cx + ca, cy + sa, 1.8f);
        g.drawLine(cx + sa, cy - ca, cx - sa, cy + ca, 1.8f);
    }
}

void Tx81zFaceplate::drawBrandWordmark(juce::Graphics& g, juce::Rectangle<float> box) const {
    auto& fonts = Tx81zFonts::instance();
    g.setColour(juce::Colour(0xfff2f4f7));
    g.setFont(fonts.condensedBold(25.0f).withExtraKerningFactor(0.06f));
    g.drawText(kBrandTop, box.withHeight(24.0f).translated(0.0f, 2.0f), juce::Justification::centred);

    g.setColour(juce::Colour(0xffd7dbe0));
    g.setFont(fonts.semiCondBold(10.8f).withExtraKerningFactor(0.04f));
    g.drawText("FM TONE GENERATOR", box.withY(box.getY() + 26.0f).withHeight(13.0f), juce::Justification::centred);

    // Iconic 1987 vermilion-orange (#E64424) TX81Z wordmark: chunky striped T/X/Z + double-outlined 81.
    const juce::Rectangle<float> mbox(box.getX() + 4.0f, box.getY() + 43.0f, box.getWidth() - 8.0f, 30.0f);
    const juce::Colour verm(0xffef4926);
    const juce::Colour slot(0xff101214);
    const float y0 = mbox.getY() + 2.0f;
    const float h = 25.0f;
    const float x0 = mbox.getX() + 4.5f;
    const bool tmFree = (std::string(kBrandModel) != "TX81Z");
    if (tmFree) {
        g.saveState();
        g.reduceClipRegion(mbox.toNearestInt());
        g.setColour(verm);
        g.setFont(fonts.tech(26.0f).withHorizontalScale(1.12f));
        g.drawText(kBrandModel, mbox, juce::Justification::centred);
        g.setColour(slot);
        for (float y = y0 + 5.0f; y < y0 + h - 2.0f; y += 5.0f)
            g.fillRect(mbox.getX(), y, mbox.getWidth(), 1.3f);
        g.restoreState();
        return;
    }

    auto drawStripes = [&](float sx0, float sw) {
        g.setColour(slot);
        for (int s = 1; s < 5; ++s) {
            const float sy = y0 + static_cast<float>(s) * (h / 5.0f) - 0.85f;
            g.fillRect(sx0 - 1.0f, sy, sw + 2.0f, 1.45f);
        }
    };

    g.setColour(verm);
    // T (x0 .. x0+27)
    g.fillRect(x0, y0, 27.0f, 6.0f);
    g.fillRect(x0 + 9.2f, y0 + 4.8f, 8.6f, h - 4.8f);
    drawStripes(x0, 27.0f);

    // X (x0+29.5 .. x0+57.5)
    g.setColour(verm);
    juce::Path xp;
    xp.startNewSubPath(x0 + 29.5f, y0); xp.lineTo(x0 + 38.5f, y0);
    xp.lineTo(x0 + 57.5f, y0 + h); xp.lineTo(x0 + 48.5f, y0 + h); xp.closeSubPath();
    xp.startNewSubPath(x0 + 57.5f, y0); xp.lineTo(x0 + 48.5f, y0);
    xp.lineTo(x0 + 29.5f, y0 + h); xp.lineTo(x0 + 38.5f, y0 + h); xp.closeSubPath();
    g.fillPath(xp);
    drawStripes(x0 + 29.5f, 28.0f);

    // Double-outlined hollow 8 (x0+62.5 .. x0+86.5)
    const float ex = x0 + 62.5f;
    g.setColour(verm);
    g.drawRoundedRectangle(ex, y0 + 0.6f, 23.0f, h * 0.48f, 4.8f, 1.50f);
    g.drawRoundedRectangle(ex + 3.1f, y0 + 3.7f, 16.8f, h * 0.48f - 6.2f, 2.0f, 1.20f);
    g.drawRoundedRectangle(ex - 0.7f, y0 + h * 0.49f - 0.2f, 24.4f, h * 0.50f, 5.2f, 1.50f);
    g.drawRoundedRectangle(ex + 2.4f, y0 + h * 0.49f + 2.9f, 18.2f, h * 0.50f - 6.2f, 2.2f, 1.20f);

    // Double-outlined hollow 1 (x0+90.5 .. x0+100.0)
    const float ox = x0 + 90.5f;
    juce::Path p1;
    p1.startNewSubPath(ox + 0.8f, y0 + 4.5f); p1.lineTo(ox + 4.4f, y0 + 0.8f);
    p1.lineTo(ox + 8.8f, y0 + 0.8f); p1.lineTo(ox + 8.8f, y0 + h - 0.8f);
    p1.lineTo(ox + 3.4f, y0 + h - 0.8f); p1.lineTo(ox + 3.4f, y0 + 6.5f);
    p1.lineTo(ox + 0.8f, y0 + 6.5f); p1.closeSubPath();
    g.strokePath(p1, juce::PathStrokeType(1.42f));

    // Z (x0+104 .. x0+131)
    const float zx = x0 + 104.0f;
    g.fillRect(zx, y0, 27.0f, 5.6f);
    g.fillRect(zx, y0 + h - 5.6f, 27.0f, 5.6f);
    juce::Path zp;
    zp.startNewSubPath(zx + 18.8f, y0 + 4.4f); zp.lineTo(zx + 27.0f, y0 + 4.4f);
    zp.lineTo(zx + 8.2f, y0 + h - 4.4f); zp.lineTo(zx, y0 + h - 4.4f); zp.closeSubPath();
    g.fillPath(zp);
    drawStripes(zx, 27.0f);
}

void Tx81zFaceplate::drawPowerPlunger(juce::Graphics& g, juce::Rectangle<float> r) const {
    g.setColour(juce::Colour(0xff050607));
    g.fillRoundedRectangle(r.expanded(2.5f), 2.0f);
    const float inset = powerOn_ ? 2.0f : 0.0f;
    const auto cap = r.reduced(inset);
    juce::ColourGradient cg(juce::Colour(powerOn_ ? 0xff22252a : 0xff2c3037), cap.getX(), cap.getY(),
                            juce::Colour(powerOn_ ? 0xff111316 : 0xff181a1f), cap.getX(), cap.getBottom(), false);
    g.setGradientFill(cg);
    g.fillRoundedRectangle(cap, 1.5f);
    g.setColour(juce::Colours::white.withAlpha(powerOn_ ? 0.12f : 0.22f));
    g.drawLine(cap.getX() + 1.0f, cap.getY() + 0.8f, cap.getRight() - 1.0f, cap.getY() + 0.8f, 1.0f);
    g.setColour(juce::Colours::black.withAlpha(0.75f));
    g.drawRoundedRectangle(cap, 1.5f, 1.0f);
    // Subtle inner concave dish.
    g.setColour(juce::Colours::black.withAlpha(0.28f));
    g.drawRoundedRectangle(cap.reduced(5.0f), 1.5f, 1.0f);
}

void Tx81zFaceplate::drawPhonesJack(juce::Graphics& g, float cx, float cy, float r) const {
    g.setColour(juce::Colours::black.withAlpha(0.8f));
    g.fillEllipse(cx - r - 2.0f, cy - r - 1.0f, (r + 2.0f) * 2.0f, (r + 2.0f) * 2.0f);
    juce::ColourGradient ring(juce::Colour(0xffd2d6dc), cx - r * 0.6f, cy - r * 0.6f,
                              juce::Colour(0xff4a4f57), cx + r * 0.7f, cy + r * 0.7f, false);
    ring.addColour(0.5, juce::Colour(0xff8e949d));
    g.setGradientFill(ring);
    g.fillEllipse(cx - r, cy - r, r * 2.0f, r * 2.0f);
    g.setColour(juce::Colour(0xff1e2024));
    g.fillEllipse(cx - r * 0.74f, cy - r * 0.74f, r * 1.48f, r * 1.48f);
    g.setColour(juce::Colour(0xff040506));
    g.fillEllipse(cx - r * 0.56f, cy - r * 0.56f, r * 1.12f, r * 1.12f);
    g.setColour(juce::Colours::white.withAlpha(0.40f));
    g.drawEllipse(cx - r * 0.76f, cy - r * 0.76f, r * 1.52f, r * 1.52f, 0.85f);
    g.setColour(juce::Colours::white.withAlpha(0.18f));
    g.drawEllipse(cx - r * 0.56f, cy - r * 0.56f, r * 1.12f, r * 1.12f, 0.65f);
}

void Tx81zFaceplate::drawLcd(juce::Graphics& g, juce::Rectangle<float> glass) const {
    // Deep recessed bezel around the 16x2 HD44780 module.
    g.setColour(juce::Colour(0xff040504));
    g.fillRoundedRectangle(glass.expanded(4.5f), 2.5f);
    g.setColour(juce::Colour(0xff2c3028));
    g.drawRoundedRectangle(glass.expanded(4.5f), 2.5f, 1.0f);

    if (!powerOn_) {
        g.setColour(juce::Colour(0xff252b18));
        g.fillRect(glass);
        return;
    }

    // Authentic positive-mode yellow-green LED-backlit LCD glass.
    juce::ColourGradient lg(juce::Colour(0xffced85c), glass.getX(), glass.getY(),
                            juce::Colour(0xffb4c149), glass.getX(), glass.getBottom(), false);
    lg.addColour(0.5, juce::Colour(0xffc6d153));
    g.setGradientFill(lg);
    g.fillRect(glass);

    // Subtle inner shadow under top & left bezel lip.
    juce::ColourGradient topSh(juce::Colours::black.withAlpha(0.32f), glass.getX(), glass.getY(),
                               juce::Colours::transparentBlack, glass.getX(), glass.getY() + 6.0f, false);
    g.setGradientFill(topSh);
    g.fillRect(glass.withHeight(6.0f));
    g.setColour(juce::Colours::black.withAlpha(0.22f));
    g.fillRect(glass.withWidth(3.0f));
    // Crisp recessed dark-olive inner glass rim along bottom & right.
    g.setColour(juce::Colour(0xff7d8a2c).withAlpha(0.65f));
    g.drawLine(glass.getX(), glass.getBottom() - 0.8f, glass.getRight(), glass.getBottom() - 0.8f, 1.4f);
    g.drawLine(glass.getRight() - 0.8f, glass.getY(), glass.getRight() - 0.8f, glass.getBottom(), 1.4f);

    if (!lcd_.displayOn)
        return;

    // 16 x 2 HD44780 5x8 pixel matrix (never hardcoded /40).
    const juce::Rectangle<float> active = glass.reduced(10.0f, 8.0f);
    const float cellW = active.getWidth() / static_cast<float>(HD44780::COLS);
    const float cellH = active.getHeight() / static_cast<float>(HD44780::ROWS);
    const float dotPitchX = (cellW - 2.0f) / 5.0f;
    const float dotPitchY = (cellH - 3.6f) / 8.0f;
    const float dotW = std::max(1.0f, dotPitchX - 0.45f);
    const float dotH = std::max(1.0f, dotPitchY - 0.45f);
    const juce::Colour inkOn(0xff13180a);
    const juce::Colour inkOff(0x161a2208);

    for (int row = 0; row < HD44780::ROWS; ++row) {
        const auto& line = (row == 0) ? lcd_.line0 : lcd_.line1;
        for (int col = 0; col < HD44780::COLS; ++col) {
            const float cx = active.getX() + static_cast<float>(col) * cellW + 1.0f;
            const float cy = active.getY() + static_cast<float>(row) * cellH + 1.8f;
            const auto glyph = HD44780::getGlyph(line[static_cast<size_t>(col)], lcd_.cgram);
            for (int py = 0; py < 8; ++py) {
                const uint8_t bits = glyph[static_cast<size_t>(py)];
                for (int px = 0; px < 5; ++px) {
                    const bool on = ((bits >> (4 - px)) & 1u) != 0
                        || (lcd_.cursorOn && row == lcd_.cursorRow && col == lcd_.cursorCol && py == 7);
                    g.setColour(on ? inkOn : inkOff);
                    g.fillRect(cx + static_cast<float>(px) * dotPitchX,
                               cy + static_cast<float>(py) * dotPitchY,
                               dotW, dotH);
                }
            }
        }
    }
}

void Tx81zFaceplate::drawArrowGlyph(juce::Graphics& g, juce::Rectangle<float> r, int dir) const {
    // Hollow outline notched arrow matching real TX81Z PARAMETER / MASTER VOLUME buttons.
    const float cx = r.getCentreX();
    const float cy = r.getCentreY();
    const float d = static_cast<float>(dir);
    juce::Path p;
    p.startNewSubPath(cx + d * 12.0f, cy);
    p.lineTo(cx - d * 9.0f, cy - 11.0f);
    p.lineTo(cx - d * 9.0f, cy - 6.0f);
    p.lineTo(cx - d * 12.0f, cy - 6.0f);
    p.lineTo(cx - d * 12.0f, cy + 6.0f);
    p.lineTo(cx - d * 9.0f, cy + 6.0f);
    p.lineTo(cx - d * 9.0f, cy + 11.0f);
    p.closeSubPath();
    g.setColour(juce::Colour(0xffebedf0));
    g.strokePath(p, juce::PathStrokeType(1.65f, juce::PathStrokeType::mitered, juce::PathStrokeType::square));
}

void Tx81zFaceplate::ensureFrameBuffer(int pw, int ph) {
    if (frame_.isValid() && frame_.getWidth() == pw && frame_.getHeight() == ph)
        return;
    frame_ = juce::Image(juce::Image::ARGB, pw, ph, true, juce::SoftwareImageType());
}

void Tx81zFaceplate::paint(juce::Graphics& g) {
    const float physScale = static_cast<float>(g.getInternalContext().getPhysicalPixelScaleFactor());
    const float compScale = static_cast<float>(getWidth()) / static_cast<float>(kLogicalW);
    const float totalScale = std::clamp(physScale * compScale, 0.5f, 3.0f);
    ensureChassisCache(totalScale);

    const int pw = chassisCache_.getWidth();
    const int ph = chassisCache_.getHeight();
    ensureFrameBuffer(pw, ph);
    const float sx = static_cast<float>(pw) / static_cast<float>(kLogicalW);
    const float sy = static_cast<float>(ph) / static_cast<float>(kLogicalH);

    // 1. Copy static chassis and draw dynamic recessed buttons & LCD base into software frame.
    {
        juce::Graphics fg(frame_);
        fg.drawImageAt(chassisCache_, 0, 0);
        fg.addTransform(juce::AffineTransform::scale(sx, sy));

        drawPowerPlunger(fg, kPowerRect);
        drawLcd(fg, kLcdGlass);

        for (size_t i = 0; i < buttons_.size(); ++i) {
            const auto& b = buttons_[i];
            const bool down = ((downMask_ | latchMask_) & (1u << i)) != 0;
            const bool hov = (static_cast<int>(i) == hoveredIdx_);
            const auto cap = b.rect.reduced(down ? 1.4f : 0.4f);
            juce::ColourGradient cg(juce::Colour(down ? 0xff16181c : (hov ? 0xff282b31 : 0xff202328)),
                                    cap.getX(), cap.getY(),
                                    juce::Colour(down ? 0xff0d0f12 : 0xff15171b),
                                    cap.getX(), cap.getBottom(), false);
            fg.setGradientFill(cg);
            fg.fillRoundedRectangle(cap, 1.4f);
            fg.setColour(juce::Colours::white.withAlpha(down ? 0.06f : 0.16f));
            fg.drawLine(cap.getX() + 1.0f, cap.getY() + 0.8f, cap.getRight() - 1.0f, cap.getY() + 0.8f, 0.9f);
            fg.setColour(juce::Colours::black.withAlpha(0.75f));
            fg.drawRoundedRectangle(cap, 1.4f, 0.9f);

            if (b.hasLed) {
                const bool lit = powerOn_ && ((ledMask_ & (1u << b.ledBit)) != 0);
                const juce::Rectangle<float> slit(cap.getCentreX() - 9.0f, cap.getY() + 4.5f, 18.0f, 3.6f);
                fg.setColour(lit ? juce::Colour(0xffff3a22) : juce::Colour(0xff2c1210));
                fg.fillRoundedRectangle(slit, 1.0f);
            }
        }
    }

    // 2. Render emissive layer (LCD backlight + lit red LEDs) into reusable bloom buffer.
    if (powerOn_) {
        auto& em = bloom_.prepareEmissive(pw, ph);
        {
            juce::Graphics eg(em);
            eg.addTransform(juce::AffineTransform::scale(sx * bloom_.scaleX(), sy * bloom_.scaleY()));
            eg.setColour(juce::Colour(0x88b8d038));
            eg.fillRoundedRectangle(kLcdGlass.expanded(1.5f), 2.0f);
            for (const auto& b : buttons_) {
                if (!b.hasLed || (ledMask_ & (1u << b.ledBit)) == 0)
                    continue;
                const juce::Rectangle<float> slit(b.rect.getCentreX() - 10.0f, b.rect.getY() + 4.0f, 20.0f, 4.5f);
                eg.setColour(juce::Colour(0xffff2e14));
                eg.fillRoundedRectangle(slit, 1.5f);
            }
        }
        bloom_.compositeAdditive(frame_, 0.65f);
    }

    // 3. Draw crisp LED cores, button silkscreen, and arrow glyphs AFTER bloom so glyphs stay razor sharp.
    {
        juce::Graphics fg(frame_);
        fg.addTransform(juce::AffineTransform::scale(sx, sy));
        auto& fonts = Tx81zFonts::instance();
        for (size_t i = 0; i < buttons_.size(); ++i) {
            const auto& b = buttons_[i];
            const bool down = ((downMask_ | latchMask_) & (1u << i)) != 0;
            const auto cap = b.rect.translated(0.0f, down ? 0.9f : 0.0f);
            if (b.hasLed && powerOn_ && (ledMask_ & (1u << b.ledBit)) != 0) {
                const juce::Rectangle<float> slit(cap.getCentreX() - 8.5f, cap.getY() + 4.8f, 17.0f, 3.0f);
                fg.setColour(juce::Colour(0xffff5232));
                fg.fillRoundedRectangle(slit, 0.9f);
                // Bright encapsulated GaAsP inner filament core.
                fg.setColour(juce::Colour(0xffffc8a0).withAlpha(0.88f));
                fg.fillRoundedRectangle(cap.getCentreX() - 5.2f, cap.getY() + 5.6f, 10.4f, 1.35f, 0.6f);
            }
            if (b.arrowDir != 0) {
                drawArrowGlyph(fg, cap, b.arrowDir);
                continue;
            }
            fg.setColour(juce::Colour(0xffe9ebef));
            const bool twoLine = (b.line2 != nullptr && b.line2[0] != '\0');
            if (twoLine) {
                fg.setFont(fonts.condensedBold(10.5f));
                fg.drawText(b.line1, cap.withY(cap.getY() + 14.0f).withHeight(12.0f), juce::Justification::centred);
                fg.drawText(b.line2, cap.withY(cap.getY() + 25.5f).withHeight(12.0f), juce::Justification::centred);
                continue;
            }
            fg.setFont(fonts.condensedBold(11.5f));
            fg.drawText(b.line1, cap.withY(cap.getY() + 19.0f).withHeight(14.0f), juce::Justification::centred);
        }
        // Subtle specular sheen on LCD glass corner after bloom.
        if (powerOn_) {
            drawLcd(fg, kLcdGlass);
            juce::ColourGradient sheen(juce::Colours::white.withAlpha(0.10f), kLcdGlass.getX(), kLcdGlass.getY(),
                                       juce::Colours::transparentWhite, kLcdGlass.getX(), kLcdGlass.getCentreY(), false);
            fg.setGradientFill(sheen);
            fg.fillRect(kLcdGlass.withHeight(kLcdGlass.getHeight() * 0.48f));
        }
    }

    g.drawImage(frame_, getLocalBounds().toFloat());
}

int Tx81zFaceplate::hitTestButton(juce::Point<float> p) const {
    const float lx = p.x * (static_cast<float>(kLogicalW) / static_cast<float>(std::max(1, getWidth())));
    const float ly = p.y * (static_cast<float>(kLogicalH) / static_cast<float>(std::max(1, getHeight())));
    for (size_t i = 0; i < buttons_.size(); ++i) {
        if (buttons_[i].rect.contains(lx, ly))
            return static_cast<int>(i);
    }
    return -1;
}

void Tx81zFaceplate::mouseMove(const juce::MouseEvent& e) {
    const int idx = hitTestButton(e.position);
    if (idx != hoveredIdx_) {
        hoveredIdx_ = idx;
        repaint();
        if (cb_.onHoverText) {
            if (idx >= 0) {
                const auto& b = buttons_[static_cast<size_t>(idx)];
                juce::String name = (juce::String(b.line1) + " " + juce::String(b.line2)).trim();
                if (name.isEmpty()) {
                    if (b.sw == PanelSwitch::ParamLeft) name = "PARAMETER <";
                    if (b.sw == PanelSwitch::ParamRight) name = "PARAMETER >";
                    if (b.sw == PanelSwitch::MasterVolLeft) name = "MASTER VOLUME <";
                    if (b.sw == PanelSwitch::MasterVolRight) name = "MASTER VOLUME >";
                }
                cb_.onHoverText("TX81Z: " + name + " (right-click to latch)");
                return;
            }
            cb_.onHoverText({});
        }
    }
}

void Tx81zFaceplate::mouseExit(const juce::MouseEvent&) {
    if (hoveredIdx_ >= 0) {
        hoveredIdx_ = -1;
        repaint();
    }
    if (cb_.onHoverText)
        cb_.onHoverText({});
}

void Tx81zFaceplate::mouseDown(const juce::MouseEvent& e) {
    const float lx = e.position.x * (static_cast<float>(kLogicalW) / static_cast<float>(std::max(1, getWidth())));
    const float ly = e.position.y * (static_cast<float>(kLogicalH) / static_cast<float>(std::max(1, getHeight())));
    if (!e.mods.isPopupMenu() && !e.mods.isAltDown() && !e.mods.isRightButtonDown() && !e.mods.isMiddleButtonDown()) {
        if (kPowerRect.contains(lx, ly)) {
            if (cb_.onPowerToggle)
                cb_.onPowerToggle();
            return;
        }
        if (kTrayTab.expanded(4.0f, 4.0f).contains(lx, ly)) {
            if (cb_.onTrayClicked)
                cb_.onTrayClicked();
            return;
        }
    }
    const int idx = hitTestButton(e.position);
    if (idx < 0)
        return;
    const uint32_t bit = 1u << static_cast<uint32_t>(idx);
    if (e.mods.isPopupMenu()) {
        const bool next = (latchMask_ & bit) == 0;
        if (next) latchMask_ |= bit;
        if (!next) latchMask_ &= ~bit;
        if (cb_.onSwitchChanged)
            cb_.onSwitchChanged(buttons_[static_cast<size_t>(idx)].sw, next);
        repaint();
        return;
    }
    if (e.mods.isRightButtonDown() || e.mods.isMiddleButtonDown())
        return;
    pressedIdx_ = idx;
    downMask_ |= bit;
    if (cb_.onSwitchChanged)
        cb_.onSwitchChanged(buttons_[static_cast<size_t>(idx)].sw, true);
    repaint();
}

void Tx81zFaceplate::mouseUp(const juce::MouseEvent& e) {
    if (e.mods.isRightButtonDown() && !e.mods.isLeftButtonDown())
        return;
    if (pressedIdx_ < 0)
        return;
    const uint32_t bit = 1u << static_cast<uint32_t>(pressedIdx_);
    downMask_ &= ~bit;
    if ((latchMask_ & bit) == 0 && cb_.onSwitchChanged)
        cb_.onSwitchChanged(buttons_[static_cast<size_t>(pressedIdx_)].sw, false);
    pressedIdx_ = -1;
    repaint();
}

} // namespace tx81z
