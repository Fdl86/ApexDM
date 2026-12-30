#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>

#include "update.h"

// Written by build.cmd and dev\build.ps1: APEX_REPO ("owner/name"), APEX_VERSION and APEX_BUILD
#if __has_include("build_info.h")
#include "build_info.h"
#endif
#ifndef APEX_REPO
#define APEX_REPO ""
#endif
#ifndef APEX_VERSION
#define APEX_VERSION "0.0.0"
#endif
#ifndef APEX_BUILD
#define APEX_BUILD 0
#endif

#include <algorithm>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>
#include <vector>

// raylib.h cannot be included next to windows.h
extern "C" {
unsigned char* DecompressData(const unsigned char* compData, int compDataSize, int* dataSize);
void           MemFree(void* ptr);
}

namespace fs = std::filesystem;

namespace game {

namespace {

using Bytes = std::vector<unsigned char>;

constexpr const char* kPackageName = "ApexDeathmatch.zip";
constexpr const char* kFiles[]     = { "game.exe", "EOSSDK-Win64-Shipping.dll", "README.txt" }; // Nothing else is ever written
constexpr size_t      kMaxPackage  = 100u * 1024u * 1024u;
constexpr const char* kTexturesName = "Textures.zip";
constexpr const char* kTextures[]   = { "0.tex", "1.tex", "2.tex", "3.tex", "4.tex", "5.tex", "6.tex", "7.tex", "leaves.png", "pack.txt" };
constexpr size_t      kMaxTextures  = 160u * 1024u * 1024u;

fs::path ExePath() {
    std::wstring buf(32768, L'\0');
    buf.resize(GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size())));
    return fs::path(buf);
}

bool HttpGet(const std::string& url, size_t maxBytes, size_t expected, Bytes& out, std::atomic<bool>& cancel, std::atomic<float>* progress) {
    out.clear();
    const std::wstring wurl(url.begin(), url.end());
    wchar_t host[256] = {}, path[2048] = {};
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    uc.lpszHostName = host; uc.dwHostNameLength = 255;
    uc.lpszUrlPath  = path; uc.dwUrlPathLength  = 2047;
    if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc)) return false;
    const bool secure = uc.nScheme == INTERNET_SCHEME_HTTPS;

    // WinHTTP keeps no cache and no cookie on the disk
    HINTERNET ses = WinHttpOpen(L"ApexDeathmatch", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses) return false;
    WinHttpSetTimeouts(ses, 4000, 4000, 6000, 10000);
    HINTERNET con = WinHttpConnect(ses, host, uc.nPort, 0);
    HINTERNET req = con ? WinHttpOpenRequest(con, L"GET", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                             WINHTTP_FLAG_REFRESH | (secure ? WINHTTP_FLAG_SECURE : 0)) : nullptr;
    bool ok = req && WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(req, nullptr);
    if (ok) {
        DWORD status = 0, len = sizeof(status);
        ok = WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &len, WINHTTP_NO_HEADER_INDEX)
             && status == 200;
    }
    Bytes chunk(64 * 1024);
    while (ok) {
        DWORD got = 0;
        if (cancel || !WinHttpReadData(req, chunk.data(), static_cast<DWORD>(chunk.size()), &got)) { ok = false; break; }
        if (got == 0) break;
        if (out.size() + got > maxBytes) { ok = false; break; }
        out.insert(out.end(), chunk.begin(), chunk.begin() + got);
        if (progress && expected) *progress = std::min(1.0f, static_cast<float>(out.size()) / static_cast<float>(expected));
    }
    if (req) WinHttpCloseHandle(req);
    if (con) WinHttpCloseHandle(con);
    WinHttpCloseHandle(ses);
    return ok && !out.empty();
}

std::string Sha256(const Bytes& data) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) return "";
    unsigned char d[32] = {};
    BCRYPT_HASH_HANDLE h = nullptr;
    const bool ok = BCryptCreateHash(alg, &h, nullptr, 0, nullptr, 0, 0) == 0
                 && BCryptHashData(h, const_cast<PUCHAR>(data.data()), static_cast<ULONG>(data.size()), 0) == 0
                 && BCryptFinishHash(h, d, sizeof(d), 0) == 0;
    if (h) BCryptDestroyHash(h);
    BCryptCloseAlgorithmProvider(alg, 0);
    if (!ok) return "";
    std::string s;
    for (unsigned char c : d) { char t[3]; std::snprintf(t, sizeof(t), "%02x", c); s += t; }
    return s;
}

