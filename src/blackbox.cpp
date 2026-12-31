#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define NOGDI            // Names shared with raylib
#define CloseWindow      WinCloseWindow
#define ShowCursor       WinShowCursor
#include <windows.h>
#include <psapi.h>
#undef CloseWindow
#undef ShowCursor
#undef DrawText
#undef DrawTextEx
#undef LoadImage
#undef PlaySound
#endif

#include "blackbox.h"

#include "external/glad.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <mutex>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

namespace game::blackbox {

#ifdef _WIN32
namespace {

constexpr double kSilence   = 1.0;   // Seconds without a sign of life of the main loop. Windows resets the card after 2
constexpr double kPeriod    = 5.0;   // Between two writings when all is well
constexpr int    kRing      = 6;     // Pictures followed on the graphics card
constexpr int    kMaxStages = 20;
constexpr int    kKept      = 5;     // Journals of games that did not close properly

struct Second { double at = 0.0; int frames = 0; float worst = 0.0f, gpu = 0.0f, stageMs = 0.0f; const char* stage = ""; Facts f; int ramMb = 0, cardMb = -1; };

HANDLE            gFile = INVALID_HANDLE_VALUE, gWake = nullptr, gWritten = nullptr;
std::thread*      gThread = nullptr; // Never destroyed: leaving without Close must stay possible
std::atomic<bool> gStop{ false }, gOpen{ false };
DWORD             gMainId = 0;
double            gFreq = 1.0;
long long         gT0 = 0;
SYSTEMTIME        gBorn{};
std::string       gCard;

// Signs of life, written by the main thread without any lock
std::atomic<long long>    gBeat{ 0 };
std::atomic<const char*>  gStep{ "" }, gSent{ "" }, gCardAt{ "" };
std::atomic<unsigned int> gFrame{ 0 }, gSentFrame{ 0 }, gCardFrame{ 0 };
std::atomic<int>          gCardMb{ -1 };

std::mutex              gLock; // Everything below. Never held during a call to the driver
Facts                   gFacts;
std::string             gSettings;
std::deque<std::string> gEvents;
std::deque<Second>      gSeconds;

// Thread that crashed: the writer does the work
struct Crash { DWORD code = 0; void* at = nullptr; };
Crash             gCrash;
std::atomic<bool> gCrashed{ false };
LPTOP_LEVEL_EXCEPTION_FILTER gPrevious = nullptr;

long long Ticks() { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart; }
double    Since(long long t) { return static_cast<double>(Ticks() - t) / gFreq; }

template <typename... Args> std::string Text(const char* format, Args... args) {
    char b[400];
    std::snprintf(b, sizeof(b), format, args...);
    return b;
}
std::string Date(const SYSTEMTIME& t) { return Text("%02d/%02d/%04d %02d:%02d:%02d", t.wDay, t.wMonth, t.wYear, t.wHour, t.wMinute, t.wSecond); }

int RamMb() {
    PROCESS_MEMORY_COUNTERS_EX c{};
    c.cb = sizeof(c);
    return K32GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&c), sizeof(c)) ? static_cast<int>(c.PrivateUsage >> 20) : -1;
}

// The player holds the title bar or a menu of the window: Windows keeps the main loop, nothing is wrong
bool WindowHeld() {
    GUITHREADINFO g{};
    g.cbSize = sizeof(g);
    return GetGUIThreadInfo(gMainId, &g) && (g.flags & (GUI_INMOVESIZE | GUI_INMENUMODE | GUI_SYSTEMMENUMODE | GUI_POPUPMENUMODE)) != 0;
}

std::string Weapons(const Facts& f) {
    std::string out;
    auto add = [&](int n, const char* name) { if (n > 0) out += Text("%s%d %s", out.empty() ? "" : ", ", n, name); };
    add(f.rockets, "roquette(s)"); add(f.missiles, "missile(s)"); add(f.shells, "obus de mortier"); add(f.mines, "mine(s)"); add(f.vortices, "trou(s) noir(s)");
    add(f.strikes, "cercle(s) de frappe orbitale"); add(f.potatoes, "patate(s) chaude(s)"); add(f.ghosts, "fantome(s)"); add(f.tracers, "balle(s)"); add(f.shockwaves, "onde(s) de choc");
    return out.empty() ? "aucune" : out;
}

