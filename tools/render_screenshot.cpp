// SPDX-License-Identifier: MPL-2.0
// Headless screenshot & macro-crop renderer for visual quality inspection rounds.
#include "../src/plugin/PluginEditor.h"
#include "../src/plugin/PluginProcessor.h"

#include <juce_gui_basics/juce_gui_basics.h>
#include <cstdio>

namespace {

bool savePng(const juce::Image& img, const juce::File& file) {
    file.getParentDirectory().createDirectory();
    juce::FileOutputStream out(file);
    if (!out.openedOk())
        return false;
    juce::PNGImageFormat png;
    return png.writeImageToStream(img, out);
}

juce::Image renderComponent(juce::Component& comp, int w, int h, float scale = 1.0f) {
    comp.setSize(w, h);
    const int pw = static_cast<int>(std::lround(static_cast<float>(w) * scale));
    const int ph = static_cast<int>(std::lround(static_cast<float>(h) * scale));
    juce::Image img(juce::Image::ARGB, pw, ph, true, juce::SoftwareImageType());
    juce::Graphics g(img);
    g.addTransform(juce::AffineTransform::scale(scale));
    comp.paintEntireComponent(g, true);
    return img;
}

} // namespace

int main(int argc, char** argv) {
    juce::ScopedJuceInitialiser_GUI guiInit;
    const juce::File outDir = (argc > 1) ? juce::File::getCurrentWorkingDirectory().getChildFile(argv[1])
                                         : juce::File::getCurrentWorkingDirectory().getChildFile("shots");
    outDir.createDirectory();

    tx81z::OpenAMTX81ZProcessor proc;
    proc.prepareToPlay(48000.0, 256);

    // Load C15 LatelyBass for iconic preview snapshot.
    const auto romEnv = juce::SystemStats::getEnvironmentVariable("OPENAM_TX81Z_ROM_PATH", {});
    const juce::File romZip = romEnv.isNotEmpty()
        ? juce::File(romEnv)
        : juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
              .getChildFile("OpenAM-TX81Z/ROMs/TX81Z-v1.6.bin");
    if (romZip.existsAsFile()) {
        juce::String msg;
        proc.loadRomFile(romZip, msg);
    }
    proc.selectBankPatch("tx81z_c", 14); // C15 LatelyBass
    auto v = proc.readUiSnapshot().voice;
    proc.setSelectedOpMask(0x01);

    tx81z::OpenAMTX81ZEditor ed(proc);

    // 1. preview.png (expanded, clean idle state, frozen scope).
    proc.setSnapshotShowcase(v, 0x04, 0x0F, 8192, 0, {}, true);
    ed.setDt81zExpanded(true);
    ed.refreshFromProcessorNow();
    const auto preview = renderComponent(ed, 1440, ed.currentLogicalHeight(), 1.0f);
    savePng(preview, outDir.getChildFile("preview.png"));

    // 2. compact.png (DT-81Z collapsed).
    ed.setDt81zExpanded(false);
    ed.refreshFromProcessorNow();
    savePng(renderComponent(ed, 1440, ed.currentLogicalHeight(), 1.0f), outDir.getChildFile("compact.png"));

    // 3. lit.png (expanded, active chord, deflected wheels, glowing DT-81Z backlit switches & TX81Z LEDs).
    v.vced[69] = 1; // PORTA ON
    v.vced[63] = 1; // MONO
    v.vced[70] = 1; // CHORUS
    v.vced[58] = 1; // LFO SYNC
    v.vced[52] = 4; // ALG 5
    proc.setSelectedOpMask(0x05); // OP1 + OP3 selected
    proc.setSnapshotShowcase(v, 0x0E, 0x3F, 13400, 96, {48, 52, 55, 60, 63, 67}, true);
    ed.setDt81zExpanded(true);
    ed.refreshFromProcessorNow();
    savePng(renderComponent(ed, 1440, ed.currentLogicalHeight(), 1.0f), outDir.getChildFile("lit.png"));

    // 4. 0.75x scaled view.
    savePng(renderComponent(ed, 1080, static_cast<int>(std::lround(ed.currentLogicalHeight() * 0.75)), 1.0f),
            outDir.getChildFile("scale_075x.png"));

    // 5. 2x macro crops (LCD + brand, TX81Z buttons, DT-81Z pots/switches, wheel bay, keybed).
    const auto hi = renderComponent(ed, 1440, ed.currentLogicalHeight(), 2.0f);
    auto crop2x = [&](int x, int y, int w, int h, const char* name) {
        savePng(hi.getClippedImage({x * 2, y * 2, w * 2, h * 2}), outDir.getChildFile(name));
    };
    crop2x(0, 34, 210, 136, "crop_power.png");
    crop2x(195, 44, 440, 120, "crop_lcd.png");
    crop2x(640, 44, 740, 120, "crop_tx81z_buttons.png");
    crop2x(60, 410, 560, 340, "crop_dt81z_pots.png");
    crop2x(620, 620, 300, 270, "crop_dt81z_ops.png");
    crop2x(0, 200, 180, 155, "crop_wheels.png");
    crop2x(160, 200, 420, 155, "crop_keybed.png");

    // 6. refcard.png & perform.png showing TX81Z side-bay tabs.
    ed.sideBay().setTab(tx81z::SideBay::Tab::RefCard);
    savePng(renderComponent(ed, 1440, ed.currentLogicalHeight(), 1.0f), outDir.getChildFile("refcard.png"));
    ed.sideBay().setTab(tx81z::SideBay::Tab::Perform);
    savePng(renderComponent(ed, 1440, ed.currentLogicalHeight(), 1.0f), outDir.getChildFile("perform.png"));

    // 7. fixed_hz.png (OP1 in FIXED frequency mode showing exact Hz readout in SideBay VOICE card & hover banner).
    ed.sideBay().setTab(tx81z::SideBay::Tab::Voice);
    proc.setSelectedOpMask(0x01);
    auto vFix = v;
    vFix.aced[3 * 5 + 0] = 1; // OP1 FIX = ON
    vFix.aced[3 * 5 + 1] = 2; // FIX RANGE = 2 (~1 kHz band)
    vFix.aced[3 * 5 + 2] = 4; // FINE = 4
    vFix.vced[3 * 13 + 11] = 16; // CRS = 16
    proc.setSnapshotShowcase(vFix, 0x04, 0x01, 8192, 0, {60}, true);
    ed.refreshFromProcessorNow();
    ed.sideBay().setHoverReadout("OP1 FREQ COARSE", tx81z::Dt81zPanel::formatControlValue(tx81z::kDt81zControls[43], 16, true, 4, 2));
    savePng(renderComponent(ed, 1440, ed.currentLogicalHeight(), 1.0f), outDir.getChildFile("fixed_hz.png"));

    std::printf("Rendered screenshots to %s\n", outDir.getFullPathName().toRawUTF8());
    return 0;
}