// One file of a zip archive, found by its name whatever its folder
bool ReadZipEntry(const Bytes& z, const std::string& name, Bytes& out) {
    auto u16 = [&](size_t p) { return static_cast<size_t>(z[p] | (z[p + 1] << 8)); };
    auto u32 = [&](size_t p) { return u16(p) | (u16(p + 2) << 16); };
    if (z.size() < 22) return false;
    size_t end = z.size() - 22;
    while (end > 0 && u32(end) != 0x06054b50u) --end;
    if (u32(end) != 0x06054b50u) return false;
    size_t p = u32(end + 16);
    for (size_t i = 0, n = u16(end + 10); i < n; ++i) {
        if (p + 46 > z.size() || u32(p) != 0x02014b50u) return false;
        const size_t method = u16(p + 10), packed = u32(p + 20), size = u32(p + 24), nameLen = u16(p + 28), local = u32(p + 42);
        if (p + 46 + nameLen > z.size()) return false;
        std::string entry(z.begin() + static_cast<long long>(p + 46), z.begin() + static_cast<long long>(p + 46 + nameLen));
        const size_t slash = entry.find_last_of("/\\");
        if (slash != std::string::npos) entry = entry.substr(slash + 1);
        p += 46 + nameLen + u16(p + 30) + u16(p + 32);
        if (entry != name) continue;
        if (local + 30 > z.size()) return false;
        const size_t at = local + 30 + u16(local + 26) + u16(local + 28);
        if (at + packed > z.size() || size == 0) return false;
        if (method == 0) {
            out.assign(z.begin() + static_cast<long long>(at), z.begin() + static_cast<long long>(at + packed));
            return out.size() == size;
        }
        if (method != 8) return false;
        int got = 0;
        unsigned char* raw = DecompressData(z.data() + at, static_cast<int>(packed), &got);
        const bool ok = raw && static_cast<size_t>(got) == size;
        if (ok) out.assign(raw, raw + size);
        if (raw) MemFree(raw);
        return ok;
    }
    return false;
}

bool ReadFileBytes(const fs::path& p, Bytes& out) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return false;
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

// One value of version.txt, empty when it is not there
std::string SheetValue(const Bytes& raw, const std::string& key) {
    std::string line;
    for (size_t i = 0; i <= raw.size(); ++i) {
        if (i < raw.size() && raw[i] != '\n') { if (raw[i] != '\r') line += static_cast<char>(raw[i]); continue; }
        if (line.rfind(key + "=", 0) == 0) return line.substr(key.size() + 1);
        line.clear();
    }
    return "";
}

GameVersion LocalVersion() {
    GameVersion v;
    ParseGameVersion(APEX_VERSION, v);
    v.n[3] = APEX_BUILD;
    return v;
}

std::string VersionToText(const GameVersion& v) {
    return std::to_string(v.n[0]) + "." + std::to_string(v.n[1]) + "." + std::to_string(v.n[2]) + "." + std::to_string(v.n[3]);
}

} // namespace

bool ParseGameVersion(const std::string& text, GameVersion& out) {
    GameVersion v;
    size_t i = (!text.empty() && text[0] == 'v') ? 1 : 0;
    int parts = 0;
    while (i < text.size() && parts < 4) {
        if (text[i] < '0' || text[i] > '9') return false;
        long n = 0;
        while (i < text.size() && text[i] >= '0' && text[i] <= '9') {
            n = n * 10 + (text[i++] - '0');
            if (n > 1000000) return false;
        }
        v.n[parts++] = static_cast<int>(n);
        if (i == text.size()) break;
        if (text[i++] != '.' || i == text.size()) return false;
    }
    if (parts < 3 || i != text.size()) return false;
    out = v;
    return true;
}

bool IsNewerVersion(const GameVersion& online, const GameVersion& local) {
    for (int i = 0; i < 3; ++i) if (online.n[i] != local.n[i]) return online.n[i] > local.n[i];
    return online.n[3] > (local.n[3] == 0 ? INT_MAX : local.n[3]);
}

