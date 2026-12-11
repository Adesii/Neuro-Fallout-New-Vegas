#include "Context/StatusReminder.hpp"
#include "TestFramework.hpp"
#include <optional>
#include <string>
#include <string_view>
#include <vector>

using Context::StatusReminder;

namespace {

// Exact binary fraction so frame summation reaches 5.0 / 7.0 / 10.0 without float drift.
constexpr float kFrame = 0.25f;

int StepCount(float seconds) { return static_cast<int>(seconds / kFrame + 0.5f); }

std::vector<std::string> RunFor(StatusReminder &reminder, float seconds, std::string_view status,
                                std::vector<float> *firedAt = nullptr, float *clock = nullptr) {
  std::vector<std::string> emitted;
  for (int i = 0; i < StepCount(seconds); ++i) {
    if (clock)
      *clock += kFrame;
    if (auto message = reminder.Update(kFrame, status)) {
      emitted.push_back(*message);
      if (firedAt && clock)
        firedAt->push_back(*clock);
    }
  }
  return emitted;
}

} // namespace

TEST("status reminder: empty or whitespace status never fires even over 300 seconds") {
  StatusReminder reminder;
  CHECK(RunFor(reminder, 100.0f, "").empty());
  CHECK(RunFor(reminder, 100.0f, "   ").empty());
  CHECK(RunFor(reminder, 100.0f, "\t\r\n ").empty());
}

TEST("status reminder: brief busy stretches never fire and first reminder fires at 7 seconds") {
  StatusReminder reminder;
  CHECK(RunFor(reminder, 6.75f, "The game is loading.").empty());
  CHECK(RunFor(reminder, 0.25f, "").empty());
  CHECK(RunFor(reminder, 6.75f, "The game is loading.").empty());

  const auto atSeven = RunFor(reminder, 0.25f, "  The game is loading.\n");
  REQUIRE(atSeven.size() == 1);
  CHECK_EQ(atSeven[0], std::string("## Status\nThe game is loading."));
}

TEST("status reminder: ongoing identical busy state repeats at 10 second intervals") {
  StatusReminder reminder;
  const std::string status = "At the Vit-O-Matic Vigor Tester, waiting for your SPECIAL allocation.";
  CHECK(RunFor(reminder, 6.75f, status).empty());
  const auto first = RunFor(reminder, 0.25f, status);
  REQUIRE(first.size() == 1);
  CHECK_EQ(first[0], "## Status\n" + status);

  CHECK(RunFor(reminder, 9.75f, status).empty());
  const auto second = RunFor(reminder, 0.25f, status);
  REQUIRE(second.size() == 1);
  CHECK_EQ(second[0], "## Status\n" + status);

  CHECK(RunFor(reminder, 9.75f, status).empty());
  const auto third = RunFor(reminder, 0.25f, status);
  REQUIRE(third.size() == 1);
  CHECK_EQ(third[0], "## Status\n" + status);
}

TEST("status reminder: NotifyActivity postpones first and repeat reminders until quiet") {
  StatusReminder reminder;
  const std::string combatStatus = "Attacking Raider.";
  // Combat notes every 3.5 s keep resetting the first-reminder timer.
  for (int i = 0; i < 6; ++i) {
    CHECK(RunFor(reminder, 3.5f, combatStatus).empty());
    reminder.NotifyActivity();
  }
  // Subtitles every 5.0 s also keep it quiet.
  for (int i = 0; i < 4; ++i) {
    CHECK(RunFor(reminder, 5.0f, combatStatus).empty());
    reminder.NotifyActivity();
  }

  // Once quiet for kFirstInterval (7 s), the first reminder fires.
  CHECK(RunFor(reminder, 6.75f, combatStatus).empty());
  const auto first = RunFor(reminder, 0.25f, combatStatus);
  REQUIRE(first.size() == 1);
  CHECK_EQ(first[0], "## Status\n" + combatStatus);

  // Activity during the repeat window postpones the repeat reminder for a full kRepeatInterval (10 s).
  CHECK(RunFor(reminder, 5.0f, combatStatus).empty());
  reminder.NotifyActivity();
  CHECK(RunFor(reminder, 9.75f, combatStatus).empty());
  const auto repeat = RunFor(reminder, 0.25f, combatStatus);
  REQUIRE(repeat.size() == 1);
  CHECK_EQ(repeat[0], "## Status\n" + combatStatus);
}

