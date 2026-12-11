#pragma once

#include "Menus/SpecialLimits.hpp"
#include <array>
#include <string>

namespace Menus::SpecialAllocationHandler {

using SpecialValues = std::array<int, Special::kAttributeCount>;

bool Process(bool unobstructed);
std::string DescribeStatus();
bool IsExecuting();
bool ValidateAllocation(const SpecialValues &values, std::string &error);
bool RevalidateAllocation(const SpecialValues &values, const void *expectedOwner, int expectedPage, int expectedTotal,
                          std::string &error);
void StartExecution(const SpecialValues &values);
void Reset();

} // namespace Menus::SpecialAllocationHandler
