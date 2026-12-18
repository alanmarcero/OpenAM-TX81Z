// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstdlib>
#include <filesystem>
#include <string>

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

} // namespace tx81z_test
