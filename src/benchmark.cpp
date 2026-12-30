#include "benchmark.h"

#include "raylib.h"
#include "external/glad.h"

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <numeric>
#include <thread>

namespace game {

namespace {
float Mean(const std::vector<float>& v) { return v.empty() ? 0.0f : std::accumulate(v.begin(), v.end(), 0.0f) / static_cast<float>(v.size()); }

template <typename... Args> std::string Line(const char* format, Args... args) {
    char b[256];
    std::snprintf(b, sizeof(b), format, args...);
    return std::string(b) + "\r\n";
}
} // namespace

void FrameMeter::Start() {
    if (!q_[0]) glGenQueries(kLag, q_);
    Collect(true);
    ms_.clear(); gpu_.clear(); cpu_.clear();
    last_ = GetTime();
}

void FrameMeter::Collect(bool wait) {
    for (int k = 0; k < kLag; ++k) {
        const int i = (at_ + k) % kLag;
        if (!asked_[i]) continue;
        GLuint ready = 0;
        glGetQueryObjectuiv(q_[i], GL_QUERY_RESULT_AVAILABLE, &ready);
        if (!ready && !wait) return;
        GLuint64 ns = 0;
        glGetQueryObjectui64v(q_[i], GL_QUERY_RESULT, &ns);
        asked_[i] = false;
        gpu_.push_back(static_cast<float>(static_cast<double>(ns) * 1e-6));
    }
}

void FrameMeter::BeginFrame() {
    Collect(false);
    begun_  = GetTime();
    timing_ = !asked_[at_];
    if (timing_) glBeginQuery(GL_TIME_ELAPSED, q_[at_]);
}

void FrameMeter::EndFrame() {
    if (timing_) { glEndQuery(GL_TIME_ELAPSED); asked_[at_] = true; at_ = (at_ + 1) % kLag; }
    cpu_.push_back(static_cast<float>((GetTime() - last_) * 1000.0)); // From the previous picture: simulation included
}

void FrameMeter::Shown() {
    const double now = GetTime();
    ms_.push_back(static_cast<float>((now - last_) * 1000.0));
    last_ = now;
}

void FrameMeter::Stop() { Collect(true); }

void FrameMeter::Shutdown() { if (q_[0]) glDeleteQueries(kLag, q_); *this = FrameMeter{}; }

float FrameMeter::Fps() const { const float m = Mean(ms_); return m > 0.0f ? 1000.0f / m : 0.0f; }

float FrameMeter::LowFps() const {
    if (ms_.empty()) return 0.0f;
    std::vector<float> s = ms_;
    std::sort(s.begin(), s.end(), std::greater<float>());
    s.resize(std::max<size_t>(1, s.size() / 100));
    return 1000.0f / std::max(0.001f, Mean(s));
}

float FrameMeter::GpuMs() const { return Mean(gpu_); }
float FrameMeter::CpuMs() const { return Mean(cpu_); }

std::string BenchmarkReport::Text() const {
    auto gl = [](GLenum e) { const char* s = reinterpret_cast<const char*>(glGetString(e)); return std::string(s ? s : "?"); };
    const int m = GetCurrentMonitor();
    char when[40] = {};
    const std::time_t now = std::time(nullptr);
    if (const std::tm* t = std::localtime(&now)) std::strftime(when, sizeof(when), "%d/%m/%Y %H:%M", t);
    std::string out;
    out += Line("%s %s", kGameTitle, kGameVersion);
    out += Line("Mesure du %s%s", when, complete ? "" : " (interrompue)");
    out += "\r\n";
    out += Line("Carte graphique : %s", gl(GL_RENDERER).c_str());
    out += Line("Pilote          : %s", gl(GL_VERSION).c_str());
    out += Line("Processeur      : %u fils", std::thread::hardware_concurrency());
    out += Line("Image           : %d x %d, ecran a %d Hz", GetScreenWidth(), GetScreenHeight(), GetMonitorRefreshRate(m));
    out += "\r\n";
    out += Line("%-10s %-24s %11s %7s %9s %11s %11s", "Ville", "Niveau", "Image 3D", "FPS", "1% bas", "Carte (ms)", "Proc. (ms)");
    for (const BenchmarkRow& r : rows) {
        char size[24];
        std::snprintf(size, sizeof(size), "%dx%d", r.width, r.height);
        out += Line("%-10s %-24s %11s %7.0f %9.0f %11.2f %11.2f", r.city.c_str(), r.name.c_str(), size, r.fps, r.low, r.gpu, r.cpu);
    }
    if (!savings.empty()) {
        out += "\r\n";
        out += Line("%s", "Chaque optimisation coupee a son tour, niveau Ultra, image fixe (temps de la carte graphique)");
        for (const BenchmarkSaving& s : savings)
            out += Line("%-10s %-32s avec %6.2f ms, sans %6.2f ms (%+.0f %%)", s.city.c_str(), s.name.c_str(), s.gpuWith, s.gpuWithout, s.gpuWithout > 0.0f ? (s.gpuWith / s.gpuWithout - 1.0f) * 100.0f : 0.0f);
    }
    out += "\r\n";
    out += Line("%s", "FPS : moyenne. 1% bas : moyenne des images les plus lentes. La limite de FPS et la synchronisation verticale sont coupees pendant la mesure.");
    return out;
}

std::string BenchmarkReport::Save(const std::string& fallbackDir) const {
    const std::string text = Text();
    for (std::string dir : { std::string(GetApplicationDirectory()), fallbackDir }) {
        if (!dir.empty() && dir.back() != '/' && dir.back() != '\\') dir += '/';
        const std::string path = dir + "mesure_fps.txt";
        std::ofstream f(path, std::ios::binary | std::ios::trunc);
        if (f << text && f.flush()) return path;
    }
    return "";
}

} // namespace game
