// SPDX-License-Identifier: MPL-2.0
#include "PluginEditor.h"

#include <algorithm>
#include <bit>
#include <cmath>

namespace tx81z {
namespace {

// Clean 25-key 1:1 QWERTY map covering C3 (48) .. C5 (72), excluding ','.
struct QwertyKey { int keyCode; int midiNote; };
constexpr std::array<QwertyKey, 25> kQwertyMap {{
    {'Z', 48}, {'S', 49}, {'X', 50}, {'D', 51}, {'C', 52}, {'V', 53},
    {'G', 54}, {'B', 55}, {'H', 56}, {'N', 57}, {'J', 58}, {'M', 59},
    {'Q', 60}, {'2', 61}, {'W', 62}, {'3', 63}, {'E', 64}, {'R', 65},
    {'5', 66}, {'T', 67}, {'6', 68}, {'Y', 69}, {'7', 70}, {'U', 71},
    {'I', 72}
}};

} // namespace

void OpenAMTX81ZEditor::StageComponent::paint(juce::Graphics& g) {
    const auto full = getLocalBounds().toFloat();
    g.fillAll(juce::Colour(0xff0f1013));

    // Rack tool row background strip.
    const juce::Rectangle<float> tool(0.0f, static_cast<float>(kToolbarH + kFaceplateH),
                                      full.getWidth(), static_cast<float>(kToolRowH));
    juce::ColourGradient tg(juce::Colour(0xff191b1f), 0.0f, tool.getY(),
                            juce::Colour(0xff111316), 0.0f, tool.getBottom(), false);
    g.setGradientFill(tg);
    g.fillRect(tool);
    g.setColour(juce::Colour(0xff2a2e36));
    g.fillRect(0.0f, tool.getBottom() - 1.0f, full.getWidth(), 1.0f);

    // Lower studio deck surface beneath the DT-81Z & side bay.
    if (dtExpanded && !dtShadowRect.isEmpty()) {
        const float deckY = dtShadowRect.getY() - 12.0f;
        juce::ColourGradient dg(juce::Colour(0xff121316), 0.0f, deckY,
                                juce::Colour(0xff0a0b0d), 0.0f, full.getHeight(), false);
        g.setGradientFill(dg);
        g.fillRect(0.0f, deckY, full.getWidth(), full.getHeight() - deckY);

        // Soft studio desk contact shadow under the DT-81Z desktop enclosure.
        for (int i = 5; i >= 1; --i) {
            const float ex = static_cast<float>(i) * 2.2f;
            g.setColour(juce::Colours::black.withAlpha(0.18f));
            g.fillRoundedRectangle(dtShadowRect.expanded(ex, ex * 0.8f).translated(0.0f, ex * 1.1f), 7.0f);
        }
    }
}

int OpenAMTX81ZEditor::computeFittedWidth(int logicalW, int logicalH, juce::Rectangle<int> userArea) {
    if (userArea.isEmpty() || logicalW <= 0 || logicalH <= 0)
        return logicalW;
    const double maxW = static_cast<double>(userArea.getWidth()) * 0.92;
    const double maxH = static_cast<double>(userArea.getHeight()) * 0.90;
    const double scale = std::clamp(std::min(maxW / logicalW, maxH / logicalH), 0.5, 1.0);
    return static_cast<int>(std::lround(static_cast<double>(logicalW) * scale));
}

OpenAMTX81ZEditor::OpenAMTX81ZEditor(OpenAMTX81ZProcessor& processor)
    : AudioProcessorEditor(processor),
      proc_(processor),
      toolbar_(suite::SuiteToolbar::Callbacks{
          [this]() { toggleBrowserOverlay(browser_ == nullptr || !browser_->isVisible()); },
          [this]() { proc_.stepPatch(-1); refreshFromProcessorNow(); },
          [this]() { proc_.stepPatch(+1); refreshFromProcessorNow(); },
          [this]() { proc_.performUndo(); refreshFromProcessorNow(); },
          [this]() { proc_.performRedo(); refreshFromProcessorNow(); },
          [this](int slot) { proc_.selectAbSlot(slot); refreshFromProcessorNow(); },
          [this]() { proc_.copyActiveAbToOther(); refreshFromProcessorNow(); },
          [this]() { proc_.uiPanic(); perfDeck_.releaseAllInputs(); showStatusToast("MIDI PANIC"); },
          [this](float db) { proc_.setMasterVolumeDb(db); },
          [this](int mode) { proc_.setLimiterMode(mode); },
          [this](bool locked) { proc_.setMasterLocked(locked); },
          [this]() { proc_.setPostFxEnabled(!proc_.extendedSettings().rt.postFx.enabled); refreshFromProcessorNow(); },
          [this](float scale) { applyZoomScale(scale); },
          [this]() { setKeyboardVisible(!kbVisible_); },
          [this]() { toggleSettingsOverlay(settings_ == nullptr || !settings_->isVisible()); },
          {}, {}
      }, false, true, true),
      faceplate_(Tx81zFaceplate::Callbacks{
          [this](PanelSwitch sw, bool down) { proc_.sendPanelSwitch(sw, down, false); },
          [this]() {
              powerOn_ = !powerOn_;
              if (powerOn_) proc_.rebootHardware(DiagBoot::None);
              if (!powerOn_) proc_.uiPanic();
              refreshFromProcessorNow();
          },
          [this]() {
              setDt81zExpanded(true);
              sideBay_.setTab(SideBay::Tab::RefCard);
          },
          [this](const juce::String& txt) {
              if (!proc_.midiCc().isLearning())
                  sideBay_.setHoverReadout(txt, {});
          }
      }),
      perfDeck_(PerfDeck::Callbacks{
          [this](int note, bool isOn, int vel) { proc_.sendUiNote(note, isOn, vel); },
          [this](int v14) { proc_.sendUiPitchBend(v14); },
          [this](int v7) { proc_.sendUiModWheel(v7); },
          [this](int v7) { proc_.sendUiAftertouch(v7); }
      }),
      dt81z_(proc_.apvts(), proc_.midiCc(), Dt81zPanel::Callbacks{
          [this]() { proc_.initCurrentVoice(); refreshFromProcessorNow(); showStatusToast("INIT VOICE"); },
          [this](int mask) { proc_.setSelectedOpMask(mask); refreshFromProcessorNow(); },
          [this](const juce::String& l, const juce::String& v) {
              if (!proc_.midiCc().isLearning())
                  sideBay_.setHoverReadout(l, v);
          },
          [this](const juce::String& tag) { proc_.pushUndoSnapshot(tag); },
          {}, {}
      }),
      sideBay_(SideBay::Callbacks{
          [this](int op1to4) {
              const int mask = 1 << std::clamp(op1to4 - 1, 0, 3);
              proc_.setSelectedOpMask(mask);
              dt81z_.setSelectedOpMask(mask);
              refreshFromProcessorNow();
          }
      }) {
    setOpaque(true);
    setWantsKeyboardFocus(proc_.extendedSettings().qwertyCaptureEnabled
                          || proc_.wrapperType == juce::AudioProcessor::wrapperType_Standalone);
    dt81z_.setScrollWheelEnabled(proc_.extendedSettings().scrollWheelEnabled);
    setLookAndFeel(&laf_);
    dt81zExpanded_ = proc_.isDt81zExpanded();
    kbVisible_ = proc_.isKeyboardVisible();

    addAndMakeVisible(stage_);
    stage_.addAndMakeVisible(toolbar_);
    auto theme = suite::ToolbarTheme::forTheme(suite::UiTheme::DarkGraphite, juce::Colour(0xffb73235));
    toolbar_.setTheme(theme);

    for (auto* b : {&dtToggleBtn_, &loadRomBtn_, &importSyxBtn_, &saveSyxBtn_}) {
        b->setWantsKeyboardFocus(false);
        stage_.addAndMakeVisible(*b);
    }
    dtToggleBtn_.onClick = [this]() { setDt81zExpanded(!dt81zExpanded_); };
    loadRomBtn_.onClick = [this]() { browseRomFile(); };
    importSyxBtn_.onClick = [this]() { browseImportSysex(); };
    saveSyxBtn_.onClick = [this]() { browseExportSysex(); };

    stage_.addAndMakeVisible(faceplate_);

    auto& fonts = Tx81zFonts::instance();
    statusPill_.setFont(fonts.semiCondBold(10.5f));
    statusPill_.setJustificationType(juce::Justification::centred);
    statusPill_.setColour(juce::Label::textColourId, juce::Colour(0xfff0f2f5));
    stage_.addAndMakeVisible(statusPill_);

    stage_.addChildComponent(sysexOffBtn_);
    sysexOffBtn_.setWantsKeyboardFocus(false);
    stylePillButton(sysexOffBtn_, juce::Colour(0xffc97a16), juce::Colours::black);
    sysexOffBtn_.onClick = [this]() { proc_.enableSysexNow(); showStatusToast("SYSEX ENABLED"); refreshFromProcessorNow(); };

    for (auto* b : {&chordBtn_, &diagBtn_, &dacBtn_, &rebootBtn_, &refCardBtn_}) {
        b->setWantsKeyboardFocus(false);
        stylePillButton(*b, juce::Colour(0xff23262c));
        stage_.addAndMakeVisible(*b);
    }
    chordBtn_.onClick = [this]() { proc_.triggerTestChord(); };
    diagBtn_.onClick = [this]() { proc_.rebootHardware(DiagBoot::Test1); showStatusToast("DIAG TEST 1"); refreshFromProcessorNow(); };
    dacBtn_.onClick = [this]() {
        if (auto* p = proc_.apvts().getParameter("ym3012_dac"))
            p->setValueNotifyingHost(p->getValue() >= 0.5f ? 0.0f : 1.0f);
        refreshFromProcessorNow();
    };
    dacBtn_.onContextMenu = [this](juce::Rectangle<int> area) { showParamMenuFor("ym3012_dac", area); };
    rebootBtn_.onClick = [this]() { proc_.rebootHardware(DiagBoot::None); showStatusToast("REBOOTED"); refreshFromProcessorNow(); };
    refCardBtn_.onClick = [this]() {
        setDt81zExpanded(true);
        sideBay_.setTab(SideBay::Tab::RefCard);
    };

    auto setupSlider = [&](juce::Label& lbl, suite::MenuGuard<juce::Slider>& s, const juce::String& id) {
        lbl.setFont(fonts.semiCondBold(10.0f));
        lbl.setColour(juce::Label::textColourId, juce::Colour(0xffa4acb8));
        lbl.setJustificationType(juce::Justification::centredRight);
        stage_.addAndMakeVisible(lbl);
        s.setSliderStyle(juce::Slider::LinearHorizontal);
        s.setTextBoxStyle(juce::Slider::NoTextBox, true, 0, 0);
        s.setWantsKeyboardFocus(false);
        s.setTooltip(proc_.apvts().getParameter(id)->getName(64));
        s.setColour(juce::Slider::trackColourId, juce::Colour(0xffb73235));
        s.setColour(juce::Slider::backgroundColourId, juce::Colour(0xff0b0c0f));
        s.setColour(juce::Slider::thumbColourId, juce::Colour(0xffe8eaee));
        s.onContextMenu = [this, id](juce::Rectangle<int> area) { showParamMenuFor(id, area); };
        s.onDoubleClickReset = [this, id]() { proc_.midiCc().clearOverride(id); };
        stage_.addAndMakeVisible(s);
    };
    setupSlider(volLbl_, volSlider_, "master_vol");
    setupSlider(widthLbl_, widthSlider_, "stereo_width");
    volAttach_ = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(proc_.apvts(), "master_vol", volSlider_);
    widthAttach_ = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(proc_.apvts(), "stereo_width", widthSlider_);

    stage_.addAndMakeVisible(perfDeck_);
    stage_.addAndMakeVisible(dt81z_);
    stage_.addAndMakeVisible(sideBay_);

    setResizable(true, true);
    updateWindowConstraints(false);
    const auto* disp = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
    const juce::Rectangle<int> area = (disp != nullptr) ? disp->userArea : juce::Rectangle<int>(0, 0, 1920, 1080);
    const int lh = currentLogicalHeight();
    const int fw = computeFittedWidth(kLogicalW, lh, area);
    const int fh = static_cast<int>(std::lround(static_cast<double>(fw) * static_cast<double>(lh) / static_cast<double>(kLogicalW)));
    setSize(fw, fh);

    layoutStage();
    refreshFromProcessorNow();
    startTimerHz(30);
}

OpenAMTX81ZEditor::~OpenAMTX81ZEditor() {
    stopTimer();
    juce::PopupMenu::dismissAllActiveMenus();
    releaseAllPerformanceInputs();
    proc_.stopTestChord();
    setLookAndFeel(nullptr);
}

void OpenAMTX81ZEditor::stylePillButton(juce::TextButton& b, juce::Colour bg, juce::Colour fg) {
    b.setColour(juce::TextButton::buttonColourId, bg);
    b.setColour(juce::TextButton::buttonOnColourId, bg.brighter(0.15f));
    b.setColour(juce::TextButton::textColourOffId, fg);
    b.setColour(juce::TextButton::textColourOnId, fg);
}

int OpenAMTX81ZEditor::currentLogicalHeight() const noexcept {
    int h = kToolbarH + kFaceplateH + kToolRowH + kBottomPadH + kFooterH;
    if (kbVisible_) h += kPerfDeckH;
    if (dt81zExpanded_) h += kDtDeckH;
    return h;
}

void OpenAMTX81ZEditor::updateWindowConstraints(bool keepScale) {
    const int lh = currentLogicalHeight();
    const double scale = keepScale ? (static_cast<double>(getWidth()) / static_cast<double>(kLogicalW)) : 1.0;
    constrainer_.setFixedAspectRatio(static_cast<double>(kLogicalW) / static_cast<double>(lh));
    constrainer_.setMinimumSize(kLogicalW / 2, lh / 2);
    constrainer_.setMaximumSize(kLogicalW * 2, lh * 2);
    setConstrainer(&constrainer_);
    if (keepScale) {
        const int nw = std::clamp(static_cast<int>(std::lround(static_cast<double>(kLogicalW) * scale)), kLogicalW / 2, kLogicalW * 2);
        const int nh = static_cast<int>(std::lround(static_cast<double>(nw) * static_cast<double>(lh) / static_cast<double>(kLogicalW)));
        setSize(nw, nh);
    }
}

void OpenAMTX81ZEditor::setDt81zExpanded(bool expanded) {
    if (dt81zExpanded_ == expanded)
        return;
    if (!expanded)
        dt81z_.endActiveGestures();
    dt81zExpanded_ = expanded;
    proc_.setDt81zExpanded(expanded);
    dt81z_.setVisible(expanded);
    sideBay_.setVisible(expanded);
    updateWindowConstraints(true);
    layoutStage();
    refreshFromProcessorNow();
}

void OpenAMTX81ZEditor::setKeyboardVisible(bool visible) {
    if (kbVisible_ == visible)
        return;
    if (!visible) {
        releaseAllPerformanceInputs();
        proc_.stopTestChord();
    }
    kbVisible_ = visible;
    proc_.setKeyboardVisible(visible);
    perfDeck_.setVisible(visible);
    updateWindowConstraints(true);
    layoutStage();
    refreshFromProcessorNow();
}

void OpenAMTX81ZEditor::applyZoomScale(float scale) {
    const int lh = currentLogicalHeight();
    if (scale < 0.0f) {
        const auto* disp = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
        const int fw = computeFittedWidth(kLogicalW, lh, disp != nullptr ? disp->userArea : juce::Rectangle<int>(0, 0, 1920, 1080));
        setSize(fw, static_cast<int>(std::lround(static_cast<double>(fw) * lh / kLogicalW)));
        return;
    }
    const float clamped = std::clamp(scale, 0.5f, 2.0f);
    setSize(static_cast<int>(std::lround(kLogicalW * clamped)),
            static_cast<int>(std::lround(lh * clamped)));
}

void OpenAMTX81ZEditor::layoutStage() {
    const int contentH = currentLogicalHeight() - kFooterH;
    stage_.setBounds(0, 0, kLogicalW, contentH);
    stage_.dtExpanded = dt81zExpanded_;

    toolbar_.setBounds(0, 0, kLogicalW, kToolbarH);
    // Center toolbar strip fits cleanly inside SuiteToolbar's open gap (x=456..776 at 1440 px).
    dtToggleBtn_.setBounds(458, 5, 68, 24);
    loadRomBtn_.setBounds(532, 5, 76, 24);
    importSyxBtn_.setBounds(612, 5, 84, 24);
    saveSyxBtn_.setBounds(700, 5, 74, 24);
    stylePillButton(dtToggleBtn_, dt81zExpanded_ ? juce::Colour(0xffb73235) : juce::Colour(0xff23262c));
    stylePillButton(loadRomBtn_, juce::Colour(0xff23262c));
    stylePillButton(importSyxBtn_, juce::Colour(0xff23262c));
    stylePillButton(saveSyxBtn_, juce::Colour(0xff23262c));

    int y = kToolbarH;
    faceplate_.setBounds(0, y, kLogicalW, kFaceplateH);
    y += kFaceplateH;

    // Compact rack tool row.
    int lx = 12;
    statusPill_.setBounds(lx, y + 6, 178, 22); lx += 186;
    if (sysexOffBtn_.isVisible()) {
        sysexOffBtn_.setBounds(lx, y + 6, 80, 22);
        lx += 88;
    }
    chordBtn_.setBounds(lx, y + 6, 62, 22); lx += 68;
    diagBtn_.setBounds(lx, y + 6, 54, 22); lx += 60;
    dacBtn_.setBounds(lx, y + 6, 92, 22); lx += 98;
    rebootBtn_.setBounds(lx, y + 6, 64, 22);

    int rx = kLogicalW - 12;
    refCardBtn_.setBounds(rx - 78, y + 6, 78, 22); rx -= 88;
    widthSlider_.setBounds(rx - 94, y + 7, 94, 20); rx -= 96;
    widthLbl_.setBounds(rx - 44, y + 7, 42, 20); rx -= 54;
    volSlider_.setBounds(rx - 104, y + 7, 104, 20); rx -= 106;
    volLbl_.setBounds(rx - 52, y + 7, 50, 20);
    y += kToolRowH;

    if (kbVisible_) {
        perfDeck_.setVisible(true);
        perfDeck_.setBounds(0, y, kLogicalW, kPerfDeckH);
        y += kPerfDeckH;
    }
    if (!kbVisible_)
        perfDeck_.setVisible(false);

    if (dt81zExpanded_) {
        const int dtH = kDtDeckH - 24;                                                        // 526 px
        const int dtW = static_cast<int>(std::lround(static_cast<double>(dtH) * kDt81zAspect)); // 897 px (exact 278:163)
        const int pad = 14;
        const int dtY = y + 12;
        dt81z_.setVisible(true);
        dt81z_.setBounds(pad, dtY, dtW, dtH);
        stage_.dtShadowRect = dt81z_.getBounds().toFloat();
        const int sbX = pad + dtW + pad;
        sideBay_.setVisible(true);
        sideBay_.setBounds(sbX, dtY, kLogicalW - sbX - pad, dtH);
    }
    if (!dt81zExpanded_) {
        dt81z_.setVisible(false);
        sideBay_.setVisible(false);
        stage_.dtShadowRect = {};
    }

    const auto fitOverlay = [this](juce::Component& overlay, int padX, int padY, int minW, int minH) {
        const auto area = stage_.getLocalBounds().withTrimmedTop(kToolbarH).reduced(
            dt81zExpanded_ ? padX : 16, dt81zExpanded_ ? padY : 8);
        const float sx = static_cast<float>(area.getWidth()) / static_cast<float>(minW);
        const float sy = static_cast<float>(area.getHeight()) / static_cast<float>(minH);
        const float sc = std::clamp(std::min(sx, sy), 0.1f, 1.0f);
        overlay.setTransform(juce::AffineTransform());
        overlay.setBounds(0, 0, juce::roundToInt(static_cast<float>(area.getWidth()) / sc),
                          juce::roundToInt(static_cast<float>(area.getHeight()) / sc));
        overlay.setTransform(juce::AffineTransform::scale(sc).translated(static_cast<float>(area.getX()),
                                                                         static_cast<float>(area.getY())));
    };
    if (browser_ != nullptr && browser_->isVisible())
        fitOverlay(*browser_, 70, 24, 860, 414);
    if (settings_ != nullptr && settings_->isVisible())
        fitOverlay(*settings_, 120, 30, 740, 436);

    const auto contentArea = getLocalBounds().withTrimmedBottom(kFooterH);
    const float scaleX = static_cast<float>(contentArea.getWidth()) / static_cast<float>(kLogicalW);
    const float scaleY = static_cast<float>(contentArea.getHeight()) / static_cast<float>(contentH);
    const float scale = std::max(0.01f, std::min(scaleX, scaleY));
    const float offsetX = (static_cast<float>(contentArea.getWidth()) - static_cast<float>(kLogicalW) * scale) * 0.5f;
    stage_.setTransform(juce::AffineTransform::scale(scale).translated(offsetX, 0.0f));
    stage_.repaint();
}

void OpenAMTX81ZEditor::resized() {
    layoutStage();
    const int pct = static_cast<int>(std::lround((static_cast<double>(getWidth()) / kLogicalW) * 100.0));
    toolbar_.setZoomPercent(pct);
}

void OpenAMTX81ZEditor::paint(juce::Graphics& g) {
    g.fillAll(juce::Colour(0xff0b0c0e));
    const auto footer = getLocalBounds().removeFromBottom(kFooterH);
    g.setColour(juce::Colour(0xff101114));
    g.fillRect(footer);
    g.setColour(juce::Colour(0xff2c303a));
    g.fillRect(footer.getX(), footer.getY(), footer.getWidth(), 1);
    g.setColour(juce::Colour(0xff8e96a4));
    g.setFont(Tx81zFonts::instance().semiCondBold(11.0f));
    g.drawText("v" JucePlugin_VersionString,
               footer.reduced(8, 1).withTrimmedRight(18),
               juce::Justification::centredRight, false);
}

void OpenAMTX81ZEditor::paintOverChildren(juce::Graphics& g) {
    if (dragActive_) {
        g.setColour(juce::Colour(0x88101216));
        g.fillAll();
        g.setColour(juce::Colour(0xffc9d858));
        g.drawRect(getLocalBounds().reduced(8), 3);
        g.setFont(Tx81zFonts::instance().semiCondBold(22.0f));
        g.drawText("DROP TX81Z ROM (.BIN/.ROM/.ZIP) OR TX81Z/DX7 .SYX", getLocalBounds(), juce::Justification::centred);
    }
    if (toastTicks_ > 0 && toastText_.isNotEmpty()) {
        const auto box = juce::Rectangle<int>(getWidth() / 2 - 160, 44, 320, 28);
        g.setColour(juce::Colour(0xe614161a));
        g.fillRoundedRectangle(box.toFloat(), 4.0f);
        g.setColour(juce::Colour(0xffc9d858));
        g.drawRoundedRectangle(box.toFloat(), 4.0f, 1.0f);
        g.setFont(Tx81zFonts::instance().semiCondBold(12.0f));
        g.drawText(toastText_, box, juce::Justification::centred);
    }
}

void OpenAMTX81ZEditor::timerCallback() {
    if (toastTicks_ > 0) {
        --toastTicks_;
        if (toastTicks_ == 0)
            repaint();
    }
    const bool anyHeld = std::any_of(qwertyHeld_.begin(), qwertyHeld_.end(), [](bool held) { return held; });
    const bool peerFocused = isShowing() && getPeer() != nullptr && getPeer()->isFocused();
    const bool isStandalone = proc_.wrapperType == juce::AudioProcessor::wrapperType_Standalone;
    const bool hasFocus = hasKeyboardFocus(true) || (isStandalone && peerFocused);
    if (hasFocus || anyHeld) {
        syncQwertyKeys([hasFocus](int kc) { return hasFocus && juce::KeyPress::isKeyCurrentlyDown(kc); },
                       juce::ModifierKeys::getCurrentModifiersRealtime(), false);
    }
    refreshFromProcessorNow();
}

void OpenAMTX81ZEditor::refreshFromProcessorNow() {
    proc_.pollPendingUiSync();
    const auto snap = proc_.readUiSnapshot();
    toolbar_.setPatchDisplay(snap.patchDisplay, snap.patchDirty);
    toolbar_.setUndoState(proc_.undoManager().canUndo(), proc_.undoManager().canRedo());
    toolbar_.setAbState(proc_.abCompare().activeSlot());
    const float vol = proc_.midiCc().valueFor("master_vol");
    const float width = proc_.midiCc().valueFor("stereo_width");
    const int lim = static_cast<int>(std::lround(proc_.midiCc().valueFor("limiter_mode")));
    toolbar_.setMasterState(vol, lim, proc_.midiCc().isLocked("master_vol"));
    if (!volSlider_.isMouseButtonDown() && std::abs(volSlider_.getValue() - static_cast<double>(vol)) > 0.05)
        volSlider_.setValue(vol, juce::dontSendNotification);
    if (!widthSlider_.isMouseButtonDown() && std::abs(widthSlider_.getValue() - static_cast<double>(width)) > 0.005)
        widthSlider_.setValue(width, juce::dontSendNotification);
    toolbar_.setPostFxActive(proc_.extendedSettings().rt.postFx.enabled);
    toolbar_.setKeyboardVisibleState(kbVisible_);
    toolbar_.updateTelemetry(snap.peakL, snap.peakR, snap.grDb, snap.clipped, std::popcount(snap.voiceMask), snap.cpuPct);

    faceplate_.setState(snap.lcd, snap.ledMask, powerOn_);

    const bool dacOn = proc_.midiCc().valueFor("ym3012_dac") >= 0.5f;
    if (dacOn != lastDacOn_) {
        lastDacOn_ = dacOn;
        stylePillButton(dacBtn_, dacOn ? juce::Colour(0xff2e3d24) : juce::Colour(0xff23262c),
                        dacOn ? juce::Colour(0xffd2e258) : juce::Colour(0xffa4acb8));
    }
    const bool syxWas = sysexOffBtn_.isVisible();
    const bool syxWarn = snap.romLoaded && !snap.sysexEnabled;
    if (syxWas != syxWarn) {
        sysexOffBtn_.setVisible(syxWarn);
        layoutStage();
    }
    juce::String shortVer(snap.romVersion);
    const int paren = shortVer.indexOf(" (");
    if (paren > 0) shortVer = shortVer.substring(0, paren);
    const juce::String pillTxt = snap.romLoaded
        ? ("ROM: " + shortVer)
        : juce::String("STANDALONE (NO ROM)");
    if (statusPill_.getText() != pillTxt || snap.romLoaded != lastRomLoaded_) {
        lastRomLoaded_ = snap.romLoaded;
        statusPill_.setText(pillTxt, juce::dontSendNotification);
        statusPill_.setColour(juce::Label::backgroundColourId,
                              snap.romLoaded ? juce::Colour(0xff1e2d1a) : juce::Colour(0xff2d2518));
        statusPill_.setColour(juce::Label::outlineColourId,
                              snap.romLoaded ? juce::Colour(0xff5b8a42) : juce::Colour(0xff8c6d2e));
        statusPill_.setColour(juce::Label::textColourId,
                              snap.romLoaded ? juce::Colour(0xffc9e474) : juce::Colour(0xfff0c46c));
    }

    perfDeck_.setTelemetry(snap.pitchBend14, snap.modWheel7, snap.heldNotesLo, snap.heldNotesHi);
    const int opMask = proc_.lastSelectedOpMask();
    dt81z_.syncFromVoice(snap.voice, snap.effects, opMask);
    if (proc_.midiCc().isLearning()) {
        sideBay_.setHoverReadout("MIDI LEARN: " + proc_.midiCc().learningDisplayName(), "MOVE CC (ESC)");
        wasLearning_ = true;
    }
    if (!proc_.midiCc().isLearning() && wasLearning_) {
        wasLearning_ = false;
        sideBay_.setHoverReadout({}, {});
    }
    sideBay_.updateState(snap.voice, snap.effects, snap.perfs, opMask,
                         snap.voiceMask, snap.voiceLevels, snap.scope);
}

void OpenAMTX81ZEditor::showParamMenuFor(const juce::String& paramId, juce::Rectangle<int> screenArea) {
    proc_.midiCc().showMenu(paramId, *this, screenArea);
}

void OpenAMTX81ZEditor::releaseAllPerformanceInputs() {
    perfDeck_.releaseAllInputs();
    for (size_t i = 0; i < kQwertyMap.size(); ++i) {
        if (qwertyHeld_[i]) {
            qwertyHeld_[i] = false;
            proc_.sendUiNote(kQwertyMap[i].midiNote, false, 0);
        }
    }
}

void OpenAMTX81ZEditor::syncQwertyKeys(const std::function<bool(int)>& isKeyDownFn,
                                       juce::ModifierKeys mods, bool forceEnable) {
    const bool overlayOpen = (browser_ != nullptr && browser_->isVisible())
                          || (settings_ != nullptr && settings_->isVisible());
    const bool textOrModalActive =
        dynamic_cast<juce::TextEditor*>(juce::Component::getCurrentlyFocusedComponent()) != nullptr
        || juce::ModalComponentManager::getInstance()->getNumModalComponents() > 0;
    const bool isStandalone = proc_.wrapperType == juce::AudioProcessor::wrapperType_Standalone;
    const bool enabled = forceEnable || isStandalone || proc_.extendedSettings().qwertyCaptureEnabled;
    const bool blocked = !enabled || (!forceEnable && (overlayOpen || textOrModalActive))
                      || mods.isCommandDown() || mods.isCtrlDown() || mods.isAltDown();
    for (size_t i = 0; i < kQwertyMap.size(); ++i) {
        const bool want = !blocked && isKeyDownFn && isKeyDownFn(kQwertyMap[i].keyCode);
        if (want == qwertyHeld_[i])
            continue;
        qwertyHeld_[i] = want;
        proc_.sendUiNote(kQwertyMap[i].midiNote, want, 104);
    }
}

void OpenAMTX81ZEditor::focusLost(FocusChangeType) {
    releaseAllPerformanceInputs();
}

bool OpenAMTX81ZEditor::keyPressed(const juce::KeyPress& key) {
    if (juce::ModalComponentManager::getInstance()->getNumModalComponents() > 0)
        return false;
    const bool overlayOpen = (browser_ != nullptr && browser_->isVisible())
                          || (settings_ != nullptr && settings_->isVisible());
    const bool textInputActive =
        dynamic_cast<juce::TextEditor*>(juce::Component::getCurrentlyFocusedComponent()) != nullptr;
    if (key == juce::KeyPress::escapeKey) {
        if (proc_.midiCc().isLearning()) { proc_.midiCc().cancelLearn(); return true; }
        if (browser_ != nullptr && browser_->isVisible()) { toggleBrowserOverlay(false); return true; }
        if (settings_ != nullptr && settings_->isVisible()) { toggleSettingsOverlay(false); return true; }
        proc_.stopTestChord();
        proc_.uiPanic();
        releaseAllPerformanceInputs();
        return true;
    }
    if (overlayOpen || textInputActive)
        return false;
    if (key.getModifiers().isCommandDown() && (key.getKeyCode() == 'Z' || key.getKeyCode() == 'z')) {
        if (key.getModifiers().isShiftDown()) proc_.performRedo();
        if (!key.getModifiers().isShiftDown()) proc_.performUndo();
        refreshFromProcessorNow();
        return true;
    }
    syncQwertyKeys([](int kc) { return juce::KeyPress::isKeyCurrentlyDown(kc); }, key.getModifiers(), false);
    return proc_.wrapperType == juce::AudioProcessor::wrapperType_Standalone
        || proc_.extendedSettings().qwertyCaptureEnabled;
}

bool OpenAMTX81ZEditor::keyStateChanged(bool) {
    syncQwertyKeys([](int kc) { return juce::KeyPress::isKeyCurrentlyDown(kc); },
                   juce::ModifierKeys::getCurrentModifiersRealtime(), false);
    return false;
}

void OpenAMTX81ZEditor::toggleBrowserOverlay(bool show) {
    if (!show) {
        proc_.stopTestChord();
        if (browser_ != nullptr) browser_->setVisible(false);
        if (isShowing() && getWantsKeyboardFocus()) grabKeyboardFocus();
        return;
    }
    releaseAllPerformanceInputs();
    if (settings_ != nullptr) settings_->setVisible(false);
    if (browser_ == nullptr) {
        suite::PatchBrowserComponent::Callbacks cb;
        cb.onLoadPatch = [this](const suite::PatchRecord& r) { proc_.loadPatchRecord(r); refreshFromProcessorNow(); };
        cb.onAutoAudition = [this]() { proc_.triggerTestChord(); };
        cb.onStopAudition = [this]() { proc_.stopTestChord(); };
        cb.onSavePatch = [this](const juce::String& n, const juce::String& c) { proc_.saveUserPatch(n, c); };
        cb.onSavePatchAs = cb.onSavePatch;
        cb.onInitPatch = [this]() { proc_.initCurrentVoice(); refreshFromProcessorNow(); };
        cb.onImportFiles = [this]() { browseImportSysex(); };
        cb.onExportSyx = [this]() { browseExportSysex(); };
        cb.onRescan = [this]() { proc_.rebuildPatchManagerBanks(); };
        cb.onClose = [this]() { toggleBrowserOverlay(false); };
        browser_ = std::make_unique<suite::PatchBrowserComponent>(proc_.patchManager(), std::move(cb));
        browser_->setTheme(suite::ToolbarTheme::forTheme(suite::UiTheme::DarkGraphite, juce::Colour(0xffb73235)));
        stage_.addAndMakeVisible(*browser_);
    }
    proc_.rebuildPatchManagerBanks();
    browser_->reload();
    browser_->setVisible(true);
    browser_->toFront(true);
    layoutStage();
}

void OpenAMTX81ZEditor::toggleSettingsOverlay(bool show) {
    if (!show) {
        if (settings_ != nullptr) settings_->setVisible(false);
        if (isShowing() && getWantsKeyboardFocus()) grabKeyboardFocus();
        return;
    }
    releaseAllPerformanceInputs();
    proc_.stopTestChord();
    if (browser_ != nullptr) browser_->setVisible(false);
    suite::ExtendedSettingsDialog::Callbacks cb;
    cb.onSettingsChanged = [this](const suite::ExtendedSettings& s) {
        proc_.applyExtendedSettings(s);
        setWantsKeyboardFocus(s.qwertyCaptureEnabled
                              || proc_.wrapperType == juce::AudioProcessor::wrapperType_Standalone);
        dt81z_.setScrollWheelEnabled(s.scrollWheelEnabled);
    };
    cb.onClose = [this]() { toggleSettingsOverlay(false); };
    auto hw = proc_.buildHardwareRomInfo([this]() { browseRomFile(); });
    suite::ExtendedSettingsCapabilities caps;
    caps.showQuality = false;
    caps.showSafetyBuffer = false;
    caps.showMulticore = false;
    caps.showOpenGl = false;
    caps.showPitchBendOverride = false;
    caps.showMpe = false;
    caps.showMacros = false;
    caps.showTuningControls = false;
    caps.showVoiceControls = false;
    caps.showVintageDrift = false;
    caps.showVoiceSpread = false;
    caps.showTooltips = false;
    caps.showHoverBar = false;
    settings_ = std::make_unique<suite::ExtendedSettingsDialog>(
        proc_.extendedSettings(), &proc_.midiCc(), &proc_.mtsClient(), hw, std::move(cb), "OpenAM-TX81Z", caps);
    settings_->setTheme(suite::ToolbarTheme::forTheme(suite::UiTheme::DarkGraphite, juce::Colour(0xffb73235)));
    stage_.addAndMakeVisible(*settings_);
    settings_->setVisible(true);
    settings_->toFront(true);
    layoutStage();
}

void OpenAMTX81ZEditor::browseRomFile() {
    fileChooser_ = std::make_unique<juce::FileChooser>("Select TX81Z 64 KB ROM (.bin / .rom / .zip)",
                                                       juce::File{}, "*.bin;*.rom;*.zip");
    juce::Component::SafePointer<OpenAMTX81ZEditor> safe(this);
    fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [safe](const juce::FileChooser& fc) {
                                  if (safe == nullptr) return;
                                  const auto f = fc.getResult();
                                  if (!f.existsAsFile()) return;
                                  juce::String msg;
                                  safe->proc_.loadRomFile(f, msg);
                                  safe->showStatusToast(msg);
                                  safe->refreshFromProcessorNow();
                              });
}

