#include "Menus/StartMenuPolicy.hpp"
#include "TestFramework.hpp"

using Menus::StartMenuPolicy::ChooseConfirmButton;
using Menus::StartMenuPolicy::ChooseMainOption;
using Menus::StartMenuPolicy::ChooseStartupPopupButton;
using Menus::StartMenuPolicy::Controller;
using Menus::StartMenuPolicy::MainChoice;
using Menus::StartMenuPolicy::StartupPopupKind;

TEST("start menu policy: prefers Continue over New regardless of option order") {
  const auto pick = ChooseMainOption({"Quit", "Credits", "Settings", "Load", "New", "Continue"}, true);
  REQUIRE(pick.has_value());
  CHECK(pick->index == 5);
  CHECK(pick->choice == MainChoice::Continue);
}

TEST("start menu policy: falls back to New when Continue is absent") {
  const auto pick = ChooseMainOption({"New", "Load", "Settings", "Credits", "Quit"}, true);
  REQUIRE(pick.has_value());
  CHECK(pick->index == 0);
  CHECK(pick->choice == MainChoice::NewGame);
}

TEST("start menu policy: picks New when Continue is disabled by caller") {
  const auto pick = ChooseMainOption({"Continue", "New", "Load", "Settings", "Quit"}, false);
  REQUIRE(pick.has_value());
  CHECK(pick->index == 1);
  CHECK(pick->choice == MainChoice::NewGame);
}

TEST("start menu policy: matches case-insensitively and ignores unrelated labels") {
  const auto pick = ChooseMainOption({"News", "New Vegas", "  NEW GAME  ", "Continued Reading"}, true);
  REQUIRE(pick.has_value());
  CHECK(pick->index == 2);
  CHECK(pick->choice == MainChoice::NewGame);
}

TEST("start menu policy: returns nothing for in-game Pause menu options") {
  CHECK(!ChooseMainOption({"Resume", "Save", "Load", "Settings", "Help", "Quit"}, true));
  CHECK(!ChooseMainOption({}, true));
}

TEST("start menu policy: confirms Continue and New Game prompts with Yes") {
  CHECK(ChooseConfirmButton("Load the last saved game?", "", {"Yes", "No"}, MainChoice::Continue) ==
        std::optional<size_t>(0));
  CHECK(ChooseConfirmButton("Start a new game?", "", {"No", "Yes"}, MainChoice::NewGame) == std::optional<size_t>(1));
  CHECK(ChooseConfirmButton("Start a new game?", "", {"Yes", "No"}, MainChoice::None) == std::optional<size_t>(0));
  CHECK(ChooseConfirmButton("Are you sure?", "", {"Yes", "No"}, MainChoice::Continue) == std::optional<size_t>(0));
}

TEST("start menu policy: refuses destructive or unrelated confirm dialogs") {
  CHECK(!ChooseConfirmButton("Are you sure you want to quit?", "", {"Yes", "No"}, MainChoice::Continue));
  CHECK(!ChooseConfirmButton("Exit to desktop?", "", {"Yes", "No"}, MainChoice::NewGame));
  CHECK(!ChooseConfirmButton("Delete this save?", "", {"Yes", "No"}, MainChoice::Continue));
  CHECK(!ChooseConfirmButton("Continue?", "Unsaved progress will be overwritten? Overwrite save?", {"Yes", "No"},
                             MainChoice::Continue));
  CHECK(!ChooseConfirmButton("Reset settings to default?", "", {"Yes", "No"}, MainChoice::Continue));
  CHECK(!ChooseConfirmButton("Some unknown question?", "", {"Yes", "No"}, MainChoice::None));
  CHECK(!ChooseConfirmButton("Start a new game?", "", {"Cancel", "Back"}, MainChoice::NewGame));
}

TEST("start menu policy: startup popups dismiss single-button and missing-content prompts") {
  const auto single = ChooseStartupPopupButton("", "Mod initialized.", {"OK"});
  CHECK(single.buttonIndex == std::optional<size_t>(0));
  CHECK(single.kind == StartupPopupKind::SingleButton);

  const auto missingContent = ChooseStartupPopupButton("",
                                                       "This save relies on content that is no longer present. Some "
                                                       "objects may no longer be available. Continue loading?",
                                                       {"Yes", "No"});
  CHECK(missingContent.buttonIndex == std::optional<size_t>(0));
  CHECK(missingContent.kind == StartupPopupKind::ContinuePrompt);

  const auto reversed = ChooseStartupPopupButton("Missing Content", "Continue loading anyway?", {"No", "Yes"});
  CHECK(reversed.buttonIndex == std::optional<size_t>(1));
  CHECK(reversed.kind == StartupPopupKind::ContinuePrompt);
}

