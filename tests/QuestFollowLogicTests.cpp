#include "Actions/ActionData.hpp"
#include "Actions/ActionRegistry.hpp"
#include "Actions/ActionWindow.hpp"
#include "Actions/Json/JsonSchema.hpp"
#include "Context/QuestFollowLogic.hpp"
#include "FakeNeuro.hpp"
#include "TestFramework.hpp"
#include <string>
#include <utility>
#include <vector>

using namespace Quests;

namespace {

constexpr uint32_t kQuestA = 0x00100001;
constexpr uint32_t kQuestB = 0x00100002;
constexpr uint32_t kQuestC = 0x00100003;

QuestOverviewInput MakeOverview(uint32_t id, std::string name, std::string category,
                                std::vector<std::string> completed = {}, std::vector<std::string> active = {}) {
  return {.questFormId = id,
          .questName = std::move(name),
          .category = std::move(category),
          .completedObjectives = std::move(completed),
          .activeObjectives = std::move(active)};
}

CourseChangeController::ConfirmationRequest MakeRequest(bool oldRouteRunning = true) {
  return {.oldQuestFormId = kQuestA,
          .oldOverview =
              MakeOverview(kQuestA, "They Went That-a-Way", "main story", {"Talk to Sunny Smiles"}, {"Head to Primm"}),
          .oldObjective = "Head to Primm",
          .oldRouteRunning = oldRouteRunning,
          .newQuestFormId = kQuestB,
          .newOverview = MakeOverview(kQuestB, "Ghost Town Gunfight", "side quest", {}, {"Recruit Trudy"}),
          .newObjective = "Recruit Trudy",
          .newDescription = "Ghost Town Gunfight: Recruit Trudy"};
}

// Mirrors ConfirmQuestChangeAction against FakeNeuro to verify the ActionWindow/ActionRegistry order:
// validate -> revalidate -> unregister window -> action/result -> execute.
class FakeConfirmAction final : public Actions::IAction {
public:
  FakeConfirmAction(CourseChangeController &controller, uint64_t generation, bool &executed, bool &confirmedChoice)
      : m_controller(controller), m_generation(generation), m_executed(executed), m_confirmedChoice(confirmedChoice) {
    auto schema = Actions::Json::JsonSchema::Object();
    auto choice = Actions::Json::JsonSchema::String();
    choice.Enum({std::string("yes"), std::string("no")});
    schema.Property("choice", std::move(choice), true);
    m_def = {.name = "confirm_quest_change", .description = "Confirm quest change.", .schema = std::move(schema)};
  }

  const Actions::Definition &GetDefinition() const override { return m_def; }

  Actions::PreparedAction Validate(const Actions::Request &request) override {
    std::string error;
    auto data = Actions::ActionData::Parse(request.data, error);
    if (!data || !data->IsObject() || data->Size() != 1)
      return Actions::PreparedAction::Failure("Expected choice.");
    std::string raw;
    if (!data->GetString("choice", raw))
      return Actions::PreparedAction::Failure("choice must be a string.");
    bool confirm = false;
    if (!ParseConfirmationChoice(raw, confirm, error))
      return Actions::PreparedAction::Failure(std::move(error));
    if (!m_controller.ValidatePending(m_generation, error))
      return Actions::PreparedAction::Failure(std::move(error));

    return Actions::PreparedAction::Success(
        [this, confirm]() {
          const auto result = m_controller.Resolve(m_generation, confirm, true);
          m_executed = result.valid;
          m_confirmedChoice = result.accepted;
          Fake::State().log.push_back(confirm ? "exec:yes" : "exec:no");
        },
        Actions::Revalidator([this](std::string &err) { return m_controller.ValidatePending(m_generation, err); }));
  }

private:
  CourseChangeController &m_controller;
  uint64_t m_generation = 0;
  bool &m_executed;
  bool &m_confirmedChoice;
  Actions::Definition m_def;
};

} // namespace