const char* GameVersionText() {
    static const std::string text = APEX_BUILD > 0 ? VersionToText(LocalVersion()) : std::string(APEX_VERSION) + " (locale)";
    return text.c_str();
}

bool TestUpdateRules() {
    auto newer = [](const char* a, const char* b) {
        GameVersion x, y;
        return ParseGameVersion(a, x) && ParseGameVersion(b, y) && IsNewerVersion(x, y);
    };
    bool ok = newer("3.7.0.2", "3.7.0.1") && newer("3.7.0.10", "3.7.0.9") && newer("3.10.0.1", "3.9.9.80") && newer("4.0.0.1", "3.9.9");
    ok = ok && !newer("3.7.0.1", "3.7.0.1") && !newer("3.7.0.1", "3.7.0.2") && !newer("3.6.9.99", "3.7.0.1");
    ok = ok && !newer("3.7.0.99", "3.7.0") && newer("3.7.1.1", "3.7.0"); // Compiled on this PC
    GameVersion v;
    for (const char* bad : { "", "v", "3.7", "3.7.0.", "3..7.0", "3.7.0.1.2", "3.7.0a", "-3.7.0", "3.7.0.99999999999" }) ok = ok && !ParseGameVersion(bad, v);
    // A stored entry, then a damaged archive
    const unsigned char zip[] = { 'P','K',3,4, 20,0,0,0,0,0, 0,0,0,0, 0,0,0,0, 2,0,0,0, 2,0,0,0, 3,0, 0,0, 'a','/','b', 'O','K',
                                  'P','K',1,2, 20,0,20,0,0,0,0,0, 0,0,0,0, 0,0,0,0, 2,0,0,0, 2,0,0,0, 3,0, 0,0, 0,0, 0,0, 0,0, 0,0,0,0, 0,0,0,0, 'a','/','b',
                                  'P','K',5,6, 0,0,0,0, 1,0, 1,0, 49,0,0,0, 35,0,0,0, 0,0 };
    Bytes z(zip, zip + sizeof(zip)), out;
    ok = ok && ReadZipEntry(z, "b", out) && out.size() == 2 && out[0] == 'O' && !ReadZipEntry(z, "c", out);
    z[35 + 42] = 250;
    ok = ok && !ReadZipEntry(z, "b", out);
    const std::string sheet = "version=3.9.0.4\r\nsha256=ab\r\nsize=12\r\ntextures_sha256=cd\r\ntextures_size=34";
    const Bytes s(sheet.begin(), sheet.end());
    ok = ok && SheetValue(s, "version") == "3.9.0.4" && SheetValue(s, "size") == "12" && SheetValue(s, "textures_size") == "34" && SheetValue(s, "textures_sha256") == "cd" && SheetValue(s, "textures").empty();
    ok = ok && Sha256({ 'a', 'b', 'c' }) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
    return ok;
}

struct Updater::Shared {
    std::atomic<int>   state{ static_cast<int>(UpdateState::Off) };
    std::atomic<float> progress{ 0.0f };
    std::atomic<bool>  cancel{ false };
    std::mutex         lock; // Protects the texts and the package
    std::string        packageUrl, sha, version, error;
    size_t             size = 0;
    Bytes              package;

    void Set(UpdateState st) { state = static_cast<int>(st); }
    void Fail(const char* why) {
        { std::lock_guard<std::mutex> g(lock); error = why; }
        Set(UpdateState::Failed);
    }
};

void Updater::Start(const std::string& testUrl) {
    s_ = std::make_shared<Shared>();
    const std::string repo = APEX_REPO;
    const bool test = testUrl.rfind("http://127.0.0.1:", 0) == 0;
    if (!test && repo.empty()) return;
    s_->Set(UpdateState::Checking);
    std::thread([s = s_, repo, test, testUrl] {
        const std::string site = "https://github.com/" + repo + "/releases/";
        Bytes raw;
        if (!HttpGet((test ? testUrl : site + "latest/download/") + "version.txt", 4096, 0, raw, s->cancel, nullptr)) { s->Fail("GitHub injoignable"); return; }
        const std::string version = SheetValue(raw, "version"), sha = SheetValue(raw, "sha256");
        const size_t size = static_cast<size_t>(std::strtoull(SheetValue(raw, "size").c_str(), nullptr, 10));
        GameVersion online;
        if (!ParseGameVersion(version, online) || sha.size() != 64 || size == 0 || size > kMaxPackage) { s->Fail("fiche de version illisible"); return; }
        {
            std::lock_guard<std::mutex> g(s->lock);
            s->version    = VersionToText(online);
            s->sha        = sha;
            s->size       = size;
            s->packageUrl = (test ? testUrl : site + "download/v" + s->version + "/") + kPackageName;
        }
        s->Set(IsNewerVersion(online, LocalVersion()) ? UpdateState::Available : UpdateState::UpToDate);
    }).detach();
}

