// SPDX-License-Identifier: MPL-2.0
#pragma once

#include "BloomPass.h"
#include "../Tx81zFonts.h"
#include "../../hw/HD44780.h"
#include "../../hw/TX81ZBoard.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <functional>

namespace tx81z {

// Factory-fresh 1987 Yamaha TX81Z 1U faceplate (1440 x 136 logical px = 3 px/mm).
class Tx81zFaceplate final : public juce::Component {
public:
    static constexpr int kLogicalW = 1440;
    static constexpr int kLogicalH = 136;

    struct Callbacks {
        std::function<void(PanelSwitch, bool down)> onSwitchChanged;
        std::function<void()> onPowerToggle;
        std::function<void()> onTrayClicked;
        std::function<void(const juce::String&)> onHoverText;
    };

    explicit Tx81zFaceplate(Callbacks cb);

    void setState(const HD44780::Snapshot& lcd, uint8_t ledMask, bool powerOn = true);
    void clearLatchedSwitches();
    bool isSoftwareBacked() const noexcept { return chassisCache_.isValid() && chassisCache_.getPixelData() != nullptr; }

    void paint(juce::Graphics& g) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;

private:
    struct ButtonDef {
        PanelSwitch sw;
        juce::Rectangle<float> rect;
        bool hasLed;
        int ledBit; // index into ledMask: 0=UTIL, 1=EDIT, 2=PLAY, 3=CURSOR
        const char* line1;
        const char* line2;
        const char* sub1;
        const char* sub2;
        int arrowDir; // -1=left, +1=right, 0=none
    };

    void ensureChassisCache(float scale);
    void ensureFrameBuffer(int pw, int ph);
    void drawBrandWordmark(juce::Graphics& g, juce::Rectangle<float> box) const;
    void drawPowerPlunger(juce::Graphics& g, juce::Rectangle<float> box) const;
    void drawPhonesJack(juce::Graphics& g, float cx, float cy, float r) const;
    void drawRackEar(juce::Graphics& g, bool left) const;
    void drawLcd(juce::Graphics& g, juce::Rectangle<float> glass) const;
    void drawArrowGlyph(juce::Graphics& g, juce::Rectangle<float> r, int dir) const;
    int hitTestButton(juce::Point<float> p) const;

    Callbacks cb_;
    std::array<ButtonDef, 11> buttons_;
    HD44780::Snapshot lcd_;
    uint8_t ledMask_ = 0x04;
    bool powerOn_ = true;
    uint32_t downMask_ = 0;
    uint32_t latchMask_ = 0;
    int pressedIdx_ = -1;
    int hoveredIdx_ = -1;

    float cachedScale_ = 0.0f;
    juce::Image chassisCache_;
    juce::Image frame_;
    BloomPass bloom_;
};

} // namespace tx81z
