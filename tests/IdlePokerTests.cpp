#include "Context/IdlePoker.hpp"
#include "TestFramework.hpp"
#include <algorithm>
#include <set>
#include <vector>

using Context::BusySignals;
using Context::GreetingTimer;
using Context::IdlePoker;
using Context::IsBusy;
using Context::PokeInput;
using Context::WaitingScreen;

namespace {

constexpr float kFrame = 0.1f;

// Runs frames of `seconds` with the given flags and returns the number of pokes; stops at the first one if
// `untilPoke` and reports the elapsed time through `elapsed`.
int Run(IdlePoker &poker, float seconds, bool busy, bool acted = false, float *firstPokeAt = nullptr,
        WaitingScreen::Kind screenKind = WaitingScreen::Kind::None) {
  int pokes = 0;
  float time = 0.0f;
  for (int i = 0; i < static_cast<int>(seconds / kFrame + 0.5f); ++i) {
    time += kFrame;
    PokeInput input;
    input.dt = kFrame;
    input.busy = busy;
    input.neuroActed = acted && i == 0;
    input.screenKind = screenKind;
    if (poker.Update(input).poke) {
      if (pokes == 0 && firstPokeAt)
        *firstPokeAt = time;
      ++pokes;
    }
  }
  return pokes;
}

// Idle time until the next poke, starting right now.
float UntilNextPoke(IdlePoker &poker, float limit = 120.0f,
                    WaitingScreen::Kind screenKind = WaitingScreen::Kind::None) {
  float time = 0.0f;
  while (time < limit) {
    time += kFrame;
    PokeInput input;
    input.dt = kFrame;
    input.screenKind = screenKind;
    if (poker.Update(input).poke)
      return time;
  }
  return -1.0f;
}

} // namespace

TEST("idle poke: the first poke comes after 6 to 10 seconds of idleness, whatever the seed") {
  for (uint32_t seed = 1; seed < 40; ++seed) {
    IdlePoker poker(seed);
    Run(poker, 1.0f, true); // settle: the session starts busy (loading)
    float at = -1.0f;
    Run(poker, 12.0f, false, false, &at);
    CHECK(at >= IdlePoker::kFirstIntervalMin - 0.2f && at <= IdlePoker::kFirstIntervalMax + 0.2f);
  }
}

TEST("idle poke: repeated pokes lengthen the interval towards the cap and never beyond it") {
  IdlePoker poker(7);
  Run(poker, 1.0f, true);
  float first = 0.0f;
  float longest = 0.0f;
  for (int i = 0; i < 8; ++i) {
    const float gap = UntilNextPoke(poker);
    CHECK(gap > 0.0f);
    longest = std::max(longest, gap);
    if (i >= 4) // 6 s * 1.7^4 is already beyond the cap
      CHECK(gap >= IdlePoker::kCapMin - 0.2f && gap <= IdlePoker::kCapMax + 0.2f);
    if (i == 0)
      first = gap;
    CHECK(gap >= first - 0.2f);
  }
  CHECK(longest <= IdlePoker::kCapMax + 0.2f);
  CHECK(poker.Repeats() >= 8);
  CHECK(UntilNextPoke(poker) >= IdlePoker::kCapMin - 0.2f);
}

TEST("idle poke: when Neuro acts the interval starts over") {
  IdlePoker poker(11);
  Run(poker, 1.0f, true);
  for (int i = 0; i < 5; ++i)
    UntilNextPoke(poker);
  CHECK(poker.Repeats() == 5);
  PokeInput acted;
  acted.dt = kFrame;
  acted.neuroActed = true;
  poker.Update(acted);
  CHECK(poker.Repeats() == 0);
  CHECK(poker.Threshold() <= IdlePoker::kFirstIntervalMax + 0.01f);
}

TEST("idle poke: nothing is sent while busy, and the idle clock restarts when the busy period ends") {
  IdlePoker poker(3);
  CHECK(Run(poker, 300.0f, true) == 0);
  float at = -1.0f;
  Run(poker, 12.0f, false, false, &at);
  CHECK(at >= IdlePoker::kFirstIntervalMin - 0.2f); // not carried over from before
}

TEST("idle poke: a short busy interruption restarts the count instead of adding up") {
  IdlePoker poker(5);
  Run(poker, 1.0f, true);
  int pokes = 0;
  for (int round = 0; round < 10; ++round) {
    pokes += Run(poker, 4.0f, false); // under the 6 s minimum
    pokes += Run(poker, 0.5f, true);
  }
  CHECK(pokes == 0);
}