void OpenAMTX81ZEditor::browseImportSysex() {
    fileChooser_ = std::make_unique<juce::FileChooser>("Import TX81Z or DX7 SysEx (.syx / .bin)",
                                                       juce::File{}, "*.syx;*.bin");
    juce::Component::SafePointer<OpenAMTX81ZEditor> safe(this);
    fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [safe](const juce::FileChooser& fc) {
                                  if (safe == nullptr) return;
                                  const auto f = fc.getResult();
                                  if (!f.existsAsFile()) return;
                                  juce::String msg;
                                  safe->proc_.loadSysexOrDx7File(f, msg);
                                  safe->showStatusToast(msg);
                                  safe->refreshFromProcessorNow();
                              });
}

void OpenAMTX81ZEditor::browseExportSysex() {
    fileChooser_ = std::make_unique<juce::FileChooser>("Save Current TX81Z Voice (.syx)",
                                                       juce::File::getSpecialLocation(juce::File::userDesktopDirectory)
                                                           .getChildFile("tx81z_voice.syx"),
                                                       "*.syx");
    juce::Component::SafePointer<OpenAMTX81ZEditor> safe(this);
    fileChooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                              [safe](const juce::FileChooser& fc) {
                                  if (safe == nullptr) return;
                                  const auto f = fc.getResult();
                                  if (f == juce::File{}) return;
                                  const bool ok = safe->proc_.exportCurrentVoiceSysex(f);
                                  safe->showStatusToast(ok ? "SAVED .SYX" : "SAVE FAILED");
                              });
}

