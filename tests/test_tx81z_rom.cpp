// SPDX-License-Identifier: MPL-2.0
#include "DumpPath.h"
#include "hw/Tx81zPatch.h"
#include "hw/Tx81zRom.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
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

} // namespace

int main() {
    // Verify SHA-256 against NIST "abc" vector first.
    const uint8_t abc[3] = {'a', 'b', 'c'};
    check(tx81z::computeSha256Hex(abc, 3)
          == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
          "SHA-256 NIST abc");

    // Verify INIT VOICE packing round-trip.
    const auto init = tx81z::makeInitVoice();
    check(init.name() == "INIT VOICE", "INIT VOICE name");
    uint8_t packed78[78]{};
    tx81z::packRom78Voice(init, packed78);
    const auto round78 = tx81z::unpackRom78Voice(packed78);
    check(round78.vced == init.vced && round78.aced == init.aced, "ROM 78-byte round-trip");

    // Verify CRS table order at 43/44, 46/47 and 49/50 (ROM B1:$9E18).
    check(tx81z::crsToDt2Mul(43) == 0x1A && tx81z::crsToDt2Mul(44) == 0x29, "CRS 43/44 ROM order");
    check(tx81z::crsToDt2Mul(46) == 0x1B && tx81z::crsToDt2Mul(47) == 0x39, "CRS 46/47 ROM order");
    check(tx81z::crsToDt2Mul(49) == 0x1C && tx81z::crsToDt2Mul(50) == 0x2B, "CRS 49/50 ROM order");

    const std::string dumpDir = tx81z_test::findDumpDir();
    if (!std::filesystem::exists(dumpDir)) {
        std::printf("SKIP: local ROM dump directory not present\n");
        return (gFails == 0) ? 0 : 1;
    }

    struct Case { const char* zip; const char* member; const char* sha; uint32_t crc; };
    const Case cases[] = {
        {"yamaha_tx81z_v1.0.zip", "TX81Z 27512 Image First Version 1_0.BIN", "1b303ccf7c0af340094994a284e07c2b0cd3d1693ca22022b130b4f7412c82ba", 0x2f9628fau},
        {"yamaha_tx81z_v1.1.zip", "TX81Z-v1.1.bin", "73b1e728c55f08a98fcca562404727a7b39184eb00b5784af1856f523cc3ba71", 0x3e78db9fu},
        {"yamaha_tx81z_v1.2.zip", "TX81Z-v1.2.bin", "3bf18c7f176b7642e8b2d12dd16ac6888ca079c7c2524ed47f5309e5403a42de", 0x8378f744u},
        {"yamaha_tx81z_v1.3.zip", "TX81Z-v1.3.bin", "92c57dadc2d320e37f3a0290892e7d1510cb003d56301efc6b20424a3ac1cfd6", 0x7abd5a61u},
        {"yamaha_tx81z_v1.4.zip", "TX81Z-v1.4.bin", "a06d42d7c41432906f8cc503ef62b3437e3f62855f374a812156bb1e88e2b709", 0x694a13e2u},
        {"yamaha_tx81z_v1.5.zip", "TX81Z 27512 Image Version 1_5.BIN", "9a9c6a5fa3661e108d0957bb142fdba0978b0164b5d16324328557588783fde0", 0x64ab615bu},
        {"yamaha_tx81z_v1.6.zip", "TX81Z-v1.6.bin", "ecd71519bd6d41a3b57cfdbd466133b3d30fedb933ca1acca93a5bb2d38f38de", 0xab9b7347u},
        {"yamaha_tx81z_v1.6_1988-02-03.zip", "TX81Z V1.6 03-Feb-88.bin", "eef7132d774e7349be6fc2d93db53ca731e1180f0beeff96583ed82b0ba8f33d", 0x45fa0ed7u},
    };

    for (const auto& c : cases) {
        const auto data = tx81z_test::readZipMember(dumpDir + "/" + c.zip, c.member);
        check(data.size() == tx81z::kRomSize, c.zip);
        if (data.size() != tx81z::kRomSize)
            continue;
        const auto m = tx81z::identifyTx81zRom(data.data(), data.size());
        check(m.valid && m.knownHash, c.member);
        check(m.sha256 == c.sha, c.sha);
        check(m.crc32 == c.crc, c.member);
        check(tx81z::extractRomVoiceName(data.data(), 0) == "GrandPiano", "A01 GrandPiano");
        check(tx81z::extractRomVoiceName(data.data(), 78) == "LatelyBass", "C15 LatelyBass");
        check(tx81z::extractRomVoiceName(data.data(), 127) == "Efem Toms ", "D32 Efem Toms ");
        check(tx81z::extractRomPerfName(data.data(), 0) == "AcustcGuit", "PF01 AcustcGuit");
        check(tx81z::extractRomPerfName(data.data(), 23) == "Percolator", "PF24 Percolator");

        // The ROM packs the CRS table as (mul << 2) | dt2, at an offset that differs per version.
        uint8_t romCrs[64]{};
        for (uint8_t crs = 0; crs < 64; ++crs)
            romCrs[crs] = static_cast<uint8_t>(((tx81z::crsToDt2Mul(crs) & 0x0F) << 2) | (tx81z::crsToDt2Mul(crs) >> 4));
        check(std::search(data.begin(), data.end(), std::begin(romCrs), std::end(romCrs)) != data.end(), "CRS table matches ROM");

        // Verify all 128 voices round-trip through 78-byte and 128-byte VMEM packing.
        std::vector<tx81z::VoicePatch> bank;
        for (size_t i = 0; i < 128; ++i) {
            const auto v = tx81z::unpackRom78Voice(data.data() + tx81z::kRomVoicesOffset + i * tx81z::kRomVoiceStride);
            uint8_t vmem[128]{};
            tx81z::packVmem128Voice(v, vmem);
            const auto v2 = tx81z::unpackVmem128Voice(vmem);
            check(v2.vced == v.vced && v2.aced == v.aced, "VMEM 128 round-trip");
            if (i < 32)
                bank.push_back(v);
        }
        const auto syx = tx81z::encodeVmemBankSysex(bank);
        check(syx.size() == 4104 && syx[4] == 0x20 && syx[5] == 0x00, "VMEM bulk 4104 B");
        const auto parsed = tx81z::parseTx81zSysex(syx.data(), syx.size());
        check(parsed.voices.size() == 32 && parsed.voices[0].name() == "GrandPiano", "VMEM parse");
    }

    std::printf("test_tx81z_rom: %d failures\n", gFails);
    return (gFails == 0) ? 0 : 1;
}
