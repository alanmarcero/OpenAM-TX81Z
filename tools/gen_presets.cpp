// SPDX-License-Identifier: MPL-2.0
// One-shot generator for bundled verified .syx banks under presets/.
#include "../tests/DumpPath.h"
#include "dsp/Dx7ToTx81z.h"
#include "hw/Tx81zPatch.h"
#include "hw/Tx81zRom.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

std::vector<uint8_t> unzipMember(const std::string& zipPath, const std::string& member) {
    const std::string tmp = "/tmp/tx81z_gen_tmp.bin";
    const std::string cmd = "unzip -p \"" + zipPath + "\" \"" + member + "\" > \"" + tmp + "\"";
    if (std::system(cmd.c_str()) != 0)
        return {};
    std::ifstream in(tmp, std::ios::binary);
    std::vector<uint8_t> out((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::remove(tmp.c_str());
    return out;
}

void writeFile(const std::filesystem::path& path, const std::vector<uint8_t>& data) {
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    std::printf("%-32s %5zu B  sha256=%s\n",
                path.filename().string().c_str(),
                data.size(),
                tx81z::computeSha256Hex(data.data(), data.size()).c_str());
}

} // namespace

int main(int argc, char** argv) {
    const std::filesystem::path outDir = (argc > 1) ? argv[1] : "presets";
    std::filesystem::create_directories(outDir);

    const std::string dumpDir = tx81z_test::findDumpDir();
    const auto rom = unzipMember(dumpDir + "/yamaha_tx81z_v1.6.zip", "TX81Z-v1.6.bin");
    if (rom.size() != tx81z::kRomSize) {
        std::fprintf(stderr, "Failed to read TX81Z v1.6 ROM\n");
        return 1;
    }

    const auto idx = tx81z::extractInternalVoiceIndices(rom.data());
    std::vector<tx81z::VoicePatch> internal;
    for (uint8_t i : idx)
        internal.push_back(tx81z::unpackRom78Voice(rom.data() + tx81z::kRomVoicesOffset + i * tx81z::kRomVoiceStride));
    writeFile(outDir / "tx81z_factory_internal.syx", tx81z::encodeVmemBankSysex(internal));

    const char* bankFiles[4] = {
        "tx81z_factory_bank_a.syx",
        "tx81z_factory_bank_b.syx",
        "tx81z_factory_bank_c.syx",
        "tx81z_factory_bank_d.syx",
    };
    for (int b = 0; b < 4; ++b) {
        std::vector<tx81z::VoicePatch> voices;
        for (size_t i = 0; i < 32; ++i) {
            const size_t off = tx81z::kRomVoicesOffset + (static_cast<size_t>(b) * 32 + i) * tx81z::kRomVoiceStride;
            voices.push_back(tx81z::unpackRom78Voice(rom.data() + off));
        }
        writeFile(outDir / bankFiles[b], tx81z::encodeVmemBankSysex(voices));
    }

    std::vector<tx81z::PerformancePatch> perfs;
    for (size_t i = 0; i < tx81z::kRomPerfCount; ++i)
        perfs.push_back(tx81z::unpackPmem76(rom.data() + tx81z::kRomPerfsOffset + i * tx81z::kRomPerfStride));
    writeFile(outDir / "tx81z_factory_perfs.syx", tx81z::encodePmemBankSysex(perfs));

    const std::string dxZip = dumpDir + "/yamaha_dx7_voice-rom-cartridges.zip";
    struct DxCase { const char* member; const char* out; };
    const DxCase dxCases[4] = {
        {"yamaha_dx7_voicerom_cartridges/yamaha_dx7_voicerom1_bank-a.bin", "tx81z_dx7_rom1a_4op.syx"},
        {"yamaha_dx7_voicerom_cartridges/yamaha_dx7_voicerom1_bank-b.bin", "tx81z_dx7_rom1b_4op.syx"},
        {"yamaha_dx7_voicerom_cartridges/yamaha_dx7_voicerom2_bank-a.bin", "tx81z_dx7_rom2a_4op.syx"},
        {"yamaha_dx7_voicerom_cartridges/yamaha_dx7_voicerom2_bank-b.bin", "tx81z_dx7_rom2b_4op.syx"},
    };
    for (const auto& c : dxCases) {
        const auto raw = unzipMember(dxZip, c.member);
        std::vector<tx81z::VoicePatch> converted;
        if (!tx81z::parseAndConvertDx7Bank(raw.data(), raw.size(), converted) || converted.size() != 32) {
            std::fprintf(stderr, "Failed to convert %s\n", c.member);
            return 1;
        }
        writeFile(outDir / c.out, tx81z::encodeVmemBankSysex(converted));
    }
    return 0;
}
