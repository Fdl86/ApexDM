#pragma once

#include "config.h"

#include <string>

namespace game::blackbox {

// Journal written while the game runs: saves/journal_partie.txt. When the driver or the PC stops answering, the main loop is held
// inside a call and Windows ends up closing the game: only a separate thread can still write what it was doing.
//  - every 5 s: where the game stands
//  - main loop silent for one second: at once, then again while it lasts
//  - the next launch keeps the file of a game that did not close properly, as saves/blocage_DATE.txt (the last five)
// The point reached by the graphics card is the last one the main loop could read: a card stuck in one picture is seen while the next ones are being sent
// No name of a player and no address in it. Everything below does nothing until Open

void Open(const std::string& savesDir, const std::string& card); // Main thread, the one of OpenGL
bool IsOpen();
void Close();                          // The game closes properly

void Frame();                          // A new picture begins
void Step(const char* name);           // What the main loop does next. Literals only: the text is not copied
void Draw(const char* name);           // Same, and the graphics card says later on when it got there
void Event(const std::string& line);   // Kept with its time: a match, a city, a change of settings

// What is going on in the match
struct Facts {
    const char*  screen = "";
    const char*  weapon = "";          // Of the player
    DmCity       city = DmCity::Neon;
    unsigned int seed = 0;
    bool         match = false, online = false, host = false;
    int          match_no = 0, players = 0, carsAlive = 0, cars = 0;
    float        clock = 0.0f, speed = 0.0f;
    Vector3      pos{ 0, 0, 0 };
    int          rockets = 0, missiles = 0, shells = 0, mines = 0, vortices = 0, strikes = 0, potatoes = 0, ghosts = 0;
    int          tracers = 0, shockwaves = 0, particles = 0, debris = 0, bits = 0, wrecks = 0, falling = 0;
};
void Tell(const Facts& f);
void TellSettings(const Settings& s, int percent); // percent: definition of the 3D picture really used

} // namespace game::blackbox
