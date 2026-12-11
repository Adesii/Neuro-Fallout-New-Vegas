#pragma once

#include "Actions/Action.hpp"
#include "Context/IdlePoker.hpp"
#include "Menus/Pacing.hpp"
#include <chrono>
#include <optional>
#include <string>

namespace Menus::PipBoyHandler {

// Main Pip-Boy tabs share native opening/closing, pacing and execution lockout.
// Tab-specific observation and actions belong in their own handlers.
enum class Tab { Stats, Items, Data };
using Pacing::Clock;
using Pacing::kStepDelay;

void Reset(bool connectionLost = false);
bool Process();
bool IsOpen();
bool IsActive(Tab tab);
bool IsTransitioning();
bool IsExecuting();
bool AwaitsDecision();
Context::WaitingScreen GetWaitingScreen();
std::string DescribeStatus();
std::optional<Tab> CurrentTab();
Actions::PreparedAction PrepareOpen(Tab tab);
Actions::PreparedAction PrepareClose();

} // namespace Menus::PipBoyHandler
