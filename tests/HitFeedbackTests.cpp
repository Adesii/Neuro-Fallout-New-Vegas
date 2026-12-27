#include "Combat/HitFeedback.hpp"
#include "TestFramework.hpp"
#include <cmath>
#include <limits>

using namespace Combat;

namespace {

bool Contains(const std::vector<std::string> &notes, const std::string &needle) {
  for (const auto &note : notes) {
    if (note.find(needle) != std::string::npos)
      return true;
  }
  return false;
}

} // namespace

TEST("hit feedback: impact window accounts for hitscan, melee, slow projectiles and thrown weapons") {
  const float hitscan = EstimateImpactWindow(WeaponKind::Ranged, 2000.0f, true, 0.0f);
  const float melee = EstimateImpactWindow(WeaponKind::Melee, 80.0f, false, 0.0f);
  const float plasmaNear = EstimateImpactWindow(WeaponKind::Ranged, 500.0f, false, 2000.0f);
  const float plasmaFar = EstimateImpactWindow(WeaponKind::Ranged, 3000.0f, false, 2000.0f);
  const float thrown = EstimateImpactWindow(WeaponKind::Thrown, 1200.0f, false, 0.0f);

  CHECK(hitscan >= 0.3f && hitscan <= 0.6f);
  CHECK(melee > hitscan);
  CHECK(plasmaFar > plasmaNear + 1.0f);
  CHECK(thrown > 1.5f);
  // Clamped for absurdly slow or invalid inputs.
  CHECK(EstimateImpactWindow(WeaponKind::Ranged, 999999.0f, false, 10.0f) <= 4.6f);
  CHECK(std::isfinite(EstimateImpactWindow(WeaponKind::Ranged, std::numeric_limits<float>::quiet_NaN(), false,
                                           std::numeric_limits<float>::quiet_NaN())));
}

TEST("shot tracker: magazine decrements count shots with ammoUse and ignore reloads and weapon swaps") {
  ShotTracker tracker;
  ShotSample sample;
  sample.dt = 0.05f;
  sample.weaponId = 0x100;
  sample.weapon = WeaponKind::Ranged;
  sample.usesAmmo = true;
  sample.clip = 10;
  sample.ammoUse = 1;

  CHECK_EQ(tracker.Update(sample), 0); // initial seed
  sample.clip = 9;
  CHECK_EQ(tracker.Update(sample), 1);
  sample.clip = 7;
  CHECK_EQ(tracker.Update(sample), 2);
  sample.clip = 10; // reload: clip increases
  CHECK_EQ(tracker.Update(sample), 0);

  // Weapon swap to a 2-cell plasma rifle with a smaller magazine must not count as shots fired.
  sample.weaponId = 0x200;
  sample.clip = 6;
  sample.ammoUse = 2;
  CHECK_EQ(tracker.Update(sample), 0);
  sample.clip = 4;
  CHECK_EQ(tracker.Update(sample), 1); // 2 cells consumed at ammoUse=2 is 1 shot
  sample.clip = 0;
  CHECK_EQ(tracker.Update(sample), 2);
}

TEST("shot tracker: trigger fallback counts melee swings and unknown-clip automatic bursts") {
  ShotTracker tracker;
  ShotSample melee;
  melee.dt = 0.05f;
  melee.weaponId = 0x300;
  melee.weapon = WeaponKind::Melee;
  melee.usesAmmo = false;

  melee.firing = true;
  CHECK_EQ(tracker.Update(melee), 1); // rising edge on first frame
  CHECK_EQ(tracker.Update(melee), 0); // held pulse does not double-count
  melee.firing = false;
  CHECK_EQ(tracker.Update(melee), 0);
  melee.firing = true;
  CHECK_EQ(tracker.Update(melee), 1);

  ShotTracker automatic;
  ShotSample smg;
  smg.dt = 0.10f;
  smg.weaponId = 0x400;
  smg.weapon = WeaponKind::Ranged;
  smg.automatic = true;
  smg.usesAmmo = true;
  smg.clip = -1; // unreadable clip fallback
  smg.fireRate = 5.0f;
  smg.firing = true;
  int total = 0;
  for (int i = 0; i < 10; ++i)
    total += automatic.Update(smg);
  CHECK(total >= 4 && total <= 6);
}