std::string Report(const std::string& state) {
    SYSTEMTIME now;
    GetLocalTime(&now);
    MEMORYSTATUSEX pc{};
    pc.dwLength = sizeof(pc);
    GlobalMemoryStatusEx(&pc);
    std::string o = std::string("JOURNAL ") + kGameTitle + " " + kGameVersion + "\nEtat : " + state + "\nLance le " + Date(gBorn) + ", derniere ecriture le " + Date(now) + "\nCarte : " + gCard + "\n";
    std::lock_guard<std::mutex> hold(gLock);
    o += "Reglages : " + gSettings + "\n\nDERNIER INSTANT CONNU\n";
    o += Text("Jeu : image %u, etape \"%s\", dernier signe de vie il y a %.1f s\n", gFrame.load(), gStep.load(), Since(gBeat));
    o += Text("Carte graphique : dernier ordre envoye = image %u, \"%s\". ", gSentFrame.load(), gSent.load());
    if (gCardFrame) o += Text("Dernier point atteint, vu par le jeu = image %u, debut de \"%s\"\n", gCardFrame.load(), gCardAt.load());
    else            o += "Avancement inconnu\n";
    const Facts& f = gFacts;
    o += Text("Ecran : %s. Ville %s, plan %u\n", f.screen, DmCityLabel(f.city), f.seed);
    if (f.match) {
        o += Text("Partie n. %d (%s, %d joueur(s)), a %.1f s. Voitures : %d sur %d\n", f.match_no, !f.online ? "solo" : f.host ? "en ligne, hote" : "en ligne, invite", f.players, f.clock, f.carsAlive, f.cars);
        o += Text("Voiture : %.0f km/h en (%.0f, %.0f, %.0f), arme %s\n", f.speed, f.pos.x, f.pos.y, f.pos.z, f.weapon);
    }
    o += "Armes actives : " + Weapons(f) + "\n";
    o += Text("Effets : %d particules, %d gravats, %d morceaux, %d epaves, %d immeuble(s) qui tombent\n", f.particles, f.debris, f.bits, f.wrecks, f.falling);
    o += Text("Memoire : jeu %d Mo, PC %d Mo libres (occupee a %d %%), carte graphique ", RamMb(), static_cast<int>(pc.ullAvailPhys >> 20), static_cast<int>(pc.dwMemoryLoad));
    o += gCardMb >= 0 ? Text("%d Mo libres\n", gCardMb.load()) : std::string("inconnue\n");
    o += "\nSECONDE PAR SECONDE (images, image la plus longue, carte graphique au pire et son etape la plus longue, memoires en Mo)\n";
    for (const Second& s : gSeconds)
        o += Text("%8.1f s  %4d im.  %6.1f ms  carte %6.1f ms (%s %.1f)  jeu %d  carte libre %d  part. %d  armes : ", s.at, s.frames, s.worst, s.gpu, s.stage, s.stageMs, s.ramMb, s.cardMb, s.f.particles) + Weapons(s.f) + "\n";
    o += "\nEVENEMENTS\n";
    for (const std::string& e : gEvents) o += e + "\n";
    for (size_t i = o.find('\n'); i != std::string::npos; i = o.find('\n', i + 2)) o.replace(i, 1, "\r\n");
    return o;
}

void Save(const std::string& state) {
    const std::string o = Report(state);
    DWORD n = 0;
    SetFilePointer(gFile, 0, nullptr, FILE_BEGIN);
    WriteFile(gFile, o.data(), static_cast<DWORD>(o.size()), &n, nullptr);
    SetEndOfFile(gFile);
    FlushFileBuffers(gFile); // On the disk even if the whole PC stops
}

void Remember(const std::string& line) {
    std::lock_guard<std::mutex> hold(gLock);
    gEvents.push_back(Text("%8.1f s  ", Since(gT0)) + line);
    if (gEvents.size() > 60) gEvents.pop_front();
}

std::string CrashPlace() {
    HMODULE m = nullptr;
    char    name[MAX_PATH] = "?";
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<const char*>(gCrash.at), &m)) GetModuleFileNameA(m, name, MAX_PATH);
    const char* file = std::strrchr(name, '\\'); // The folder may carry the name of the user
    return Text("ERREUR 0x%08lX dans %s + 0x%llX", gCrash.code, file ? file + 1 : name, static_cast<unsigned long long>(static_cast<const char*>(gCrash.at) - reinterpret_cast<const char*>(m)));
}

LONG WINAPI OnCrash(EXCEPTION_POINTERS* e) {
    if (gOpen && !gCrashed.exchange(true)) {
        gCrash = { e->ExceptionRecord->ExceptionCode, e->ExceptionRecord->ExceptionAddress };
        SetEvent(gWake);
        WaitForSingleObject(gWritten, 2000); // Never longer: the game must be able to close
    }
    return gPrevious ? gPrevious(e) : EXCEPTION_CONTINUE_SEARCH;
}