TEST("quest overview: formats completed history and active objectives with category") {
  const auto overview = MakeOverview(kQuestA, "They Went That-a-Way", "main story",
                                     {"Talk to Doc Mitchell", "Speak with Victor"}, {"Go to Primm", "Ask around"});
  CHECK_EQ(FormatQuestOverview(overview), std::string("## Quest overview: They Went That-a-Way (main story)\n"
                                                      "Completed so far:\n"
                                                      "- Talk to Doc Mitchell\n"
                                                      "- Speak with Victor\n"
                                                      "Current objectives:\n"
                                                      "- Go to Primm\n"
                                                      "- Ask around"));
}

TEST("quest overview: omits empty sections and handles empty objectives fallback") {
  CHECK_EQ(FormatQuestOverview(MakeOverview(kQuestA, "Back in the Saddle", "", {}, {"Talk to Sunny"})),
           std::string("## Quest overview: Back in the Saddle\n"
                       "Current objectives:\n"
                       "- Talk to Sunny"));
  CHECK_EQ(FormatQuestOverview(MakeOverview(kQuestA, "Mystery Quest", "side quest", {}, {})),
           std::string("## Quest overview: Mystery Quest (side quest)\n"
                       "No displayed objectives yet."));
}

TEST("quest overview tracker: shown once per quest, coordinates with MarkShown, resets on load") {
  QuestOverviewTracker tracker;
  const auto a = MakeOverview(kQuestA, "Quest A", "main story", {}, {"Do A"});
  const auto b = MakeOverview(kQuestB, "Quest B", "side quest", {}, {"Do B"});

  CHECK(!tracker.HasShown(kQuestA));
  const auto firstA = tracker.TakeOverviewIfUnseen(a);
  REQUIRE(firstA.has_value());
  CHECK(firstA->find("Quest A") != std::string::npos);
  CHECK(tracker.HasShown(kQuestA));
  CHECK(!tracker.TakeOverviewIfUnseen(a).has_value());

  // Todo 51 marks a quest shown when its overview appeared in the course-change confirmation window.
  tracker.MarkShown(kQuestB);
  CHECK(tracker.HasShown(kQuestB));
  CHECK(!tracker.TakeOverviewIfUnseen(b).has_value());

  // Reset on save load / new game allows showing again once.
  tracker.Reset();
  CHECK(!tracker.HasShown(kQuestA));
  CHECK(!tracker.HasShown(kQuestB));
  CHECK(tracker.TakeOverviewIfUnseen(a).has_value());
  CHECK(tracker.TakeOverviewIfUnseen(b).has_value());
}

TEST("confirm choice parser: accepts yes/no case-insensitively and rejects anything else") {
  bool confirm = false;
  std::string error;
  CHECK(ParseConfirmationChoice("yes", confirm, error) && confirm);
  CHECK(ParseConfirmationChoice(" YES ", confirm, error) && confirm);
  CHECK(ParseConfirmationChoice("no", confirm, error) && !confirm);
  CHECK(ParseConfirmationChoice("\tNo\n", confirm, error) && !confirm);
  CHECK(!ParseConfirmationChoice("maybe", confirm, error));
  CHECK(!error.empty());
  CHECK(!ParseConfirmationChoice("", confirm, error));
}

TEST("course change: switches immediately when nothing followed, same quest, or previous finished") {
  CourseChangeController controller;
  using Decision = CourseChangeController::SwitchDecision;

  // Nothing followed yet: immediate even if a menu is open.
  CHECK(controller.EvaluateSwitch({0, false, kQuestA, true, true}) == Decision::Immediate);

  // Follow quest A, then select another objective on quest A: immediate.
  controller.OnFollowStarted(kQuestA, "Quest A");
  CHECK(controller.EvaluateSwitch({kQuestA, true, kQuestA, false, false}) == Decision::Immediate);
  CHECK(controller.EvaluateSwitch({0, true, kQuestA, true, false}) == Decision::Immediate);

  // Quest A finished (route stopped and no longer active): immediate switch to B.
  CHECK(controller.EvaluateSwitch({0, false, kQuestB, false, false}) == Decision::Immediate);
  controller.ClearStaleFollowedIfInactive(false, 0);
  CHECK_EQ(controller.FollowedQuestFormId(), 0u);
}

