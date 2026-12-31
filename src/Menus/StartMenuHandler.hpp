#pragma once

#include <string>

namespace Menus::StartMenuHandler {

// Handles the title-screen StartMenu flow (Continue / New Game, confirmation prompts, and startup MessageMenu popups).
// Never acts on the in-game Pause menu. Returns true while the title screen owns menu handling.
bool Process();
std::string DescribeStatus();
void Reset();
// Opt-in test harness control: suppresses automatic Continue/New clicks on the title screen while keeping
// title-screen gameplay blocking intact. Defaults to true in normal play.
void SetAutoEnabled(bool enabled);
bool IsAutoEnabled();

} // namespace Menus::StartMenuHandler
