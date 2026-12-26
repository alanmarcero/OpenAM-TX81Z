// SPDX-License-Identifier: MPL-2.0
#pragma once

#include "Dt81zSpec.h"
#include "Tx81zFonts.h"
#include "faceplate/BloomPass.h"
#include "../hw/Tx81zPatch.h"
#include "../suite/MidiCcMapping.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <functional>
#include <vector>

namespace tx81z {

// Picture-perfect DT-81Z programmer (278 x 163 mm, 37 trim pots + 17 backlit switches).
class Dt81zPanel final : public juce::Component {
public:
    struct Callbacks {
        std::function<void()> onInitVoice;
        std::function<void(int opSelMask)> onOpSelChanged;
        std::function<void(const juce::String& label, const juce::String& value)> onHoverReadout;
        std::function<void(const juce::String& tag)> onPushUndo;
        std::function<void(juce::RangedAudioParameter&, bool begin)> onGestureHook; // test seam
        std::function<void()> onMenuOpened; // test seam
    };

    Dt81zPanel(juce::AudioProcessorValueTreeState& apvts, MidiCcMapping& midiCc, Callbacks cb);
    ~Dt81zPanel() override;

    void syncFromVoice(const VoicePatch& v, const EffectSettings& e, int opSelMask);
    void setSelectedOpMask(int mask);
    int selectedOpMask() const noexcept { return opSelMask_; }
    void setScrollWheelEnabled(bool enabled) noexcept { scrollWheelEnabled_ = enabled; }
    void endActiveGestures();

    // Programmatic hit/test seams for test_tx81z_ui.
    juce::Rectangle<float> controlBoundsLocal(size_t index) const;
    int hitTestControl(juce::Point<float> p) const;
    void applyPotValue(size_t index, int value);
    void openContextMenuForControl(size_t index);
    bool hasValidSoftwareCache() const noexcept { return chassisCache_.isValid(); }
    static juce::String formatControlValue(const DtControlDef& def, int val, bool fixedMode,
                                           uint8_t fine0to15 = 0, uint8_t fixRange0to7 = 0);

    void paint(juce::Graphics& g) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseDoubleClick(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;

private:
    void ensureChassisCache(int pw, int ph);
    void ensureFrameBuffer(int pw, int ph);
    void drawProgrammerWordmark(juce::Graphics& g, float w, float h) const;
    void drawPot(juce::Graphics& g, float cx, float cy, float r, float norm, bool hovered, bool divergent) const;
    void drawSwitch(juce::Graphics& g, juce::Rectangle<float> r, juce::Colour litCol, bool isOn, bool hovered, bool divergent) const;
    juce::Colour switchGlowColour(const DtControlDef& def, int val) const;
    int readControlValue(const DtControlDef& def, int op1to4) const;
    bool isControlDivergent(const DtControlDef& def) const;
    int primarySelectedOp() const;
    std::vector<int> selectedOps() const;
    std::vector<int> editableOps(const DtControlDef& def) const;
    void setParamWithGesture(const juce::String& id, int val, bool wrapGesture);
    void updateHoverReadout(int idx);

    juce::AudioProcessorValueTreeState& apvts_;
    MidiCcMapping& midiCc_;
    Callbacks cb_;

    VoicePatch voice_;
    EffectSettings effects_;
    int opSelMask_ = 0x01; // bit 0=OP1 .. bit 3=OP4
    int hoveredIdx_ = -1;
    int dragIdx_ = -1;
    float dragStartY_ = 0.0f;
    int dragStartVal_ = 0;
    bool scrollWheelEnabled_ = true;
    uint32_t lastCcRev_ = 0;
    std::vector<juce::String> activeGestureIds_;

    juce::Image chassisCache_;
    juce::Image frame_;
    BloomPass bloom_;
};

} // namespace tx81z
