#pragma once

namespace game {

// Headless checks of the Deathmatch mode ([DEATHMATCH-TEST] lines of --smoke-test, or --dm-test alone).
// quick = one simulated match instead of several. Returns true when every check passed.
bool RunDeathmatchTests(bool quick);

} // namespace game
