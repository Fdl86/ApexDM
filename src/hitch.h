#pragma once

#include "raylib.h"
#include <algorithm>
#include <cstdio>
#include <string>

namespace game {

// Where the time of a slow picture went. One line per slow picture in saves/freezes.txt, nothing the rest of the time
class HitchLog {
public:
    void Open(const std::string& dir, const char* name = "/freezes.txt") { path_ = dir + name; }
    void Begin() { last_ = start_ = GetTime(); count_ = 0; }
    void Mark(const char* name) {
        const double t = GetTime();
        if (count_ < kMax) parts_[count_++] = { name, static_cast<float>((t - last_) * 1000.0) };
        last_ = t;
    }
    void End(const char* where, float limitMs) {
        const float total = static_cast<float>((GetTime() - start_) * 1000.0);
        average_ += (std::min(total, 100.0f) - average_) * 0.05f;
        if (path_.empty() || lines_ >= 400 || total < std::max(limitMs, average_ * 1.8f)) return; // Slow all the time is not a freeze
        ++lines_;
        char line[96];
        std::snprintf(line, sizeof(line), "%8.2f s  %6.1f ms  %-10s", GetTime(), total, where);
        text_ += line;
        for (int i = 0; i < count_; ++i) if (parts_[i].ms >= 1.0f) { std::snprintf(line, sizeof(line), "  %s %.1f", parts_[i].name[0] ? parts_[i].name : "-", parts_[i].ms); text_ += line; }
        text_ += '\n';
    }

    void Note(const std::string& line) { text_ += line + "\n"; }
    void Close() { // At the end: nothing is written while playing
        if (path_.empty()) return;
        if (FILE* f = std::fopen(path_.c_str(), "w")) { std::fwrite(text_.data(), 1, text_.size(), f); std::fclose(f); }
    }

private:
    static constexpr int kMax = 24;
    struct Part { const char* name; float ms; } parts_[kMax]{};
    std::string path_, text_;
    double      start_ = 0.0, last_ = 0.0;
    float       average_ = 8.0f;
    int         count_ = 0, lines_ = 0;
};

} // namespace game
