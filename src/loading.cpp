#include "loading.h"

#include <algorithm>
#include <cstdlib>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

#include "raylib.h"
#include "external/glad.h"
#define GLFW_INCLUDE_NONE
#include "external/glfw/include/GLFW/glfw3.h"

#ifdef _WIN32
extern "C" __declspec(dllimport) void* __stdcall GetCurrentThread();
extern "C" __declspec(dllimport) int   __stdcall SetThreadPriority(void*, int);
#endif

namespace game::bg {

namespace {
struct Job { const std::function<void()>* work; bool done = false; };
std::mutex              gLock;
std::condition_variable gDone;
std::deque<Job*>        gJobs;
std::atomic<bool>       gCancel{ false };
double                  gLongest = 0.0;
thread_local bool       tWorker = false;
thread_local bool       tContext = false;
GLFWwindow*             gShared[2] = {};
using Clock = std::chrono::steady_clock;
} // namespace

void Enter() {
    tWorker = true;
#ifdef _WIN32
    SetThreadPriority(GetCurrentThread(), -1); // The game being displayed goes first
#endif
}

bool InWorker() { return tWorker; }

void MakeContexts() {
    GLFWwindow* main = glfwGetCurrentContext();
    if (!main || !std::getenv("APEX_TWOCONTEXTS")) return; // Off: on a real card the driver holds the window all the same, and works slower (see prepare.h)
    for (GLFWwindow*& w : gShared) {
        glfwDefaultWindowHints();
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        glfwWindowHint(GLFW_FOCUSED, GLFW_FALSE);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3); // As raylib asks for the window
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_FALSE);
        glfwWindowHint(GLFW_SAMPLES, 4);
        w = glfwCreateWindow(16, 16, "", nullptr, main);
        if (!w) { TraceLog(LOG_WARNING, "[LOAD] pas de second acces a la carte graphique"); break; }
    }
    if (glfwGetCurrentContext() != main) glfwMakeContextCurrent(main);
}

void TakeContext(int which) {
    if (!gShared[which]) return;
    glfwMakeContextCurrent(gShared[which]);
    tContext = glfwGetCurrentContext() == gShared[which];
}

void LeaveContext() {
    if (!tContext) return;
    glFinish();
    glfwMakeContextCurrent(nullptr);
    tContext = false;
}

void KeepFocusElsewhere() { glfwSetWindowAttrib(glfwGetCurrentContext(), GLFW_FOCUS_ON_SHOW, GLFW_FALSE); }
bool SharesCard() { return gShared[0] != nullptr; }
bool HasContext() { return tContext; }

void OnGpu(const std::function<void()>& work) {
    if (tContext) work(); else OnMain(work);
}

void OnMain(const std::function<void()>& work) {
    if (!tWorker) { work(); return; }
    if (tContext) glFinish(); // What this worker made is complete before the window uses it
    Job job{ &work };
    std::unique_lock<std::mutex> l(gLock);
    gJobs.push_back(&job);
    gDone.wait(l, [&] { return job.done; });
}

void Pump(double seconds) {
    const auto end = Clock::now() + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(seconds));
    std::unique_lock<std::mutex> l(gLock);
    auto idleSince = Clock::time_point{};
    while (true) {
        // Never a timed wait here: the timer of Windows ticks every 15.6 ms, which held the whole game at 64 pictures per second.
        // Nothing to do: back at once. After a piece, the next one often comes right away: a short look, without sleeping
        if (gJobs.empty()) {
            const auto now = Clock::now();
            if (now >= end || now - idleSince > std::chrono::microseconds(700)) return;
            l.unlock();
            std::this_thread::yield();
            l.lock();
            continue;
        }
        Job* job = gJobs.front();
        gJobs.pop_front();
        l.unlock();
        const auto t0 = Clock::now();
        (*job->work)();
        gLongest = std::max(gLongest, std::chrono::duration<double>(Clock::now() - t0).count());
        l.lock();
        job->done = true;
        gDone.notify_all();
        idleSince = Clock::now();
        if (idleSince >= end) return;
    }
}

double LongestJob(bool reset) { const double v = gLongest; if (reset) gLongest = 0.0; return v; }
void   Cancel(bool on) { gCancel = on; }
bool   Cancelled()     { return gCancel; }

} // namespace game::bg
