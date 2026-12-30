#pragma once

#include <string>

namespace game {

// First launch of a version: the driver has to compile every shader, and while it does, no thread of that process can show a picture
// (AMD: up to 4 s at once, even with a second access to the card, and even with programs kept in files).
// So the visible game only draws its menus. A second, invisible one prepares everything, then takes its place on the screen.
// The driver keeps its work on the disk for this very exe: the next launches need nobody else.

// What goes from the first game to the second one. The settings go through the usual file
struct Passage {
    int  screen = 0;                   // AppState
    int  row[3] = {};                  // Selected line of the menus
    int  x = 0, y = 0, w = 0, h = 0;   // Window
    int  track = 0;
    bool focused = true;               // Otherwise the player is typing elsewhere: the keyboard stays there
    bool play = false, measure = false, bench = false, oldSettings = false;
};

// Side of the visible game
class Understudy {
public:
    ~Understudy() { Stop(); }
    bool Start();
    bool Alive();                      // Never waits
    int  Ready() const;                // 1 = the menus and a match can go on there, 2 = every graphics option too
    void HandOver(const Passage& p);
    bool Shown() const;
    void Release();                    // It is the game from now on
    void Stop();                       // The player leaves: no process stays behind

private:
    void* process_ = nullptr;
    void* job_     = nullptr;
    void* memory_  = nullptr;
    void* view_    = nullptr;
    unsigned long id_ = 0;
};

// Side of the invisible game (--prepare N, N = process of the visible one)
namespace understudy {
bool Attach(int front);
void SetReady(int step);
bool Called(Passage& out);             // The place is free
void SetShown();
bool FrontGone();
}

// saves/effets.txt: this exe was prepared for this card and this driver. bootMs: how long the shaders take since then, 0 = not known yet
bool IsPrepared(const std::string& savesDir, const std::string& card, int& bootMs);
void NotePrepared(const std::string& savesDir, const std::string& card, int bootMs);
void ForgetPrepared(const std::string& savesDir);

} // namespace game