UpdateState Updater::GetState() const { return s_ ? static_cast<UpdateState>(s_->state.load()) : UpdateState::Off; }
float       Updater::GetProgress() const { return s_ ? s_->progress.load() : 0.0f; }
std::string Updater::GetOnlineVersion() const { if (!s_) return ""; std::lock_guard<std::mutex> g(s_->lock); return s_->version; }
std::string Updater::GetError() const { if (!s_) return ""; std::lock_guard<std::mutex> g(s_->lock); return s_->error; }
void        Updater::Cancel() { if (s_) s_->cancel = true; }

void Updater::Download() {
    if (GetState() != UpdateState::Available) return;
    s_->Set(UpdateState::Downloading);
    std::thread([s = s_] {
        std::string url, sha;
        size_t size = 0;
        { std::lock_guard<std::mutex> g(s->lock); url = s->packageUrl; sha = s->sha; size = s->size; }
        Bytes data;
        if (!HttpGet(url, size, size, data, s->cancel, &s->progress)) { s->Fail(s->cancel ? "annulee" : "telechargement interrompu"); return; }
        if (data.size() != size || Sha256(data) != sha) { s->Fail("fichier recu abime"); return; }
        { std::lock_guard<std::mutex> g(s->lock); s->package = std::move(data); }
        s->Set(UpdateState::Ready);
    }).detach();
}