TEST("status reminder: changing status resets timer to first interval and emits new status") {
  StatusReminder reminder;
  CHECK(RunFor(reminder, 5.0f, "Opening VATS.").empty());

  const std::string next = "In VATS targeting mode, waiting for your shot selection.";
  CHECK(RunFor(reminder, 6.75f, next).empty());
  const auto first = RunFor(reminder, 0.25f, next);
  REQUIRE(first.size() == 1);
  CHECK_EQ(first[0], "## Status\n" + next);

  // Even after a reminder has already been sent, switching to a different status uses kFirstInterval (7 s).
  CHECK(RunFor(reminder, 2.0f, next).empty());
  const std::string playback = "Watching VATS attack playback.";
  CHECK(RunFor(reminder, 6.75f, playback).empty());
  const auto switched = RunFor(reminder, 0.25f, playback);
  REQUIRE(switched.size() == 1);
  CHECK_EQ(switched[0], "## Status\n" + playback);
}

TEST("status reminder: leaving busy state and re-entering resets timer to first interval") {
  StatusReminder reminder;
  const std::string status = "In combat.";
  REQUIRE(RunFor(reminder, 7.0f, status).size() == 1);

  CHECK(RunFor(reminder, 0.25f, "").empty());
  CHECK(RunFor(reminder, 6.75f, status).empty());
  const auto reentered = RunFor(reminder, 0.25f, status);
  REQUIRE(reentered.size() == 1);
  CHECK_EQ(reentered[0], "## Status\n" + status);
}

TEST("status reminder: rapid status flips never fire faster than the first interval") {
  StatusReminder reminder;
  for (int i = 0; i < 10; ++i) {
    CHECK(RunFor(reminder, 2.0f, i % 2 == 0 ? "In combat." : "Walking toward Door.").empty());
  }

  std::vector<float> times;
  float now = 0.0f;
  // First reminder fires at 7 s, then status flips after 0.25 s; next reminder waits a full kFirstInterval (7 s).
  const auto initial = RunFor(reminder, 7.0f, "Opening VATS.", &times, &now);
  REQUIRE(initial.size() == 1);
  CHECK(RunFor(reminder, 0.25f, "Opening VATS.", &times, &now).empty());
  const auto flipped = RunFor(reminder, 7.0f, "Watching VATS attack playback.", &times, &now);
  REQUIRE(flipped.size() == 1);
  const auto repeated = RunFor(reminder, 10.0f, "Watching VATS attack playback.", &times, &now);
  REQUIRE(repeated.size() == 1);

  REQUIRE(times.size() == 3);
  for (size_t i = 1; i < times.size(); ++i)
    CHECK(times[i] - times[i - 1] >= StatusReminder::kFirstInterval - 0.01f);
}

TEST("status reminder: Reset clears status and timers cleanly and negative dt is clamped") {
  StatusReminder reminder;
  const std::string status = "Following quest route toward Primm.";
  REQUIRE(RunFor(reminder, 7.0f, status).size() == 1);
  CHECK(RunFor(reminder, 6.0f, status).empty());

  reminder.Reset();
  CHECK(!reminder.Update(-5.0f, status).has_value());
  CHECK(RunFor(reminder, 6.75f, status).empty());
  const auto afterReset = RunFor(reminder, 0.25f, status);
  REQUIRE(afterReset.size() == 1);
  CHECK_EQ(afterReset[0], "## Status\n" + status);
}
