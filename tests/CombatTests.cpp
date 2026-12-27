#include "Combat/CombatLogic.hpp"
#include "TestFramework.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

using namespace Combat;

namespace {

EngagementInput ReadyRanged() {
  EngagementInput input;
  input.dt = 0.05f;
  input.weapon = WeaponKind::Ranged;
  input.weaponDrawn = true;
  input.lineOfSight = true;
  input.aimed = true;
  input.usesAmmo = true;
  input.clip = 10;
  input.reserve = 50;
  return input;
}

// Runs the engagement for `seconds` and reports how many frames had the trigger down.
int FramesFiring(Engagement &engagement, EngagementInput input, float seconds) {
  int firing = 0;
  for (float elapsed = 0.0f; elapsed < seconds && engagement.IsActive(); elapsed += input.dt) {
    if (engagement.Update(input).fire)
      ++firing;
  }
  return firing;
}

} // namespace

TEST("combat: only explicit ally/friend/teammate are friendly, neutrals stay attackable") {
  CHECK(Classify({.relation = 3}) == Disposition::Friendly);
  CHECK(Classify({.relation = 2}) == Disposition::Friendly);
  CHECK(Classify({.relation = 0, .teammate = true}) == Disposition::Friendly);
  CHECK(Classify({.relation = 0}) == Disposition::Neutral);
  CHECK(Classify({.relation = 1}) == Disposition::Hostile);
}

TEST("combat: an actor fighting the player is hostile whatever its faction relation") {
  CHECK(Classify({.relation = 3, .fightingPlayer = true}) == Disposition::Hostile);
  CHECK(Classify({.relation = 0, .teammate = true, .fightingPlayer = true}) == Disposition::Hostile);
  CHECK(Classify({.relation = 0, .fightingPlayer = true}) == Disposition::Hostile);
}

TEST("combat: a very aggressive neutral is labelled hostile, but friendliness always wins") {
  CHECK(Classify({.relation = 0, .aggression = 2}) == Disposition::Hostile);
  CHECK(Classify({.relation = 0, .aggression = 3}) == Disposition::Hostile);
  CHECK(Classify({.relation = 0, .aggression = 1}) == Disposition::Neutral);
  CHECK(Classify({.relation = 0, .aggression = 0}) == Disposition::Neutral);
  CHECK(Classify({.relation = 3, .aggression = 3}) == Disposition::Friendly);
  CHECK(Classify({.relation = 2, .aggression = 3}) == Disposition::Friendly);
  CHECK(Classify({.relation = 0, .teammate = true, .aggression = 3}) == Disposition::Friendly);
}

TEST("combat: weapon types group by how the attack is performed") {
  CHECK(ClassifyWeapon(0) == WeaponKind::Unarmed);
  CHECK(ClassifyWeapon(1) == WeaponKind::Melee);
  CHECK(ClassifyWeapon(2) == WeaponKind::Melee);
  for (int type : {3, 4, 5, 6, 7, 8, 9})
    CHECK(ClassifyWeapon(type) == WeaponKind::Ranged);
  CHECK(ClassifyWeapon(10) == WeaponKind::Thrown);
  CHECK(ClassifyWeapon(13) == WeaponKind::Thrown);
  CHECK(ClassifyWeapon(11) == WeaponKind::Placed);
  CHECK(ClassifyWeapon(12) == WeaponKind::Placed);
  CHECK(NeedsReach(WeaponKind::Unarmed) && NeedsReach(WeaponKind::Melee));
  CHECK(!NeedsReach(WeaponKind::Ranged) && !NeedsReach(WeaponKind::Thrown));
}

TEST("combat: attack arguments need exactly one positive id") {
  AttackRequest request;
  std::string error;
  CHECK(ParseAttackRequest(R"({"enemy_id":3})", request, error));
  CHECK(request.enemyId == std::optional<int>(3) && !request.objectId);
  CHECK(ParseAttackRequest(R"({"object_id":7})", request, error));
  CHECK(request.objectId == std::optional<int>(7) && !request.enemyId);

  CHECK(!ParseAttackRequest("", request, error));
  CHECK(!ParseAttackRequest("{}", request, error));
  CHECK(!ParseAttackRequest(R"({"enemy_id":1,"object_id":2})", request, error));
  CHECK(!ParseAttackRequest(R"({"enemy_id":0})", request, error));
  CHECK(!ParseAttackRequest(R"({"enemy_id":"a"})", request, error));
  CHECK(!ParseAttackRequest(R"({"target":1})", request, error));
  CHECK(!ParseAttackRequest("[1]", request, error));
}

TEST("combat: attack takes an optional boolean approach next to its one id") {
  AttackRequest request;
  std::string error;
  CHECK(ParseAttackRequest(R"({"enemy_id":3})", request, error) && !request.approach);
  CHECK(ParseAttackRequest(R"({"enemy_id":3,"approach":true})", request, error));
  CHECK(request.enemyId == std::optional<int>(3) && request.approach);
  CHECK(ParseAttackRequest(R"({"approach":true,"object_id":7})", request, error));
  CHECK(request.objectId == std::optional<int>(7) && !request.enemyId && request.approach);
  CHECK(ParseAttackRequest(R"({"enemy_id":3,"approach":false})", request, error) && !request.approach);

  CHECK(!ParseAttackRequest(R"({"approach":true})", request, error)); // no target
  CHECK(!ParseAttackRequest(R"({"enemy_id":1,"object_id":2,"approach":true})", request, error));
  CHECK(!ParseAttackRequest(R"({"enemy_id":1,"other":true})", request, error));
  CHECK(!ParseAttackRequest(R"({"enemy_id":1,"approach":"yes"})", request, error));
  CHECK(error.find("approach") != std::string::npos);
  CHECK(!ParseAttackRequest(R"({"enemy_id":1,"approach":1})", request, error));
}