TEST("hit feedback: consecutive ranged misses warn once, rate-limit follow-ups, and confirm recovery") {
  HitFeedback feedback;
  feedback.Begin("Powder Ganger", true);
  feedback.Update(0.05f, 100.0f, 100.0f);

  // Fire 3 semi-auto shots that never land.
  for (int i = 0; i < 3; ++i) {
    feedback.RecordShots(1, 0.4f, WeaponKind::Ranged, false);
    feedback.Update(0.25f, 100.0f, 100.0f);
  }
  auto notes = feedback.Update(0.5f, 100.0f, 100.0f);
  CHECK(Contains(notes, "missing"));
  CHECK(Contains(notes, "VATS"));
  CHECK_EQ(feedback.TotalMisses(), 3);

  // Immediate additional misses are rate-limited by kFeedbackInterval.
  feedback.RecordShots(2, 0.4f, WeaponKind::Ranged, false);
  CHECK(feedback.Update(1.0f, 100.0f, 100.0f).empty());

  // After the cooldown, a concise follow-up fires.
  feedback.RecordShots(1, 0.4f, WeaponKind::Ranged, false);
  notes = feedback.Update(6.0f, 100.0f, 100.0f);
  CHECK(Contains(notes, "Still missing"));

  // Neuro moves closer and lands two damaging shots: recovery confirmation fires.
  feedback.RecordShots(1, 0.4f, WeaponKind::Ranged, false);
  feedback.RecordTargetHit();
  CHECK(feedback.Update(0.1f, 80.0f, 100.0f).empty());
  feedback.RecordShots(1, 0.4f, WeaponKind::Ranged, false);
  feedback.RecordTargetHit();
  notes = feedback.Update(0.1f, 60.0f, 100.0f);
  CHECK(Contains(notes, "landing now"));
  CHECK(Contains(notes, "60/100"));
}

TEST("hit feedback: normal hits stay quiet on short fights and give periodic progress on long fights") {
  HitFeedback feedback;
  feedback.Begin("Super Mutant", true);
  feedback.Update(0.05f, 200.0f, 200.0f);

  // 5 seconds of steady hits: completely quiet.
  float hp = 200.0f;
  for (int i = 0; i < 10; ++i) {
    feedback.RecordShots(1, 0.4f, WeaponKind::Ranged, false);
    feedback.RecordTargetHit();
    hp -= 8.0f;
    CHECK(feedback.Update(0.5f, hp, 200.0f).empty());
  }

  // Past kProgressInterval (8 s) with meaningful damage dealt: one calm progress note.
  feedback.RecordShots(1, 0.4f, WeaponKind::Ranged, false);
  feedback.RecordTargetHit();
  hp -= 10.0f;
  auto notes = feedback.Update(3.5f, hp, 200.0f);
  CHECK(Contains(notes, "landing on Super Mutant"));
  CHECK(Contains(notes, "110/200"));
  // Not repeated on the next hit.
  feedback.RecordShots(1, 0.4f, WeaponKind::Ranged, false);
  feedback.RecordTargetHit();
  hp -= 10.0f;
  CHECK(feedback.Update(0.5f, hp, 200.0f).empty());
}

