// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <array>
#include <cstdint>
#include <string>

namespace tx81z {

// Single source of truth for all 37 DT-81Z trim pots and 17 backlit switches
// measured from the official straight-on DT-81Z photo (278 x 163 mm, 1.7055:1).
constexpr double kDt81zAspect = 278.0 / 163.0;
constexpr int kDt81zPotCount = 37;
constexpr int kDt81zSwitchCount = 17;
constexpr float kDt81zPotRadiusNormW = 0.0145f; // T18 cap + bushing visual radius
constexpr float kDt81zSwWidthNorm = 0.0505f;
constexpr float kDt81zSwHeightNorm = 0.0440f;

constexpr float kDtCol[11] = {
    0.1304f, 0.2032f, 0.2761f, 0.3489f, 0.4218f, 0.4946f,
    0.5675f, 0.6403f, 0.7132f, 0.7860f, 0.8589f
};
constexpr float kDtRow[5] = { 0.1645f, 0.3198f, 0.5056f, 0.6920f, 0.8470f };
constexpr float kDtOpRow[4] = { 0.6132f, 0.6914f, 0.7695f, 0.8467f };

enum class DtTarget : uint8_t {
    GlobalVced = 0, // group 0x12, paramIndex = vced[param]
    GlobalAced,     // group 0x13, paramIndex = aced[param]
    GlobalEfeds,    // group 0x10 0x7C, paramIndex = efeds[param]
    OpVced,         // group 0x12, wireSlot * 13 + paramIndex
    OpAced,         // group 0x13, wireSlot * 5 + paramIndex
    OpSelect,       // UI-only OP SEL 1..4 (paramIndex = 0..3 for OP1..OP4)
    OpEnable,       // group 0x12 param 93 (paramIndex = 0..3 for OP1..OP4)
    InitVoice       // momentary INIT voice action
};

enum class DtControlKind : uint8_t { Pot = 0, Switch = 1 };

struct DtControlDef {
    DtControlKind kind;
    DtTarget target;
    uint8_t paramIndex;
    uint8_t minVal;
    uint8_t maxVal;
    float nx; // center X in [0, 1] of DT-81Z faceplate
    float ny; // center Y in [0, 1] of DT-81Z faceplate
    const char* idStem; // APVTS id (or suffix appended to "opN_" for per-op)
    const char* label1; // verbatim line 1 silkscreen
    const char* label2; // verbatim line 2 silkscreen (may be "")
    const char* readoutName;
};

struct DtBarDef {
    float x0;
    float x1;
    float y;
    float h;
    const char* title;
};

constexpr float kDtFrameL = 0.0825f;
constexpr float kDtFrameR = 0.9145f;
constexpr float kDtFrameT = 0.1086f;
constexpr float kDtFrameB = 0.9360f;
constexpr float kDtBarH = 0.0235f;

constexpr std::array<DtBarDef, 10> kDt81zBars {{
    {0.0825f, 0.9145f, 0.1086f, kDtBarH, "GLOBAL"},
    {0.0825f, 0.1715f, 0.2580f, kDtBarH, "ALGO"},
    {0.1765f, 0.4590f, 0.2580f, kDtBarH, "DELAY"},
    {0.4640f, 0.6060f, 0.2580f, kDtBarH, "PAN"},
    {0.6110f, 0.6790f, 0.2580f, kDtBarH, "REVERB"},
    {0.6840f, 0.7520f, 0.2580f, kDtBarH, "CHORUS"},
    {0.7570f, 0.9145f, 0.2580f, kDtBarH, ""},
    {0.0825f, 0.6060f, 0.4370f, kDtBarH, "LFO"},
    {0.0825f, 0.7450f, 0.6170f, kDtBarH, "OPERATORS"},
    {0.7500f, 0.9145f, 0.5170f, kDtBarH, "OPERATORS"},
}};

constexpr std::array<DtControlDef, kDt81zPotCount + kDt81zSwitchCount> kDt81zControls {{
    // Row 1: GLOBAL (8 pots + 2 switches)
    {DtControlKind::Pot,    DtTarget::GlobalVced,  61, 0,   3, kDtCol[0],  kDtRow[0], "ams",        "AMP MOD",    "SENSE", "AMP MOD SENSE"},
    {DtControlKind::Pot,    DtTarget::GlobalVced,  60, 0,   7, kDtCol[1],  kDtRow[0], "pms",        "P-MOD",      "SENSE", "PITCH MOD SENSE"},
    {DtControlKind::Pot,    DtTarget::GlobalVced,  64, 0,  12, kDtCol[2],  kDtRow[0], "pbr",        "P-BEND",     "RANGE", "PITCH BEND RANGE"},
    {DtControlKind::Pot,    DtTarget::GlobalVced,  72, 0,  99, kDtCol[3],  kDtRow[0], "mw_amp",     "MW AMP",     "RANGE", "MOD WHEEL AMP"},
    {DtControlKind::Pot,    DtTarget::GlobalVced,  71, 0,  99, kDtCol[4],  kDtRow[0], "mw_pitch",   "MW PITCH",   "RANGE", "MOD WHEEL PITCH"},
    {DtControlKind::Pot,    DtTarget::GlobalVced,  53, 0,   7, kDtCol[5],  kDtRow[0], "fbl",        "FB",         "LEVEL", "FEEDBACK LEVEL"},
    {DtControlKind::Pot,    DtTarget::GlobalVced,  62, 0,  48, kDtCol[6],  kDtRow[0], "trps",       "TRANSPOSE",  "",      "TRANSPOSE"},
    {DtControlKind::Pot,    DtTarget::GlobalVced,  66, 0,  99, kDtCol[7],  kDtRow[0], "porta_time", "PORTA",      "TIME",  "PORTAMENTO TIME"},
    {DtControlKind::Switch, DtTarget::GlobalVced,  65, 0,   1, kDtCol[8],  kDtRow[0], "porta_mode", "PORTA",      "MODE",  "PORTAMENTO MODE"},
    {DtControlKind::Switch, DtTarget::GlobalVced,  69, 0,   1, kDtCol[9],  kDtRow[0], "porta_on",   "PORTA",      "ON",    "PORTAMENTO"},

    // Row 2: ALGO / DELAY / PAN / REVERB / CHORUS / POLY MONO / INIT (7 pots + 4 switches)
    {DtControlKind::Pot,    DtTarget::GlobalVced,  52, 0,   7, kDtCol[0],  kDtRow[1], "alg",        "ALGO",       "",      "ALGORITHM"},
    {DtControlKind::Pot,    DtTarget::GlobalEfeds,  0, 0, 127, kDtCol[1],  kDtRow[1], "ef_dtime",   "DELAY",      "TIME",  "EFFECT DELAY TIME"},
    {DtControlKind::Pot,    DtTarget::GlobalEfeds,  1, 0,  48, kDtCol[2],  kDtRow[1], "ef_dpitch",  "PITCH",      "SHIFT", "EFFECT PITCH SHIFT"},
    {DtControlKind::Pot,    DtTarget::GlobalEfeds,  2, 0,   7, kDtCol[3],  kDtRow[1], "ef_dfb",     "FEEDBACK",   "",      "EFFECT FEEDBACK"},
    {DtControlKind::Pot,    DtTarget::GlobalEfeds,  3, 0,  99, kDtCol[4],  kDtRow[1], "ef_dlvl",    "LEVEL",      "",      "EFFECT LEVEL"},
    {DtControlKind::Switch, DtTarget::GlobalEfeds,  5, 0,   1, kDtCol[5],  kDtRow[1], "ef_pdir",    "DIRECTION",  "",      "PAN DIRECTION"},
    {DtControlKind::Pot,    DtTarget::GlobalEfeds,  6, 0,  99, kDtCol[6],  kDtRow[1], "ef_prng",    "RANGE",      "",      "PAN RANGE"},
    {DtControlKind::Pot,    DtTarget::GlobalAced,  20, 0,   7, kDtCol[7],  kDtRow[1], "reverb",     "REVERB",     "",      "REVERB RATE"},
    {DtControlKind::Switch, DtTarget::GlobalVced,  70, 0,   1, kDtCol[8],  kDtRow[1], "chorus",     "CHORUS",     "",      "CHORUS"},
    {DtControlKind::Switch, DtTarget::GlobalVced,  63, 0,   1, kDtCol[9],  kDtRow[1], "poly_mono",  "POLY",       "MONO",  "POLY / MONO"},
    {DtControlKind::Switch, DtTarget::InitVoice,    0, 0,   1, kDtCol[10], kDtRow[1], "",           "INIT",       "",      "INIT VOICE"},

    // Row 3: LFO (6 pots + 1 switch)
    {DtControlKind::Pot,    DtTarget::GlobalVced,  59, 0,   3, kDtCol[0],  kDtRow[2], "lfw",        "WAVEFORM",   "",      "LFO WAVEFORM"},
    {DtControlKind::Pot,    DtTarget::GlobalVced,  54, 0,  99, kDtCol[1],  kDtRow[2], "lfs",        "SPEED",      "",      "LFO SPEED"},
    {DtControlKind::Pot,    DtTarget::GlobalVced,  55, 0,  99, kDtCol[2],  kDtRow[2], "lfd",        "DELAY",      "",      "LFO DELAY"},
    {DtControlKind::Pot,    DtTarget::GlobalVced,  56, 0,  99, kDtCol[3],  kDtRow[2], "pmd",        "PITCH",      "",      "LFO PITCH DEPTH"},
    {DtControlKind::Pot,    DtTarget::GlobalVced,  57, 0,  99, kDtCol[4],  kDtRow[2], "amd",        "AMP",        "",      "LFO AMP DEPTH"},
    {DtControlKind::Pot,    DtTarget::GlobalEfeds,  4, 0,   2, kDtCol[5],  kDtRow[2], "ef_psel",    "MOD",        "SOURCE","PAN MOD SOURCE"},
    {DtControlKind::Switch, DtTarget::GlobalVced,  58, 0,   1, kDtCol[6],  kDtRow[2], "lfo_sync",   "SYNC",       "",      "LFO SYNC"},

    // Row 4: OPERATORS top (9 pots)
    {DtControlKind::Pot,    DtTarget::OpAced,       3, 0,   7, kDtCol[0],  kDtRow[3], "wave",       "WAVE",       "",      "OP WAVEFORM"},
    {DtControlKind::Pot,    DtTarget::OpVced,       0, 0,  31, kDtCol[1],  kDtRow[3], "ar",         "ATTACK",     "RATE",  "OP ATTACK RATE"},
    {DtControlKind::Pot,    DtTarget::OpVced,       1, 0,  31, kDtCol[2],  kDtRow[3], "d1r",        "DECAY1",     "RATE",  "OP DECAY 1 RATE"},
    {DtControlKind::Pot,    DtTarget::OpVced,       2, 0,  31, kDtCol[3],  kDtRow[3], "d2r",        "DECAY2",     "RATE",  "OP DECAY 2 RATE"},
    {DtControlKind::Pot,    DtTarget::OpVced,       4, 0,  15, kDtCol[4],  kDtRow[3], "d1l",        "DECAY1",     "LEVEL", "OP DECAY 1 LEVEL"},
    {DtControlKind::Pot,    DtTarget::OpVced,       3, 0,  15, kDtCol[5],  kDtRow[3], "rr",         "RELEASE",    "RATE",  "OP RELEASE RATE"},
    {DtControlKind::Pot,    DtTarget::OpVced,       7, 0,   7, kDtCol[6],  kDtRow[3], "ebs",        "EG",         "BIAS",  "OP EG BIAS SENS"},
    {DtControlKind::Pot,    DtTarget::OpAced,       4, 0,   3, kDtCol[7],  kDtRow[3], "egsft",      "EG",         "SHIFT", "OP EG SHIFT"},
    {DtControlKind::Pot,    DtTarget::OpVced,       9, 0,   7, kDtCol[8],  kDtRow[3], "kvs",        "KEY",        "VEL",   "OP KEY VELOCITY"},

    // Row 5: OPERATORS bottom (7 pots + 2 switches; both col 1 & 2 printed FIXED / RANGE on hardware)
    {DtControlKind::Pot,    DtTarget::OpVced,      12, 0,   6, kDtCol[0],  kDtRow[4], "det",        "DETUNE",     "",      "OP DETUNE"},
    {DtControlKind::Pot,    DtTarget::OpAced,       1, 0,   7, kDtCol[1],  kDtRow[4], "fixrg",      "FIXED",      "RANGE", "OP FIXED RANGE"},
    {DtControlKind::Switch, DtTarget::OpAced,       0, 0,   1, kDtCol[2],  kDtRow[4], "fix",        "FIXED",      "RANGE", "OP RATIO / FIXED"},
    {DtControlKind::Pot,    DtTarget::OpVced,      10, 0,  99, kDtCol[3],  kDtRow[4], "out",        "LEVEL",      "",      "OP OUTPUT LEVEL"},
    {DtControlKind::Pot,    DtTarget::OpVced,       5, 0,  99, kDtCol[4],  kDtRow[4], "ls",         "LEVEL",      "SCALE", "OP LEVEL SCALING"},
    {DtControlKind::Pot,    DtTarget::OpVced,       6, 0,   3, kDtCol[5],  kDtRow[4], "rs",         "RATE",       "SCALE", "OP RATE SCALING"},
    {DtControlKind::Pot,    DtTarget::OpVced,      11, 0,  63, kDtCol[6],  kDtRow[4], "crs",        "FREQ",       "",      "OP FREQ COARSE"},
    {DtControlKind::Pot,    DtTarget::OpAced,       2, 0,  15, kDtCol[7],  kDtRow[4], "fine",       "FREQ RANGE", "FINE",  "OP FREQ FINE"},
    {DtControlKind::Switch, DtTarget::OpVced,       8, 0,   1, kDtCol[8],  kDtRow[4], "ame",        "AMP",        "MOD",   "OP AMP MOD ENABLE"},

    // Right OPERATORS SEL / ON/OFF (8 switches)
    {DtControlKind::Switch, DtTarget::OpSelect,     0, 0,   1, kDtCol[9],  kDtOpRow[0], "",         "", "", "SELECT OP 1"},
    {DtControlKind::Switch, DtTarget::OpSelect,     1, 0,   1, kDtCol[9],  kDtOpRow[1], "",         "", "", "SELECT OP 2"},
    {DtControlKind::Switch, DtTarget::OpSelect,     2, 0,   1, kDtCol[9],  kDtOpRow[2], "",         "", "", "SELECT OP 3"},
    {DtControlKind::Switch, DtTarget::OpSelect,     3, 0,   1, kDtCol[9],  kDtOpRow[3], "",         "", "", "SELECT OP 4"},
    {DtControlKind::Switch, DtTarget::OpEnable,     0, 0,   1, kDtCol[10], kDtOpRow[0], "op_on_1",  "", "", "OP 1 ON/OFF"},
    {DtControlKind::Switch, DtTarget::OpEnable,     1, 0,   1, kDtCol[10], kDtOpRow[1], "op_on_2",  "", "", "OP 2 ON/OFF"},
    {DtControlKind::Switch, DtTarget::OpEnable,     2, 0,   1, kDtCol[10], kDtOpRow[2], "op_on_3",  "", "", "OP 3 ON/OFF"},
    {DtControlKind::Switch, DtTarget::OpEnable,     3, 0,   1, kDtCol[10], kDtOpRow[3], "op_on_4",  "", "", "OP 4 ON/OFF"},
}};

inline bool isPerOpTarget(DtTarget t) {
    return t == DtTarget::OpVced || t == DtTarget::OpAced;
}

inline std::string dtParamId(const DtControlDef& def, int op1to4) {
    if (def.idStem == nullptr || def.idStem[0] == '\0')
        return {};
    if (isPerOpTarget(def.target))
        return "op" + std::to_string(op1to4) + "_" + def.idStem;
    return def.idStem;
}

} // namespace tx81z
