#pragma once

#include <string>

namespace Menus::StartMenuHandler {

// Handles the title-screen StartMenu flow (Continue / New Game, confirmation prompts, and startup MessageMenu popups).
// Never acts on the in-game Pause menu. Returns true while the title screen owns menu handling.
bool Process();
std::string DescribeStatus();
void Reset();

} // namespace Menus::StartMenuHandler
