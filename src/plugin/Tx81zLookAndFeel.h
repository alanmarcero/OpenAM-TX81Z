// SPDX-License-Identifier: MPL-2.0
#pragma once

#include "Tx81zFonts.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <algorithm>
#include <cmath>

namespace tx81z {

// Unified matte machined studio-rack LookAndFeel (eliminates stock JUCE outlines & cyan thumbs).
class Tx81zLookAndFeel final : public juce::LookAndFeel_V4 {
public:
    Tx81zLookAndFeel() {
        setColour(juce::PopupMenu::backgroundColourId, juce::Colour(0xff14161a));
        setColour(juce::PopupMenu::textColourId, juce::Colour(0xffeceef2));
        setColour(juce::PopupMenu::highlightedBackgroundColourId, juce::Colour(0xffb73235));
        setColour(juce::PopupMenu::highlightedTextColourId, juce::Colours::white);
        setColour(juce::ComboBox::backgroundColourId, juce::Colour(0xff1a1c21));
        setColour(juce::ComboBox::textColourId, juce::Colour(0xffe8eaee));
        setColour(juce::ComboBox::outlineColourId, juce::Colour(0xff2e323b));
        setColour(juce::ComboBox::arrowColourId, juce::Colour(0xff9aa2b0));
        setColour(juce::Label::outlineWhenEditingColourId, juce::Colour(0xffb73235));
    }

    juce::Font getTextButtonFont(juce::TextButton&, int buttonHeight) override {
        const float h = std::clamp(static_cast<float>(buttonHeight) * 0.48f, 9.5f, 11.8f);
        return Tx81zFonts::instance().semiCondBold(h).withExtraKerningFactor(0.03f);
    }

    juce::Font getComboBoxFont(juce::ComboBox&) override {
        return Tx81zFonts::instance().semiCondBold(11.0f);
    }

    juce::Font getPopupMenuFont() override {
        return Tx81zFonts::instance().semiCondBold(12.5f);
    }

    void drawButtonBackground(juce::Graphics& g, juce::Button& button,
                              const juce::Colour& backgroundColour,
                              bool isHighlighted, bool isDown) override {
        const auto r = button.getLocalBounds().toFloat().reduced(0.5f);
        juce::Colour base = backgroundColour;
        if (!button.isEnabled()) base = base.withAlpha(0.45f);
        if (isHighlighted && button.isEnabled()) base = base.brighter(0.14f);
        if (isDown && button.isEnabled()) base = base.darker(0.18f);

        juce::ColourGradient grad(base.brighter(0.08f), r.getX(), r.getY(),
                                  base.darker(0.12f), r.getX(), r.getBottom(), false);
        g.setGradientFill(grad);
        g.fillRoundedRectangle(r, 2.5f);

        // Subtle machined top edge sheen and crisp hairline border (no harsh white stroke).
        g.setColour(juce::Colours::white.withAlpha(isDown ? 0.03f : 0.10f));
        g.drawHorizontalLine(static_cast<int>(r.getY() + 1.0f), r.getX() + 1.5f, r.getRight() - 1.5f);
        const bool isAccent = base.getSaturation() > 0.35f;
        g.setColour(isAccent ? base.brighter(0.32f).withAlpha(0.65f) : juce::Colour(0xff30343d));
        g.drawRoundedRectangle(r, 2.5f, 0.9f);
    }

    void drawButtonText(juce::Graphics& g, juce::TextButton& button, bool, bool isDown) override {
        auto font = getTextButtonFont(button, button.getHeight());
        g.setFont(font);
        const auto col = button.findColour(button.getToggleState()
                                           ? juce::TextButton::textColourOnId
                                           : juce::TextButton::textColourOffId);
        g.setColour(col.withMultipliedAlpha(button.isEnabled() ? 1.0f : 0.56f));
        const auto box = button.getLocalBounds().reduced(2, 0).translated(0, isDown ? 1 : 0);
        g.drawFittedText(button.getButtonText(), box, juce::Justification::centred, 1, 0.78f);
    }

    void drawLinearSlider(juce::Graphics& g, int x, int y, int width, int height,
                          float sliderPos, float, float,
                          const juce::Slider::SliderStyle, juce::Slider& slider) override {
        const float cy = static_cast<float>(y) + static_cast<float>(height) * 0.5f;
        const float trackH = 3.6f;
        const float tx = static_cast<float>(x) + 4.0f;
        const float tw = std::max(8.0f, static_cast<float>(width) - 8.0f);
        const juce::Rectangle<float> track(tx, cy - trackH * 0.5f, tw, trackH);

        g.setColour(juce::Colour(0xff08090b));
        g.fillRoundedRectangle(track.expanded(0.0f, 0.6f), 2.0f);
        g.setColour(juce::Colour(0xff23262d));
        g.drawRoundedRectangle(track, 1.8f, 0.8f);

        const float fillW = std::clamp(sliderPos - tx, 0.0f, tw);
        g.setColour(juce::Colour(0xffc0393b));
        g.fillRoundedRectangle(track.withWidth(fillW), 1.8f);

        // Slim vertical machined steel thumb cap (replaces JUCE cyan dot).
        const float thumbW = 6.5f;
        const float thumbH = std::min(13.0f, static_cast<float>(height) - 2.0f);
        const juce::Rectangle<float> thumb(std::clamp(sliderPos, tx, tx + tw) - thumbW * 0.5f,
                                           cy - thumbH * 0.5f, thumbW, thumbH);
        const bool hov = slider.isMouseOverOrDragging();
        juce::ColourGradient tg(juce::Colour(hov ? 0xfff5f6f8 : 0xffdcdfe4), thumb.getX(), thumb.getY(),
                                juce::Colour(hov ? 0xffa8aeb8 : 0xff8c929c), thumb.getX(), thumb.getBottom(), false);
        g.setGradientFill(tg);
        g.fillRoundedRectangle(thumb, 1.6f);
        g.setColour(juce::Colours::black.withAlpha(0.75f));
        g.drawRoundedRectangle(thumb, 1.6f, 0.8f);
    }

    void drawComboBox(juce::Graphics& g, int width, int height, bool,
                      int, int, int, int, juce::ComboBox& box) override {
        const juce::Rectangle<float> r(0.5f, 0.5f, static_cast<float>(width) - 1.0f, static_cast<float>(height) - 1.0f);
        g.setColour(juce::Colour(0xff1a1c21));
        g.fillRoundedRectangle(r, 2.5f);
        g.setColour(juce::Colour(0xff30343d));
        g.drawRoundedRectangle(r, 2.5f, 0.9f);
        const float ax = static_cast<float>(width) - 12.0f;
        const float ay = static_cast<float>(height) * 0.5f - 1.5f;
        juce::Path p;
        p.startNewSubPath(ax - 3.2f, ay);
        p.lineTo(ax, ay + 3.4f);
        p.lineTo(ax + 3.2f, ay);
        g.setColour(box.findColour(juce::ComboBox::arrowColourId));
        g.strokePath(p, juce::PathStrokeType(1.35f));
    }

    void positionComboBoxText(juce::ComboBox& box, juce::Label& label) override {
        label.setBounds(5, 1, box.getWidth() - 18, box.getHeight() - 2);
        label.setFont(getComboBoxFont(box));
    }
};

} // namespace tx81z