TEST("combat: open_vats accepts an optional enemy id only") {
  std::optional<int> enemy;
  std::string error;
  CHECK(ParseOptionalEnemyId("", enemy, error) && !enemy);
  CHECK(ParseOptionalEnemyId("{}", enemy, error) && !enemy);
  CHECK(ParseOptionalEnemyId(R"({"enemy_id":2})", enemy, error) && enemy == std::optional<int>(2));
  CHECK(!ParseOptionalEnemyId(R"({"enemy_id":-1})", enemy, error));
  CHECK(!ParseOptionalEnemyId(R"({"other":1})", enemy, error));
}

TEST("combat engagement: an automatic ranged weapon holds the trigger while it can see and aim at the target") {
  Engagement engagement;
  engagement.Begin(true);
  auto input = ReadyRanged();
  input.automatic = true;
  const auto output = engagement.Update(input);
  CHECK(output.aim && output.fire && !output.stop);
}

TEST("combat engagement: a semi-automatic weapon pulses the trigger instead of holding it") {
  Engagement engagement;
  engagement.Begin(true);
  const int total = static_cast<int>(2.0f / 0.05f);
  const int firing = FramesFiring(engagement, ReadyRanged(), 2.0f);
  CHECK(firing > 0);
  CHECK(firing < total / 2);
}

TEST("combat engagement: nothing fires without line of sight and the engagement ends after the limit") {
  Engagement engagement;
  engagement.Begin(true);
  auto input = ReadyRanged();
  input.lineOfSight = false;
  EngagementOutput last;
  for (int frame = 0; frame < 400 && engagement.IsActive(); ++frame) {
    last = engagement.Update(input);
    CHECK(!last.fire);
  }
  CHECK(last.stop == std::optional<StopReason>(StopReason::LineOfSightLost));
}

TEST("combat engagement: peeking out of cover resets the line-of-sight timer") {
  Engagement engagement;
  engagement.Begin(true);
  auto input = ReadyRanged();
  input.automatic = true;
  for (int round = 0; round < 5; ++round) {
    input.lineOfSight = false;
    for (int frame = 0; frame < 100; ++frame) // 5 s hidden, under the limit
      CHECK(!engagement.Update(input).stop);
    input.lineOfSight = true;
    CHECK(engagement.Update(input).fire);
  }
  CHECK(engagement.IsActive());
}

TEST("combat engagement: melee approaches when out of reach and swings only inside it") {
  Engagement engagement;
  engagement.Begin(true);
  EngagementInput input;
  input.dt = 0.05f;
  input.weapon = WeaponKind::Melee;
  input.weaponDrawn = true;
  input.lineOfSight = true;
  input.aimed = true;
  input.meleeRange = 100.0f;

  input.distance = 400.0f;
  auto output = engagement.Update(input);
  CHECK(output.approach && !output.fire);

  input.externalMovement = true; // Neuro is walking: her move wins, no competing approach
  CHECK(!engagement.Update(input).approach);
  input.externalMovement = false;

  input.distance = 80.0f;
  CHECK(FramesFiring(engagement, input, 2.0f) > 0);
}

TEST("combat engagement: ranged weapons ignore distance") {
  Engagement engagement;
  engagement.Begin(true);
  auto input = ReadyRanged();
  input.automatic = true;
  input.distance = 5000.0f;
  const auto output = engagement.Update(input);
  CHECK(output.fire && !output.approach);
}

TEST("combat engagement: a holstered weapon is drawn first, then retried only after the cooldown") {
  Engagement engagement;
  engagement.Begin(true);
  auto input = ReadyRanged();
  input.weaponDrawn = false;
  auto output = engagement.Update(input);
  CHECK(output.tapReadyWeapon && !output.fire);
  CHECK(!engagement.Update(input).tapReadyWeapon);
  input.dt = 2.0f;
  CHECK(engagement.Update(input).tapReadyWeapon);
}

TEST("combat engagement: unarmed attacks do not need a drawn weapon") {
  Engagement engagement;
  engagement.Begin(true);
  EngagementInput input;
  input.dt = 0.05f;
  input.weapon = WeaponKind::Unarmed;
  input.weaponDrawn = false;
  input.lineOfSight = true;
  input.aimed = true;
  input.distance = 50.0f;
  const auto output = engagement.Update(input);
  CHECK(!output.tapReadyWeapon);
  CHECK(FramesFiring(engagement, input, 2.0f) > 0);
}

TEST("combat engagement: an empty magazine reloads, an empty inventory ends the fight") {
  Engagement engagement;
  engagement.Begin(true);
  auto input = ReadyRanged();
  input.clip = 0;
  auto output = engagement.Update(input);
  CHECK(output.tapReload && !output.fire && !output.stop);

  input.reserve = 0;
  output = engagement.Update(input);
  CHECK(output.stop == std::optional<StopReason>(StopReason::OutOfAmmo));
  CHECK(!engagement.IsActive());
}

TEST("combat engagement: a dead or vanished target ends the fight with the right reason") {
  Engagement dead;
  dead.Begin(true);
  auto input = ReadyRanged();
  input.targetAlive = false;
  CHECK(dead.Update(input).stop == std::optional<StopReason>(StopReason::TargetDead));

  Engagement gone;
  gone.Begin(true);
  input = ReadyRanged();
  input.targetPresent = false;
  CHECK(gone.Update(input).stop == std::optional<StopReason>(StopReason::TargetGone));
}

