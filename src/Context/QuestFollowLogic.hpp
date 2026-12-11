#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

// Engine-free quest follow overview (todo 52) and course-change confirmation policy (todo 51).
// Host-tested in tests/QuestFollowLogicTests.cpp.
namespace Quests {

// Pip-Boy quest overview: FNV has no player-facing journal prose (CNAM holds internal dev notes and is never shown in
// the Pip-Boy). A human player sees the quest title plus its completed and currently active displayed objectives.
struct QuestOverviewInput {
  uint32_t questFormId = 0;
  std::string questName;
  std::string category; // e.g. "main story", "side quest", "DLC: Dead Money"; empty omits tag
  std::vector<std::string> completedObjectives;
  std::vector<std::string> activeObjectives;
};

// Standalone Markdown overview sent silently the first time a quest is followed.
std::string FormatQuestOverview(const QuestOverviewInput &overview);

// Compact summary block for embedding one quest inside the course-change confirmation state.
std::string FormatQuestSummaryBlock(const QuestOverviewInput &overview, std::string_view highlightedObjective = {});

// Remembers which quests have already had their overview shown (reset on load/disconnect).
class QuestOverviewTracker {
public:
  bool HasShown(uint32_t questFormId) const;
  void MarkShown(uint32_t questFormId);
  // Returns the formatted overview and records questFormId if unseen; returns nullopt if already shown or id is 0.
  std::optional<std::string> TakeOverviewIfUnseen(const QuestOverviewInput &overview);
  void Reset();

private:
  std::unordered_set<uint32_t> m_shownQuestIds;
};

// Parses the confirm_quest_change "choice" value ("yes" or "no", ASCII case-insensitive with optional outer
// whitespace).
bool ParseConfirmationChoice(std::string_view raw, bool &confirm, std::string &error);

// Consistent `## Selected quest` context message describing what changed when a quest/objective is selected.
std::string FormatSelectQuestMessage(uint32_t previousQuestId, std::string_view previousQuestName, bool stoppedRoute,
                                     uint32_t newQuestId, std::string_view newQuestName,
                                     std::string_view newDescription);

// Skyrim-style quest course-change confirmation policy (todo 51):
// asks before switching away from a quest that is currently being followed or was previously followed and is still
// active, while allowing immediate switches for the same quest, finished previous quests, or when nothing was followed.
class CourseChangeController {
public:
  enum class SwitchDecision {
    Immediate,
    NeedConfirmation,
    RejectPendingConfirmation,
    RejectForceBusy,
    RejectMenuOpen,
  };

  struct SwitchInput {
    uint32_t currentRouteQuestId = 0;
    bool followedQuestStillActive = false;
    uint32_t targetQuestId = 0;
    bool gameplayBlocked = false;
    bool forceOutstanding = false;
  };

  struct ConfirmationRequest {
    uint32_t oldQuestFormId = 0;
    QuestOverviewInput oldOverview;
    std::string oldObjective;
    bool oldRouteRunning = false;
    uint32_t newQuestFormId = 0;
    QuestOverviewInput newOverview;
    std::string newObjective;
    std::string newDescription;
  };

  struct Prompt {
    uint64_t generation = 0;
    std::string query;
    std::string state;
  };

  enum class TickOutcome {
    None,
    CancelledByMenu,
    CancelledOldQuestFinished,
    CancelledTargetInvalid,
  };

  struct TickResult {
    TickOutcome outcome = TickOutcome::None;
    std::string contextMessage;
  };

  struct DecisionResult {
    bool valid = false;
    bool accepted = false;
    std::string contextMessage;
  };

  void Reset();
  void OnFollowStarted(uint32_t questFormId, std::string questName);
  void ClearStaleFollowedIfInactive(bool followedQuestStillActive, uint32_t currentRouteQuestId);

  uint32_t FollowedQuestFormId() const { return m_followedQuestFormId; }
  const std::string &FollowedQuestName() const { return m_followedQuestName; }
  bool HasPendingConfirmation() const { return m_pending.has_value(); }
  uint64_t PendingGeneration() const { return m_pending ? m_pending->generation : 0; }
  uint32_t PendingOldQuestFormId() const { return m_pending ? m_pending->oldQuestFormId : 0; }
  uint32_t PendingNewQuestFormId() const { return m_pending ? m_pending->newQuestFormId : 0; }

  SwitchDecision EvaluateSwitch(const SwitchInput &input) const;
  static std::string RejectionMessage(SwitchDecision decision);

  Prompt BeginConfirmation(const ConfirmationRequest &request);
  void AbortPendingConfirmation();

  // Checks whether live game state invalidated the pending confirmation (menu opened, old quest finished, or proposed
  // target vanished). Forced ActionWindows do not time out waiting for Neuro; only game-state changes cancel them.
  TickResult EvaluatePendingState(bool oldQuestStillActive, bool newTargetStillValid, bool gameplayBlocked);

  bool ValidatePending(uint64_t generation, std::string &error) const;
  DecisionResult Resolve(uint64_t generation, bool confirm, bool oldRouteRunning);

private:
  struct Pending {
    uint64_t generation = 0;
    uint32_t oldQuestFormId = 0;
    std::string oldQuestName;
    uint32_t newQuestFormId = 0;
    std::string newQuestName;
    std::string newDescription;
  };

  uint32_t m_followedQuestFormId = 0;
  std::string m_followedQuestName;
  uint64_t m_generation = 0;
  std::optional<Pending> m_pending;
};

} // namespace Quests
