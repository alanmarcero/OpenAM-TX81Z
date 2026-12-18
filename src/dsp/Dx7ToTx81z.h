// SPDX-License-Identifier: MPL-2.0
#pragma once

#include "../hw/Tx81zPatch.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace tx81z {

constexpr size_t kDx7VmemSize = 128;
constexpr size_t kDx7BankVoices = 32;
constexpr size_t kDx7RawBankBytes = kDx7VmemSize * kDx7BankVoices;

// Clean-room DX7 (6-op) -> TX81Z (4-op) voice converter (no GPL code).
VoicePatch convertDx7VmemToTx81z(const uint8_t* dx7Vmem128);

// Parses raw 4,096 B DX7 ROM cartridge dumps, 4,104 B DX7 VMEM .syx banks, or 163 B VCED .syx.
bool parseAndConvertDx7Bank(const uint8_t* data, size_t len, std::vector<VoicePatch>& outVoices);

} // namespace tx81z
