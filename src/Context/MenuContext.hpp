#pragma once

#include <string>
#include <string_view>

namespace Context {

// State-first context formatting when opening decision menus (engine-free, tested in tests/MenuContextTests.cpp).
// Keeps messages strictly state-only with no action how-to instructions.
std::string FormatContainerOpened(std::string_view title, bool empty, std::string_view listing);
std::string FormatPipBoyInventoryOpened(bool empty, std::string_view listing);
std::string FormatPipBoyTabOpened(std::string_view tabName);
std::string FormatStubMenuOpened(std::string_view title);

} // namespace Context
