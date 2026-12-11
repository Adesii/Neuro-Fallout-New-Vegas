#include "IdlePoker.hpp"
#include <algorithm>
#include <cmath>
#include <string_view>

namespace Context {
namespace {

// Short, stateless, Fallout-flavoured nudges: no game state in the text, no suggestions (Skyrim's integration drops
// its suggestions on purpose, they steer her into a rut).
constexpr const char *kPhrases[] = {
    "The wasteland waits. What do you do next?",
    "Another quiet moment in the Mojave. What's your next move?",
    "The road ahead is yours to choose.",
    "Nothing is stopping you. Pick your next action.",
    "The desert doesn't wait forever. Decide what to do next.",
    "Still standing out here, Courier? Do something.",
};

// Draft screen-specific poke phrases for designer review: state + nudge only, no action names, IDs, or backticks.
constexpr const char *kContainerPhrases[] = {
    "You are still inside the <name>. Take what you want or close it.",
    "The <name> menu is still open, not gameplay. Decide what to do here or close it.",
    "Still looking through the <name>? Take or stow what you need, or close it.",
    "You are still in the <name> menu. Finish up or close it to return to gameplay.",
};

// Draft Pip-Boy inventory poke phrases for designer review (state + nudge only, no action names, IDs, or backticks).
constexpr const char *kPipBoyInventoryPhrases[] = {
    "Your Pip-Boy inventory is still open, not gameplay. Manage your items or close it.",
    "You are still inside your Pip-Boy inventory. Decide what to do here or close it.",
    "Still browsing your Pip-Boy inventory? Finish up or close it to return to gameplay.",
    "The Pip-Boy inventory menu is waiting on you. Use, equip, drop, or close it.",
};

// Draft generic open-menu poke phrases for designer review (state + nudge only, no action names, IDs, or backticks).
constexpr const char *kMenuPhrases[] = {
    "The <name> is still open, not gameplay. Close it when you are ready to move on.",
    "You are still inside the <name>. Close it to return to gameplay.",
    "Still in the <name>? Close it to get gameplay controls back.",
    "The <name> is waiting on you. Close it to return to the wasteland.",
};

bool IsBlank(std::string_view text) { return text.find_first_not_of(" \t\r\n") == std::string_view::npos; }

std::string FormatWithScreenName(std::string_view tmpl, std::string_view name, std::string_view fallback) {
  const std::string_view resolved = IsBlank(name) ? fallback : name;
  constexpr std::string_view kPlaceholder = "<name>";
  std::string result;
  std::size_t cursor = 0;
  while (true) {
    const std::size_t pos = tmpl.find(kPlaceholder, cursor);
    if (pos == std::string_view::npos) {
      result.append(tmpl.substr(cursor));
      break;
    }
    result.append(tmpl.substr(cursor, pos - cursor));
    result.append(resolved);
    cursor = pos + kPlaceholder.size();
  }
  return result;
}

} // namespace

bool IsBusy(const BusySignals &signals) {
  if (signals.other)
    return true;
  if (signals.menuBlocksGameplay)
    return !signals.menuAwaitsNeuro;
  return signals.gameplayActive;
}

IdlePoker::IdlePoker(uint32_t seed) : m_state(seed ? seed : 1u) { Reset(); }

float IdlePoker::Uniform(float low, float high) {
  // xorshift32; the top 24 bits make an exact float in [0, 1).
  m_state ^= m_state << 13;
  m_state ^= m_state >> 17;
  m_state ^= m_state << 5;
  const float unit = static_cast<float>(m_state >> 8) / 16777216.0f;
  return low + (high - low) * unit;
}

float IdlePoker::NextThreshold() {
  const float base = Uniform(kFirstIntervalMin, kFirstIntervalMax);
  const float grown = base * std::pow(kGrowth, static_cast<float>(m_repeats));
  return std::min(grown, Uniform(kCapMin, kCapMax));
}

void IdlePoker::Reset() {
  m_idle = 0.0f;
  m_sinceLastPoke = kMinGap;
  m_postAction = -1.0f;
  m_repeats = 0;
  m_wasBusy = true;
  m_actedSinceBusyEnd = false;
  m_hasLastPhrase = false;
  m_lastScreenKind = WaitingScreen::Kind::None;
  m_threshold = NextThreshold();
}

void IdlePoker::NotifyPrompted() {
  m_idle = 0.0f;
  m_postAction = -1.0f;
  m_actedSinceBusyEnd = false;
}

PokeOutput IdlePoker::Fire(WaitingScreen::Kind kind) {
  PokeOutput output;
  output.poke = true;
  // Never the same phrase twice in a row.
  const std::size_t count = PhraseCount(kind);
  std::size_t index = static_cast<std::size_t>(Uniform(0.0f, static_cast<float>(count))) % count;
  if (m_hasLastPhrase && index == m_lastPhrase)
    index = (index + 1) % count;
  m_lastPhrase = index;
  m_hasLastPhrase = true;
  output.phrase = index;

  ++m_repeats;
  m_idle = 0.0f;
  m_sinceLastPoke = 0.0f;
  m_postAction = -1.0f;
  m_threshold = NextThreshold();
  return output;
}

PokeOutput IdlePoker::Update(const PokeInput &input) {
  m_sinceLastPoke += input.dt;
  if (input.screenKind != m_lastScreenKind) {
    m_hasLastPhrase = false;
    m_repeats = 0;
    m_threshold = NextThreshold();
    m_lastScreenKind = input.screenKind;
  }
  if (input.neuroActed) {
    m_repeats = 0;
    m_idle = 0.0f;
    m_postAction = -1.0f;
    m_actedSinceBusyEnd = true;
    m_threshold = NextThreshold();
  }
  if (input.busy) {
    // Whatever is going on resets the idle clock; a post-action poke is scheduled once it is over.
    m_idle = 0.0f;
    m_postAction = -1.0f;
    m_wasBusy = true;
    return {};
  }
  if (m_wasBusy) {
    m_wasBusy = false;
    // Only what Neuro started counts as "an action finished"; loading a save or a cutscene ending is not one.
    if (m_actedSinceBusyEnd)
      m_postAction = kPostActionDelay;
    m_actedSinceBusyEnd = false;
  }

  m_idle += input.dt;
  if (m_postAction >= 0.0f) {
    m_postAction -= input.dt;
    if (m_postAction < 0.0f) {
      if (m_sinceLastPoke >= kMinGap)
        return Fire(input.screenKind);
      m_postAction = 0.0f; // wait out the minimum gap, then fire on the first frame it is over
    }
  }
  if (m_postAction < 0.0f && m_idle >= m_threshold && m_sinceLastPoke >= kMinGap)
    return Fire(input.screenKind);
  return {};
}

std::size_t IdlePoker::PhraseCount(WaitingScreen::Kind kind) {
  switch (kind) {
  case WaitingScreen::Kind::None:
    return sizeof(kPhrases) / sizeof(kPhrases[0]);
  case WaitingScreen::Kind::Container:
    return sizeof(kContainerPhrases) / sizeof(kContainerPhrases[0]);
  case WaitingScreen::Kind::PipBoyInventory:
    return sizeof(kPipBoyInventoryPhrases) / sizeof(kPipBoyInventoryPhrases[0]);
  case WaitingScreen::Kind::Menu:
    return sizeof(kMenuPhrases) / sizeof(kMenuPhrases[0]);
  }
  return sizeof(kPhrases) / sizeof(kPhrases[0]);
}

const char *IdlePoker::Phrase(std::size_t index) { return kPhrases[index % PhraseCount(WaitingScreen::Kind::None)]; }

std::string IdlePoker::FormatPoke(std::size_t index, const WaitingScreen &screen) {
  const std::size_t wrapped = index % PhraseCount(screen.kind);
  switch (screen.kind) {
  case WaitingScreen::Kind::None:
    return kPhrases[wrapped];
  case WaitingScreen::Kind::Container:
    return FormatWithScreenName(kContainerPhrases[wrapped], screen.name, "container");
  case WaitingScreen::Kind::PipBoyInventory:
    return kPipBoyInventoryPhrases[wrapped];
  case WaitingScreen::Kind::Menu:
    return FormatWithScreenName(kMenuPhrases[wrapped], screen.name, "menu");
  }
  return kPhrases[wrapped];
}

bool GreetingTimer::Update(float dt) {
  m_elapsed += dt;
  if (m_elapsed < kPeriod)
    return false;
  m_elapsed = 0.0f;
  return true;
}

} // namespace Context
