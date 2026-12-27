#include "Combat/HitFeedback.hpp"
#include "Context/Distance.hpp"
#include <algorithm>
#include <cmath>

namespace Combat {
namespace {

constexpr float kBaseGrace = 0.40f;
constexpr float kMeleeGrace = 0.65f;
constexpr float kUnknownRangedGrace = 0.75f;
constexpr float kThrownFallbackSpeed = 900.0f;
constexpr float kThrownFuseMargin = 0.50f;
constexpr float kMinThrownGrace = 1.0f;
constexpr float kMaxFlightGrace = 4.5f;

constexpr float kFallbackAutoFireRate = 4.0f;
constexpr float kMinAutoFireRate = 0.5f;
constexpr float kMaxAutoFireRate = 15.0f;

constexpr float kMinProgressDamage = 5.0f;
constexpr float kMinProgressFraction = 0.10f;

} // namespace

float EstimateImpactWindow(WeaponKind kind, float distance, bool hitscan, float projectileSpeed) {
  if (NeedsReach(kind))
    return kMeleeGrace;
  if (hitscan)
    return kBaseGrace;
  const float safeDistance = (std::isfinite(distance) && distance > 0.0f) ? distance : 0.0f;
  if (std::isfinite(projectileSpeed) && projectileSpeed > 1.0f) {
    const float margin = kind == WeaponKind::Thrown ? kBaseGrace + kThrownFuseMargin : kBaseGrace;
    const float minimum = kind == WeaponKind::Thrown ? kMinThrownGrace : kBaseGrace;
    return std::clamp(safeDistance / projectileSpeed + margin, minimum, kMaxFlightGrace);
  }
  if (kind == WeaponKind::Thrown) {
    const float flight = safeDistance > 0.0f ? safeDistance / kThrownFallbackSpeed : 0.5f;
    return std::clamp(flight + kBaseGrace + kThrownFuseMargin, kMinThrownGrace, kMaxFlightGrace);
  }
  return kUnknownRangedGrace;
}

void ShotTracker::Reset() { *this = ShotTracker(); }

int ShotTracker::Update(const ShotSample &sample) {
  const bool weaponChanged = !m_initialized || sample.weaponId != m_lastWeaponId;
  if (weaponChanged) {
    m_initialized = true;
    m_lastWeaponId = sample.weaponId;
    m_lastClip = sample.clip;
    m_autoAccum = 0.0f;
  }

  if (sample.usesAmmo && sample.clip >= 0) {
    int shots = 0;
    if (!weaponChanged && m_lastClip >= 0 && sample.clip < m_lastClip) {
      const int consumed = m_lastClip - sample.clip;
      const int perShot = std::max(1, sample.ammoUse);
      shots = std::max(1, (consumed + perShot - 1) / perShot);
    }
    m_lastClip = sample.clip;
    m_wasFiring = sample.firing;
    m_autoAccum = 0.0f;
    return shots;
  }

  // Trigger-based fallback (melee, unarmed, thrown, or ranged weapons without a readable magazine).
  m_lastClip = -1;
  int shots = 0;
  if (sample.automatic && sample.weapon == WeaponKind::Ranged) {
    if (sample.firing) {
      const float rate = (std::isfinite(sample.fireRate) && sample.fireRate > 0.1f)
                             ? std::clamp(sample.fireRate, kMinAutoFireRate, kMaxAutoFireRate)
                             : kFallbackAutoFireRate;
      const float interval = 1.0f / rate;
      if (!m_wasFiring) {
        shots = 1;
        m_autoAccum = 0.0f;
      } else {
        m_autoAccum += (std::isfinite(sample.dt) && sample.dt > 0.0f) ? sample.dt : 0.0f;
        while (m_autoAccum >= interval) {
          m_autoAccum -= interval;
          ++shots;
        }
      }
    } else {
      m_autoAccum = 0.0f;
    }
  } else if (sample.firing && !m_wasFiring) {
    shots = 1;
  }
  m_wasFiring = sample.firing;
  return shots;
}

void HitFeedback::Begin(const std::string &targetName, bool targetIsActor) {
  *this = HitFeedback();
  m_active = true;
  m_targetName = targetName;
  m_targetIsActor = targetIsActor;
}

void HitFeedback::Reset() { *this = HitFeedback(); }

void HitFeedback::NotifyWeaponChanged(WeaponKind weapon, bool automatic) {
  if (!m_active)
    return;
  m_weapon = weapon;
  m_automatic = automatic;
  m_missStreak = 0;
  m_windowHits = 0;
  m_windowMisses = 0;
  m_hitsSinceDamage = 0;
  m_noDamageWarned = false;
}

int HitFeedback::MinMissStreak() const {
  if (m_weapon == WeaponKind::Thrown)
    return 2;
  return m_automatic && m_weapon == WeaponKind::Ranged ? 5 : 3;
}

int HitFeedback::MinWindowShots() const { return m_automatic && m_weapon == WeaponKind::Ranged ? 8 : 5; }

int HitFeedback::MinNoDamageHits() const { return m_automatic && m_weapon == WeaponKind::Ranged ? 5 : 3; }

std::string HitFeedback::TargetLabel() const { return m_targetName.empty() ? "the target" : m_targetName; }

void HitFeedback::RecordShots(int count, float impactWindow, WeaponKind weapon, bool automatic) {
  if (!m_active || count <= 0)
    return;
  m_weapon = weapon;
  m_automatic = automatic;
  const float window = (std::isfinite(impactWindow) && impactWindow > 0.0f) ? impactWindow : kBaseGrace;
  if (m_clock > m_hitCreditExpiresAt)
    m_hitCredit = 0;
  for (int i = 0; i < count; ++i) {
    ++m_totalShots;
    if (m_hitCredit > 0) {
      --m_hitCredit;
      continue;
    }
    m_inFlight.push_back({m_clock + window});
  }
}

void HitFeedback::RecordTargetHit() {
  if (!m_active)
    return;
  if (!m_inFlight.empty()) {
    m_inFlight.pop_front();
  } else {
    // Multiple shotgun pellets arriving across adjacent frames without another shot fired merge into the same shot.
    if (m_clock - m_lastHitTime < kPelletMergeWindow)
      return;
    // Otherwise OnHit may have arrived a frame before ShotTracker saw the magazine drop: credit the next shot.
    ++m_hitCredit;
    m_hitCreditExpiresAt = m_clock + kHitCreditWindow;
  }
  ++m_totalHits;
  ++m_windowHits;
  m_missStreak = 0;
  ++m_recoveryHits;
  m_lastHitTime = m_clock;
  if (m_hitsSinceDamage == 0)
    m_firstNoDamageHitTime = m_clock;
  ++m_hitsSinceDamage;
}

void HitFeedback::RecordBystanderHit(const BystanderHit &hit) {
  if (!m_active)
    return;
  auto existing = m_bystanderCooldowns.find(hit.victimId);
  if (existing != m_bystanderCooldowns.end() && m_clock - existing->second < kBystanderInterval)
    return;
  m_bystanderCooldowns[hit.victimId] = m_clock;

  const std::string bystander = hit.name.empty() ? "someone else" : hit.name;
  const std::string target = TargetLabel();
  if (hit.disposition == Disposition::Friendly) {
    m_pendingBystanderNotes.push_back("Careful: a stray shot hit " + bystander + " (friendly) while aiming at " +
                                      target + "!");
  } else if (hit.disposition == Disposition::Neutral) {
    m_pendingBystanderNotes.push_back("A stray shot hit " + bystander + " (neutral bystander) while aiming at " +
                                      target + ".");
  } else {
    m_pendingBystanderNotes.push_back("A stray shot hit " + bystander + " instead of " + target + ".");
  }
}

void HitFeedback::ObserveObject(const ObjectState &state) {
  if (!m_active || m_targetIsActor)
    return;

  if (!m_objectObserved) {
    m_objectObserved = true;
    m_objectStartedDestroyed = state.destroyed;
    if (std::isfinite(state.objectHealth) && state.objectHealth >= 0.0f)
      m_lastObjectHealth = state.objectHealth;
  } else {
    if (!m_objectStartedDestroyed && state.destroyed && !m_objectDestroyed) {
      m_objectDestroyed = true;
      RecordTargetHit();
    }
    if (std::isfinite(state.objectHealth) && state.objectHealth >= 0.0f) {
      const bool healthAppeared = m_lastObjectHealth < 0.0f && state.hasFired;
      const bool healthDropped = m_lastObjectHealth >= 0.0f && state.objectHealth < m_lastObjectHealth - 0.01f;
      if (healthAppeared || healthDropped) {
        m_objectDamaged = true;
        RecordTargetHit();
      }
      m_lastObjectHealth = state.objectHealth;
    }
  }

  const bool validPos = state.hasPosition && std::isfinite(state.x) && std::isfinite(state.y) && std::isfinite(state.z);
  if (!validPos)
    return;

  // Keep updating the resting anchor before the first shot, or if the position source changes (bound vs origin) so a
  // source switch never masquerades as physics knockback.
  if (!state.hasFired || !m_hasAnchor || state.usingBound != m_anchorUsingBound) {
    m_hasAnchor = true;
    m_anchorUsingBound = state.usingBound;
    m_anchorX = state.x;
    m_anchorY = state.y;
    m_anchorZ = state.z;
    return;
  }

  const float dx = state.x - m_anchorX;
  const float dy = state.y - m_anchorY;
  const float dz = state.z - m_anchorZ;
  const float displacement = std::sqrt(dx * dx + dy * dy + dz * dz);
  if (std::isfinite(displacement) && displacement > m_maxObjectDisplacement) {
    m_maxObjectDisplacement = displacement;
    if (m_maxObjectDisplacement >= kObjectMoveThreshold)
      m_objectDisplaced = true;
  }
}

std::vector<std::string> HitFeedback::Update(float dt, float targetHealth, float targetMaxHealth) {
  std::vector<std::string> notes;
  if (!m_active)
    return notes;

  const float safeDt = (std::isfinite(dt) && dt > 0.0f) ? dt : 0.0f;
  m_clock += safeDt;
  if (m_clock > m_hitCreditExpiresAt)
    m_hitCredit = 0;

  if (!m_pendingBystanderNotes.empty()) {
    notes.swap(m_pendingBystanderNotes);
  }

  // Observe target health changes (actors only).
  if (m_targetIsActor && targetHealth >= 0.0f) {
    if (m_lastHealth < 0.0f) {
      m_lastHealth = targetHealth;
      m_lastProgressHealth = targetHealth;
    } else if (targetHealth < m_lastHealth - 0.01f) {
      m_damageDealt += (m_lastHealth - targetHealth);
      m_hitsSinceDamage = 0;
      m_noDamageWarned = false;
      // Fallback hit confirmation in case OnHit did not fire for a damage source, only when a shot was in flight.
      if (m_clock - m_lastHitTime > kHealthDropHitGrace && !m_inFlight.empty()) {
        m_inFlight.pop_front();
        ++m_totalHits;
        ++m_windowHits;
        m_missStreak = 0;
        ++m_recoveryHits;
        m_lastHitTime = m_clock;
      }
      m_lastHealth = targetHealth;
    } else {
      m_lastHealth = targetHealth;
    }
  }

  // Expire shots whose impact window passed with no hit.
  while (!m_inFlight.empty() && m_clock >= m_inFlight.front().expiresAt) {
    m_inFlight.pop_front();
    ++m_totalMisses;
    ++m_windowMisses;
    ++m_missStreak;
    m_recoveryHits = 0;
  }

  // Non-actor bursts are very short and summarized by DescribeObjectFinish; only stray bystander hits go out mid-burst.
  if (!m_targetIsActor)
    return notes;

  const std::string target = TargetLabel();
  const bool cooldownReady = (m_clock - m_lastFeedbackTime) >= kFeedbackInterval;

  // 1. Hits landing for zero damage (armor / invulnerability).
  const int minNoDamage = MinNoDamageHits();
  if (targetHealth >= 0.0f && m_hitsSinceDamage >= minNoDamage &&
      (m_clock - m_firstNoDamageHitTime) >= kNoDamageGrace && (!m_noDamageWarned || cooldownReady)) {
    if (!m_noDamageWarned) {
      notes.push_back("Your attacks are hitting " + target +
                      ", but dealing little or no damage (it may be heavily armored or invulnerable). Consider "
                      "switching to a stronger weapon or different ammo.");
    } else {
      notes.push_back("Your hits on " + target + " are still dealing no damage.");
    }
    m_noDamageWarned = true;
    m_lastFeedbackTime = m_clock;
    m_hitsSinceDamage = 0;
    m_windowHits = 0;
    m_windowMisses = 0;
    return notes;
  }

  // 2. Recovery confirmation after previously missing.
  const bool dealingDamage =
      targetHealth < 0.0f || m_damageDealt > m_damageAtMissing || m_hitsSinceDamage < minNoDamage;
  if (m_wasMissing && m_recoveryHits >= 2 && dealingDamage) {
    std::string note = "Your attacks on " + target + " are landing now";
    if (targetHealth >= 0.0f && targetMaxHealth > 0.0f)
      note += " (" + FormatFraction(targetHealth, targetMaxHealth) + " health remaining)";
    note += ".";
    notes.push_back(std::move(note));
    m_wasMissing = false;
    m_missWarnCount = 0;
    m_windowHits = 0;
    m_windowMisses = 0;
    m_lastProgressTime = m_clock;
    if (targetHealth >= 0.0f)
      m_lastProgressHealth = targetHealth;
    m_lastFeedbackTime = m_clock;
    return notes;
  }

  // 3. Consecutive misses.
  if (m_missStreak >= MinMissStreak() && cooldownReady) {
    if (m_missWarnCount == 0) {
      if (NeedsReach(m_weapon)) {
        notes.push_back("Your swings at " + target + " are missing (" + std::to_string(m_missStreak) +
                        " missed in a row). Try getting closer or repositioning.");
      } else if (m_weapon == WeaponKind::Thrown) {
        notes.push_back("Your thrown attacks at " + target + " are missing (" + std::to_string(m_missStreak) +
                        " missed in a row). Try moving closer or switching weapons.");
      } else {
        notes.push_back("Your shots at " + target + " are missing (" + std::to_string(m_missStreak) +
                        " missed in a row; weapon spread or range may be too high). Consider moving closer, "
                        "switching to a more accurate weapon, or using VATS.");
      }
    } else {
      notes.push_back("Still missing " + target + " (" + std::to_string(m_missStreak) + " missed in a row).");
    }
    m_wasMissing = true;
    m_damageAtMissing = m_damageDealt;
    ++m_missWarnCount;
    m_lastFeedbackTime = m_clock;
    m_windowHits = 0;
    m_windowMisses = 0;
    return notes;
  }

  // 4. Low hit rate over the recent accuracy window (some hits landing, most missing).
  const int windowTotal = m_windowHits + m_windowMisses;
  const int minWindow = MinWindowShots();
  if (windowTotal >= minWindow) {
    const float hitRate = static_cast<float>(m_windowHits) / static_cast<float>(windowTotal);
    if (m_windowHits > 0 && hitRate <= kLowHitRateThreshold && cooldownReady) {
      if (NeedsReach(m_weapon)) {
        notes.push_back("Most of your swings at " + target + " are missing (" + std::to_string(m_windowHits) + " of " +
                        std::to_string(windowTotal) + " landed).");
      } else {
        notes.push_back("Most of your shots at " + target + " are missing (" + std::to_string(m_windowHits) + " of " +
                        std::to_string(windowTotal) +
                        " hit). Moving closer, switching to a more accurate weapon, or using VATS could help.");
      }
      m_wasMissing = true;
      m_damageAtMissing = m_damageDealt;
      ++m_missWarnCount;
      m_lastFeedbackTime = m_clock;
      m_windowHits = 0;
      m_windowMisses = 0;
      return notes;
    }
    // Keep the accuracy window fresh when hits are landing well so an old streak does not mask later misses.
    if (hitRate > kLowHitRateThreshold && windowTotal >= minWindow * 2) {
      m_windowHits = 0;
      m_windowMisses = 0;
    }
  }

  // 5. Periodic damage progress on long fights (quiet on short normal fights).
  if (!m_wasMissing && !m_noDamageWarned && targetHealth >= 0.0f && targetMaxHealth > 0.0f && m_totalHits > 0 &&
      (m_clock - m_lastProgressTime) >= kProgressInterval) {
    const float dropped = m_lastProgressHealth - targetHealth;
    if (dropped >= std::max(kMinProgressDamage, targetMaxHealth * kMinProgressFraction)) {
      notes.push_back("Your attacks are landing on " + target + " (" + FormatFraction(targetHealth, targetMaxHealth) +
                      " health remaining).");
      m_lastProgressTime = m_clock;
      m_lastProgressHealth = targetHealth;
    }
  }

  return notes;
}

std::string HitFeedback::DescribeObjectFinish(bool removedFromWorld, bool knockedOutOfView) const {
  const std::string target = TargetLabel();
  if (m_objectDestroyed) {
    return "You finished attacking " + target + "; it was destroyed.";
  }
  if (m_totalHits > 0) {
    const std::string hitWord = m_totalHits == 1 ? " hit" : " hits";
    if (m_objectDisplaced) {
      return "You finished attacking " + target + " (" + std::to_string(m_totalHits) + hitWord +
             " landed, and it was knocked out of place). Look at the result yourself and use attack again if needed.";
    }
    return "You finished attacking " + target + " (" + std::to_string(m_totalHits) + hitWord +
           " landed). Objects have no health to track, so look at the result yourself and use attack again to keep "
           "hitting it.";
  }
  if (m_objectDisplaced) {
    std::string note = "You finished attacking " + target + "; your shots hit it and knocked it ";
    note += knockedOutOfView ? "out of view" : "out of place";
    if (m_maxObjectDisplacement >= Units::kUnitsPerMeter)
      note += " (moved " + Units::FormatDistance(m_maxObjectDisplacement) + ")";
    return note + ".";
  }
  if (removedFromWorld) {
    return "You finished attacking " + target + "; it is no longer there (it may have been destroyed or knocked away).";
  }
  if (m_totalShots > 0) {
    const std::string attemptSummary =
        NeedsReach(m_weapon) ? (std::to_string(m_totalShots) + (m_totalShots == 1 ? " swing" : " swings"))
                             : (std::to_string(m_totalShots) + (m_totalShots == 1 ? " shot fired" : " shots fired"));
    return "You finished attacking " + target + " (" + attemptSummary +
           "); it did not move or take detectable damage (your shots may have missed, or this object does not react to "
           "hits). Look at the result yourself and use attack again if needed.";
  }
  return "You finished attacking " + target +
         ", but no shots were actually fired (your weapon may still have been busy or unable to fire). Use attack "
         "again to retry.";
}

} // namespace Combat