TEST("idle poke: one second after Neuro's action ends the game it pokes, once") {
  IdlePoker poker(9);
  CHECK(Run(poker, 5.0f, true, true) == 0); // Neuro acted and a walk is running
  float at = -1.0f;
  const int pokes = Run(poker, 2.5f, false, false, &at);
  CHECK(pokes == 1);
  CHECK(at >= IdlePoker::kPostActionDelay - 0.01f && at <= IdlePoker::kPostActionDelay + 2 * kFrame);
}

TEST("idle poke: busy ending without anything Neuro did gets no quick poke (a load, a cutscene)") {
  IdlePoker poker(13);
  Run(poker, 5.0f, true);
  CHECK(Run(poker, 4.0f, false) == 0);
}

TEST("idle poke: the post-action poke is cancelled when the game turns busy again within the delay") {
  IdlePoker poker(17);
  Run(poker, 2.0f, true, true);
  CHECK(Run(poker, 0.5f, false) == 0);
  CHECK(Run(poker, 3.0f, true) == 0);
  CHECK(Run(poker, 0.5f, false) == 0); // no acted flag any more: back to plain idleness
}

TEST("idle poke: a prompt Neuro just received counts as activity") {
  IdlePoker poker(19);
  Run(poker, 1.0f, true);
  Run(poker, 5.0f, false);
  poker.NotifyPrompted();
  float at = -1.0f;
  Run(poker, 12.0f, false, false, &at);
  CHECK(at >= IdlePoker::kFirstIntervalMin - 0.2f);
}

TEST("idle poke: a prompt cancels the pending post-action poke") {
  IdlePoker poker(23);
  Run(poker, 2.0f, true, true);
  CHECK(Run(poker, 0.5f, false) == 0);
  poker.NotifyPrompted();
  CHECK(Run(poker, 1.0f, false) == 0);
}

TEST("idle poke: pokes are never closer than the minimum gap") {
  IdlePoker poker(29);
  std::vector<float> times;
  float now = 0.0f;
  auto step = [&](bool busy, bool acted) {
    now += kFrame;
    PokeInput input;
    input.dt = kFrame;
    input.busy = busy;
    input.neuroActed = acted;
    if (poker.Update(input).poke)
      times.push_back(now);
  };
  // Neuro keeps starting short actions: each one ends and asks for a post-action poke almost at once.
  for (int round = 0; round < 12; ++round) {
    step(true, true);
    for (int i = 0; i < 4; ++i)
      step(true, false);
    for (int i = 0; i < 12; ++i)
      step(false, false);
  }
  CHECK(times.size() >= 3);
  for (size_t i = 1; i < times.size(); ++i)
    CHECK(times[i] - times[i - 1] >= IdlePoker::kMinGap - 0.15f);
}

TEST("idle poke: phrases are Fallout-flavoured, never repeat back to back and carry no ids") {
  CHECK(IdlePoker::PhraseCount() >= 6);
  for (std::size_t i = 0; i < IdlePoker::PhraseCount(); ++i) {
    const std::string phrase = IdlePoker::Phrase(i);
    CHECK(!phrase.empty() && phrase.size() < 80);
    CHECK(phrase.find('`') == std::string::npos);
  }
  IdlePoker poker(31);
  Run(poker, 1.0f, true);
  std::set<std::size_t> seen;
  std::size_t last = 1000;
  for (int i = 0; i < 40; ++i) {
    float time = 0.0f;
    while (time < 100.0f) {
      time += kFrame;
      PokeInput input;
      input.dt = kFrame;
      const auto out = poker.Update(input);
      if (out.poke) {
        CHECK(out.phrase != last);
        last = out.phrase;
        seen.insert(out.phrase);
        break;
      }
    }
  }
  CHECK(seen.size() >= 4);
}

TEST("idle poke: reset clears the backoff and goes back to waiting for real idleness") {
  IdlePoker poker(37);
  Run(poker, 1.0f, true);
  for (int i = 0; i < 4; ++i)
    UntilNextPoke(poker);
  poker.Reset();
  CHECK(poker.Repeats() == 0);
  CHECK(Run(poker, 3.0f, false) == 0);
}

TEST("greeting timer: fires once every ten minutes and restarts when a greeting went out") {
  GreetingTimer timer;
  int fired = 0;
  for (int i = 0; i < 6000 * 3; ++i)
    fired += timer.Update(0.1f) ? 1 : 0;
  CHECK(fired == 3);
  GreetingTimer other;
  for (int i = 0; i < 5900; ++i)
    CHECK(!other.Update(0.1f));
  other.Sent();
  for (int i = 0; i < 5900; ++i)
    CHECK(!other.Update(0.1f));
  CHECK(other.Update(10.1f));
}

