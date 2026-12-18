// SPDX-License-Identifier: MIT
// Evolved from OpenAM-TX802 HD44780 (Copyright (c) 2026 Alan Marcero).
#pragma once

#include <array>
#include <cstdint>
#include <string>

namespace tx81z {

class HD44780 {
public:
    static constexpr int COLS = 16;
    static constexpr int ROWS = 2;

    HD44780();

    void reset();
    void writeCommand(uint8_t cmd);
    void writeData(uint8_t data);
    uint8_t readStatus() const;
    uint8_t readData();

    struct Snapshot {
        std::array<uint8_t, COLS> line0{};
        std::array<uint8_t, COLS> line1{};
        std::array<uint8_t, 64> cgram{};
        bool displayOn = true;
        bool cursorOn = false;
        bool blinkOn = false;
        int cursorRow = 0;
        int cursorCol = 0;

        bool operator==(const Snapshot& o) const = default;
    };

    Snapshot snapshot() const;
    std::string lineString(int row) const;
    static Snapshot fromStrings(const std::string& row0, const std::string& row1);
    static std::array<uint8_t, 8> getGlyph(uint8_t code, const std::array<uint8_t, 64>& cgram);

private:
    std::array<uint8_t, 128> ddram_{};
    std::array<uint8_t, 64> cgram_{};
    uint8_t addrCounter_ = 0;
    bool inCgram_ = false;
    bool increment_ = true;
    bool displayShift_ = false;
    bool displayOn_ = true;
    bool cursorOn_ = false;
    bool blinkOn_ = false;
    uint8_t readBuf_ = 0;
};

} // namespace tx81z
