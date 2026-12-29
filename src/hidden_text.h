#pragma once

// Texts that never appear as such in game.exe (Epic identifiers). It stops the tools that list the texts of a program,
// not someone who takes the time to run the game in a debugger: the real limit is set by the client policy at Epic.

#include <cstddef>
#include <cstdint>
#include <string>

namespace game {

template <size_t N>
struct HiddenText {
    unsigned char data[N] = {};
    uint32_t      seed    = 0;

    static constexpr uint32_t Next(uint32_t s) {
        s ^= s << 13; s ^= s >> 17; s ^= s << 5;
        return s;
    }
    constexpr HiddenText(const char (&text)[N], uint32_t start) : seed(start) {
        uint32_t s = start;
        for (size_t i = 0; i < N; ++i) {
            s = Next(s);
            data[i] = static_cast<unsigned char>(static_cast<unsigned char>(text[i]) ^ (s >> 11));
        }
    }
    std::string Reveal() const {
        volatile uint32_t start = seed; // Read at run time: the compiler cannot write the result in the program
        uint32_t s = start;
        std::string out(N - 1, '\0');
        for (size_t i = 0; i + 1 < N; ++i) {
            s = Next(s);
            out[i] = static_cast<char>(data[i] ^ static_cast<unsigned char>(s >> 11));
        }
        return out;
    }
};

} // namespace game

#define HIDDEN_TEXT(text) ([] { static constexpr ::game::HiddenText<sizeof(text)> h(text, 0x9E3779B9u * (__LINE__ + 7u)); return h.Reveal(); }())
