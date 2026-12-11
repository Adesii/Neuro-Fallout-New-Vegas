#pragma once

#include <string>

namespace MenuHandler {
bool Process();
std::string DescribeStatus();
void Reset(bool connectionLost = false);
} // namespace MenuHandler