TEST("hit feedback: slow projectiles in flight do not trigger false misses before impact") {
  HitFeedback feedback;
  feedback.Begin("Gecko", true);
  const float window = EstimateImpactWindow(WeaponKind::Ranged, 2400.0f, false, 2000.0f); // ~1.6 s
  CHECK(window > 1.4f);

  for (int i = 0; i < 3; ++i) {
    feedback.RecordShots(1, window, WeaponKind::Ranged, false);
    CHECK(feedback.Update(0.3f, 80.0f, 80.0f).empty());
  }
  // 1.0 s after first shot: still in flight, zero misses.
  CHECK_EQ(feedback.TotalMisses(), 0);
  CHECK_EQ(feedback.InFlightCount(), 3);

  // All three plasma bolts arrive within the window.
  feedback.RecordTargetHit();
  feedback.RecordTargetHit();
  feedback.RecordTargetHit();
  CHECK(feedback.Update(0.5f, 20.0f, 80.0f).empty());
  CHECK_EQ(feedback.TotalHits(), 3);
  CHECK_EQ(feedback.TotalMisses(), 0);
}

TEST("hit feedback: low hit rate warns even when occasional shots reset the miss streak") {
  HitFeedback feedback;
  feedback.Begin("Fiend", true);
  feedback.Update(0.05f, 100.0f, 100.0f);

  // 1 hit out of 5 shots (20% accuracy): miss streak never reaches 3, but accuracy window catches it.
  // Pattern: miss, miss, hit, miss, miss.
  feedback.RecordShots(2, 0.3f, WeaponKind::Ranged, false);
  feedback.Update(0.5f, 100.0f, 100.0f); // 2 misses
  feedback.RecordShots(1, 0.3f, WeaponKind::Ranged, false);
  feedback.RecordTargetHit();
  feedback.Update(0.2f, 90.0f, 100.0f); // 1 hit resets streak
  feedback.RecordShots(2, 0.3f, WeaponKind::Ranged, false);
  auto notes = feedback.Update(0.5f, 90.0f, 100.0f); // 2 more misses -> 1 of 5 hit
  CHECK(Contains(notes, "Most of your shots"));
  CHECK(Contains(notes, "1 of 5"));
}

TEST("hit feedback: zero-damage hits are reported distinctly from misses") {
  HitFeedback feedback;
  feedback.Begin("Brotherhood Paladin", true);
  feedback.Update(0.05f, 150.0f, 150.0f);

  // 3 hits land, spread over > kNoDamageGrace, health never moves.
  std::vector<std::string> notes;
  for (int i = 0; i < 3; ++i) {
    feedback.RecordShots(1, 0.4f, WeaponKind::Ranged, false);
    feedback.RecordTargetHit();
    auto stepNotes = feedback.Update(0.8f, 150.0f, 150.0f);
    notes.insert(notes.end(), stepNotes.begin(), stepNotes.end());
  }
  CHECK(Contains(notes, "hitting Brotherhood Paladin"));
  CHECK(Contains(notes, "little or no damage"));
  CHECK_EQ(feedback.TotalMisses(), 0);
}

TEST("hit feedback: early OnHit before clip read and multi-pellet shotgun hits do not miscount") {
  HitFeedback feedback;
  feedback.Begin("Gecko", true);
  feedback.Update(0.05f, 60.0f, 60.0f);

  // OnHit arrives before ShotTracker reads the magazine drop.
  feedback.RecordTargetHit();
  feedback.RecordShots(1, 0.4f, WeaponKind::Ranged, false);
  feedback.Update(0.6f, 40.0f, 60.0f);
  CHECK_EQ(feedback.TotalHits(), 1);
  CHECK_EQ(feedback.TotalMisses(), 0);

  // Shotgun fires 1 shell, 3 delayed pellets arrive within kPelletMergeWindow: counts as 1 hit, not 3.
  feedback.RecordShots(1, 0.4f, WeaponKind::Ranged, false);
  feedback.RecordTargetHit();
  feedback.Update(0.03f, 20.0f, 60.0f);
  feedback.RecordTargetHit();
  feedback.Update(0.03f, 20.0f, 60.0f);
  feedback.RecordTargetHit();
  CHECK_EQ(feedback.TotalHits(), 2);
}