TEST("course change: asks while route runs AND while previously followed quest is still active (Skyrim-style)") {
  CourseChangeController controller;
  using Decision = CourseChangeController::SwitchDecision;

  controller.OnFollowStarted(kQuestA, "They Went That-a-Way");

  // Active route running on A -> switching to B asks for confirmation.
  CHECK(controller.EvaluateSwitch({kQuestA, true, kQuestB, false, false}) == Decision::NeedConfirmation);

  // Route stopped (e.g. interrupted by move_to_object), but A is still active -> still asks.
  CHECK(controller.EvaluateSwitch({0, true, kQuestB, false, false}) == Decision::NeedConfirmation);

  // Respects force guard and menu obstruction instead of silently bypassing confirmation.
  CHECK(controller.EvaluateSwitch({kQuestA, true, kQuestB, false, true}) == Decision::RejectForceBusy);
  CHECK(controller.EvaluateSwitch({kQuestA, true, kQuestB, true, false}) == Decision::RejectMenuOpen);
}

TEST("course change: No keeps followed quest, Yes switches and clears followed quest") {
  CourseChangeController controller;
  using Decision = CourseChangeController::SwitchDecision;

  controller.OnFollowStarted(kQuestA, "They Went That-a-Way");
  const auto prompt1 = controller.BeginConfirmation(MakeRequest(true));
  CHECK(controller.HasPendingConfirmation());
  CHECK(prompt1.query.find("They Went That-a-Way") != std::string::npos);
  CHECK(prompt1.query.find("Ghost Town Gunfight") != std::string::npos);
  CHECK(prompt1.state.find("Talk to Sunny Smiles") != std::string::npos);
  CHECK(prompt1.state.find("Recruit Trudy") != std::string::npos);

  // Duplicate select_quest while confirmation is pending is rejected.
  CHECK(controller.EvaluateSwitch({kQuestA, true, kQuestC, false, false}) == Decision::RejectPendingConfirmation);

  // Answering No keeps quest A as the followed quest.
  const auto declined = controller.Resolve(prompt1.generation, false, true);
  REQUIRE(declined.valid);
  CHECK(!declined.accepted);
  CHECK(declined.contextMessage.find("Keeping They Went That-a-Way") != std::string::npos);
  CHECK(declined.contextMessage.find("continues") != std::string::npos);
  CHECK(!controller.HasPendingConfirmation());
  CHECK_EQ(controller.FollowedQuestFormId(), kQuestA);

  // Stale generation is rejected.
  std::string err;
  CHECK(!controller.ValidatePending(prompt1.generation, err));

  // Asking again and answering Yes switches and clears followedQuestFormId so switching to C before
  // calling do_current_quest on B does not re-ask about A.
  const auto prompt2 = controller.BeginConfirmation(MakeRequest(true));
  CHECK(prompt2.generation != prompt1.generation);
  const auto accepted = controller.Resolve(prompt2.generation, true, true);
  REQUIRE(accepted.valid);
  CHECK(accepted.accepted);
  CHECK(accepted.contextMessage.find("Switched from They Went That-a-Way") != std::string::npos);
  CHECK(accepted.contextMessage.find("Stopped the previous quest route") != std::string::npos);
  CHECK_EQ(controller.FollowedQuestFormId(), 0u);
  CHECK(controller.EvaluateSwitch({0, false, kQuestC, false, false}) == Decision::Immediate);
}