void Watch() {
    double lastWrite = -kPeriod;
    bool   silent = false, toldHeld = false;
    double longest = 0.0;
    std::string at;
    while (!gStop) {
        WaitForSingleObject(gWake, 200);
        if (gCrashed) { Save(CrashPlace()); SetEvent(gWritten); return; }
        if (gStop) return;
        const double now = Since(gT0), quiet = Since(gBeat);
        const bool   held = quiet > kSilence && WindowHeld();
        if (quiet > kSilence && !held) {
            if (!silent) { silent = true; at = gStep.load(); }
            longest = quiet;
            if (now - lastWrite >= (quiet < 12.0 ? 1.0 : kPeriod) || longest < kSilence + 0.25) { Save(Text("BLOCAGE depuis %.1f s, a l'etape \"%s\"", quiet, at.c_str())); lastWrite = now; }
            continue;
        }
        if (silent && !held) {
            silent = false;
            Remember(Text("Le jeu ne repondait plus pendant %.1f s, a l'etape \"%s\", puis il est reparti", longest, at.c_str()));
            lastWrite = -kPeriod;
        }
        if (held && !toldHeld) Remember("Fenetre tenue par le joueur");
        toldHeld = held;
        if (now - lastWrite >= kPeriod) { Save("EN COURS"); lastWrite = now; }
    }
}

// ---- Progress of the graphics card: one time stamp at the beginning of each stage, read without ever waiting

struct Followed { unsigned int q[kMaxStages]{}; const char* name[kMaxStages]{}; unsigned int frame = 0; int asked = 0, read = 0; uint64_t first = 0, last = 0; };
Followed gRing[kRing];
int      gWriteAt = 0, gReadAt = 0; // Pictures, not places
bool     gTiming = false;
int      gMemoryKind = 0;           // 1 = AMD, 2 = NVIDIA
double   gNextMemory = 0.0;
Second   gNow;                      // Being filled, main thread only
long long gFrameFrom = 0;

void FinishPicture(const Followed& p) { gNow.gpu = std::max(gNow.gpu, static_cast<float>(static_cast<double>(p.last - p.first) * 1e-6)); }

void Poll() {
    while (gReadAt < gWriteAt || (gTiming && gReadAt == gWriteAt)) {
        Followed& p = gRing[gReadAt % kRing];
        while (p.read < p.asked) {
            GLuint ready = 0;
            glGetQueryObjectuiv(p.q[p.read], GL_QUERY_RESULT_AVAILABLE, &ready);
            if (!ready) return;
            GLuint64 t = 0;
            glGetQueryObjectui64v(p.q[p.read], GL_QUERY_RESULT, &t);
            if (p.read == 0) p.first = t;
            else {
                const float ms = static_cast<float>(static_cast<double>(t - p.last) * 1e-6);
                if (ms > gNow.stageMs) { gNow.stageMs = ms; gNow.stage = p.name[p.read - 1]; }
            }
            p.last = t;
            gCardAt = p.name[p.read]; gCardFrame = p.frame;
            ++p.read;
        }
        if (gReadAt == gWriteAt) return; // Picture still being sent
        FinishPicture(p);
        ++gReadAt;
    }
}

void AskMemory() {
    GLint v[4] = { -1, -1, -1, -1 };
    if (gMemoryKind == 1)      glGetIntegerv(0x87FC, v); // GL_TEXTURE_FREE_MEMORY_ATI, in KB
    else if (gMemoryKind == 2) glGetIntegerv(0x9049, v); // GL_GPU_MEMORY_INFO_CURRENT_AVAILABLE_VIDMEM_NVX
    gCardMb = v[0] >= 0 ? v[0] / 1024 : -1;
}

// The previous game did not close properly: its journal is kept under another name
void KeepOld(const fs::path& dir, const fs::path& file) {
    HANDLE h = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return; // None, or another game is running
    char  b[300] = {};
    DWORD n = 0;
    FILETIME w{}, l{};
    SYSTEMTIME t{};
    ReadFile(h, b, sizeof(b) - 1, &n, nullptr);
    GetFileTime(h, nullptr, nullptr, &w);
    CloseHandle(h);
    if (n == 0 || std::strstr(b, "Etat : FERME")) return;
    FileTimeToLocalFileTime(&w, &l); FileTimeToSystemTime(&l, &t);
    std::error_code ec;
    fs::rename(file, dir / Text("blocage_%04d-%02d-%02d_%02d%02d%02d.txt", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond), ec);
    std::vector<fs::path> kept;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        const std::wstring name = it->path().filename().wstring();
        if (name.rfind(L"blocage_", 0) == 0 && it->path().extension() == L".txt") kept.push_back(it->path());
    }
    std::sort(kept.begin(), kept.end()); // The date is in the name
    for (size_t i = 0; i + kKept < kept.size(); ++i) fs::remove(kept[i], ec);
}
} // namespace

bool IsOpen() { return gOpen; }