TEST("hit feedback: stray hits call out friendly, neutral and hostile bystanders with per-actor cooldown") {
  HitFeedback feedback;
  feedback.Begin("Gecko", true);
  feedback.Update(0.05f, 50.0f, 50.0f);

  feedback.RecordBystanderHit({0x10, "Sunny Smiles", Disposition::Friendly});
  feedback.RecordBystanderHit({0x10, "Sunny Smiles", Disposition::Friendly}); // rate-limited
  feedback.RecordBystanderHit({0x20, "Goodsprings Settler", Disposition::Neutral});
  feedback.RecordBystanderHit({0x30, "Bloatfly", Disposition::Hostile});

  auto notes = feedback.Update(0.1f, 50.0f, 50.0f);
  CHECK_EQ(notes.size(), 3u);
  CHECK(Contains(notes, "Sunny Smiles (friendly)"));
  CHECK(Contains(notes, "Goodsprings Settler (neutral bystander)"));
  CHECK(Contains(notes, "Bloatfly instead of Gecko"));

  // Same bystander stays suppressed inside kBystanderInterval, then reports again after.
  CHECK(feedback.Update(4.0f, 50.0f, 50.0f).empty());
  feedback.RecordBystanderHit({0x10, "Sunny Smiles", Disposition::Friendly});
  CHECK(feedback.Update(5.0f, 50.0f, 50.0f).empty()); // recorded at t=4.15, still inside 8 s cooldown
  feedback.RecordBystanderHit({0x10, "Sunny Smiles", Disposition::Friendly});
  notes = feedback.Update(0.1f, 50.0f, 50.0f); // recorded at t=9.15, past 8 s cooldown
  CHECK(Contains(notes, "Sunny Smiles (friendly)"));
}

TEST("hit feedback: weapon switch clears the old miss streak while preserving recovery notice") {
  HitFeedback feedback;
  feedback.Begin("Raider", true);
  feedback.Update(0.05f, 100.0f, 100.0f);

  // Trigger a miss warning with a shotgun.
  feedback.RecordShots(3, 0.3f, WeaponKind::Ranged, false);
  auto notes = feedback.Update(0.5f, 100.0f, 100.0f);
  CHECK(Contains(notes, "missing"));

  // Switch to a rifle: 1 miss does not re-trigger immediately, and 2 hits trigger recovery.
  feedback.NotifyWeaponChanged(WeaponKind::Ranged, false);
  CHECK_EQ(feedback.MissStreak(), 0);
  feedback.RecordShots(1, 0.3f, WeaponKind::Ranged, false);
  feedback.Update(6.5f, 100.0f, 100.0f);
  CHECK_EQ(feedback.MissStreak(), 1);

  feedback.RecordShots(2, 0.3f, WeaponKind::Ranged, false);
  feedback.RecordTargetHit();
  feedback.RecordTargetHit();
  notes = feedback.Update(0.1f, 60.0f, 100.0f);
  CHECK(Contains(notes, "landing now"));
}

TEST("hit feedback: non-actor objects summarize hits, removal, or undetected hits without mid-burst miss spam") {
  HitFeedback hitObj;
  hitObj.Begin("Sunset Sarsaparilla", false);
  hitObj.RecordShots(5, 0.3f, WeaponKind::Ranged, false);
  hitObj.RecordTargetHit();
  hitObj.RecordTargetHit();
  CHECK(hitObj.Update(1.0f, -1.0f, -1.0f).empty());
  CHECK(hitObj.DescribeObjectFinish(false).find("2 hits landed") != std::string::npos);

  HitFeedback destroyedObj;
  destroyedObj.Begin("Sunset Sarsaparilla", false);
  destroyedObj.RecordShots(3, 0.3f, WeaponKind::Ranged, false);
  CHECK(destroyedObj.DescribeObjectFinish(true).find("no longer there") != std::string::npos);

  HitFeedback missedObj;
  missedObj.Begin("Sunset Sarsaparilla", false);
  missedObj.RecordShots(5, 0.3f, WeaponKind::Ranged, false);
  CHECK(missedObj.Update(1.0f, -1.0f, -1.0f).empty()); // no mid-burst miss spam
  const std::string missedText = missedObj.DescribeObjectFinish(false);
  CHECK(missedText.find("5 shots fired") != std::string::npos);
  CHECK(missedText.find("did not move or take detectable damage") != std::string::npos);

  HitFeedback zeroShots;
  zeroShots.Begin("Sunset Sarsaparilla", false);
  CHECK(zeroShots.DescribeObjectFinish(false).find("no shots were actually fired") != std::string::npos);
}

