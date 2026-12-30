#pragma once

#include <atomic>
#include <functional>

namespace game {

// Called while something long is prepared, on the main thread only: step in progress, and how much of it is done (0..1).
// Empty in the tests: nothing is drawn then
inline std::function<void(const char* step, float done)> loadTick;

// Work done behind the menus. A worker computes; what touches the graphics card is handed to the main thread,
// which does a little of it between two pictures.
namespace bg {

struct Progress { std::atomic<const char*> step{ "" }; std::atomic<float> done{ 0.0f }; };
inline Progress progress;

void Enter();                                      // First line of a worker thread
bool InWorker();
void OnMain(const std::function<void()>& work);    // Runs it on the main thread and waits. Already there: runs it at once
// A worker can own a second access to the graphics card, which shares textures, buffers and shaders with the window (never vertex
// arrays nor framebuffers: those are made with OnMain). The driver then works without holding the picture. 0 = game and cities, 1 = spare shaders
void MakeContexts();                               // Main thread, right after the window opens
void TakeContext(int which);                       // Worker, after Enter. Without a context everything still goes through OnMain
void LeaveContext();                               // Worker, before it ends
bool HasContext();
bool SharesCard();                                 // The extra accesses could be made
void OnGpu(const std::function<void()>& work);     // Here if this worker has its access, otherwise on the main thread
void KeepFocusElsewhere();                         // The window will show itself without taking the keyboard
void Pump(double seconds);                         // Main thread, once per picture: does the waiting work for about that long
double LongestJob(bool reset);                     // Longest single piece of work done by Pump, in seconds
void Cancel(bool on);                              // The city being built is no longer wanted
bool Cancelled();
inline std::atomic<bool> leaving{ false };         // The game is closing: optional work stops where it is
inline bool Leaving() { return leaving; }

} // namespace bg

inline void LoadTick(const char* step, float done) {
    if (bg::InWorker()) { bg::progress.step = step; bg::progress.done = done; }
    else if (loadTick) loadTick(step, done);
}

} // namespace game
