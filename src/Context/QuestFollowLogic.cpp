#include "QuestFollowLogic.hpp"
#include <algorithm>
#include <cctype>
#include <sstream>
#include <utility>

namespace Quests {
namespace {

void AppendObjectiveLists(std::ostringstream &out, const QuestOverviewInput &overview) {
  if (!overview.completedObjectives.empty()) {
    out << "\nCompleted so far:";
    for (const auto &obj : overview.completedObjectives)
      out << "\n- " << obj;
  }
  if (!overview.activeObjectives.empty()) {
    out << "\nCurrent objectives:";
    for (const auto &obj : overview.activeObjectives)
      out << "\n- " << obj;
  }
  if (overview.completedObjectives.empty() && overview.activeObjectives.empty())
    out << "\nNo displayed objectives yet.";
}

std::string SafeQuestName(std::string_view name) { return name.empty() ? "Unknown quest" : std::string(name); }

} // namespace

std::string FormatQuestOverview(const QuestOverviewInput &overview) {
  std::ostringstream out;
  out << "## Quest overview: " << SafeQuestName(overview.questName);
  if (!overview.category.empty())
    out << " (" << overview.category << ")";
  AppendObjectiveLists(out, overview);
  return out.str();
}

std::string FormatQuestSummaryBlock(const QuestOverviewInput &overview, std::string_view highlightedObjective) {
  std::ostringstream out;
  out << "**" << SafeQuestName(overview.questName) << "**";
  if (!overview.category.empty())
    out << " (" << overview.category << ")";
  if (!highlightedObjective.empty())
    out << "\nObjective: " << highlightedObjective;
  AppendObjectiveLists(out, overview);
  return out.str();
}

bool QuestOverviewTracker::HasShown(uint32_t questFormId) const {
  return questFormId != 0 && m_shownQuestIds.contains(questFormId);
}

void QuestOverviewTracker::MarkShown(uint32_t questFormId) {
  if (questFormId != 0)
    m_shownQuestIds.insert(questFormId);
}

std::optional<std::string> QuestOverviewTracker::TakeOverviewIfUnseen(const QuestOverviewInput &overview) {
  if (overview.questFormId == 0 || m_shownQuestIds.contains(overview.questFormId))
    return std::nullopt;
  m_shownQuestIds.insert(overview.questFormId);
  return FormatQuestOverview(overview);
}

void QuestOverviewTracker::Reset() { m_shownQuestIds.clear(); }

bool ParseConfirmationChoice(std::string_view raw, bool &confirm, std::string &error) {
  size_t begin = 0;
  size_t end = raw.size();
  while (begin < end && std::isspace(static_cast<unsigned char>(raw[begin])))
    ++begin;
  while (end > begin && std::isspace(static_cast<unsigned char>(raw[end - 1])))
    --end;

  std::string normalized;
  normalized.reserve(end - begin);
  for (size_t i = begin; i < end; ++i)
    normalized.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(raw[i]))));

  if (normalized == "yes") {
    confirm = true;
    return true;
  }
  if (normalized == "no") {
    confirm = false;
    return true;
  }
  error = "choice must be \"yes\" or \"no\".";
  return false;
}

std::string FormatSelectQuestMessage(uint32_t previousQuestId, std::string_view previousQuestName, bool stoppedRoute,
                                     uint32_t newQuestId, std::string_view newQuestName,
                                     std::string_view newDescription) {
  std::ostringstream out;
  out << "## Selected quest\n" << (newDescription.empty() ? SafeQuestName(newQuestName) : std::string(newDescription));
  if (previousQuestId != 0 && previousQuestId != newQuestId && !previousQuestName.empty()) {
    out << "\nSwitched from " << previousQuestName << ".";
  } else if (previousQuestId != 0 && previousQuestId == newQuestId) {
    out << "\nUpdated objective on the same quest.";
  }
  if (stoppedRoute)
    out << (previousQuestId != 0 ? " " : "\n") << "Stopped the previous quest route.";
  out << (previousQuestId != 0 || stoppedRoute ? " " : "\n") << "Call do_current_quest when you want to travel to it.";
  return out.str();
}

void CourseChangeController::Reset() {
  m_followedQuestFormId = 0;
  m_followedQuestName.clear();
  m_pending.reset();
}

void CourseChangeController::OnFollowStarted(uint32_t questFormId, std::string questName) {
  if (questFormId == 0)
    return;
  m_followedQuestFormId = questFormId;
  m_followedQuestName = SafeQuestName(questName);
}

void CourseChangeController::ClearStaleFollowedIfInactive(bool followedQuestStillActive, uint32_t currentRouteQuestId) {
  if (m_pending || currentRouteQuestId != 0 || m_followedQuestFormId == 0)
    return;
  if (!followedQuestStillActive) {
    m_followedQuestFormId = 0;
    m_followedQuestName.clear();
  }
}

CourseChangeController::SwitchDecision CourseChangeController::EvaluateSwitch(const SwitchInput &input) const {
  if (m_pending)
    return SwitchDecision::RejectPendingConfirmation;

  uint32_t activeFollowedId = 0;
  if (input.currentRouteQuestId != 0)
    activeFollowedId = input.currentRouteQuestId;
  else if (m_followedQuestFormId != 0 && input.followedQuestStillActive)
    activeFollowedId = m_followedQuestFormId;

  if (activeFollowedId == 0 || activeFollowedId == input.targetQuestId)
    return SwitchDecision::Immediate;

  if (input.forceOutstanding)
    return SwitchDecision::RejectForceBusy;
  if (input.gameplayBlocked)
    return SwitchDecision::RejectMenuOpen;
  return SwitchDecision::NeedConfirmation;
}

