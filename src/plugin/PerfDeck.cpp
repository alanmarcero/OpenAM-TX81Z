// SPDX-License-Identifier: MPL-2.0
#include "PerfDeck.h"

#include <algorithm>
#include <cmath>

namespace tx81z {

PerfDeck::PerfDeck(Callbacks cb) : cb_(std::move(cb)) {
    setOpaque(true);
    setWantsKeyboardFocus(false);
}

bool PerfDeck::isBlack(int note) {
    const int m = ((note % 12) + 12) % 12;
    return m == 1 || m == 3 || m == 6 || m == 8 || m == 10;
}

bool PerfDeck::isNoteHeld(int note) const noexcept {
    if (note < 0 || note > 127)
        return false;
    if (note < 64)
        return ((heldLo_ >> note) & 1ull) != 0;
    return ((heldHi_ >> (note - 64)) & 1ull) != 0;
}

void PerfDeck::setTelemetry(int pitchBend14, int modWheel7, uint64_t heldLo, uint64_t heldHi) {
    const int p = (dragMode_ == DragMode::Pitch) ? pitch14_ : std::clamp(pitchBend14, 0, 16383);
    const int m = (dragMode_ == DragMode::Mod) ? mod7_ : std::clamp(modWheel7, 0, 127);
    if (p == pitch14_ && m == mod7_ && heldLo == heldLo_ && heldHi == heldHi_)
        return;
    pitch14_ = p;
    mod7_ = m;
    heldLo_ = heldLo;
    heldHi_ = heldHi;
    repaint();
}

void PerfDeck::releaseAllInputs() {
    if (mouseNote_ >= 0) {
        if (cb_.onNote) cb_.onNote(mouseNote_, false, 0);
        mouseNote_ = -1;
    }
    if (pitch14_ != 8192) {
        pitch14_ = 8192;
        if (cb_.onPitchBend) cb_.onPitchBend(8192);
    }
    if (cb_.onAftertouch)
        cb_.onAftertouch(0);
    dragMode_ = DragMode::None;
    repaint();
}

void PerfDeck::resized() {
    const float w = static_cast<float>(getWidth());
    const float h = static_cast<float>(getHeight());
    const float ww = 30.0f;
    const float wh = h - 42.0f;
    const float wy = 16.0f;
    pitchRect_ = {38.0f, wy, ww, wh};
    modRect_ = {96.0f, wy, ww, wh};
    keybedRect_ = {static_cast<float>(kCheekW), 10.0f, w - static_cast<float>(kCheekW) - 18.0f, h - 18.0f};
}

juce::Rectangle<float> PerfDeck::whiteKeyRect(int whiteIdx) const {
    const float kw = keybedRect_.getWidth() / static_cast<float>(kNumWhite);
    return {keybedRect_.getX() + static_cast<float>(whiteIdx) * kw, keybedRect_.getY(), kw, keybedRect_.getHeight()};
}

juce::Rectangle<float> PerfDeck::blackKeyRect(int note) const {
    int whiteBefore = 0;
    for (int n = kFirstNote; n < note; ++n) {
        if (!isBlack(n))
            ++whiteBefore;
    }
    const float ww = keybedRect_.getWidth() / static_cast<float>(kNumWhite);
    const float bw = ww * 0.60f;
    const float bh = keybedRect_.getHeight() * 0.61f;
    const float shift = kShift[static_cast<size_t>(((note % 12) + 12) % 12)] * ww;
    const float cx = keybedRect_.getX() + static_cast<float>(whiteBefore) * ww + shift;
    return {cx - bw * 0.5f, keybedRect_.getY(), bw, bh};
}

int PerfDeck::hitTestKey(juce::Point<float> p) const {
    if (!keybedRect_.contains(p))
        return -1;
    // Black keys first.
    for (int n = kFirstNote; n <= kLastNote; ++n) {
        if (isBlack(n) && blackKeyRect(n).contains(p))
            return n;
    }
    int wi = 0;
    for (int n = kFirstNote; n <= kLastNote; ++n) {
        if (isBlack(n))
            continue;
        if (whiteKeyRect(wi).contains(p))
            return n;
        ++wi;
    }
    return -1;
}

int PerfDeck::velocityForY(float y, bool black) const {
    const float top = keybedRect_.getY();
    const float span = keybedRect_.getHeight() * (black ? 0.61f : 1.0f);
    const float t = std::clamp((y - top) / std::max(1.0f, span), 0.15f, 1.0f);
    return std::clamp(static_cast<int>(std::lround(42.0f + t * 85.0f)), 24, 127);
}

void PerfDeck::drawWheel(juce::Graphics& g, juce::Rectangle<float> r, float norm01, const char* label, bool isPitch) const {
    // Deep recessed slot bezel matching DX11 wheel well.
    g.setColour(juce::Colour(0xff050607));
    g.fillRoundedRectangle(r.expanded(6.0f, 5.0f), 4.0f);
    g.setColour(juce::Colours::white.withAlpha(0.11f));
    g.drawRoundedRectangle(r.expanded(6.0f, 5.0f), 4.0f, 1.0f);

    // Cylindrical rubber/knurled wheel shading (top lit, bottom dark, slight center crown).
    juce::ColourGradient cyl(juce::Colour(0xff141619), r.getX(), r.getY(),
                             juce::Colour(0xff0d0e11), r.getX(), r.getBottom(), false);
    cyl.addColour(0.28, juce::Colour(0xff34373e));
    cyl.addColour(0.50, juce::Colour(0xff26292f));
    cyl.addColour(0.75, juce::Colour(0xff16181c));
    g.setGradientFill(cyl);
    g.fillRoundedRectangle(r, 2.5f);

    // Horizontal traction ribs scrolling vertically with wheel angle.
    const float offset = (0.5f - norm01) * (r.getHeight() * 0.52f);
    g.saveState();
    g.reduceClipRegion(r.reduced(1.0f).toNearestInt());
    for (int i = -14; i <= 14; ++i) {
        const float ry = r.getCentreY() + offset + static_cast<float>(i) * 5.2f;
        if (ry < r.getY() - 2.0f || ry > r.getBottom() + 2.0f)
            continue;
        const float dist = std::fabs((ry - r.getCentreY()) / (r.getHeight() * 0.5f));
        const float shade = std::clamp(1.0f - dist * 0.75f, 0.15f, 1.0f);
        g.setColour(juce::Colours::black.withAlpha(0.55f * shade));
        g.fillRect(r.getX() + 1.0f, ry, r.getWidth() - 2.0f, 1.6f);
        g.setColour(juce::Colours::white.withAlpha(0.09f * shade));
        g.fillRect(r.getX() + 1.0f, ry + 1.6f, r.getWidth() - 2.0f, 0.9f);
    }

    // Concave thumb-notch recess & bright index bar + subtle crown specular sheen.
    const float thumbY = r.getBottom() - 10.0f - norm01 * (r.getHeight() - 20.0f);
    const juce::Rectangle<float> notch(r.getX() + 1.5f, thumbY - 4.0f, r.getWidth() - 3.0f, 8.0f);
    g.setColour(juce::Colours::black.withAlpha(0.55f));
    g.fillRect(notch.expanded(0.0f, 2.0f));
    g.setColour(juce::Colour(0xff0b0c0e));
    g.fillRect(notch);
    g.setColour(isPitch ? juce::Colour(0xfff2f4f7) : juce::Colour(0xffe04a3d));
    g.fillRect(r.getX() + 3.0f, thumbY - 1.1f, r.getWidth() - 6.0f, 2.2f);
    // Subtle vertical crown specular gradient across curved cylinder width.
    juce::ColourGradient crown(juce::Colours::transparentWhite, r.getX(), 0.0f,
                               juce::Colours::transparentWhite, r.getRight(), 0.0f, false);
    crown.addColour(0.32, juce::Colours::white.withAlpha(0.08f));
    crown.addColour(0.50, juce::Colours::white.withAlpha(0.04f));
    g.setGradientFill(crown);
    g.fillRect(r);
    g.restoreState();

    // Side shadow along well walls & center-detent tick on pitch wheel.
    g.setColour(juce::Colours::black.withAlpha(0.65f));
    g.drawRoundedRectangle(r, 2.5f, 1.2f);
    if (isPitch) {
        g.setColour(juce::Colours::white.withAlpha(0.45f));
        g.fillRect(r.getX() - 10.0f, r.getCentreY() - 0.8f, 3.5f, 1.6f);
        g.fillRect(r.getRight() + 6.5f, r.getCentreY() - 0.8f, 3.5f, 1.6f);
    }

    auto& fonts = Tx81zFonts::instance();
    g.setColour(juce::Colour(0xffd0d4dc));
    g.setFont(fonts.semiCondBold(9.5f).withExtraKerningFactor(0.05f));
    g.drawText(label, static_cast<int>(r.getX() - 24.0f), static_cast<int>(r.getBottom() + 7.0f),
               static_cast<int>(r.getWidth() + 48.0f), 14, juce::Justification::centred, false);
}

void PerfDeck::paint(juce::Graphics& g) {
    const auto full = getLocalBounds().toFloat();
    // Matte-black DX11-inspired cheek & keybed tray.
    juce::ColourGradient bg(juce::Colour(0xff191b1f), 0.0f, 0.0f,
                            juce::Colour(0xff0c0d10), 0.0f, full.getHeight(), false);
    g.setGradientFill(bg);
    g.fillRect(full);
    g.setColour(juce::Colours::white.withAlpha(0.08f));
    g.fillRect(0.0f, 0.0f, full.getWidth(), 1.0f);
    g.setColour(juce::Colours::black);
    g.fillRect(0.0f, full.getBottom() - 2.0f, full.getWidth(), 2.0f);

    // Subtle divider between wheel cheek and keybed.
    g.setColour(juce::Colours::black.withAlpha(0.85f));
    g.fillRect(static_cast<float>(kCheekW) - 3.0f, 0.0f, 3.0f, full.getHeight());

    drawWheel(g, pitchRect_, static_cast<float>(pitch14_) / 16383.0f, "PITCH", true);
    drawWheel(g, modRect_, static_cast<float>(mod7_) / 127.0f, "MODULATION", false);

    // Recessed keybed bed & classic DX11 dark crimson felt dust strip.
    g.setColour(juce::Colour(0xff050607));
    g.fillRoundedRectangle(keybedRect_.expanded(3.0f, 4.0f), 2.5f);

    // White keys (29).
    auto& fonts = Tx81zFonts::instance();
    int wi = 0;
    for (int n = kFirstNote; n <= kLastNote; ++n) {
        if (isBlack(n))
            continue;
        const auto kr = whiteKeyRect(wi).reduced(0.65f, 0.0f);
        const bool held = isNoteHeld(n) || (n == mouseNote_);
        juce::ColourGradient wg(juce::Colour(held ? 0xffd2d9c2 : 0xfff3f2ee), kr.getX(), kr.getY(),
                                juce::Colour(held ? 0xffb7c49a : 0xffdcdbd4), kr.getX(), kr.getBottom(), false);
        wg.addColour(0.06, juce::Colour(held ? 0xffc6cfad : 0xffeeede8));
        g.setGradientFill(wg);
        g.fillRoundedRectangle(kr, 2.0f);

        // Key-front lip & held-note accent bar tucked cleanly inside rounded corners.
        g.setColour(held ? juce::Colour(0xffc03838) : juce::Colour(0xffb5b3aa));
        g.fillRect(kr.getX() + 0.8f, kr.getBottom() - 3.6f, kr.getWidth() - 1.6f, 2.8f);
        g.setColour(juce::Colours::white.withAlpha(held ? 0.14f : 0.35f));
        g.drawHorizontalLine(static_cast<int>(kr.getBottom() - 3.8f), kr.getX() + 1.0f, kr.getRight() - 1.0f);
        g.setColour(juce::Colour(0xff23252a));
        g.drawRoundedRectangle(kr, 2.0f, 0.8f);

        if ((n % 12) == 0) {
            const int oct = (n / 12) - 1;
            g.setColour(juce::Colour(0xff6a6c70));
            g.setFont(fonts.mono(8.5f));
            g.drawText("C" + juce::String(oct), kr.withTrimmedBottom(6.0f).withTop(kr.getBottom() - 18.0f),
                       juce::Justification::centred);
        }
        ++wi;
    }

    // Black keys (20, drawn after white keys with directional drop shadows).
    for (int n = kFirstNote; n <= kLastNote; ++n) {
        if (!isBlack(n))
            continue;
        const auto kr = blackKeyRect(n);
        const bool held = isNoteHeld(n) || (n == mouseNote_);
        g.setColour(juce::Colours::black.withAlpha(held ? 0.25f : 0.44f));
        g.fillRoundedRectangle(kr.translated(held ? 1.0f : 2.0f, held ? 1.5f : 3.2f), 1.8f);

        juce::ColourGradient bk(juce::Colour(held ? 0xff222428 : 0xff2d3036), kr.getX(), kr.getY(),
                                juce::Colour(held ? 0xff0d0e11 : 0xff0c0d10), kr.getX(), kr.getBottom(), false);
        g.setGradientFill(bk);
        g.fillRoundedRectangle(kr, 1.8f);
        // Glossy top chamfer facet; held state adds refined crimson sheen + front edge rather than flat fill.
        const auto facet = kr.reduced(2.4f, 2.0f).withTrimmedBottom(held ? 4.0f : 6.5f);
        g.setColour(held ? juce::Colour(0x38e0483e) : juce::Colours::white.withAlpha(0.11f));
        g.fillRoundedRectangle(facet, 1.2f);
        g.setColour(juce::Colours::white.withAlpha(held ? 0.10f : 0.16f));
        g.drawVerticalLine(static_cast<int>(facet.getX() + 0.6f), facet.getY() + 1.5f, facet.getBottom() - 1.5f);
        if (held) {
            g.setColour(juce::Colour(0xffd94238));
            g.fillRect(kr.getX() + 1.5f, kr.getBottom() - 4.0f, kr.getWidth() - 3.0f, 3.0f);
            g.setColour(juce::Colour(0x88e85848));
            g.drawRoundedRectangle(kr.reduced(0.5f), 1.8f, 1.0f);
        }
        g.setColour(juce::Colours::black);
        g.drawRoundedRectangle(kr, 1.8f, 0.9f);
    }

    // Top crimson felt strip & overhead lip shadow across entire keybed.
    g.setColour(juce::Colour(0xff4a1618));
    g.fillRect(keybedRect_.getX(), keybedRect_.getY() - 2.5f, keybedRect_.getWidth(), 3.2f);
    juce::ColourGradient lip(juce::Colours::black.withAlpha(0.42f), keybedRect_.getX(), keybedRect_.getY(),
                             juce::Colours::transparentBlack, keybedRect_.getX(), keybedRect_.getY() + 8.0f, false);
    g.setGradientFill(lip);
    g.fillRect(keybedRect_.withHeight(8.0f));
}

void PerfDeck::mouseDown(const juce::MouseEvent& e) {
    if (e.mods.isPopupMenu() || e.mods.isAltDown() || e.mods.isRightButtonDown() || e.mods.isMiddleButtonDown())
        return;
    if (pitchRect_.expanded(8.0f).contains(e.position)) {
        dragMode_ = DragMode::Pitch;
        mouseDrag(e);
        return;
    }
    if (modRect_.expanded(8.0f).contains(e.position)) {
        dragMode_ = DragMode::Mod;
        mouseDrag(e);
        return;
    }
    const int note = hitTestKey(e.position);
    if (note >= 0) {
        dragMode_ = DragMode::Key;
        mouseNote_ = note;
        mouseNoteStartY_ = e.position.y;
        if (cb_.onNote)
            cb_.onNote(note, true, velocityForY(e.position.y, isBlack(note)));
        repaint();
    }
}

void PerfDeck::mouseDrag(const juce::MouseEvent& e) {
    if (dragMode_ == DragMode::Pitch) {
        const float t = std::clamp((pitchRect_.getBottom() - e.position.y) / std::max(1.0f, pitchRect_.getHeight()), 0.0f, 1.0f);
        const int v = static_cast<int>(std::lround(t * 16383.0f));
        if (v != pitch14_) {
            pitch14_ = v;
            if (cb_.onPitchBend) cb_.onPitchBend(pitch14_);
            repaint();
        }
        return;
    }
    if (dragMode_ == DragMode::Mod) {
        const float t = std::clamp((modRect_.getBottom() - e.position.y) / std::max(1.0f, modRect_.getHeight()), 0.0f, 1.0f);
        const int v = static_cast<int>(std::lround(t * 127.0f));
        if (v != mod7_) {
            mod7_ = v;
            if (cb_.onModWheel) cb_.onModWheel(mod7_);
            repaint();
        }
        return;
    }
    if (dragMode_ == DragMode::Key) {
        const int note = hitTestKey(e.position);
        if (note != mouseNote_) {
            if (mouseNote_ >= 0 && cb_.onNote)
                cb_.onNote(mouseNote_, false, 0);
            if (note < 0 && cb_.onAftertouch)
                cb_.onAftertouch(0);
            mouseNote_ = note;
            mouseNoteStartY_ = e.position.y;
            if (mouseNote_ >= 0 && cb_.onNote)
                cb_.onNote(mouseNote_, true, velocityForY(e.position.y, isBlack(mouseNote_)));
            repaint();
            return;
        }
        if (mouseNote_ >= 0 && cb_.onAftertouch) {
            const float push = std::clamp((e.position.y - mouseNoteStartY_) / 36.0f, 0.0f, 1.0f);
            cb_.onAftertouch(static_cast<int>(std::lround(push * 127.0f)));
        }
    }
}

void PerfDeck::mouseUp(const juce::MouseEvent& e) {
    if (e.mods.isRightButtonDown() && !e.mods.isLeftButtonDown())
        return;
    if (dragMode_ == DragMode::Pitch) {
        // Spring-return pitch wheel snaps back to center (8192).
        pitch14_ = 8192;
        if (cb_.onPitchBend) cb_.onPitchBend(8192);
        repaint();
    }
    if (dragMode_ == DragMode::Key && mouseNote_ >= 0) {
        if (cb_.onNote) cb_.onNote(mouseNote_, false, 0);
        if (cb_.onAftertouch) cb_.onAftertouch(0);
        mouseNote_ = -1;
        repaint();
    }
    dragMode_ = DragMode::None;
}

void PerfDeck::mouseDoubleClick(const juce::MouseEvent& e) {
    if (modRect_.expanded(8.0f).contains(e.position)) {
        mod7_ = 0;
        if (cb_.onModWheel) cb_.onModWheel(0);
        repaint();
    }
    if (pitchRect_.expanded(8.0f).contains(e.position)) {
        pitch14_ = 8192;
        if (cb_.onPitchBend) cb_.onPitchBend(8192);
        repaint();
    }
}

} // namespace tx81z