TEST("course change: timeout, menu open, old quest finishing, and target vanishing cancel cleanly") {
  using Outcome = CourseChangeController::TickOutcome;

  // Timeout acts as No and keeps followedQuestFormId.
  {
    CourseChangeController controller;
    controller.OnFollowStarted(kQuestA, "They Went That-a-Way");
    controller.BeginConfirmation(MakeRequest(true));
    CHECK(controller.Tick(20.0f, true, true, false).outcome == Outcome::None);
    CHECK(controller.HasPendingConfirmation());
    const auto expired = controller.Tick(kCourseChangeConfirmTimeout, true, true, false);
    CHECK(expired.outcome == Outcome::TimedOut);
    CHECK(expired.contextMessage.find("Keeping They Went That-a-Way") != std::string::npos);
    CHECK(!controller.HasPendingConfirmation());
    CHECK_EQ(controller.FollowedQuestFormId(), kQuestA);
  }

  // Menu opening yields the force as No.
  {
    CourseChangeController controller;
    controller.OnFollowStarted(kQuestA, "They Went That-a-Way");
    controller.BeginConfirmation(MakeRequest(true));
    const auto menuCancel = controller.Tick(0.1f, true, true, true);
    CHECK(menuCancel.outcome == Outcome::CancelledByMenu);
    CHECK(!controller.HasPendingConfirmation());
    CHECK_EQ(controller.FollowedQuestFormId(), kQuestA);
  }

  // Old quest finishing clears pending and clears followedQuestFormId.
  {
    CourseChangeController controller;
    controller.OnFollowStarted(kQuestA, "They Went That-a-Way");
    controller.BeginConfirmation(MakeRequest(false));
    const auto finished = controller.Tick(0.1f, false, true, false);
    CHECK(finished.outcome == Outcome::CancelledOldQuestFinished);
    CHECK(!controller.HasPendingConfirmation());
    CHECK_EQ(controller.FollowedQuestFormId(), 0u);
  }

  // Proposed target disappearing cancels cleanly while keeping old quest.
  {
    CourseChangeController controller;
    controller.OnFollowStarted(kQuestA, "They Went That-a-Way");
    controller.BeginConfirmation(MakeRequest(true));
    const auto invalid = controller.Tick(0.1f, true, false, false);
    CHECK(invalid.outcome == Outcome::CancelledTargetInvalid);
    CHECK(!controller.HasPendingConfirmation());
    CHECK_EQ(controller.FollowedQuestFormId(), kQuestA);
  }
}

TEST("course change: forced ActionWindow follows validate -> close -> result -> execute order") {
  Fake::ResetWorld();
  CourseChangeController controller;
  controller.OnFollowStarted(kQuestA, "They Went That-a-Way");
  const auto prompt = controller.BeginConfirmation(MakeRequest(true));

  bool executed = false;
  bool confirmedChoice = false;
  Actions::ActionWindow window;
  window.Add(std::make_unique<FakeConfirmAction>(controller, prompt.generation, executed, confirmedChoice))
      .SetForce(prompt.query, prompt.state, NeuroSDK::ActionPriority::Medium, false);
  REQUIRE(window.Register());
  CHECK(Actions::ActionWindow::ForceOutstanding());

  // Invalid choice keeps the window open so the force can retry.
  Actions::ActionRegistry::Get().Dispatch({{"req-bad", "confirm_quest_change", R"({"choice":"maybe"})"}});
  CHECK(!executed);
  CHECK(window.GetState() == Actions::ActionWindow::State::Forced);
  CHECK(Actions::ActionWindow::ForceOutstanding());

  // Valid "yes" unregisters the window, sends action/result, then executes.
  Fake::State().log.clear();
  Actions::ActionRegistry::Get().Dispatch({{"req-ok", "confirm_quest_change", R"({"choice":"yes"})"}});
  CHECK(executed);
  CHECK(confirmedChoice);
  CHECK(window.GetState() == Actions::ActionWindow::State::Ended);
  CHECK(!Actions::ActionWindow::ForceOutstanding());
  const std::vector<std::string> expected = {"unregister:confirm_quest_change", "result:req-ok:true:", "exec:yes"};
  CHECK(Fake::State().log == expected);
}