TEST("hit feedback: non-actor clutter detects physics knockback, destructible damage, and destroyed state") {
  // Havok clutter bottle on a fence: OnHit never fires, but bullet knocks it 120 units (~2 m) off the fence.
  HitFeedback bottle;
  bottle.Begin("Sunset Sarsaparilla Bottle", false);
  bottle.ObserveObject({100.0f, 200.0f, 50.0f, true, true, false, -1.0f, false});
  bottle.ObserveObject({100.2f, 200.0f, 50.0f, true, true, false, -1.0f, false}); // pre-shot settle updates anchor
  bottle.RecordShots(1, 0.4f, WeaponKind::Ranged, false);
  bottle.ObserveObject({210.0f, 240.0f, 10.0f, true, true, false, -1.0f, true}); // knocked off the fence
  CHECK(bottle.ObjectReacted());
  CHECK(bottle.ObjectDisplaced());
  const std::string knockedText = bottle.DescribeObjectFinish(false);
  CHECK(knockedText.find("hit it and knocked it out of place") != std::string::npos);
  CHECK(knockedText.find("2 meters") != std::string::npos);
  CHECK(bottle.DescribeObjectFinish(false, true).find("knocked it out of view") != std::string::npos);

  // Switching between bound-centre and origin must not trigger a fake displacement hit.
  HitFeedback sourceSwitch;
  sourceSwitch.Begin("Bottle", false);
  sourceSwitch.ObserveObject({100.0f, 200.0f, 60.0f, true, true, false, -1.0f, false});
  sourceSwitch.RecordShots(1, 0.4f, WeaponKind::Ranged, false);
  sourceSwitch.ObserveObject(
      {100.0f, 200.0f, 40.0f, true, false, false, -1.0f, true}); // 20 u offset from source change
  CHECK(!sourceSwitch.ObjectDisplaced());

  // Destructible object: ExtraObjectHealth appears/drops and GetDestroyed() flips true.
  HitFeedback barrel;
  barrel.Begin("Explosive Barrel", false);
  barrel.ObserveObject({0.0f, 0.0f, 0.0f, true, true, false, -1.0f, false});
  barrel.RecordShots(1, 0.4f, WeaponKind::Ranged, false);
  barrel.ObserveObject({0.0f, 0.0f, 0.0f, true, true, false, 30.0f, true}); // ExtraObjectHealth created on first damage
  CHECK_EQ(barrel.TotalHits(), 1);
  barrel.RecordShots(1, 0.4f, WeaponKind::Ranged, false);
  barrel.ObserveObject({0.0f, 0.0f, 0.0f, true, true, true, 0.0f, true}); // destroyed
  CHECK(barrel.ObjectDestroyed());
  CHECK(barrel.DescribeObjectFinish(false).find("it was destroyed") != std::string::npos);
}

TEST("hit feedback: health drop confirms an in-flight shot even if OnHit did not fire") {
  HitFeedback feedback;
  feedback.Begin("Radscorpion", true);
  feedback.Update(0.05f, 100.0f, 100.0f);

  feedback.RecordShots(1, 0.5f, WeaponKind::Melee, false);
  feedback.Update(0.2f, 80.0f, 100.0f); // health dropped without OnHit
  feedback.Update(0.6f, 80.0f, 100.0f); // past impact window
  CHECK_EQ(feedback.TotalHits(), 1);
  CHECK_EQ(feedback.TotalMisses(), 0);
}