void OpenAMTX81ZEditor::showStatusToast(const juce::String& msg) {
    toastText_ = msg;
    toastTicks_ = 75;
    repaint();
}

bool OpenAMTX81ZEditor::isInterestedInFileDrag(const juce::StringArray& files) {
    for (const auto& p : files) {
        const auto ext = juce::File(p).getFileExtension().toLowerCase();
        if (ext == ".bin" || ext == ".rom" || ext == ".zip" || ext == ".syx")
            return true;
    }
    return false;
}

void OpenAMTX81ZEditor::fileDragEnter(const juce::StringArray&, int, int) {
    dragActive_ = true;
    repaint();
}

void OpenAMTX81ZEditor::fileDragExit(const juce::StringArray&) {
    dragActive_ = false;
    repaint();
}

void OpenAMTX81ZEditor::filesDropped(const juce::StringArray& files, int, int) {
    dragActive_ = false;
    for (const auto& p : files) {
        const juce::File f(p);
        juce::String msg;
        if (proc_.loadRomFile(f, msg)) {
            showStatusToast(msg);
            refreshFromProcessorNow();
            continue;
        }
        if (proc_.loadSysexOrDx7File(f, msg)) {
            showStatusToast(msg);
            refreshFromProcessorNow();
        }
    }
    repaint();
}

} // namespace tx81z
