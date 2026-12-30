// SPDX-License-Identifier: MPL-2.0
#pragma once

#include "Dt81zPanel.h"
#include "PerfDeck.h"
#include "PluginProcessor.h"
#include "SideBay.h"
#include "Tx81zFonts.h"
#include "Tx81zLookAndFeel.h"
#include "faceplate/Tx81zFaceplate.h"
#include "../suite/ExtendedSettingsDialog.h"
#include "../suite/PatchBrowserComponent.h"
#include "../suite/SuiteToolbar.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <functional>
#include <memory>

namespace tx81z {

class OpenAMTX81ZEditor final : public juce::AudioProcessorEditor,
                                public juce::FileDragAndDropTarget,
                                private juce::Timer {
public:
    static constexpr int kLogicalW = 1440;
    static constexpr int kToolbarH = 34;
    static constexpr int kFaceplateH = 136;
    static constexpr int kToolRowH = 34;
    static constexpr int kPerfDeckH = 148;
    static constexpr int kBottomPadH = 8;
    static constexpr int kDtDeckH = 550;
    static constexpr int kFooterH = 20;
    static constexpr int kCompactH = kToolbarH + kFaceplateH + kToolRowH + kPerfDeckH + kBottomPadH + kFooterH; // 380
    static constexpr int kExpandedH = kCompactH + kDtDeckH;                                                      // 930

    explicit OpenAMTX81ZEditor(OpenAMTX81ZProcessor& processor);
    ~OpenAMTX81ZEditor() override;

    static int computeFittedWidth(int logicalW, int logicalH, juce::Rectangle<int> userArea);

    void setDt81zExpanded(bool expanded);
    bool isDt81zExpanded() const noexcept { return dt81zExpanded_; }
    void setKeyboardVisible(bool visible);
    bool isKeyboardVisible() const noexcept { return kbVisible_; }
    int currentLogicalHeight() const noexcept;
    void refreshFromProcessorNow();
    void timerCallback() override;
    void releaseAllPerformanceInputs();

    // Pure QWERTY test seam: 25-key 1:1 map C3..C5 (excluding ',') with modifier-safe noteOff.
    void syncQwertyKeys(const std::function<bool(int)>& isKeyDownFn,
                        juce::ModifierKeys mods,
                        bool forceEnable = false);

    // Component accessors for tests & headless renderer.
    Tx81zFaceplate& faceplate() noexcept { return faceplate_; }
    Dt81zPanel& dt81zPanel() noexcept { return dt81z_; }
    SideBay& sideBay() noexcept { return sideBay_; }
    PerfDeck& perfDeck() noexcept { return perfDeck_; }
    juce::Component& stageComponent() noexcept { return stage_; }

    void paint(juce::Graphics& g) override;
    void paintOverChildren(juce::Graphics& g) override;
    void resized() override;
    void focusLost(FocusChangeType cause) override;
    bool keyPressed(const juce::KeyPress& key) override;
    bool keyStateChanged(bool isKeyDown) override;

    bool isInterestedInFileDrag(const juce::StringArray& files) override;
    void fileDragEnter(const juce::StringArray& files, int x, int y) override;
    void fileDragExit(const juce::StringArray& files) override;
    void filesDropped(const juce::StringArray& files, int x, int y) override;

private:
    class StageComponent final : public juce::Component {
    public:
        void paint(juce::Graphics& g) override;
        bool dtExpanded = true;
        juce::Rectangle<float> dtShadowRect;
    };

    void layoutStage();
    void updateWindowConstraints(bool keepScale);
    void applyZoomScale(float scale);
    void showParamMenuFor(const juce::String& paramId, juce::Rectangle<int> screenArea);
    void toggleBrowserOverlay(bool show);
    void toggleSettingsOverlay(bool show);
    void browseRomFile();
    void browseImportSysex();
    void browseExportSysex();
    void showStatusToast(const juce::String& msg);
    void stylePillButton(juce::TextButton& b, juce::Colour bg, juce::Colour fg = juce::Colour(0xfff0f2f5));

    OpenAMTX81ZProcessor& proc_;
    Tx81zLookAndFeel laf_;
    StageComponent stage_;
    suite::SuiteToolbar toolbar_;
    suite::MenuGuard<juce::TextButton> dtToggleBtn_{"DT-81Z", "Show or hide the DT-81Z programmer"};
    suite::MenuGuard<juce::TextButton> loadRomBtn_{"LOAD ROM", "Load the TX81Z firmware ROM (.bin, .rom or .zip)"};
    suite::MenuGuard<juce::TextButton> importSyxBtn_{"IMPORT .SYX", "Import a TX81Z or DX7 SysEx file"};
    suite::MenuGuard<juce::TextButton> saveSyxBtn_{"SAVE .SYX", "Save the current voice as a SysEx file"};

    Tx81zFaceplate faceplate_;

    // Rack tool row (zero duplicated patch dropdown or PANIC).
    juce::Label statusPill_;
    suite::MenuGuard<juce::TextButton> sysexOffBtn_{"SYSEX OFF", "The firmware ignores SysEx. Click to turn SysEx on"};
    suite::MenuGuard<juce::TextButton> chordBtn_{"CHORD", "Play a test chord"};
    suite::MenuGuard<juce::TextButton> diagBtn_{"DIAG", "Restart the firmware in its TEST 1 mode"};
    suite::MenuGuard<juce::TextButton> dacBtn_{"YM3012 DAC", "Turn the YM3012 floating-point DAC stage on or off"};
    suite::MenuGuard<juce::TextButton> rebootBtn_{"REBOOT", "Restart the firmware"};
    juce::Label volLbl_{{}, "VOLUME"};
    suite::MenuGuard<juce::Slider> volSlider_;
    juce::Label widthLbl_{{}, "WIDTH"};
    suite::MenuGuard<juce::Slider> widthSlider_;
    suite::MenuGuard<juce::TextButton> refCardBtn_{"REF CARD", "Show the reference card"};
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> volAttach_;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> widthAttach_;

    PerfDeck perfDeck_;
    Dt81zPanel dt81z_;
    SideBay sideBay_;

    std::unique_ptr<suite::PatchBrowserComponent> browser_;
    std::unique_ptr<suite::ExtendedSettingsDialog> settings_;
    std::unique_ptr<juce::FileChooser> fileChooser_;
    juce::TooltipWindow tooltipWindow_{this, 700};

    bool dt81zExpanded_ = true;
    bool kbVisible_ = true;
    bool dragActive_ = false;
    bool powerOn_ = true;
    bool lastRomLoaded_ = false;
    bool lastDacOn_ = false;
    bool wasLearning_ = false;
    juce::String toastText_;
    int toastTicks_ = 0;

    std::array<bool, 25> qwertyHeld_{};
    juce::ComponentBoundsConstrainer constrainer_;
};

} // namespace tx81z
