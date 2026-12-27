// SPDX-License-Identifier: MPL-2.0
#pragma once

#include "Tx81zFonts.h"
#include "../hw/Tx81zPatch.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <functional>

namespace tx81z {

// Right studio side bay paired beside the DT-81Z programmer (no stretching of the DT-81Z).
class SideBay final : public juce::Component {
public:
    enum class Tab : int { Voice = 0, Perform = 1, RefCard = 2 };

    struct Callbacks {
        std::function<void(int op1to4)> onSelectOperator;
    };

    explicit SideBay(Callbacks cb);

    void setTab(Tab t);
    Tab activeTab() const noexcept { return tab_; }
    void setHoverReadout(const juce::String& label, const juce::String& value);
    void updateState(const VoicePatch& voice, const EffectSettings& effects,
                     const std::array<PerformancePatch, 24>& perfs, int selectedOpMask,
                     uint32_t voiceMask, const std::array<uint8_t, 24>& voiceLevels,
                     const std::array<float, 128>& scope);

    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& e) override;

private:
    static float evalOpzWave(int wave0to7, float phase01);
    void drawTabs(juce::Graphics& g, juce::Rectangle<float> bar) const;
    void drawAlgorithmDiagram(juce::Graphics& g, juce::Rectangle<float> box, int alg,
                              uint8_t opEnableMask, int selMask, int feedback, bool mini) const;
    void drawWaveformGallery(juce::Graphics& g, juce::Rectangle<float> box, int activeWave) const;
    void drawOperatorStrips(juce::Graphics& g, juce::Rectangle<float> box) const;
    void drawTelemetry(juce::Graphics& g, juce::Rectangle<float> box) const;
    void drawPerformView(juce::Graphics& g, juce::Rectangle<float> area) const;
    void drawRefCardView(juce::Graphics& g, juce::Rectangle<float> area) const;

    Callbacks cb_;
    Tab tab_ = Tab::Voice;
    VoicePatch voice_;
    EffectSettings effects_;
    std::array<PerformancePatch, 24> perfs_{};
    int perfIdx_ = 0;
    int selMask_ = 0x01;
    uint32_t voiceMask_ = 0;
    std::array<uint8_t, 24> voiceLevels_{};
    std::array<float, 128> scope_{};
    juce::String hoverLabel_;
    juce::String hoverValue_;
    mutable std::array<juce::Rectangle<float>, 3> tabRects_{};
    mutable std::array<juce::Rectangle<float>, 4> opRects_{};
    mutable juce::Rectangle<float> perfPrevRect_{};
    mutable juce::Rectangle<float> perfNextRect_{};
};

} // namespace tx81z