std::string CourseChangeController::RejectionMessage(SwitchDecision decision) {
  switch (decision) {
  case SwitchDecision::RejectPendingConfirmation:
    return "A quest-change confirmation is already waiting for your answer. Respond with confirm_quest_change first.";
  case SwitchDecision::RejectForceBusy:
    return "Another decision is waiting for your answer. Finish it before switching away from your followed quest.";
  case SwitchDecision::RejectMenuOpen:
    return "Close the current menu before switching away from your followed quest.";
  case SwitchDecision::Immediate:
  case SwitchDecision::NeedConfirmation:
    return {};
  }
  return {};
}

CourseChangeController::Prompt CourseChangeController::BeginConfirmation(const ConfirmationRequest &request) {
  const uint64_t generation = ++m_generation;
  const std::string oldName = SafeQuestName(request.oldOverview.questName);
  const std::string newName = SafeQuestName(request.newOverview.questName);

  m_pending = Pending{.generation = generation,
                      .oldQuestFormId = request.oldQuestFormId,
                      .oldQuestName = oldName,
                      .newQuestFormId = request.newQuestFormId,
                      .newQuestName = newName,
                      .newDescription = request.newDescription.empty() ? newName : request.newDescription,
                      .elapsedSeconds = 0.0f};

  std::ostringstream query;
  query << "You were " << (request.oldRouteRunning ? "following " : "working on ") << oldName
        << ". Are you sure you want to change course and switch to " << newName
        << "? Answer \"yes\" to switch or \"no\" to keep your current quest.";

  std::ostringstream state;
  state << "## Confirm quest change\n"
        << (request.oldRouteRunning ? "Your current quest route is still running while you decide.\n\n"
                                    : "Your previously followed quest is still active.\n\n")
        << "### Currently followed quest\n"
        << FormatQuestSummaryBlock(request.oldOverview, request.oldObjective) << "\n\n"
        << "### Proposed new quest\n"
        << FormatQuestSummaryBlock(request.newOverview, request.newObjective);

  return {.generation = generation, .query = query.str(), .state = state.str()};
}

void CourseChangeController::AbortPendingConfirmation() { m_pending.reset(); }

CourseChangeController::TickResult CourseChangeController::Tick(float dt, bool oldQuestStillActive,
                                                                bool newTargetStillValid, bool gameplayBlocked) {
  if (!m_pending)
    return {};

  if (gameplayBlocked) {
    const std::string oldName = m_pending->oldQuestName;
    m_pending.reset();
    return {TickOutcome::CancelledByMenu,
            "## Quest change cancelled\nA menu opened before you confirmed switching quests. Keeping " + oldName + "."};
  }

  if (!oldQuestStillActive) {
    const uint32_t oldId = m_pending->oldQuestFormId;
    const std::string oldName = m_pending->oldQuestName;
    const std::string newName = m_pending->newQuestName;
    m_pending.reset();
    if (m_followedQuestFormId == oldId) {
      m_followedQuestFormId = 0;
      m_followedQuestName.clear();
    }
    return {TickOutcome::CancelledOldQuestFinished,
            "## Quest change cancelled\n" + oldName +
                " is no longer active. Call select_quest again if you still want to switch to " + newName + "."};
  }

  if (!newTargetStillValid) {
    const std::string oldName = m_pending->oldQuestName;
    const std::string newDescription = m_pending->newDescription;
    m_pending.reset();
    return {TickOutcome::CancelledTargetInvalid,
            "## Quest change cancelled\n" + newDescription + " is no longer active. Keeping " + oldName + "."};
  }

  if (dt > 0.0f)
    m_pending->elapsedSeconds += dt;
  if (m_pending->elapsedSeconds >= kCourseChangeConfirmTimeout) {
    const std::string oldName = m_pending->oldQuestName;
    m_pending.reset();
    return {TickOutcome::TimedOut,
            "## Quest change cancelled\nNo confirmation received in time. Keeping " + oldName + "."};
  }

  return {};
}

bool CourseChangeController::ValidatePending(uint64_t generation, std::string &error) const {
  if (!m_pending || m_pending->generation != generation) {
    error = "There is no active quest-change confirmation to answer.";
    return false;
  }
  return true;
}

CourseChangeController::DecisionResult CourseChangeController::Resolve(uint64_t generation, bool confirm,
                                                                       bool oldRouteRunning) {
  std::string ignored;
  if (!ValidatePending(generation, ignored))
    return {};

  const Pending resolved = *m_pending;
  m_pending.reset();

  if (confirm) {
    m_followedQuestFormId = 0;
    m_followedQuestName.clear();
    return {.valid = true,
            .accepted = true,
            .contextMessage =
                FormatSelectQuestMessage(resolved.oldQuestFormId, resolved.oldQuestName, oldRouteRunning,
                                         resolved.newQuestFormId, resolved.newQuestName, resolved.newDescription)};
  }

  return {.valid = true,
          .accepted = false,
          .contextMessage = "## Quest unchanged\nKeeping " + resolved.oldQuestName +
                            (oldRouteRunning ? "; your current route continues." : ".")};
}

} // namespace Quests
