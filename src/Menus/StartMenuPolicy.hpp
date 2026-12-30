#pragma once

#include <chrono>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Menus::StartMenuPolicy {

enum class MainChoice {
  None,
  Continue,
  NewGame,
};

struct MainSelection {
  size_t index = 0;
  MainChoice choice = MainChoice::None;
};

enum class StartupPopupKind {
  Unhandled,
  SingleButton,
  ContinuePrompt,
};

struct StartupPopupDecision {
  std::optional<size_t> buttonIndex;
  StartupPopupKind kind = StartupPopupKind::Unhandled;
};

// Selects "Continue" when preferContinue is true and available, otherwise "New" / "New Game".
// Matches option labels structurally (trimmed, case-insensitive, whole-word) rather than by list index.
std::optional<MainSelection> ChooseMainOption(const std::vector<std::string> &optionLabels, bool preferContinue);

// Selects the "Yes" button in StartMenu's confirm_container when confirming a Continue/New Game entry.
// Refuses destructive prompts (Quit, Exit, Delete, Overwrite, Default, Reset) even if pendingChoice is set.
std::optional<size_t> ChooseConfirmButton(std::string_view question, std::string_view warning,
                                          const std::vector<std::string> &buttonLabels, MainChoice pendingChoice);

// Decides how to handle a MessageMenu popup shown over the title-screen StartMenu:
// - Single-button popups are always dismissed (index 0).
// - Known continue-loading / missing-content / new-game prompts choose "Yes" (or "OK"/"Continue").
// - Unknown multi-button popups are left unhandled rather than clicking blindly.
StartupPopupDecision ChooseStartupPopupButton(std::string_view title, std::string_view text,
                                              const std::vector<std::string> &buttonLabels);

// Engine-free pacing, retry, and Continue->New fallback state for title-screen entry.
class Controller {
public:
  // Exceeds StartMenu::HandleClick's ~500 ms debounce and gives fade-in animations time to settle.
  static constexpr auto kMainMenuDelay = std::chrono::milliseconds(1500);
  static constexpr auto kConfirmDelay = std::chrono::milliseconds(1000);
  static constexpr auto kPopupDelay = std::chrono::milliseconds(1000);
  // Grace period after confirming Continue/New before retrying if StartMenu stays open.
  static constexpr auto kPostConfirmDelay = std::chrono::seconds(3);
  static constexpr auto kSlowRetryDelay = std::chrono::seconds(15);
  static constexpr int kFastClickAttempts = 5;
  static constexpr int kMaxContinueAttempts = 2;

  void Reset();

  bool PreferContinue() const { return !m_continueFailed && m_continueAttempts < kMaxContinueAttempts; }
  MainChoice PendingChoice() const { return m_pendingChoice; }
  bool ContinueFailed() const { return m_continueFailed; }
  int ContinueAttempts() const { return m_continueAttempts; }
  int MainClickAttempts() const { return m_mainClickAttempts; }
  int ConfirmClickAttempts() const { return m_confirmClickAttempts; }
  int PopupClickAttempts() const { return m_popupClickAttempts; }

  std::chrono::milliseconds MainMenuDelay() const;
  std::chrono::milliseconds ConfirmDelay() const;
  std::chrono::milliseconds PopupDelay() const;

  void OnMainOptionClicked(MainChoice choice);
  void OnConfirmClicked();
  void OnStartupPopupClicked(StartupPopupKind kind);
  void ResetPopupRetries() { m_popupClickAttempts = 0; }

private:
  MainChoice m_pendingChoice = MainChoice::None;
  bool m_continueSubmitted = false;
  bool m_continueFailed = false;
  bool m_postConfirmWait = false;
  int m_continueAttempts = 0;
  int m_mainClickAttempts = 0;
  int m_confirmClickAttempts = 0;
  int m_popupClickAttempts = 0;
};

} // namespace Menus::StartMenuPolicy