void Open(const std::string& savesDir, const std::string& card) {
    if (gOpen) return;
    const fs::path dir(savesDir), file = dir / "journal_partie.txt";
    KeepOld(dir, file);
    gFile = CreateFileW(file.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (gFile == INVALID_HANDLE_VALUE) return; // Second game in the same folder: it goes without
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    gFreq = static_cast<double>(f.QuadPart);
    gT0 = gFrameFrom = Ticks();
    gBeat = gT0;
    GetLocalTime(&gBorn);
    gMainId = GetCurrentThreadId();
    gCard   = card;
    gWake    = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    gWritten = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (glQueryCounter) for (Followed& p : gRing) glGenQueries(kMaxStages, p.q);
    GLint n = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &n);
    for (GLint i = 0; i < n; ++i) {
        const char* e = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, static_cast<GLuint>(i)));
        if (e && std::strcmp(e, "GL_ATI_meminfo") == 0) gMemoryKind = 1;
        if (e && std::strcmp(e, "GL_NVX_gpu_memory_info") == 0) gMemoryKind = 2;
    }
    gOpen     = true;
    gPrevious = SetUnhandledExceptionFilter(OnCrash);
    gThread   = new std::thread(Watch);
}

void Close() {
    if (!gOpen) return;
    gStop = true;
    SetEvent(gWake);
    gThread->join();
    SetUnhandledExceptionFilter(gPrevious);
    gOpen = false;
    Save("FERME NORMALEMENT");
    CloseHandle(gFile); CloseHandle(gWake); CloseHandle(gWritten);
    gFile = INVALID_HANDLE_VALUE;
}

void Step(const char* name) {
    if (!gOpen) return;
    gStep = name;
    gBeat = Ticks();
}

void Frame() {
    if (!gOpen) return;
    const long long now = Ticks();
    gNow.worst = std::max(gNow.worst, static_cast<float>(static_cast<double>(now - gFrameFrom) / gFreq * 1000.0));
    gFrameFrom = now;
    ++gNow.frames;
    if (gTiming) { gTiming = false; ++gWriteAt; }
    Poll();
    ++gFrame;
    if (glQueryCounter && gWriteAt - gReadAt < kRing) { // Otherwise the card is late: this picture is not followed
        Followed& p = gRing[gWriteAt % kRing];
        p.frame = gFrame; p.asked = p.read = 0; p.first = p.last = 0;
        gTiming = true;
    }
    const double at = Since(gT0);
    if (at >= gNextMemory) { gNextMemory = at + 3.0; AskMemory(); }
    if (at - gNow.at >= 1.0) {
        const double since = at;
        std::lock_guard<std::mutex> hold(gLock);
        gNow.at = at; gNow.f = gFacts; gNow.ramMb = RamMb(); gNow.cardMb = gCardMb;
        gSeconds.push_back(gNow);
        if (gSeconds.size() > 30) gSeconds.pop_front();
        gNow = Second{};
        gNow.at = since;
    }
}

void Draw(const char* name) {
    if (!gOpen) return;
    Step(name);
    if (!gTiming) return;
    Poll();
    Followed& p = gRing[gWriteAt % kRing];
    if (p.asked >= kMaxStages) return;
    p.name[p.asked] = name;
    glQueryCounter(p.q[p.asked++], GL_TIMESTAMP);
    gSentFrame = gFrame.load(); gSent = name;
}

void Event(const std::string& line) { if (gOpen) Remember(line); }

void Tell(const Facts& f) {
    if (!gOpen) return;
    std::lock_guard<std::mutex> hold(gLock);
    gFacts = f;
}

void TellSettings(const Settings& s, int percent) {
    if (!gOpen) return;
    const std::string t = Text("%s%s%s%s, %s, reflets %d, ombres %d, detail %d, definition %d %%, %s%s%s%s", s.visualQuality == VisualQuality::Realistic ? "Realiste" : "Standard",
        s.celShading ? ", cel-shading" : "", s.inkOutlines ? ", contours" : "", s.lightMode ? ", allege" : "",
        s.antialiasing == AntiAliasing::MSAA ? "MSAA" : s.antialiasing == AntiAliasing::FXAA ? "FXAA" : "sans anticrenelage", s.reflections, s.shadows, s.cityDetail, std::min(s.renderScale, percent),
        s.postProcessing ? "finition" : "sans finition", s.steadyImage ? ", image stable" : "", s.chaseRearviewMirror ? ", retroviseur" : "", s.vsync ? ", synchro verticale" : "");
    bool changed = false;
    { std::lock_guard<std::mutex> hold(gLock); changed = t != gSettings; gSettings = t; }
    if (changed) Remember("Reglages : " + t);
}

#else
void Open(const std::string&, const std::string&) {}
bool IsOpen() { return false; }
void Close() {}
void Frame() {}
void Step(const char*) {}
void Draw(const char*) {}
void Event(const std::string&) {}
void Tell(const Facts&) {}
void TellSettings(const Settings&, int) {}
#endif

} // namespace game::blackbox
