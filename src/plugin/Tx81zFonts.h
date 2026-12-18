// SPDX-License-Identifier: MPL-2.0
#pragma once

#include "BinaryData.h"
#include <juce_graphics/juce_graphics.h>

namespace tx81z {

// Bundled SIL OFL static typefaces (zero reliance on platform system fonts).
class Tx81zFonts final {
public:
    static Tx81zFonts& instance() {
        static Tx81zFonts inst;
        return inst;
    }

    juce::Font condensedBold(float heightPx) const { return makeFont(condensed_, heightPx); }
    juce::Font semiCondBold(float heightPx) const { return makeFont(semiCond_, heightPx); }
    juce::Font boldItalic(float heightPx) const { return makeFont(boldItalic_, heightPx); }
    juce::Font mono(float heightPx) const { return makeFont(mono_, heightPx); }
    juce::Font tech(float heightPx) const { return makeFont(michroma_, heightPx); }

private:
    Tx81zFonts()
        : condensed_(juce::Typeface::createSystemTypefaceFor(
              BinaryData::ArchivoCondensedBold_ttf, BinaryData::ArchivoCondensedBold_ttfSize)),
          semiCond_(juce::Typeface::createSystemTypefaceFor(
              BinaryData::ArchivoSemiCondensedBold_ttf, BinaryData::ArchivoSemiCondensedBold_ttfSize)),
          boldItalic_(juce::Typeface::createSystemTypefaceFor(
              BinaryData::ArchivoBoldItalic_ttf, BinaryData::ArchivoBoldItalic_ttfSize)),
          mono_(juce::Typeface::createSystemTypefaceFor(
              BinaryData::JetBrainsMonoMedium_ttf, BinaryData::JetBrainsMonoMedium_ttfSize)),
          michroma_(juce::Typeface::createSystemTypefaceFor(
              BinaryData::MichromaRegular_ttf, BinaryData::MichromaRegular_ttfSize)) {}

    static juce::Font makeFont(const juce::Typeface::Ptr& tf, float h) {
        if (tf != nullptr)
            return juce::Font(juce::FontOptions(tf).withHeight(h));
        return juce::Font(juce::FontOptions(h));
    }

    juce::Typeface::Ptr condensed_;
    juce::Typeface::Ptr semiCond_;
    juce::Typeface::Ptr boldItalic_;
    juce::Typeface::Ptr mono_;
    juce::Typeface::Ptr michroma_;
};

} // namespace tx81z
