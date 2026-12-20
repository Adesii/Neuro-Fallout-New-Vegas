#pragma once

// Engine-independent hit/miss feedback during an attack engagement (todo 57): tracks shots fired, projectile travel
// windows, confirmed hits (outgoing OnHit or fallback target health drops), consecutive misses, low accuracy windows,
// zero-damage hits, recovery after missing, long-fight damage progress, and stray hits on unintended bystanders.
// Nothing here reads game memory, so tests/HitFeedbackTests.cpp covers it on the host.

#include "Combat/CombatLogic.hpp"
#include <cstdint>
#include <deque>
#include <string>
#include <unordered_map>
#include <vector>

namespace Combat {

// Grace time (seconds) before an unconfirmed shot is counted as missed, accounting for projectile travel time and
// swing/event latency so slow projectiles (plasma, launchers, thrown weapons) at range are not reported as misses
// while still in flight.
float EstimateImpactWindow(WeaponKind kind, float distance, bool hitscan, float projectileSpeed);

struct ShotSample {
  float dt = 0.0f;
  uint32_t weaponId = 0; // form id of equipped weapon (0 for unarmed/fists)
  WeaponKind weapon = WeaponKind::Unarmed;
  bool automatic = false;
  bool usesAmmo = false;
  int clip = -1;         // magazine rounds, -1 unknown
  int ammoUse = 1;       // rounds consumed per shot (>= 1)
  float fireRate = 0.0f; // shots per second, used only for automatic weapons with unknown clip
  bool firing = false;   // EngagementOutput::fire on this frame
};

// Infers shots/swings fired each frame from magazine decrements (when known) or Engagement's trigger output (when
// clip tracking is unavailable, such as melee, unarmed, thrown, or recharging weapons).
class ShotTracker {
public:
  void Reset();
  int Update(const ShotSample &sample);

private:
  bool m_initialized = false;
  uint32_t m_lastWeaponId = 0;
  int m_lastClip = -1;
  bool m_wasFiring = false;
  float m_autoAccum = 0.0f;
};

struct BystanderHit {
  uint32_t victimId = 0;
  std::string name;
  Disposition disposition = Disposition::Neutral;
};

// Tracks outgoing hits and misses for one active attack engagement and produces concise, rate-limited notes for
// Neuro's combat updates. Quiet when shots land normally on short fights; speaks up on sustained misses, low hit
// rates, zero-damage hits, unintended bystander hits, recovery after missing, and periodic damage progress on long
// fights.
class HitFeedback {
public:
  static constexpr float kFeedbackInterval = 6.0f;     // minimum seconds between repeated miss/accuracy/no-damage notes
  static constexpr float kBystanderInterval = 8.0f;    // per-bystander cooldown for stray-hit callouts
  static constexpr float kProgressInterval = 8.0f;     // periodic damage progress on long fights
  static constexpr float kPelletMergeWindow = 0.15f;   // extra hits with no pending shot within this window merge
  static constexpr float kHitCreditWindow = 0.25f;     // credit an early OnHit that arrives just before clip drop reads
  static constexpr float kHealthDropHitGrace = 0.35f;  // health-drop fallback skips if OnHit already confirmed recently
  static constexpr float kNoDamageGrace = 1.5f;        // seconds after first unhurt hit before warning of zero damage
  static constexpr float kLowHitRateThreshold = 0.35f; // <= 35% hit rate in the recent window triggers a warning

  void Begin(const std::string &targetName, bool targetIsActor);
  void Reset();
  bool IsActive() const { return m_active; }

  // Resets the current miss streak and accuracy window when switching weapons mid-engagement, while remembering if
  // she was missing so landing shots with the new weapon produces a recovery confirmation.
  void NotifyWeaponChanged(WeaponKind weapon, bool automatic);

  void RecordShots(int count, float impactWindow, WeaponKind weapon, bool automatic);
  void RecordTargetHit();
  void RecordBystanderHit(const BystanderHit &hit);

  // Advances the unpaused engagement clock, resolves expired in-flight shots, observes target health (actors only;
  // pass < 0 when unknown), and returns any context notes ready to queue.
  std::vector<std::string> Update(float dt, float targetHealth, float targetMaxHealth);

  // Stop sentence for a non-actor target (StopReason::ObjectFinished) incorporating hit detection results.
  std::string DescribeObjectFinish(bool removedFromWorld) const;

  int TotalShots() const { return m_totalShots; }
  int TotalHits() const { return m_totalHits; }
  int TotalMisses() const { return m_totalMisses; }
  int MissStreak() const { return m_missStreak; }
  int InFlightCount() const { return static_cast<int>(m_inFlight.size()); }

private:
  struct PendingShot {
    float expiresAt = 0.0f;
  };

  int MinMissStreak() const;
  int MinWindowShots() const;
  int MinNoDamageHits() const;
  std::string TargetLabel() const;

  bool m_active = false;
  std::string m_targetName;
  bool m_targetIsActor = true;

  WeaponKind m_weapon = WeaponKind::Ranged;
  bool m_automatic = false;

  float m_clock = 0.0f;
  std::deque<PendingShot> m_inFlight;
  int m_hitCredit = 0;
  float m_hitCreditExpiresAt = -1.0f;

  int m_totalShots = 0;
  int m_totalHits = 0;
  int m_totalMisses = 0;
  int m_windowHits = 0;
  int m_windowMisses = 0;
  int m_missStreak = 0;
  int m_recoveryHits = 0;

  float m_lastHitTime = -10.0f;
  float m_lastHealth = -1.0f;
  float m_lastProgressHealth = -1.0f;
  float m_lastProgressTime = 0.0f;
  float m_damageDealt = 0.0f;
  float m_damageAtMissing = 0.0f;

  int m_hitsSinceDamage = 0;
  float m_firstNoDamageHitTime = 0.0f;
  bool m_noDamageWarned = false;

  bool m_wasMissing = false;
  int m_missWarnCount = 0;
  float m_lastFeedbackTime = -kFeedbackInterval;

  std::unordered_map<uint32_t, float> m_bystanderCooldowns;
  std::vector<std::string> m_pendingBystanderNotes;
};

} // namespace Combat