TEST("combat engagement: a menu pauses without ending, releases the trigger and freezes the timers") {
  Engagement engagement;
  engagement.Begin(true);
  auto input = ReadyRanged();
  input.automatic = true;
  CHECK(engagement.Update(input).fire);

  input.paused = true;
  input.lineOfSight = false;
  for (int frame = 0; frame < 1000; ++frame) {
    const auto output = engagement.Update(input);
    CHECK(!output.fire && !output.aim && !output.stop);
  }
  CHECK(engagement.IsActive());

  input.paused = false;
  input.lineOfSight = true;
  CHECK(engagement.Update(input).fire);
}

TEST("combat engagement: disabled fight controls end the fight only after a grace period") {
  Engagement engagement;
  engagement.Begin(true);
  auto input = ReadyRanged();
  input.fightDisabled = true;
  EngagementOutput output;
  int frames = 0;
  while (engagement.IsActive() && frames < 1000) {
    output = engagement.Update(input);
    CHECK(!output.fire);
    ++frames;
  }
  CHECK(output.stop == std::optional<StopReason>(StopReason::ControlsDisabled));
  CHECK(frames > 10);
}

TEST("combat engagement: an unaimed shot waits, and a long stall ends the fight") {
  Engagement engagement;
  engagement.Begin(true);
  auto input = ReadyRanged();
  input.aimed = false;
  EngagementOutput output;
  for (int frame = 0; frame < 2000 && engagement.IsActive(); ++frame) {
    output = engagement.Update(input);
    CHECK(!output.fire);
  }
  CHECK(output.stop == std::optional<StopReason>(StopReason::Stalled));
}

TEST("combat engagement: Neuro walking does not count as a stall") {
  Engagement engagement;
  engagement.Begin(true);
  auto input = ReadyRanged();
  input.aimed = false;
  input.externalMovement = true;
  for (int frame = 0; frame < 2000; ++frame)
    CHECK(!engagement.Update(input).stop);
}

TEST("combat engagement: free-aim targets finish after a bounded burst") {
  Engagement semi;
  semi.Begin(false);
  EngagementOutput last;
  for (int frame = 0; frame < 400 && semi.IsActive(); ++frame)
    last = semi.Update(ReadyRanged());
  CHECK(last.stop == std::optional<StopReason>(StopReason::ObjectFinished));

  Engagement automatic;
  automatic.Begin(false);
  auto input = ReadyRanged();
  input.automatic = true;
  for (int frame = 0; frame < 400 && automatic.IsActive(); ++frame)
    last = automatic.Update(input);
  CHECK(last.stop == std::optional<StopReason>(StopReason::ObjectFinished));
}

TEST("combat engagement: attacking a target whose health never drops ends with a no-effect reason") {
  Engagement engagement;
  engagement.Begin(true);
  auto input = ReadyRanged();
  input.automatic = true;
  input.targetHealth = 50.0f;
  EngagementOutput last;
  float seconds = 0.0f;
  while (engagement.IsActive() && seconds < 60.0f) {
    last = engagement.Update(input);
    seconds += input.dt;
  }
  CHECK(last.stop == std::optional<StopReason>(StopReason::NoEffect));
  CHECK(seconds > 14.0f && seconds < 17.0f);
}

TEST("combat engagement: any damage restarts the no-effect clock") {
  Engagement engagement;
  engagement.Begin(true);
  auto input = ReadyRanged();
  input.automatic = true;
  input.targetHealth = 100.0f;
  for (int round = 0; round < 6; ++round) { // 6 x 10 s of firing, but a hit lands every round
    for (int frame = 0; frame < 200; ++frame)
      CHECK(!engagement.Update(input).stop);
    input.targetHealth -= 5.0f;
  }
  CHECK(engagement.IsActive());
}

TEST("combat engagement: no-effect needs known health and a real actor, and ignores time spent unable to fire") {
  Engagement unknown;
  unknown.Begin(true);
  auto input = ReadyRanged();
  input.automatic = true;
  for (int frame = 0; frame < 2000; ++frame)
    CHECK(!unknown.Update(input).stop); // health unknown: -1

  Engagement object;
  object.Begin(false);
  input.targetHealth = 10.0f;
  EngagementOutput last;
  for (int frame = 0; frame < 2000 && object.IsActive(); ++frame)
    last = object.Update(input);
  CHECK(last.stop != std::optional<StopReason>(StopReason::NoEffect)); // free-aim ends by its own burst limit

  Engagement hiding;
  hiding.Begin(true);
  input.lineOfSight = false;
  for (int frame = 0; frame < 120; ++frame) // 6 s behind cover is not 15 s of ineffective firing
    CHECK(!hiding.Update(input).stop);
  input.lineOfSight = true;
  for (int frame = 0; frame < 200; ++frame) // another 10 s in the open: still under the limit
    CHECK(!hiding.Update(input).stop);
}

TEST("combat engagement: placed explosives cannot be used to attack") {
  Engagement engagement;
  engagement.Begin(true);
  auto input = ReadyRanged();
  input.weapon = WeaponKind::Placed;
  CHECK(engagement.Update(input).stop == std::optional<StopReason>(StopReason::NoWeapon));
}

