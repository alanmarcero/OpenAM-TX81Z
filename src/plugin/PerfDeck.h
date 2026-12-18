// SPDX-License-Identifier: MPL-2.0
#pragma once

#include "Tx81zFonts.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <array>
#include <cstdint>
#include <functional>

namespace tx81z {

// DX11-inspired pitch/mod wheel bay + 49-key (MIDI 36-84) velocity + aftertouch keybed.
class PerfDeck final : public juce::Component {
public:
    static constexpr int kFirstNote = 36; // C2
    static constexpr int kLastNote = 84;  // C6
    static constexpr int kNumWhite = 29;
    static constexpr int kCheekW = 166;

    // Exact OpenAM-SP asymmetrical black-key optical offsets.
    static constexpr std::array<float, 12> kShift = {
        0.0f, -0.09f, 0.0f, 0.09f, 0.0f, 0.0f, -0.10f, 0.0f, 0.0f, 0.0f, 0.10f, 0.0f
    };

    struct Callbacks {
        std::function<void(int note, bool isOn, int vel)> onNote;
        std::function<void(int value14)> onPitchBend;
        std::function<void(int value7)> onModWheel;
        std::function<void(int value7)> onAftertouch;
    };

    explicit PerfDeck(Callbacks cb);

    void setTelemetry(int pitchBend14, int modWheel7, uint64_t heldLo, uint64_t heldHi);
    void releaseAllInputs();
    int pitchBend14() const noexcept { return pitch14_; }
    int modWheel7() const noexcept { return mod7_; }
    juce::Rectangle<float> pitchWheelRect() const noexcept { return pitchRect_; }
    juce::Rectangle<float> modWheelRect() const noexcept { return modRect_; }

    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseDoubleClick(const juce::MouseEvent& e) override;

private:
    static bool isBlack(int note);
    void drawWheel(juce::Graphics& g, juce::Rectangle<float> r, float norm01, const char* label, bool isPitch) const;
    juce::Rectangle<float> whiteKeyRect(int whiteIdx) const;
    juce::Rectangle<float> blackKeyRect(int note) const;
    int hitTestKey(juce::Point<float> p) const;
    int velocityForY(float y, bool black) const;
    bool isNoteHeld(int note) const noexcept;

    Callbacks cb_;
    int pitch14_ = 8192;
    int mod7_ = 0;
    uint64_t heldLo_ = 0;
    uint64_t heldHi_ = 0;

    enum class DragMode : uint8_t { None, Pitch, Mod, Key };
    DragMode dragMode_ = DragMode::None;
    int mouseNote_ = -1;
    float mouseNoteStartY_ = 0.0f;

    juce::Rectangle<float> pitchRect_;
    juce::Rectangle<float> modRect_;
    juce::Rectangle<float> keybedRect_;
};

} // namespace tx81z