bool Updater::InstallAndRelaunch(int argc, char** argv) {
    (void)argc; (void)argv; // The command line is taken from Windows, with its original characters
    if (GetState() != UpdateState::Ready) return false;
    const fs::path exe = ExePath(), dir = exe.parent_path(), stage = dir / "update";
    std::error_code ec;
    struct Change { fs::path target, fresh, old; bool hadOld = false; bool done = false; };
    std::vector<Change> changes;
    auto fail = [&](const char* why) { fs::remove_all(stage, ec); s_->Fail(why); return false; };

    // 1. Everything is written next to the game before anything is replaced
    fs::remove_all(stage, ec);
    fs::create_directories(stage, ec);
    for (const char* name : kFiles) {
        Bytes data, current;
        if (!ReadZipEntry(s_->package, name, data)) return fail("archive incomplete");
        const bool isGame = std::strcmp(name, "game.exe") == 0;
        const fs::path target = isGame ? exe : dir / name; // The player may have renamed the game
        if (ReadFileBytes(target, current) && current == data) continue;
        const fs::path fresh = stage / name;
        std::ofstream f(fresh, std::ios::binary | std::ios::trunc);
        f.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
        f.close();
        if (!f) return fail("dossier du jeu protege ou disque plein");
        changes.push_back({ target, fresh, fs::path(target.wstring() + L".old") });
    }

    // 2. A running program can be renamed, not overwritten: old files aside, new ones in place, all or nothing
    auto undo = [&] {
        for (auto it = changes.rbegin(); it != changes.rend(); ++it) {
            if (it->done)   DeleteFileW(it->target.c_str());
            if (it->hadOld) MoveFileExW(it->old.c_str(), it->target.c_str(), MOVEFILE_REPLACE_EXISTING);
        }
    };
    for (Change& c : changes) {
        if (fs::exists(c.target, ec)) c.hadOld = MoveFileExW(c.target.c_str(), c.old.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
        c.done = MoveFileExW(c.fresh.c_str(), c.target.c_str(), 0) != 0;
        if (!c.done) { undo(); return fail("remplacement impossible"); }
    }
    fs::remove_all(stage, ec);

    // 3. The new game, with the same options. --updated: it does not check again, so it can never loop
    std::wstring cmd = GetCommandLineW();
    cmd += L" --updated";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        undo();
        s_->Fail("relance impossible");
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

void Updater::Cleanup() {
    const fs::path exe = ExePath(), dir = exe.parent_path();
    std::error_code ec;
    for (const char* name : kFiles) {
        const fs::path target = std::strcmp(name, "game.exe") == 0 ? exe : dir / name;
        fs::remove(fs::path(target.wstring() + L".old"), ec);
    }
    fs::remove_all(dir / "update", ec);
}

struct TexturePack::Shared {
    std::atomic<int>   state{ static_cast<int>(State::Idle) };
    std::atomic<float> progress{ 0.0f };
    std::atomic<bool>  cancel{ false };
    std::mutex         lock; // Protects the text
    std::string        error;

    void Fail(const char* why) {
        { std::lock_guard<std::mutex> g(lock); error = why; }
        state = static_cast<int>(State::Failed);
    }
};

bool TexturePack::Installed() {
    const fs::path dir = ExePath().parent_path() / "textures";
    std::error_code ec;
    for (const char* name : kTextures) if (std::strcmp(name, "pack.txt") != 0 && !fs::exists(dir / name, ec)) return false;
    std::ifstream in(dir / "pack.txt");
    int number = 0;
    return (in >> number) && number >= kTexturePack;
}

void TexturePack::Start(const std::string& testUrl) {
    const std::string repo = APEX_REPO;
    const bool test = testUrl.rfind("http://127.0.0.1:", 0) == 0;
    if (s_ || (!test && repo.empty())) return; // One try per launch
    s_ = std::make_shared<Shared>();
    s_->state = static_cast<int>(State::Working);
    std::thread([s = s_, repo, test, testUrl] {
        const std::string site = "https://github.com/" + repo + "/releases/";
        Bytes sheet, data, file;
        if (!HttpGet((test ? testUrl : site + "latest/download/") + "version.txt", 4096, 0, sheet, s->cancel, nullptr)) { s->Fail("GitHub injoignable"); return; }
        GameVersion v;
        const std::string sha = SheetValue(sheet, "textures_sha256");
        const size_t size = static_cast<size_t>(std::strtoull(SheetValue(sheet, "textures_size").c_str(), nullptr, 10));
        if (!ParseGameVersion(SheetValue(sheet, "version"), v) || sha.size() != 64 || size == 0 || size > kMaxTextures) { s->Fail("absentes de la derniere version"); return; }
        if (!HttpGet((test ? testUrl : site + "download/v" + VersionToText(v) + "/") + kTexturesName, size, size, data, s->cancel, &s->progress)) { s->Fail("telechargement interrompu"); return; }
        if (data.size() != size || Sha256(data) != sha) { s->Fail("fichier recu abime"); return; }

        // Written aside, then the whole folder at once: never half a set
        const fs::path dir = ExePath().parent_path(), fresh = dir / "textures.new", old = dir / "textures.old", target = dir / "textures";
        std::error_code ec;
        fs::remove_all(fresh, ec);
        fs::remove_all(old, ec);
        fs::create_directories(fresh, ec);
        auto fail = [&](const char* why) { fs::remove_all(fresh, ec); s->Fail(why); };
        for (const char* name : kTextures) {
            if (!ReadZipEntry(data, name, file)) return fail("archive incomplete");
            std::ofstream f(fresh / name, std::ios::binary | std::ios::trunc);
            f.write(reinterpret_cast<const char*>(file.data()), static_cast<std::streamsize>(file.size()));
            f.close();
            if (!f) return fail("dossier du jeu protege ou disque plein");
        }
        const bool had = fs::exists(target, ec);
        if (had && !MoveFileExW(target.c_str(), old.c_str(), 0)) return fail("dossier textures occupe");
        if (!MoveFileExW(fresh.c_str(), target.c_str(), 0)) {
            if (had) MoveFileExW(old.c_str(), target.c_str(), 0);
            return fail("dossier du jeu protege");
        }
        fs::remove_all(old, ec);
        s->state = static_cast<int>(State::Done);
    }).detach();
}

TexturePack::State TexturePack::GetState() const { return s_ ? static_cast<State>(s_->state.load()) : State::Idle; }
float              TexturePack::GetProgress() const { return s_ ? s_->progress.load() : 0.0f; }
std::string        TexturePack::GetError() const { if (!s_) return ""; std::lock_guard<std::mutex> g(s_->lock); return s_->error; }

} // namespace game