TEST("combat engagement: retargeting restarts cleanly") {
  Engagement engagement;
  engagement.Begin(true);
  auto input = ReadyRanged();
  input.lineOfSight = false;
  for (int frame = 0; frame < 150; ++frame)
    engagement.Update(input);
  engagement.Begin(true); // a new attack call replaces the target and its timers
  for (int frame = 0; frame < 150; ++frame)
    CHECK(!engagement.Update(input).stop);
}

TEST("combat reporter: health is announced when it crosses a lower band, not on every point lost") {
  CombatReporter reporter;
  PlayerSnapshot player;
  player.health = 100;
  player.maxHealth = 100;
  player.weaponName = "Pistol";
  reporter.Seed(player);

  player.health = 90;
  CHECK(reporter.Update(player).empty());
  player.health = 70; // below 75%
  CHECK(reporter.Update(player).size() == 1);
  player.health = 65;
  CHECK(reporter.Update(player).empty());
  player.health = 20; // jumps two bands: still a single note
  CHECK(reporter.Update(player).size() == 1);
  player.health = 100; // recovery is silent but re-arms the bands
  CHECK(reporter.Update(player).empty());
  player.health = 40;
  CHECK(reporter.Update(player).size() == 1);
}

TEST("combat reporter: radiation is announced per 200-rad stage") {
  CombatReporter reporter;
  PlayerSnapshot player;
  player.health = player.maxHealth = 100;
  reporter.Seed(player);
  player.radiation = 150;
  CHECK(reporter.Update(player).empty());
  player.radiation = 210;
  CHECK(reporter.Update(player).size() == 1);
  player.radiation = 390;
  CHECK(reporter.Update(player).empty());
  player.radiation = 420;
  CHECK(reporter.Update(player).size() == 1);
}

TEST("combat reporter: a weapon change and ammo exhaustion are each reported once") {
  CombatReporter reporter;
  PlayerSnapshot player;
  player.health = player.maxHealth = 100;
  player.weaponName = "Pistol";
  player.usesAmmo = true;
  player.clip = 3;
  player.reserve = 12;
  reporter.Seed(player);

  player.clip = 0;
  auto notes = reporter.Update(player);
  CHECK(notes.size() == 1);
  CHECK(notes[0].find("empty") != std::string::npos);
  CHECK(reporter.Update(player).empty()); // not repeated every frame

  player.clip = 8;
  player.reserve = 4;
  CHECK(reporter.Update(player).empty());
  player.clip = 0;
  player.reserve = 0;
  notes = reporter.Update(player);
  CHECK(notes.size() == 1);
  CHECK(notes[0].find("no ammunition") != std::string::npos);
  CHECK(reporter.Update(player).empty());

  player.weaponName = "Combat Knife";
  player.weapon = WeaponKind::Melee;
  player.usesAmmo = false;
  notes = reporter.Update(player);
  CHECK(notes.size() == 1);
  CHECK(notes[0].find("Combat Knife") != std::string::npos);
}

TEST("combat: stop messages always name what was being attacked") {
  for (auto reason : {StopReason::Requested, StopReason::TargetDead, StopReason::TargetGone, StopReason::ObjectFinished,
                      StopReason::OutOfAmmo, StopReason::NoEffect, StopReason::Missing, StopReason::LineOfSightLost,
                      StopReason::Stalled, StopReason::Unreachable, StopReason::ControlsDisabled, StopReason::NoWeapon,
                      StopReason::PlayerDied, StopReason::AreaChanged}) {
    CHECK(DescribeStop(reason, "Powder Ganger").find("Powder Ganger") != std::string::npos);
    CHECK(DescribeStop(reason, "Powder Ganger", true).find("Powder Ganger") != std::string::npos);
  }
}

TEST("combat: a lost line of sight suggests approach, unless the engagement already walked toward the target") {
  const std::string waited = DescribeStop(StopReason::LineOfSightLost, "Gecko");
  CHECK(waited.find("approach set to true") != std::string::npos);
  const std::string walked = DescribeStop(StopReason::LineOfSightLost, "Gecko", true);
  CHECK(walked.find("approach set to true") == std::string::npos);
  CHECK(walked.find("walking toward it") != std::string::npos);
}

TEST("combat: health bands and fractions format as expected") {
  CHECK(HealthBand(100, 100) == 0);
  CHECK(HealthBand(74, 100) == 1);
  CHECK(HealthBand(49, 100) == 2);
  CHECK(HealthBand(24, 100) == 3);
  CHECK(HealthBand(9, 100) == 4);
  CHECK(HealthBand(0, 0) == 0);
  CHECK(FormatFraction(48, 120) == "48/120 (40%)");
  CHECK(RadiationStage(0) == 0 && RadiationStage(199) == 0 && RadiationStage(200) == 1 && RadiationStage(5000) == 5);
}

TEST("combat engagement: the first shot of a semi-automatic weapon is not delayed by the pulse off time") {
  Engagement engagement;
  engagement.Begin(true);
  CHECK(engagement.Update(ReadyRanged()).fire);
}

TEST("combat engagement: the trigger goes down on the very frame the weapon first becomes ready") {
  for (auto kind : {WeaponKind::Ranged, WeaponKind::Thrown, WeaponKind::Melee}) {
    Engagement engagement;
    engagement.Begin(true);
    auto input = ReadyRanged();
    input.weapon = kind;
    input.meleeRange = 100.0f;
    input.distance = 50.0f;
    input.aimed = false;
    for (int frame = 0; frame < 30; ++frame)
      CHECK(!engagement.Update(input).fire); // lining up the shot
    input.aimed = true;
    CHECK(engagement.Update(input).fire);
  }
}

