#include "Context/MenuContext.hpp"

namespace Context {
namespace {

bool IsBlank(std::string_view text) { return text.find_first_not_of(" \t\r\n") == std::string_view::npos; }

} // namespace

std::string FormatContainerOpened(std::string_view title, bool empty, std::string_view listing) {
  const std::string displayTitle(IsBlank(title) ? std::string_view("a container") : title);
  std::string result =
      "## Container opened\nYou opened " + displayTitle + " and are now inside its menu, not in gameplay.";
  if (empty) {
    result += " It is empty. Movement and world actions are unavailable until you close it.";
    return result;
  }
  result +=
      " Movement and world actions are unavailable until you close it.\n\n## Container contents: " + displayTitle +
      "\n";
  result.append(listing);
  return result;
}

std::string FormatPipBoyInventoryOpened(bool empty, std::string_view listing) {
  std::string result =
      "## Pip-Boy inventory opened\nYou opened your Pip-Boy inventory and are now inside its menu, not in gameplay.";
  if (empty) {
    result += " Your inventory is empty. Movement and world actions are unavailable until you close it.";
    return result;
  }
  result += " Movement and world actions are unavailable until you close it.\n\n## Your inventory: Pip-Boy\n";
  result.append(listing);
  return result;
}

std::string FormatPipBoyTabOpened(std::string_view tabName) {
  return "## Pip-Boy opened\nYou are now inside your Pip-Boy (" + std::string(tabName) +
         " tab), not in gameplay. Movement and world actions are unavailable until you close it. This tab has no "
         "item actions; only closing the Pip-Boy is available here.";
}

std::string FormatStubMenuOpened(std::string_view title) {
  const std::string displayTitle(title);
  return "## " + displayTitle + " menu opened\nYou are now inside the " + displayTitle +
         " menu, not in gameplay. Movement and world actions are unavailable until you close it. Controls for this "
         "menu are not implemented yet, so you can only close it.";
}

} // namespace Context
