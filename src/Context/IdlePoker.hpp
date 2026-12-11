#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace Context {

// When to nudge Neuro because she has been doing nothing, and when to repeat the greeting. Engine-free
// (tests/IdlePokerTests.cpp); NeuroSDK::MainLoop owns the single instance and feeds it once per frame, after the
// handlers ran. See docs/design/idle-poke.md.
//
// A poke is a short, non-silent context line (the draft phrase tables live in IdlePoker.cpp), tailored to the active
// waiting screen when a decision menu is open. Two things trigger it: a stretch of true idleness, and a short delay
// after the game stops being busy once Neuro had acted (her walk or fight ended, her menu closed). Repeated pokes space
// out and the spacing resets as soon as Neuro acts.
struct WaitingScreen {
  enum class Kind { None, Container, PipBoyInventory, Menu };
  Kind kind = Kind::None;
  std::string name;
  bool operator==(const WaitingScreen &) const = default;
};

struct PokeInput {
  float dt = 0.0f;
  // Something other than Neuro's decision is in progress: Walker or combat running (unless paused under an open
  // decision menu), a non-decision menu, VATS, the Pip-Boy executing, a pending action result, an outstanding force,
  // loading, no game loaded. Nothing is sent while this is true.
  bool busy = false;
  // An action arrived from Neuro this frame.
  bool neuroActed = false;
  WaitingScreen::Kind screenKind = WaitingScreen::Kind::None;
};

// What makes the game busy for the poker. A menu does, except one waiting on Neuro's decision with nothing else going
// on (an open container, Pip-Boy tab, or stub menu, todo 40): a menu she has to act in is where a nudge is needed most.
struct BusySignals {
  bool menuBlocksGameplay = false;
  bool menuAwaitsNeuro = false;
  bool gameplayActive = false; // Walker, combat, or disabled controls (paused under an open menu)
  bool other = false;          // loading, no player, dead, Pip-Boy executing, VATS, force, pending result
};
bool IsBusy(const BusySignals &signals);

struct PokeOutput {
  bool poke = false;
  std::size_t phrase = 0; // index for IdlePoker::Phrase / IdlePoker::FormatPoke
};

class IdlePoker {
public:
  static constexpr float kFirstIntervalMin = 6.0f; // seconds of idleness before the first poke (jittered)
  static constexpr float kFirstIntervalMax = 10.0f;
  static constexpr float kGrowth = 1.7f;  // each repeat multiplies the interval
  static constexpr float kCapMin = 30.0f; // the interval stops growing at a value drawn from this range
  static constexpr float kCapMax = 60.0f;
  static constexpr float kPostActionDelay = 1.0f; // after the game stops being busy
  static constexpr float kMinGap = 3.0f;          // never two pokes closer than this, whatever the trigger

  explicit IdlePoker(uint32_t seed = 0x2545F491u);

  // Back to a fresh state (load, new game, disconnect). Keeps the random sequence.
  void Reset();
  PokeOutput Update(const PokeInput &input);
  // A non-silent context message reached Neuro: she has just been prompted, so a nudge now would be redundant.
  void NotifyPrompted();

  static std::size_t PhraseCount(WaitingScreen::Kind kind = WaitingScreen::Kind::None);
  static const char *Phrase(std::size_t index);
  static std::string FormatPoke(std::size_t index, const WaitingScreen &screen);

  // For tests and logs.
  float Threshold() const { return m_threshold; }
  int Repeats() const { return m_repeats; }

private:
  uint32_t m_state;
  float m_idle = 0.0f;
  float m_sinceLastPoke = 0.0f;
  float m_postAction = -1.0f; // negative: no post-action poke pending
  float m_threshold = 0.0f;
  int m_repeats = 0;
  bool m_wasBusy = true; // starts busy so a fresh session waits for the first real idleness
  bool m_actedSinceBusyEnd = false;
  bool m_hasLastPhrase = false;
  std::size_t m_lastPhrase = 0;
  WaitingScreen::Kind m_lastScreenKind = WaitingScreen::Kind::None;

  float Uniform(float low, float high);
  float NextThreshold();
  PokeOutput Fire(WaitingScreen::Kind kind);
};

// Repeats the greeting on a fixed period. The first greeting of a session is requested by the caller (connect, load,
// new game); this only supplies the periodic one.
class GreetingTimer {
public:
  static constexpr float kPeriod = 600.0f;

  // True once per period.
  bool Update(float dt);
  // A greeting went out by any route: restart the period.
  void Sent() { m_elapsed = 0.0f; }

private:
  float m_elapsed = 0.0f;
};

} // namespace Context