TEST("combat engagement: after a menu closes the first shot is immediate again") {
  Engagement engagement;
  engagement.Begin(true);
  auto input = ReadyRanged();
  CHECK(engagement.Update(input).fire);
  input.paused = true;
  CHECK(!engagement.Update(input).fire);
  input.paused = false;
  CHECK(engagement.Update(input).fire);
}

TEST("combat engagement: a pulsed weapon still waits the off time between shots") {
  Engagement engagement;
  engagement.Begin(true);
  const auto input = ReadyRanged();
  CHECK(engagement.Update(input).fire);
  int frames = 0;
  while (engagement.Update(input).fire && frames < 100)
    ++frames; // the trigger comes up
  int waiting = 0;
  while (!engagement.Update(input).fire && waiting < 100)
    ++waiting;
  CHECK(waiting >= 2); // 0.16 s off time at 0.05 s per frame
}

namespace {
EngagementInput MeleeInput(float distance) {
  EngagementInput input;
  input.dt = 0.1f;
  input.weapon = WeaponKind::Melee;
  input.weaponDrawn = true;
  input.lineOfSight = true;
  input.aimed = true;
  input.meleeRange = 100.0f;
  input.distance = distance;
  return input;
}
} // namespace

TEST("combat engagement: a long melee approach that keeps closing in never counts as a stall") {
  Engagement engagement;
  engagement.Begin(true);
  auto input = MeleeInput(30000.0f);
  for (int frame = 0; frame < 2000 && input.distance > 100.0f; ++frame) { // 300 units per second for 100 s
    input.distance -= 30.0f;
    const auto output = engagement.Update(input);
    CHECK(!output.stop);
    if (output.stop)
      break;
  }
  CHECK(engagement.IsActive());
}

TEST("combat engagement: an approach that does not get any closer still stalls after the limit") {
  Engagement engagement;
  engagement.Begin(true);
  const auto input = MeleeInput(3000.0f);
  EngagementOutput last;
  float elapsed = 0.0f;
  while (engagement.IsActive() && elapsed < 40.0f) {
    last = engagement.Update(input);
    elapsed += input.dt;
  }
  CHECK(last.stop == std::optional<StopReason>(StopReason::Stalled));
  CHECK(elapsed > 19.0f && elapsed < 25.0f);
}

TEST("combat engagement: an empty magazine with an unknown reserve ends as out of ammo, not as a stall") {
  Engagement engagement;
  engagement.Begin(true);
  auto input = ReadyRanged();
  input.clip = 0;
  input.reserve = -1;
  EngagementOutput last;
  float elapsed = 0.0f;
  while (engagement.IsActive() && elapsed < 15.0f) {
    last = engagement.Update(input);
    elapsed += input.dt;
  }
  CHECK(last.stop == std::optional<StopReason>(StopReason::OutOfAmmo));
  CHECK(elapsed < 8.0f);
}

TEST("combat engagement: a reload that fills the magazine, or a known reserve, never ends it as out of ammo") {
  Engagement refilled;
  refilled.Begin(true);
  auto input = ReadyRanged();
  input.reserve = -1;
  for (int round = 0; round < 10; ++round) {
    input.clip = 0;
    for (int frame = 0; frame < 80; ++frame) // 4 s reloading
      CHECK(!refilled.Update(input).stop);
    input.clip = 10;
    refilled.Update(input);
  }

  Engagement reserve;
  reserve.Begin(true);
  input = ReadyRanged();
  input.clip = 0;
  input.reserve = 30;
  for (int frame = 0; frame < 100; ++frame)
    CHECK(!reserve.Update(input).stop);
}

TEST("combat: weapon type constants and health band names line up with their tables") {
  CHECK(ClassifyWeapon(WeaponType::HandToHandMelee) == WeaponKind::Unarmed);
  CHECK(ClassifyWeapon(WeaponType::OneHandMelee) == WeaponKind::Melee);
  CHECK(ClassifyWeapon(WeaponType::TwoHandLauncher) == WeaponKind::Ranged);
  CHECK(ClassifyWeapon(WeaponType::OneHandGrenade) == WeaponKind::Thrown);
  CHECK(ClassifyWeapon(WeaponType::OneHandLunchboxMine) == WeaponKind::Placed);
  CHECK(HealthBand(5.0f, 100.0f) == kBandCritical);
  CHECK(HealthBand(20.0f, 100.0f) == kBandVeryLow);
  CHECK(HealthBand(40.0f, 100.0f) == kBandLow);
  CHECK(HealthBand(70.0f, 100.0f) == kBandDropping);
  CHECK(HealthBand(100.0f, 100.0f) == 0);
}

namespace {

// Turns the view the way AimUtils::AimAt does (heading: 10/s response capped at 7 rad/s; pitch: exponential at 12/s)
// and returns the time the gate first said lined up, or -1. `firstInsideOld` gets the time the error first fell
// within the old fixed tolerances (0.05 / 0.07), when shots used to start.
float LineUp(float heading, float pitch, float headingTolerance, float pitchTolerance, float fps,
             float &firstInsideOld) {
  Combat::AimGate gate;
  const float dt = 1.0f / fps;
  firstInsideOld = -1.0f;
  for (float t = 0.0f; t < 5.0f; t += dt) {
    float turn = std::clamp(heading * 10.0f, -7.0f, 7.0f) * dt;
    if (std::abs(turn) > std::abs(heading))
      turn = heading;
    heading -= turn;
    pitch -= pitch * (1.0f - std::exp(-12.0f * dt));
    if (firstInsideOld < 0.0f && std::abs(heading) <= 0.05f && std::abs(pitch) <= 0.07f)
      firstInsideOld = t;
    if (gate.Update(dt, heading, pitch, headingTolerance, pitchTolerance))
      return t;
  }
  return -1.0f;
}

} // namespace

