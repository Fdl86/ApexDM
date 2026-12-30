#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "prepare.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

namespace game {

#ifdef _WIN32
namespace {
struct Shared {
    volatile LONG ready, called, shown;
    Passage       passage;
};
LONG Get(const volatile LONG& v) { return InterlockedCompareExchange(const_cast<volatile LONG*>(&v), 0, 0); }

std::wstring SharedName(unsigned long front) { return L"Local\\ApexDeathmatchPassage" + std::to_wstring(front); }

fs::path ThisExe() {
    std::wstring buf(32768, L'\0');
    buf.resize(GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size())));
    return fs::path(buf);
}
Shared* Of(void* view) { return static_cast<Shared*>(view); }

// In the invisible game
Shared* gStage = nullptr;
HANDLE  gFront = nullptr;
} // namespace

bool Understudy::Start() {
    Stop();
    memory_ = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(Shared), SharedName(GetCurrentProcessId()).c_str());
    if (!memory_) return false;
    view_ = MapViewOfFile(memory_, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Shared));
    if (!view_) { Stop(); return false; }
    new (view_) Shared{};
    const fs::path exe = ThisExe();
    std::wstring cmd = L"\"" + exe.wstring() + L"\" --prepare " + std::to_wstring(GetCurrentProcessId());
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_FORCEOFFFEEDBACK;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, BELOW_NORMAL_PRIORITY_CLASS | CREATE_SUSPENDED, nullptr, nullptr, &si, &pi)) { Stop(); return false; }
    // Whatever happens to this game, Windows ends the other one with it, until Release
    if (HANDLE job = CreateJobObjectW(nullptr, nullptr)) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
        info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &info, sizeof(info));
        AssignProcessToJobObject(job, pi.hProcess);
        job_ = job;
    }
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    process_ = pi.hProcess;
    id_ = pi.dwProcessId;
    return true;
}

bool Understudy::Alive() { return process_ && WaitForSingleObject(process_, 0) == WAIT_TIMEOUT; }
int  Understudy::Ready() const { return view_ ? static_cast<int>(Get(Of(view_)->ready)) : 0; }
bool Understudy::Shown() const { return view_ && Get(Of(view_)->shown) != 0; }

void Understudy::HandOver(const Passage& p) {
    if (!view_) return;
    AllowSetForegroundWindow(id_); // The new window may take the keyboard
    Of(view_)->passage = p;
    InterlockedExchange(&Of(view_)->called, 1);
}

void Understudy::Release() {
    if (job_) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
        SetInformationJobObject(job_, JobObjectExtendedLimitInformation, &info, sizeof(info));
        CloseHandle(job_);
    }
    if (process_) CloseHandle(process_);
    process_ = job_ = nullptr;
    Stop();
}

void Understudy::Stop() {
    if (process_) { TerminateProcess(process_, 1); CloseHandle(process_); } // Only ever the process started above
    if (job_)    CloseHandle(job_);
    if (view_)   UnmapViewOfFile(view_);
    if (memory_) CloseHandle(memory_);
    process_ = job_ = view_ = memory_ = nullptr;
}

namespace understudy {
bool Attach(int front) {
    const HANDLE memory = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, SharedName(static_cast<unsigned long>(front)).c_str());
    if (!memory) return false;
    gStage = static_cast<Shared*>(MapViewOfFile(memory, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Shared)));
    CloseHandle(memory); // The view keeps it
    gFront = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(front));
    return gStage && gFront;
}
void SetReady(int step) { if (gStage) InterlockedExchange(&gStage->ready, step); }
bool Called(Passage& out) {
    if (!gStage || Get(gStage->called) == 0) return false;
    out = gStage->passage;
    SetPriorityClass(GetCurrentProcess(), NORMAL_PRIORITY_CLASS);
    return true;
}
void SetShown()  { if (gStage) InterlockedExchange(&gStage->shown, 1); }
bool FrontGone() { return !gFront || WaitForSingleObject(gFront, 0) != WAIT_TIMEOUT; }
} // namespace understudy

#else // Development builds on other systems: everything is prepared in place
namespace { fs::path ThisExe() { return {}; } }
bool Understudy::Start() { return false; }
bool Understudy::Alive() { return false; }
int  Understudy::Ready() const { return 0; }
bool Understudy::Shown() const { return false; }
void Understudy::HandOver(const Passage&) {}
void Understudy::Release() {}
void Understudy::Stop() {}
namespace understudy {
bool Attach(int) { return false; }
void SetReady(int) {}
bool Called(Passage&) { return false; }
void SetShown() {}
bool FrontGone() { return true; }
}
#endif

namespace {
// The driver sorts its work by exe: a new file, or the same one elsewhere, starts from nothing
std::string Stamp(const std::string& card) {
    std::error_code ec;
    const fs::path exe = ThisExe();
    const auto size = fs::file_size(exe, ec);
    const auto time = fs::last_write_time(exe, ec).time_since_epoch().count();
    return exe.u8string() + "|" + std::to_string(size) + "|" + std::to_string(time) + "|" + card;
}
} // namespace

bool IsPrepared(const std::string& savesDir, const std::string& card, int& bootMs) {
    std::ifstream in(fs::path(savesDir) / "effets.txt");
    std::string stamp, ms;
    bootMs = 0;
    if (!std::getline(in, stamp) || stamp != Stamp(card)) return false;
    if (std::getline(in, ms)) bootMs = std::atoi(ms.c_str());
    return true;
}

void NotePrepared(const std::string& savesDir, const std::string& card, int bootMs) {
    std::ofstream out(fs::path(savesDir) / "effets.txt", std::ios::trunc);
    out << Stamp(card) << "\n" << bootMs << "\n";
}

void ForgetPrepared(const std::string& savesDir) {
    std::error_code ec;
    fs::remove(fs::path(savesDir) / "effets.txt", ec);
}

} // namespace game