TEST("start menu policy: startup popups leave unknown or destructive multi-button dialogs alone") {
  const auto unknown = ChooseStartupPopupButton("Mod Setup", "Pick a preset:", {"Normal", "Hard"});
  CHECK(!unknown.buttonIndex.has_value());
  CHECK(unknown.kind == StartupPopupKind::Unhandled);

  const auto destructive = ChooseStartupPopupButton("", "Delete missing content save?", {"Yes", "No"});
  CHECK(!destructive.buttonIndex.has_value());
  CHECK(destructive.kind == StartupPopupKind::Unhandled);

  const auto empty = ChooseStartupPopupButton("", "Loading...", {});
  CHECK(!empty.buttonIndex.has_value());
}

TEST("start menu policy: controller falls back to New Game after single-button error popup following Continue") {
  Controller ctrl;
  CHECK(ctrl.PreferContinue());

  // A startup notice before Continue was clicked must not disable Continue.
  ctrl.OnStartupPopupClicked(StartupPopupKind::SingleButton);
  CHECK(ctrl.PreferContinue());
  CHECK(!ctrl.ContinueFailed());

  // Clicking Continue -> Confirm Yes -> missing-content Yes keeps Continue active.
  ctrl.OnMainOptionClicked(MainChoice::Continue);
  ctrl.OnConfirmClicked();
  CHECK(ctrl.MainMenuDelay() == Controller::kPostConfirmDelay);
  ctrl.OnStartupPopupClicked(StartupPopupKind::ContinuePrompt);
  CHECK(ctrl.PreferContinue());
  CHECK(!ctrl.ContinueFailed());

  // A single-button OK error popup after submitting Continue marks Continue as failed.
  ctrl.OnStartupPopupClicked(StartupPopupKind::SingleButton);
  CHECK(ctrl.ContinueFailed());
  CHECK(!ctrl.PreferContinue());
  CHECK(ctrl.MainMenuDelay() == Controller::kMainMenuDelay);
}

TEST("start menu policy: controller falls back to New Game after repeated Continue attempts and slows stuck retries") {
  Controller ctrl;
  CHECK(ctrl.MainMenuDelay() == Controller::kMainMenuDelay);

  ctrl.OnMainOptionClicked(MainChoice::Continue);
  CHECK(ctrl.PreferContinue());
  ctrl.OnMainOptionClicked(MainChoice::Continue);
  CHECK(!ctrl.PreferContinue());

  // Subsequent New Game clicks keep fast pacing until kFastClickAttempts, then slow down.
  for (int i = ctrl.MainClickAttempts(); i < Controller::kFastClickAttempts; ++i) {
    CHECK(ctrl.MainMenuDelay() == Controller::kMainMenuDelay);
    ctrl.OnMainOptionClicked(MainChoice::NewGame);
  }
  CHECK(ctrl.MainMenuDelay() == Controller::kSlowRetryDelay);

  // Confirm and popup retries also slow down after kFastClickAttempts, and popup retries reset for a new popup.
  for (int i = 0; i < Controller::kFastClickAttempts; ++i) {
    CHECK(ctrl.ConfirmDelay() == Controller::kConfirmDelay);
    ctrl.OnConfirmClicked();
  }
  CHECK(ctrl.ConfirmDelay() == Controller::kSlowRetryDelay);

  for (int i = 0; i < Controller::kFastClickAttempts; ++i) {
    CHECK(ctrl.PopupDelay() == Controller::kPopupDelay);
    ctrl.OnStartupPopupClicked(StartupPopupKind::SingleButton);
  }
  CHECK(ctrl.PopupDelay() == Controller::kSlowRetryDelay);
  ctrl.ResetPopupRetries();
  CHECK(ctrl.PopupDelay() == Controller::kPopupDelay);

  ctrl.Reset();
  CHECK(ctrl.PreferContinue());
  CHECK(ctrl.MainClickAttempts() == 0);
  CHECK(ctrl.ConfirmClickAttempts() == 0);
  CHECK(ctrl.PopupClickAttempts() == 0);
  CHECK(ctrl.PendingChoice() == MainChoice::None);
}
