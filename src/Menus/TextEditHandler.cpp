#include "TextEditHandler.hpp"
#include "GameUI.h"
#include "NeuroSDK.hpp"
#include "Utils/DebugLog.hpp"
#include "utils/ScopedState.hpp"
#include "utils/UIUtils.hpp"
#include <chrono>
#include <string>

namespace Menus::TextEditHandler {
namespace {

constexpr auto kCharacterNameDelay = std::chrono::milliseconds(1500);
// After this many OK clicks that did not close the menu the retries slow down instead of clicking every 1.5 s forever.
constexpr int kFastClickAttempts = 5;
constexpr auto kSlowCharacterNameDelay = std::chrono::seconds(15);
ScopedState::Delay g_acceptDelay;
int g_clickAttempts = 0;
bool g_missingNameLogged = false;
ScopedState::Observation g_context;

TextEditMenu *GetOpenMenu() {
  auto *menu = TextEditMenu::Get();
  if (!menu || !menu->tile || !menu->currTextTile || !menu->isActive || !UIUtils::IsTopMenu(menu, Interface::TextEdit))
    return nullptr;
  return menu;
}

std::string ReadPrompt(TextEditMenu *menu) {
  // A writable copy: Tile::GetComponent splits the path in place, so a string literal would be modified.
  char componentPath[] = "TEM_MainRect/textedit_prompt/string";
  auto *promptValue = menu->tile->GetComponentValue(componentPath);
  return promptValue && promptValue->str ? promptValue->str : "Text input requested.";
}

void SendContextOnce(TextEditMenu *menu, const std::string &prompt, bool silent) {
  if (g_context.IsCurrent(menu, prompt))
    return;
  if (NeuroSDK::SendContext(("## Text input\n" + prompt).c_str(), silent))
    g_context.Commit(menu, prompt);
}

} // namespace

void Reset() {
  g_acceptDelay.Reset();
  g_clickAttempts = 0;
  g_missingNameLogged = false;
  g_context.Reset();
}

bool Process() {
  auto *menu = GetOpenMenu();
  if (!menu) {
    Reset();
    return false;
  }

  const std::string prompt = ReadPrompt(menu);
  const bool isCharacterName = prompt == "Enter character name.";
  // Auto-completed prompts expose no actions and should not nudge Neuro to speak.
  SendContextOnce(menu, prompt, isCharacterName);

  if (!isCharacterName) {
    g_acceptDelay.Reset();
    return true;
  }

  if (!menu->okButton) {
    if (!g_missingNameLogged) {
      _WARNING("Cannot fill the character name: the OK button is missing");
      g_missingNameLogged = true;
    }
    g_acceptDelay.Reset();
    return true;
  }

  std::string characterName = NeuroSDK::GetCharacterDisplayName();
  if (characterName.empty()) {
    // S2C startup acknowledgement is optional in the Neuro API (SPECIFICATION.md); fall back so character creation
    // never deadlocks on servers that omit it.
    if (!g_missingNameLogged) {
      _WARNING("NeuroSDK has no character display name; falling back to default character name 'Neuro'");
      g_missingNameLogged = true;
    }
    characterName = "Neuro";
  } else {
    g_missingNameLogged = false;
  }

  if (menu->currentText.c_str() != characterName) {
    menu->currentText.Set(characterName.c_str());
    menu->cursorIndex = characterName.length();
    g_acceptDelay.Reset();
    return true;
  }

  const auto delay = g_clickAttempts < kFastClickAttempts ? kCharacterNameDelay : kSlowCharacterNameDelay;
  if (g_acceptDelay.Ready(menu, characterName, delay) && UIUtils::ClickTile(menu, menu->okButton)) {
    ++g_clickAttempts;
    _MESSAGE("Accepted character name: %s (click %d)", characterName.c_str(), g_clickAttempts);
    g_acceptDelay.Reset();
  }
  return true;
}

std::string DescribeStatus() {
  auto *menu = GetOpenMenu();
  if (!menu)
    return {};
  return ReadPrompt(menu) == "Enter character name." ? "Entering your character name." : "A text input prompt is open.";
}

} // namespace Menus::TextEditHandler