TEST("idle poke: a menu is busy, except one that waits on Neuro's decision (an open container)") {
  CHECK(!IsBusy(BusySignals{}));
  CHECK(IsBusy(BusySignals{.gameplayActive = true}));
  CHECK(IsBusy(BusySignals{.menuBlocksGameplay = true}));
  CHECK(IsBusy(BusySignals{.menuBlocksGameplay = true, .gameplayActive = true}));
  CHECK(!IsBusy(BusySignals{.menuBlocksGameplay = true, .menuAwaitsNeuro = true}));
  // Paused Walker, combat or disabled controls under an open menu must not suppress pokes while waiting on Neuro.
  CHECK(!IsBusy(BusySignals{.menuBlocksGameplay = true, .menuAwaitsNeuro = true, .gameplayActive = true}));
  CHECK(IsBusy(BusySignals{.menuBlocksGameplay = true, .menuAwaitsNeuro = true, .other = true}));
  CHECK(
      IsBusy(BusySignals{.menuBlocksGameplay = true, .menuAwaitsNeuro = true, .gameplayActive = true, .other = true}));
  CHECK(IsBusy(BusySignals{.gameplayActive = true, .other = true}));
  CHECK(IsBusy(BusySignals{.other = true}));
}

TEST("idle poke: after Neuro's walk opens a container that waits on her, she is poked once soon after") {
  IdlePoker poker;
  Run(poker, 5.0f, false);
  // She asks to interact: the walk runs (busy), then the container opens and waits on her (not busy).
  CHECK_EQ(Run(poker, 3.0f, true, true), 0);
  float at = 0.0f;
  CHECK_EQ(Run(poker, 2.0f, false, false, &at), 1);
  CHECK(at <= IdlePoker::kPostActionDelay + 2 * kFrame);
}

TEST("idle poke: a non-silent prompt at the end of a busy stretch suppresses the 1 s post-action poke") {
  IdlePoker poker(41);
  // Neuro triggers a walk or menu action, then waits while busy.
  CHECK_EQ(Run(poker, 3.0f, true, true), 0);
  // A non-silent opening message (or Walker failure) prompts her right as the busy stretch ends.
  poker.NotifyPrompted();
  // Busy ends and the decision screen awaits Neuro: no 1 s post-action poke should fire.
  CHECK_EQ(Run(poker, 4.0f, false, false, nullptr, WaitingScreen::Kind::Container), 0);
  // Normal idle interval (6-10 s total from NotifyPrompted / busy end) still fires afterward.
  float at = -1.0f;
  CHECK_EQ(Run(poker, 8.0f, false, false, &at, WaitingScreen::Kind::Container), 1);
  CHECK(at + 4.0f >= IdlePoker::kFirstIntervalMin - 0.2f);
}

