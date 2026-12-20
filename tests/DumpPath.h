// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <vector>

namespace tx81z_test {

inline std::string findDumpDir() {
    if (const char* env = std::getenv("OPENAM_TX81Z_DUMP_DIR")) {
        if (*env != '\0' && std::filesystem::exists(env))
            return env;
    }
    const char* candidates[] = {
        "../synthesizer-dumps/Synthesizers/Yamaha",
        "../../synthesizer-dumps/Synthesizers/Yamaha",
        "../../../synthesizer-dumps/Synthesizers/Yamaha",
    };
    for (const char* p : candidates) {
        if (std::filesystem::exists(p))
            return p;
    }
    return {};
}

inline std::vector<uint8_t> readZipMember(const std::string& zipPath, const std::string& member) {
    std::error_code ec;
    const auto nonce = std::to_string(std::random_device{}());
    const auto tmpDir = std::filesystem::temp_directory_path() / ("openam_tx81z_test_" + nonce);
    std::filesystem::create_directories(tmpDir, ec);
#ifdef _WIN32
    const auto outPath = tmpDir / std::filesystem::path(member);
    const std::string cmd = "\"tar -xf \"" + zipPath + "\" -C \"" + tmpDir.string() + "\" \"" + member + "\" 2>NUL\"";
#else
    const auto outPath = tmpDir / "member.bin";
    const std::string cmd = "unzip -p \"" + zipPath + "\" \"" + member + "\" > \"" + outPath.string() + "\" 2>/dev/null";
#endif
    if (std::system(cmd.c_str()) != 0) {
        std::filesystem::remove_all(tmpDir, ec);
        return {};
    }
    std::ifstream in(outPath, std::ios::binary);
    std::vector<uint8_t> out((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    in.close();
    std::filesystem::remove_all(tmpDir, ec);
    return out;
}

} // namespace tx81z_test
