// SPDX-License-Identifier: MPL-2.0
#include "Tx81zRom.h"

#include <cstring>

namespace tx81z {
namespace {

constexpr std::array<KnownRom, 8> kKnownRoms {{
    {"V1.0", "TX81Z V1.0", 0x2f9628fau, "1b303ccf7c0af340094994a284e07c2b0cd3d1693ca22022b130b4f7412c82ba"},
    {"V1.1", "TX81Z V1.1", 0x3e78db9fu, "73b1e728c55f08a98fcca562404727a7b39184eb00b5784af1856f523cc3ba71"},
    {"V1.2", "TX81Z V1.2", 0x8378f744u, "3bf18c7f176b7642e8b2d12dd16ac6888ca079c7c2524ed47f5309e5403a42de"},
    {"V1.3", "TX81Z V1.3", 0x7abd5a61u, "92c57dadc2d320e37f3a0290892e7d1510cb003d56301efc6b20424a3ac1cfd6"},
    {"V1.4", "TX81Z V1.4", 0x694a13e2u, "a06d42d7c41432906f8cc503ef62b3437e3f62855f374a812156bb1e88e2b709"},
    {"V1.5", "TX81Z V1.5", 0x64ab615bu, "9a9c6a5fa3661e108d0957bb142fdba0978b0164b5d16324328557588783fde0"},
    {"V1.6", "TX81Z V1.6 (03-Feb-88)", 0xab9b7347u, "ecd71519bd6d41a3b57cfdbd466133b3d30fedb933ca1acca93a5bb2d38f38de"},
    {"V1.6", "TX81Z V1.6 (03-Feb-88 alt)", 0x45fa0ed7u, "eef7132d774e7349be6fc2d93db53ca731e1180f0beeff96583ed82b0ba8f33d"},
}};

constexpr uint32_t rotr(uint32_t x, uint32_t n) {
    return (x >> n) | (x << (32u - n));
}

constexpr uint32_t kShaK[64] = {
    0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
    0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
    0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
    0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
    0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
    0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
    0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
    0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u
};

void sha256Transform(uint32_t state[8], const uint8_t block[64]) {
    uint32_t w[64]{};
    for (int i = 0; i < 16; ++i) {
        w[i] = (static_cast<uint32_t>(block[i * 4]) << 24)
             | (static_cast<uint32_t>(block[i * 4 + 1]) << 16)
             | (static_cast<uint32_t>(block[i * 4 + 2]) << 8)
             | static_cast<uint32_t>(block[i * 4 + 3]);
    }
    for (int i = 16; i < 64; ++i) {
        const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
        const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
    uint32_t e = state[4], f = state[5], g = state[6], h = state[7];
    for (int i = 0; i < 64; ++i) {
        const uint32_t s1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
        const uint32_t ch = (e & f) ^ ((~e) & g);
        const uint32_t t1 = h + s1 + ch + kShaK[i] + w[i];
        const uint32_t s0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
        const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        const uint32_t t2 = s0 + maj;
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    state[0] += a; state[1] += b; state[2] += c; state[3] += d;
    state[4] += e; state[5] += f; state[6] += g; state[7] += h;
}

uint16_t readBe16(const uint8_t* p) {
    return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | p[1]);
}

bool containsAscii(const uint8_t* data, size_t len, const char* needle) {
    const size_t nlen = std::strlen(needle);
    if (nlen == 0 || len < nlen)
        return false;
    for (size_t i = 0; i + nlen <= len; ++i) {
        if (std::memcmp(data + i, needle, nlen) == 0)
            return true;
    }
    return false;
}

std::string cleanAscii10(const uint8_t* src) {
    std::string out(10, ' ');
    for (size_t i = 0; i < 10; ++i) {
        const uint8_t c = src[i];
        out[i] = (c >= 0x20 && c <= 0x7E) ? static_cast<char>(c) : ' ';
    }
    return out;
}

} // namespace

uint32_t computeCrc32(const uint8_t* data, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b) {
            const uint32_t mask = static_cast<uint32_t>(-static_cast<int32_t>(crc & 1u));
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

std::string computeSha256Hex(const uint8_t* data, size_t len) {
    uint32_t state[8] = {
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
    };
    uint8_t tail[128]{};
    const size_t full = (len / 64u) * 64u;
    for (size_t i = 0; i < full; i += 64u)
        sha256Transform(state, data + i);
    const size_t rem = len - full;
    if (rem > 0)
        std::memcpy(tail, data + full, rem);
    tail[rem] = 0x80;
    const size_t totalTail = (rem < 56u) ? 64u : 128u;
    const uint64_t bitLen = static_cast<uint64_t>(len) * 8u;
    for (int i = 0; i < 8; ++i)
        tail[totalTail - 8 + i] = static_cast<uint8_t>((bitLen >> (56 - i * 8)) & 0xFF);
    sha256Transform(state, tail);
    if (totalTail == 128u)
        sha256Transform(state, tail + 64);

    static constexpr char kHex[] = "0123456789abcdef";
    std::string out(64, '0');
    for (int i = 0; i < 8; ++i) {
        for (int n = 0; n < 8; ++n)
            out[static_cast<size_t>(i * 8 + n)] = kHex[(state[i] >> (28 - n * 4)) & 0xF];
    }
    return out;
}

RomMatch identifyTx81zRom(const uint8_t* data, size_t len) {
    RomMatch m;
    if (data == nullptr || len != kRomSize)
        return m;
    m.crc32 = computeCrc32(data, len);
    m.sha256 = computeSha256Hex(data, len);
    for (const auto& k : kKnownRoms) {
        if (m.sha256 == k.sha256) {
            m.valid = true;
            m.knownHash = true;
            m.version = k.label;
            return m;
        }
    }
    const uint16_t rst0 = readBe16(data + 0x7FFE);
    const uint16_t rst1 = readBe16(data + 0xFFFE);
    const uint16_t cmi0 = readBe16(data + 0x7FEC);
    const uint16_t cmi1 = readBe16(data + 0xFFEC);
    if (rst0 == 0x8000 && rst1 == 0x8000 && cmi0 == cmi1
        && containsAscii(data, len, "LM  8976AE")) {
        m.valid = true;
        m.version = "TX81Z (Custom ROM)";
    }
    return m;
}

std::string extractRomVoiceName(const uint8_t* rom64k, size_t index0to127) {
    if (rom64k == nullptr || index0to127 >= kRomVoiceCount)
        return "          ";
    return cleanAscii10(rom64k + kRomVoicesOffset + index0to127 * kRomVoiceStride + 57);
}

std::string extractRomPerfName(const uint8_t* rom64k, size_t index0to23) {
    if (rom64k == nullptr || index0to23 >= kRomPerfCount)
        return "          ";
    return cleanAscii10(rom64k + kRomPerfsOffset + index0to23 * kRomPerfStride + 66);
}

std::array<uint8_t, 32> extractInternalVoiceIndices(const uint8_t* rom64k) {
    std::array<uint8_t, 32> out{};
    if (rom64k == nullptr)
        return out;
    for (size_t i = 0; i < 32; ++i)
        out[i] = rom64k[kRomInternalIndexOffset + i] < kRomVoiceCount ? rom64k[kRomInternalIndexOffset + i] : 0;
    return out;
}

} // namespace tx81z