TEST("idle poke: WaitingScreen phrases match each screen, avoid backticks/ids and never repeat back to back") {
  CHECK(IdlePoker::PhraseCount(WaitingScreen::Kind::None) >= 6);
  CHECK_EQ(IdlePoker::PhraseCount(WaitingScreen::Kind::Container), 4u);
  CHECK_EQ(IdlePoker::PhraseCount(WaitingScreen::Kind::PipBoyInventory), 4u);
  CHECK_EQ(IdlePoker::PhraseCount(WaitingScreen::Kind::Menu), 4u);

  for (std::size_t i = 0; i < IdlePoker::PhraseCount(WaitingScreen::Kind::None); ++i)
    CHECK_EQ(IdlePoker::FormatPoke(i, {WaitingScreen::Kind::None, ""}), std::string(IdlePoker::Phrase(i)));

  auto checkNoActionTextOrPlaceholders = [](const std::string &text) {
    CHECK(!text.empty());
    CHECK(text.find('`') == std::string::npos);
    CHECK(text.find('_') == std::string::npos);
    CHECK(text.find("<name>") == std::string::npos);
  };

  for (std::size_t i = 0; i < IdlePoker::PhraseCount(WaitingScreen::Kind::Container); ++i) {
    const std::string named = IdlePoker::FormatPoke(i, {WaitingScreen::Kind::Container, "Footlocker"});
    checkNoActionTextOrPlaceholders(named);
    CHECK(named.find("Footlocker") != std::string::npos);

    const std::string emptyName = IdlePoker::FormatPoke(i, {WaitingScreen::Kind::Container, ""});
    checkNoActionTextOrPlaceholders(emptyName);
    CHECK(emptyName.find("container") != std::string::npos);
    CHECK(emptyName.find("the the") == std::string::npos);
    CHECK(emptyName.find("The the") == std::string::npos);
    CHECK(emptyName.find("container container") == std::string::npos);

    const std::string blankName = IdlePoker::FormatPoke(i, {WaitingScreen::Kind::Container, "   "});
    checkNoActionTextOrPlaceholders(blankName);
    CHECK(blankName.find("container") != std::string::npos);
    CHECK(blankName.find("the the") == std::string::npos);
    CHECK(blankName.find("The the") == std::string::npos);
    CHECK(blankName.find("container container") == std::string::npos);
  }

  for (std::size_t i = 0; i < IdlePoker::PhraseCount(WaitingScreen::Kind::PipBoyInventory); ++i) {
    const std::string text = IdlePoker::FormatPoke(i, {WaitingScreen::Kind::PipBoyInventory, "Pip-Boy inventory"});
    checkNoActionTextOrPlaceholders(text);
    CHECK(text.find("Pip-Boy inventory") != std::string::npos);
  }

  for (std::size_t i = 0; i < IdlePoker::PhraseCount(WaitingScreen::Kind::Menu); ++i) {
    const std::string named = IdlePoker::FormatPoke(i, {WaitingScreen::Kind::Menu, "Pip-Boy Stats tab"});
    checkNoActionTextOrPlaceholders(named);
    CHECK(named.find("Pip-Boy Stats tab") != std::string::npos);

    const std::string emptyName = IdlePoker::FormatPoke(i, {WaitingScreen::Kind::Menu, ""});
    checkNoActionTextOrPlaceholders(emptyName);
    CHECK(emptyName.find("menu") != std::string::npos);

    const std::string blankName = IdlePoker::FormatPoke(i, {WaitingScreen::Kind::Menu, "  "});
    checkNoActionTextOrPlaceholders(blankName);
    CHECK(blankName.find("menu") != std::string::npos);
  }

  // Never repeats back-to-back within each screen kind, and handles switching screenKind cleanly.
  IdlePoker poker(53);
  Run(poker, 1.0f, true);
  const WaitingScreen::Kind kinds[] = {
      WaitingScreen::Kind::None, WaitingScreen::Kind::Container, WaitingScreen::Kind::PipBoyInventory,
      WaitingScreen::Kind::Menu, WaitingScreen::Kind::None,
  };
  for (const auto kind : kinds) {
    std::set<std::size_t> seen;
    std::size_t last = 1000;
    for (int round = 0; round < 20; ++round) {
      float time = 0.0f;
      bool fired = false;
      while (time < 100.0f) {
        time += kFrame;
        PokeInput input;
        input.dt = kFrame;
        input.screenKind = kind;
        const auto out = poker.Update(input);
        if (out.poke) {
          CHECK(out.phrase < IdlePoker::PhraseCount(kind));
          CHECK(out.phrase != last);
          last = out.phrase;
          seen.insert(out.phrase);
          fired = true;
          break;
        }
      }
      CHECK(fired);
    }
    CHECK(seen.size() >= 3);
  }
}

TEST("idle poke: entering a waiting screen manually after gameplay backoff resets the first poke to 6-10 s") {
  IdlePoker poker(61);
  Run(poker, 1.0f, true);
  // Idle in gameplay until backoff reaches the 30-60 s cap.
  for (int i = 0; i < 6; ++i)
    UntilNextPoke(poker);
  CHECK(poker.Repeats() >= 6);
  CHECK(poker.Threshold() >= IdlePoker::kCapMin - 0.1f);

  // Player opens a container by hand (neuroActed=false): brief busy kStepDelay, non-silent opening prompt, then awaits.
  CHECK_EQ(Run(poker, 0.4f, true, false, nullptr, WaitingScreen::Kind::None), 0);
  poker.NotifyPrompted();
  float at = -1.0f;
  CHECK_EQ(Run(poker, 12.0f, false, false, &at, WaitingScreen::Kind::Container), 1);
  CHECK(at >= IdlePoker::kFirstIntervalMin - 0.2f && at <= IdlePoker::kFirstIntervalMax + 0.2f);
}

TEST("idle poke: closing a container still schedules the 1 s post-action gameplay poke") {
  IdlePoker poker(67);
  Run(poker, 1.0f, false, false, nullptr, WaitingScreen::Kind::Container);
  // Neuro calls close_container: busy while closing, then returns to gameplay (Kind::None).
  CHECK_EQ(Run(poker, 1.0f, true, true, nullptr, WaitingScreen::Kind::None), 0);
  float at = -1.0f;
  CHECK_EQ(Run(poker, 2.5f, false, false, &at, WaitingScreen::Kind::None), 1);
  CHECK(at >= IdlePoker::kPostActionDelay - 0.01f && at <= IdlePoker::kPostActionDelay + 2 * kFrame);
}