TEST("combat aim gate: no shot while the view is still turning onto the target, at any frame rate") {
  for (float fps : {30.0f, 60.0f, 144.0f}) {
    float insideOld = 0.0f;
    const float linedUp = LineUp(2.9f, 0.3f, 0.017f, 0.017f, fps, insideOld);
    REQUIRE(linedUp > 0.0f);
    CHECK(insideOld > 0.0f);
    CHECK(linedUp > insideOld + 0.1f); // the old gate fired well before the view arrived
    CHECK(linedUp < 1.5f);             // but it does not wait forever
  }
}

TEST("combat aim gate: a view resting just off a small target never fires") {
  Combat::AimGate gate;
  for (int frame = 0; frame < 300; ++frame)
    CHECK(!gate.Update(1.0f / 60.0f, 0.03f, 0.0f, 0.017f, 0.017f)); // still, but beside the bottle
}

TEST("combat aim gate: following a moving target at a steady small lag fires after the settle time") {
  Combat::AimGate gate;
  bool fired = false;
  float t = 0.0f;
  for (; t < 1.0f && !fired; t += 1.0f / 60.0f)
    fired = gate.Update(1.0f / 60.0f, 0.02f, 0.01f, 0.05f, 0.07f);
  CHECK(fired);
  CHECK(t >= Combat::AimGate::kSettleSeconds);
}

TEST("combat aim gate: bad input and a reset start the settle time over") {
  Combat::AimGate gate;
  for (int frame = 0; frame < 30; ++frame)
    gate.Update(1.0f / 60.0f, 0.0f, 0.0f, 0.05f, 0.07f);
  CHECK(gate.Update(1.0f / 60.0f, 0.0f, 0.0f, 0.05f, 0.07f));
  CHECK(!gate.Update(1.0f / 60.0f, std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.05f, 0.07f));
  CHECK(!gate.Update(1.0f / 60.0f, 0.0f, 0.0f, 0.05f, 0.07f));
  gate.Reset();
  CHECK(!gate.Update(1.0f / 60.0f, 0.0f, 0.0f, 0.05f, 0.07f));
}

TEST("combat aim gate: a target's angular radius comes from its bound, capped by the fallback") {
  CHECK(std::abs(Combat::AngularRadius(12.0f, 700.0f, 0.05f) - std::atan2(12.0f, 700.0f)) < 1e-6f); // a bottle at 10 m
  CHECK_EQ(Combat::AngularRadius(200.0f, 100.0f, 0.05f), 0.05f); // close and large: never wider than before
  CHECK_EQ(Combat::AngularRadius(0.0f, 700.0f, 0.05f), 0.05f);
  CHECK_EQ(Combat::AngularRadius(12.0f, 0.0f, 0.05f), 0.05f);
  CHECK_EQ(Combat::AngularRadius(std::numeric_limits<float>::quiet_NaN(), 700.0f, 0.07f), 0.07f);
}

// --- attack's approach: walking toward a target that is not in view (todo 55) ------------------------------------

namespace {
// A ranged attacker whose target is behind cover; `speed` is how fast the walk covers ground, in units per second.
struct SightWalk {
  Engagement engagement;
  EngagementInput input = ReadyRanged();
  float elapsed = 0.0f;

  explicit SightWalk(bool approach) {
    engagement.Begin(true, approach);
    input.lineOfSight = false;
  }
  EngagementOutput Step(float speed) {
    input.travelled += speed * input.dt;
    elapsed += input.dt;
    return engagement.Update(input);
  }
};
} // namespace

TEST("combat approach: without it an unseen target is only waited for, with it she walks toward the target") {
  SightWalk waiting(false);
  CHECK(!waiting.Step(0.0f).approach);
  SightWalk walking(true);
  const auto output = walking.Step(150.0f);
  CHECK(output.approach && !output.fire);
}

TEST("combat approach: a walk that keeps covering ground outlasts the line-of-sight limit") {
  SightWalk walk(true);
  for (int frame = 0; frame < 1200; ++frame) { // 60 s around a building
    const auto output = walk.Step(150.0f);
    CHECK(output.approach && !output.stop);
    if (output.stop)
      break;
  }
  CHECK(walk.engagement.IsActive());
}

TEST("combat approach: the walk stops shortly after the target comes into view, and she fires meanwhile") {
  SightWalk walk(true);
  for (int frame = 0; frame < 40; ++frame)
    walk.Step(150.0f);
  walk.input.lineOfSight = true;
  bool fired = false;
  float walkedOn = 0.0f;
  for (int frame = 0; frame < 40; ++frame) {
    const auto output = walk.Step(150.0f);
    fired = fired || output.fire;
    if (output.approach)
      walkedOn += walk.input.dt;
  }
  CHECK(fired);
  CHECK(walkedOn > 0.0f); // clear of the corner, not on its edge
  CHECK(walkedOn <= Engagement::kSightHold + walk.input.dt);
  CHECK(!walk.Step(0.0f).approach);
}

TEST("combat approach: a view that flickers at the edge of cover does not stop and restart the walk") {
  SightWalk walk(true);
  walk.Step(150.0f);
  for (int frame = 0; frame < 100; ++frame) {
    walk.input.lineOfSight = frame % 3 == 0; // clear for one frame in three, well under the hold
    CHECK(walk.Step(150.0f).approach);
  }
}

