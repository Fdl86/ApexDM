#pragma once

#include "config.h"

#include <string>
#include <vector>

namespace game {

// Frame rates of one run: how long each picture took, and how much of it the graphics card worked
class FrameMeter {
public:
    void Start();
    void BeginFrame();   // Around everything sent to the graphics card for one picture
    void EndFrame();     // Before the picture is shown
    void Shown();        // After it
    void Stop();         // Collects the last answers of the graphics card
    void Shutdown();

    int   Frames() const { return static_cast<int>(ms_.size()); }
    float Fps() const;
    float LowFps() const;                      // Mean of the slowest hundredth
    float GpuMs() const;                       // 0: the driver does not say
    float CpuMs() const;                       // Simulation and orders, without waiting for the card

private:
    static constexpr int kLag = 6;
    unsigned int       q_[kLag]{};
    bool               asked_[kLag]{};
    int                at_ = 0;
    double             last_ = 0.0, begun_ = 0.0;
    bool               timing_ = false;
    std::vector<float> ms_, gpu_, cpu_;
    void Collect(bool wait);
};

struct BenchmarkRow {
    std::string city, name;
    float fps = 0.0f, low = 0.0f, gpu = 0.0f, cpu = 0.0f;
    int   width = 0, height = 0, frames = 0;
};

// One saving switched off at a time, on a still picture
struct BenchmarkSaving { std::string city, name; float gpuWith = 0.0f, gpuWithout = 0.0f; };

struct BenchmarkReport {
    std::vector<BenchmarkRow>    rows;
    std::vector<BenchmarkSaving> savings;
    bool complete = false;
    std::string Text() const;
    std::string Save(const std::string& fallbackDir) const; // Next to the game, or in the folder of the saves. Returns the path, empty if it failed
};

} // namespace game
