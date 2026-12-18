// SPDX-License-Identifier: MPL-2.0
#include "DumpPath.h"
#include "dsp/Dx7ToTx81z.h"
#include "dsp/TX81ZStandaloneEngine.h"
#include "hw/Tx81zPatch.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

int gFails = 0;

void check(bool cond, const char* msg) {
    if (cond)
        return;
    std::fprintf(stderr, "FAIL: %s\n", msg);
    ++gFails;
}

std::vector<uint8_t> readZipMember(const std::string& zipPath, const std::string& member) {
    const std::string tmp = "/tmp/tx81z_dx7_bank.bin";
    const std::string cmd = "unzip -p \"" + zipPath + "\" \"" + member + "\" > \"" + tmp + "\" 2>/dev/null";
    if (std::system(cmd.c_str()) != 0)
        return {};
    std::ifstream in(tmp, std::ios::binary);
    std::vector<uint8_t> out((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::remove(tmp.c_str());
    return out;
}

bool isVoiceLegal(const tx81z::VoicePatch& v) {
    tx81z::VoicePatch copy = v;
    tx81z::clampVoicePatch(copy);
    for (uint8_t b : v.vced) {
        if ((b & 0x80u) != 0) return false;
    }
    for (uint8_t b : v.aced) {
        if ((b & 0x80u) != 0) return false;
    }
    return copy.vced == v.vced && copy.aced == v.aced;
}

} // namespace

int main() {
    // Also verify standalone engine plays INIT VOICE cleanly at 440 Hz.
    {
        tx81z::TX81ZStandaloneEngine eng;
        eng.noteOn(69, 100);
        std::vector<float> l(4800, 0.0f), r(4800, 0.0f);
        eng.processAudio(l.data(), r.data(), 4800, 48000.0);
        float peak = 0.0f;
        for (size_t i = 0; i < l.size(); ++i)
            peak = std::max(peak, std::max(std::fabs(l[i]), std::fabs(r[i])));
        check(peak > 0.05f && peak <= 1.0f, "Standalone engine plays INIT VOICE");
        eng.applyParamChange(0x12, 52, 4);
        eng.applyParamChange(0x13, 3, 2);
        eng.applyParamChange(0x11, 52, 7);
        check(eng.currentVoice().algorithm() == 4 && eng.currentVoice().aced[3] == 2,
              "Standalone engine accepts 0x12/0x13 and ignores 0x11");
    }

    const std::string dumpDir = tx81z_test::findDumpDir();
    const std::string zp = dumpDir.empty() ? std::string{} : (dumpDir + "/yamaha_dx7_voice-rom-cartridges.zip");
    if (!std::filesystem::exists(zp)) {
        std::printf("SKIP: DX7 ROM cartridge archive not present\n");
        return (gFails == 0) ? 0 : 1;
    }

    const char* members[4] = {
        "yamaha_dx7_voicerom_cartridges/yamaha_dx7_voicerom1_bank-a.bin",
        "yamaha_dx7_voicerom_cartridges/yamaha_dx7_voicerom1_bank-b.bin",
        "yamaha_dx7_voicerom_cartridges/yamaha_dx7_voicerom2_bank-a.bin",
        "yamaha_dx7_voicerom_cartridges/yamaha_dx7_voicerom2_bank-b.bin",
    };

    tx81z::TX81ZStandaloneEngine eng;
    int total = 0;
    int audible = 0;
    bool anyBad = false;
    for (int b = 0; b < 4; ++b) {
        const auto raw = readZipMember(zp, members[b]);
        check(raw.size() == tx81z::kDx7RawBankBytes, members[b]);
        bool anyHi = false;
        for (uint8_t x : raw) {
            if ((x & 0x80u) != 0) anyHi = true;
        }
        check(!anyHi, "DX7 ROM bank has 0 bytes >= 0x80");

        std::vector<tx81z::VoicePatch> converted;
        check(tx81z::parseAndConvertDx7Bank(raw.data(), raw.size(), converted), "DX7 raw bank parse");
        check(converted.size() == 32, "DX7 converted count == 32");

        // Wrap in 4,104 B DX7 VMEM .syx and verify runtime .syx import matches.
        std::vector<uint8_t> dxSyx{0xF0, 0x43, 0x00, 0x09, 0x20, 0x00};
        dxSyx.insert(dxSyx.end(), raw.begin(), raw.end());
        dxSyx.push_back(tx81z::yamahaChecksum(raw.data(), raw.size()));
        dxSyx.push_back(0xF7);
        std::vector<tx81z::VoicePatch> fromSyx;
        check(tx81z::parseAndConvertDx7Bank(dxSyx.data(), dxSyx.size(), fromSyx), "DX7 .syx import");
        check(fromSyx.size() == 32 && fromSyx[0].name() == converted[0].name(), "DX7 .syx matches raw");

        // Round-trip converted TX81Z bank through VMEM .syx.
        const auto txSyx = tx81z::encodeVmemBankSysex(converted);
        const auto parsed = tx81z::parseTx81zSysex(txSyx.data(), txSyx.size());
        check(parsed.voices.size() == 32, "TX81Z VMEM round-trip size");

        for (size_t i = 0; i < converted.size(); ++i) {
            ++total;
            check(isVoiceLegal(converted[i]), "Converted voice legal");
            eng.reset();
            eng.loadVoice(converted[i], "DX", static_cast<int>(i));
            eng.noteOn(60, 110);
            std::vector<float> l(9600, 0.0f), r(9600, 0.0f);
            eng.processAudio(l.data(), r.data(), 9600, 48000.0);
            float vp = 0.0f;
            for (size_t s = 0; s < l.size(); ++s) {
                if (!std::isfinite(l[s]) || !std::isfinite(r[s]))
                    anyBad = true;
                vp = std::max(vp, std::max(std::fabs(l[s]), std::fabs(r[s])));
            }
            if (vp <= 1e-3f) {
                std::vector<float> l2(48000, 0.0f), r2(48000, 0.0f);
                eng.processAudio(l2.data(), r2.data(), 48000, 48000.0);
                for (size_t s = 0; s < l2.size(); ++s)
                    vp = std::max(vp, std::max(std::fabs(l2[s]), std::fabs(r2[s])));
            }
            if (vp > 1e-3f)
                ++audible;
        }
        std::printf("Bank %d: [0]=%s [10]=%s [31]=%s\n", b,
                    converted[0].name().c_str(), converted[10].name().c_str(), converted[31].name().c_str());
    }
    std::printf("DX7 total=%d audible=%d bad=%d\n", total, audible, anyBad ? 1 : 0);
    check(total == 128 && audible == 128 && !anyBad, "All 128 converted DX7 voices audible and finite");
    std::printf("test_tx81z_dx7: %d failures\n", gFails);
    return (gFails == 0) ? 0 : 1;
}