TEST("combat approach: losing the target behind cover again starts the walk again") {
  SightWalk walk(true);
  walk.input.lineOfSight = true;
  for (int frame = 0; frame < 40; ++frame)
    CHECK(!walk.Step(0.0f).approach); // in view from the start: nothing to walk for
  walk.input.lineOfSight = false;
  CHECK(walk.Step(150.0f).approach);
}

TEST("combat approach: Neuro's own walk command wins over the approach, and the limit runs again") {
  SightWalk walk(true);
  walk.input.externalMovement = true;
  EngagementOutput last;
  while (walk.engagement.IsActive() && walk.elapsed < 20.0f) {
    last = walk.Step(150.0f);
    CHECK(!last.approach);
  }
  CHECK(last.stop == std::optional<StopReason>(StopReason::LineOfSightLost));
  CHECK(walk.elapsed > 7.5f && walk.elapsed < 9.0f);
}

TEST("combat approach: a walk that covers no ground (arrived, or pushing into something) ends as line of sight lost") {
  SightWalk walk(true);
  for (int frame = 0; frame < 100; ++frame) // 5 s of real walking first
    CHECK(!walk.Step(150.0f).stop);
  const float arrived = walk.elapsed;
  EngagementOutput last;
  while (walk.engagement.IsActive() && walk.elapsed < arrived + 30.0f)
    last = walk.Step(0.0f);
  CHECK(last.stop == std::optional<StopReason>(StopReason::LineOfSightLost));
  // One progress window to notice the standstill, then the usual limit.
  CHECK(walk.elapsed - arrived > 8.0f && walk.elapsed - arrived < 10.5f);
}

TEST("combat approach: a failed walk ends the engagement as unreachable at once, for melee too") {
  SightWalk walk(true);
  walk.Step(150.0f);
  walk.input.approachFailed = true;
  CHECK(walk.Step(0.0f).stop == std::optional<StopReason>(StopReason::Unreachable));
  CHECK(!walk.engagement.IsActive());

  Engagement melee;
  melee.Begin(true);
  auto input = MeleeInput(900.0f);
  CHECK(melee.Update(input).approach);
  input.approachFailed = true;
  CHECK(melee.Update(input).stop == std::optional<StopReason>(StopReason::Unreachable));
}

TEST("combat approach: melee out of reach and out of view walks either way, but only approach outlasts the limit") {
  for (bool approach : {false, true}) {
    Engagement engagement;
    engagement.Begin(true, approach);
    auto input = MeleeInput(900.0f);
    input.lineOfSight = false;
    EngagementOutput last;
    float elapsed = 0.0f;
    while (engagement.IsActive() && elapsed < 15.0f) {
      input.travelled += 150.0f * input.dt; // walking around the cover: the straight distance does not shrink
      last = engagement.Update(input);
      CHECK(last.approach || last.stop);
      elapsed += input.dt;
    }
    if (approach)
      CHECK(engagement.IsActive());
    else
      CHECK(last.stop == std::optional<StopReason>(StopReason::LineOfSightLost));
  }
}

TEST("combat approach: a menu pauses the walk with everything else") {
  SightWalk walk(true);
  walk.Step(150.0f);
  walk.input.paused = true;
  for (int frame = 0; frame < 400; ++frame) {
    const auto output = walk.Step(0.0f);
    CHECK(!output.approach && !output.stop);
  }
  walk.input.paused = false;
  CHECK(walk.Step(150.0f).approach);
}

TEST("combat engagement: 15 s without health dropping ends as Missing when shots miss and NoEffect when hits land") {
  Engagement missing;
  missing.Begin(true);
  auto input = ReadyRanged();
  input.automatic = true;
  input.targetHealth = 100.0f;
  input.hitTrackingAvailable = true;
  input.shotsFired = 12;
  input.targetHits = 0;
  EngagementOutput last;
  for (int frame = 0; frame < 600 && missing.IsActive(); ++frame)
    last = missing.Update(input);
  CHECK(last.stop == std::optional<StopReason>(StopReason::Missing));
  CHECK(DescribeStop(StopReason::Missing, "Gecko").find("missing") != std::string::npos);

  Engagement armored;
  armored.Begin(true);
  input.targetHits = 10;
  for (int frame = 0; frame < 600 && armored.IsActive(); ++frame)
    last = armored.Update(input);
  CHECK(last.stop == std::optional<StopReason>(StopReason::NoEffect));
  CHECK(DescribeStop(StopReason::NoEffect, "Deathclaw").find("hitting it") != std::string::npos);
}

TEST("combat engagement: hits before a health drop do not mask a later 15 s stretch of misses") {
  Engagement engagement;
  engagement.Begin(true);
  auto input = ReadyRanged();
  input.automatic = true;
  input.targetHealth = 100.0f;
  input.hitTrackingAvailable = true;
  input.shotsFired = 3;
  input.targetHits = 3;
  engagement.Update(input);

  // Target takes damage once (resets the ineffective window baseline), then all later shots miss.
  input.targetHealth = 80.0f;
  engagement.Update(input);
  input.shotsFired = 20; // 17 more shots fired, 0 new hits
  EngagementOutput last;
  for (int frame = 0; frame < 600 && engagement.IsActive(); ++frame)
    last = engagement.Update(input);
  CHECK(last.stop == std::optional<StopReason>(StopReason::Missing));
}

