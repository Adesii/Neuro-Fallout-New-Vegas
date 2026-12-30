#include "StartMenuPolicy.hpp"
#include <algorithm>
#include <array>
#include <cctype>

namespace Menus::StartMenuPolicy {
namespace {

std::string Normalize(std::string_view text) {
  size_t begin = 0;
  while (begin < text.size() && std::isspace(static_cast<unsigned char>(text[begin])))
    ++begin;
  size_t end = text.size();
  while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1])))
    --end;
  std::string out(text.substr(begin, end - begin));
  std::transform(out.begin(), out.end(), out.begin(),
                 [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
  return out;
}

bool StartsWithWord(std::string_view text, std::string_view word) {
  if (!text.starts_with(word))
    return false;
  return text.size() == word.size() || !std::isalnum(static_cast<unsigned char>(text[word.size()]));
}

bool ContainsWord(std::string_view haystack, std::string_view word) {
  size_t pos = haystack.find(word);
  while (pos != std::string_view::npos) {
    const bool leftOk = pos == 0 || !std::isalnum(static_cast<unsigned char>(haystack[pos - 1]));
    const size_t after = pos + word.size();
    const bool rightOk = after == haystack.size() || !std::isalnum(static_cast<unsigned char>(haystack[after]));
    if (leftOk && rightOk)
      return true;
    pos = haystack.find(word, pos + 1);
  }
  return false;
}

bool IsDestructivePrompt(std::string_view combinedLower) {
  constexpr std::array<std::string_view, 6> kBlockedWords = {
      "quit", "exit", "delete", "overwrite", "default", "reset",
  };
  for (const auto word : kBlockedWords) {
    if (ContainsWord(combinedLower, word))
      return true;
  }
  return false;
}

bool IsContinueOptionLabel(std::string_view normalized) { return StartsWithWord(normalized, "continue"); }

bool IsNewGameOptionLabel(std::string_view normalized) {
  return normalized == "new" || StartsWithWord(normalized, "new game");
}

std::optional<size_t> FindButtonByWord(const std::vector<std::string> &buttonLabels, std::string_view wanted) {
  for (size_t index = 0; index < buttonLabels.size(); ++index) {
    if (StartsWithWord(Normalize(buttonLabels[index]), wanted))
      return index;
  }
  return std::nullopt;
}

} // namespace

std::optional<MainSelection> ChooseMainOption(const std::vector<std::string> &optionLabels, bool preferContinue) {
  std::optional<size_t> continueIndex;
  std::optional<size_t> newGameIndex;

  for (size_t index = 0; index < optionLabels.size(); ++index) {
    const std::string normalized = Normalize(optionLabels[index]);
    if (!continueIndex && IsContinueOptionLabel(normalized))
      continueIndex = index;
    else if (!newGameIndex && IsNewGameOptionLabel(normalized))
      newGameIndex = index;
  }

  if (preferContinue && continueIndex)
    return MainSelection{.index = *continueIndex, .choice = MainChoice::Continue};
  if (newGameIndex)
    return MainSelection{.index = *newGameIndex, .choice = MainChoice::NewGame};
  return std::nullopt;
}

std::optional<size_t> ChooseConfirmButton(std::string_view question, std::string_view warning,
                                          const std::vector<std::string> &buttonLabels, MainChoice pendingChoice) {
  if (buttonLabels.empty())
    return std::nullopt;

  const std::string combined = Normalize(question) + "\n" + Normalize(warning);
  if (IsDestructivePrompt(combined))
    return std::nullopt;

  const bool recognizedEntryConfirm = combined.find("last saved") != std::string::npos ||
                                      combined.find("new game") != std::string::npos ||
                                      combined.find("continue") != std::string::npos;
  if (pendingChoice == MainChoice::None && !recognizedEntryConfirm)
    return std::nullopt;

  return FindButtonByWord(buttonLabels, "yes");
}

StartupPopupDecision ChooseStartupPopupButton(std::string_view title, std::string_view text,
                                              const std::vector<std::string> &buttonLabels) {
  if (buttonLabels.empty())
    return {};
  if (buttonLabels.size() == 1)
    return {.buttonIndex = 0, .kind = StartupPopupKind::SingleButton};

  const std::string combined = Normalize(title) + "\n" + Normalize(text);
  if (IsDestructivePrompt(combined))
    return {};

  constexpr std::array<std::string_view, 5> kSafeStartupPrompts = {
      "no longer present", "continue loading", "missing content", "last saved", "new game",
  };
  bool matchedPrompt = false;
  for (const auto phrase : kSafeStartupPrompts) {
    if (combined.find(phrase) != std::string::npos) {
      matchedPrompt = true;
      break;
    }
  }
  if (!matchedPrompt)
    return {};

  for (const std::string_view wanted : {"yes", "ok", "continue"}) {
    if (auto index = FindButtonByWord(buttonLabels, wanted))
      return {.buttonIndex = index, .kind = StartupPopupKind::ContinuePrompt};
  }
  return {};
}

void Controller::Reset() {
  m_pendingChoice = MainChoice::None;
  m_continueSubmitted = false;
  m_continueFailed = false;
  m_postConfirmWait = false;
  m_continueAttempts = 0;
  m_mainClickAttempts = 0;
  m_confirmClickAttempts = 0;
  m_popupClickAttempts = 0;
}

std::chrono::milliseconds Controller::MainMenuDelay() const {
  if (m_mainClickAttempts >= kFastClickAttempts)
    return kSlowRetryDelay;
  return m_postConfirmWait ? kPostConfirmDelay : kMainMenuDelay;
}

std::chrono::milliseconds Controller::ConfirmDelay() const {
  return m_confirmClickAttempts >= kFastClickAttempts ? kSlowRetryDelay : kConfirmDelay;
}

std::chrono::milliseconds Controller::PopupDelay() const {
  return m_popupClickAttempts >= kFastClickAttempts ? kSlowRetryDelay : kPopupDelay;
}

void Controller::OnMainOptionClicked(MainChoice choice) {
  m_pendingChoice = choice;
  m_postConfirmWait = false;
  m_confirmClickAttempts = 0;
  ++m_mainClickAttempts;
  if (choice == MainChoice::Continue)
    ++m_continueAttempts;
}

void Controller::OnConfirmClicked() {
  if (m_pendingChoice == MainChoice::Continue)
    m_continueSubmitted = true;
  m_postConfirmWait = true;
  ++m_confirmClickAttempts;
}

void Controller::OnStartupPopupClicked(StartupPopupKind kind) {
  ++m_popupClickAttempts;
  if (kind == StartupPopupKind::SingleButton && (m_continueSubmitted || m_pendingChoice == MainChoice::Continue)) {
    m_continueFailed = true;
    m_continueSubmitted = false;
    m_pendingChoice = MainChoice::None;
    m_postConfirmWait = false;
  }
}

} // namespace Menus::StartMenuPolicy
