// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace tx81z {

constexpr size_t kRomSize = 65536;
constexpr size_t kRomVoicesOffset = 0x51C0;
constexpr size_t kRomVoiceCount = 128;
constexpr size_t kRomVoiceStride = 78;
constexpr size_t kRomPerfsOffset = 0x78C0;
constexpr size_t kRomPerfCount = 24;
constexpr size_t kRomPerfStride = 76;
constexpr size_t kRomInitVoiceOffset = 0x0086;
constexpr size_t kRomGreetingOffset = 0x00EF;
constexpr size_t kRomInternalIndexOffset = 0x076B;
constexpr size_t kRomEffectsDefaultOffset = 0x19C9;

struct KnownRom {
    const char* version;
    const char* label;
    uint32_t crc32;
    const char* sha256;
};

struct RomMatch {
    bool valid = false;
    bool knownHash = false;
    std::string version;
    std::string sha256;
    uint32_t crc32 = 0;
};

uint32_t computeCrc32(const uint8_t* data, size_t len);
std::string computeSha256Hex(const uint8_t* data, size_t len);
RomMatch identifyTx81zRom(const uint8_t* data, size_t len);
std::string extractRomVoiceName(const uint8_t* rom64k, size_t index0to127);
std::string extractRomPerfName(const uint8_t* rom64k, size_t index0to23);
std::array<uint8_t, 32> extractInternalVoiceIndices(const uint8_t* rom64k);

} // namespace tx81z