TEST("combat: animation action helpers match verified FNV draw and reload action ids") {
  CHECK(IsDrawingAction(AnimAction::kEquipWeapon));
  CHECK(IsDrawingAction(AnimAction::kUnequipWeapon));
  CHECK(!IsDrawingAction(AnimAction::kNone));
  CHECK(!IsDrawingAction(AnimAction::kReload));

  CHECK(IsReloadingAction(AnimAction::kReload));
  CHECK(IsReloadingAction(AnimAction::kReloadLoopStart));
  CHECK(IsReloadingAction(AnimAction::kReloadLoopEnd));
  CHECK(IsReloadingAction(AnimAction::kReloadLoop));
  CHECK(!IsReloadingAction(AnimAction::kNone));
  CHECK(!IsReloadingAction(AnimAction::kEquipWeapon));
}

TEST("combat engagement: holstered draw animation does not fire or short-change a non-actor burst") {
  Engagement engagement;
  engagement.Begin(false);
  auto input = ReadyRanged();
  input.weaponDrawn = false;
  input.clip = 5;

  // Frame 0: holstered -> taps ready weapon, does not fire.
  auto output = engagement.Update(input);
  CHECK(output.tapReadyWeapon && !output.fire && !output.stop);

  // Draw animation runs for 1.0 s; mid-draw the engine flips isWeaponOut=true while EquipWeapon is still playing.
  input.weaponDrawing = true;
  for (int frame = 0; frame < 20; ++frame) {
    if (frame == 6)
      input.weaponDrawn = true;
    output = engagement.Update(input);
    CHECK(!output.fire && !output.tapReadyWeapon && !output.stop);
  }

  // Draw finishes: engagement fires all 3 real shots (simulated at 0.75 s bolt-action cadence) and settles.
  input.weaponDrawing = false;
  float boltCooldown = 0.0f;
  int realShots = 0;
  for (int frame = 0; frame < 200 && engagement.IsActive(); ++frame) {
    boltCooldown = std::max(0.0f, boltCooldown - input.dt);
    output = engagement.Update(input);
    if (output.fire && boltCooldown <= 0.0f) {
      ++realShots;
      --input.clip;
      input.shotsFired = realShots;
      boltCooldown = 0.75f;
    }
  }
  CHECK_EQ(realShots, 3);
  CHECK(output.stop == std::optional<StopReason>(StopReason::ObjectFinished));
}

TEST("combat engagement: mid-burst reload waits until animation completes and continues the burst") {
  Engagement engagement;
  engagement.Begin(false);
  auto input = ReadyRanged();
  input.clip = 1; // only 1 round in the magazine before reload
  input.reserve = 20;

  // Fire shot 1 -> clip drops to 0.
  auto output = engagement.Update(input);
  CHECK(output.fire);
  input.clip = 0;
  input.shotsFired = 1;

  // Reload starts: first clip==0, then halfway through the 2.2 s reload animation clip refills to 5 while
  // reloading is still true (and loop-reloading weapons refill 1 round at a time while reloading).
  input.reloading = true;
  for (int frame = 0; frame < 44; ++frame) { // 2.2 s
    if (frame == 20) {
      input.clip = 5;
      input.reserve = 15;
    }
    output = engagement.Update(input);
    CHECK(!output.fire && !output.tapReload && !output.stop);
  }
  CHECK(engagement.IsActive()); // must NOT have stopped after shot 1 during the reload

  // Reload animation finishes: engagement resumes and fires shots 2 and 3.
  input.reloading = false;
  float boltCooldown = 0.0f;
  for (int frame = 0; frame < 200 && engagement.IsActive(); ++frame) {
    boltCooldown = std::max(0.0f, boltCooldown - input.dt);
    output = engagement.Update(input);
    if (output.fire && boltCooldown <= 0.0f) {
      --input.clip;
      ++input.shotsFired;
      boltCooldown = 0.75f;
    }
  }
  CHECK_EQ(input.shotsFired, 3);
  CHECK(output.stop == std::optional<StopReason>(StopReason::ObjectFinished));
}

TEST("combat engagement: active reload suppresses unknown-reserve timeout and last-mag OutOfAmmo") {
  Engagement engagement;
  engagement.Begin(true);
  auto input = ReadyRanged();
  input.clip = 0;
  input.reserve = 0; // last-mag HUD transition while reload animation is actively running
  input.reloading = true;
  for (int frame = 0; frame < 80; ++frame) { // 4 s reload
    const auto output = engagement.Update(input);
    CHECK(!output.stop && !output.fire && !output.tapReload);
  }
  input.reserve = -1;                         // unreadable HUD reserve during a long loop reload
  for (int frame = 0; frame < 160; ++frame) { // 8 s (> 6 s unknown-reserve limit)
    const auto output = engagement.Update(input);
    CHECK(!output.stop && !output.fire && !output.tapReload);
  }
  CHECK(engagement.IsActive());
}

TEST("combat engagement: non-actor burst waits for final shot impact settle and avoids false OutOfAmmo on last round") {
  // Final (3rd) shot empties the player's last round and knocks the bottle over 0.25 s later.
  Engagement engagement;
  engagement.Begin(false);
  auto input = ReadyRanged();
  input.clip = 0;
  input.reserve = 0;
  input.shotsFired = 3;
  input.inFlightShots = 1;

  // Holds fire=false while settling (does not stop as OutOfAmmo).
  for (int frame = 0; frame < 4; ++frame) {
    const auto output = engagement.Update(input);
    CHECK(!output.fire && !output.stop);
  }
  // Bottle reacts to shot 3 -> finishes immediately as ObjectFinished.
  input.objectReacted = true;
  const auto finished = engagement.Update(input);
  CHECK(finished.stop == std::optional<StopReason>(StopReason::ObjectFinished));
}
