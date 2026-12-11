#include "GameplayHandler.hpp"
#include "Actions/ActionRegistry.hpp"
#include "Actions/ActionWindow.hpp"
#include "Actions/Gameplay/ConfirmQuestChangeAction.hpp"
#include "Actions/Gameplay/DoCurrentQuestAction.hpp"
#include "Actions/Gameplay/ExploreAction.hpp"
#include "Actions/Gameplay/QueryNearbyAction.hpp"
#include "Actions/Gameplay/QueryQuestsAction.hpp"
#include "Actions/Gameplay/SearchNearbyAction.hpp"
#include "Actions/Gameplay/SelectQuestAction.hpp"
#include "Actions/Gameplay/StopMoveAction.hpp"
#include "Actions/Gameplay/TargetObjectAction.hpp"
#include "Actions/IdList.hpp"
#include "Actions/PersistentActionSet.hpp"
#include "Actions/PipBoy/OpenInventoryAction.hpp"
#include "CombatHandler.hpp"
#include "Context/Distance.hpp"
#include "Context/Greeting.hpp"
#include "Context/Location.hpp"
#include "Context/NearbyListing.hpp"
#include "Context/ObjectPriority.hpp"
#include "Context/QuestFollowLogic.hpp"
#include "Context/QuestListing.hpp"
#include "Context/SeePush.hpp"
#include "GameData.h"
#include "GameExtraData.h"
#include "GameObjects.h"
#include "Menus/PipBoyHandler.hpp"
#include "NeuroSDK.hpp"
#include "Utils/DebugLog.hpp"
#include "common.hpp"
#include "decoding.h"
#include "nvse/GameForms.h"
#include "utils/TimeUtils.hpp"
#include "utils/WorldUtils.hpp"
#include "utils/math.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <iterator>
#include <memory>
#include <optional>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace GameplayHandler {
namespace {

using WorldUtils::Distance3D;
using WorldUtils::LookupReference;

constexpr float kNearbyRadius = 2500.0f;
constexpr float kExploreRadius = 5000.0f;
constexpr float kExploreMinimumDistance = 300.0f;
constexpr size_t kRecentExplorationLimit = 8;
constexpr float kQuestResolveTimeout = 10.0f;
constexpr auto kQuestObservationInterval = std::chrono::milliseconds(500);
constexpr auto kPlaceObservationInterval = std::chrono::milliseconds(500);
constexpr auto kSeeObservationInterval = std::chrono::seconds(2);
// "Entering range" for the unprompted "you see" summary: about 21 meters, closer than query_nearby reaches.
constexpr float kSeeRadius = 1500.0f;

// TESQuest::flags bits and the BGSQuestObjective::status display mask.
constexpr uint8_t kQuestFlagCompleted = 0x02;
constexpr uint8_t kQuestFlagFailed = 0x40;
constexpr uint8_t kQuestFlagFinished = kQuestFlagCompleted | kQuestFlagFailed;
constexpr uint32_t kObjectiveDisplayMask = 3;

struct QuestEntry : QuestSelection {
  int id = 0;
  int priority = 0;
  float distance = 0.0f;
  bool sameTravelSpace = false;
  // Only meaningful when the target is in another area: the door to walk through, how far it is, and where the
  // objective itself is. doorDistance stays negative when the door is not in the player's own area.
  std::string doorName;
  float doorDistance = -1.0f;
  bool hasDoor = false;
  std::string destinationName;
  int rank = 1; // Quests::CategoryRank of the quest
};

struct ObjectEntry : ObjectSelection {
  int id = 0;
  float distance = 0.0f;
  Objects::Category category = Objects::Category::None;
  bool questTarget = false;
};

struct ObjectiveObservation {
  uint32_t status = 0;
  uint8_t questFlags = 0;
  std::string description;
};

Actions::PersistentActionSet g_worldActions;
Actions::PersistentActionSet g_questActions;
// Walker commands pause across menus rather than ending, so stopping one stays possible while a menu is open.
Actions::PersistentActionSet g_moveActions;
bool g_ready = false;
bool g_gameplayBlocked = true;
std::vector<QuestEntry> g_quests;
std::vector<ObjectEntry> g_objects;
std::optional<QuestSelection> g_currentQuestRoute;
// What select_quest last chose: do_current_quest follows this objective, not merely the first one of the quest.
std::optional<QuestSelection> g_selectedObjective;
std::optional<QuestSelection> g_pendingConfirmSelection;
std::unique_ptr<Actions::ActionWindow> g_confirmWindow;
Quests::CourseChangeController g_courseChange;
Quests::QuestOverviewTracker g_questOverviews;
uint32_t g_completedQuestStep = 0;
float g_questResolveTime = 0.0f;
std::vector<uint32_t> g_recentExploration;
uint32_t g_randomState = 0x6D2B79F5;
bool g_observationInitialized = false;
std::chrono::steady_clock::time_point g_nextQuestObservation{};
std::unordered_map<uint64_t, ObjectiveObservation> g_objectiveObservations;
std::unordered_map<uint32_t, uint8_t> g_questFlags;
Location::PlaceTracker g_place;
Context::SeePush g_see;
uint32_t g_seeSpace = 0;
std::chrono::steady_clock::time_point g_nextSeeObservation{};
std::chrono::steady_clock::time_point g_lastSeeObservation{};
std::chrono::steady_clock::time_point g_nextPlaceObservation{};
std::chrono::steady_clock::time_point g_lastPlaceObservation{};

void BuildActions() {
  if (!g_questActions.Empty())
    return;
  g_questActions.Add(std::make_unique<Actions::Gameplay::QueryQuestsAction>())
      .Add(std::make_unique<Actions::Gameplay::SelectQuestAction>());
  g_worldActions.Add(std::make_unique<Actions::Gameplay::DoCurrentQuestAction>())
      .Add(std::make_unique<Actions::Gameplay::QueryNearbyAction>())
      .Add(std::make_unique<Actions::Gameplay::SearchNearbyAction>())
      .Add(std::make_unique<Actions::Gameplay::TargetObjectAction>(false))
      .Add(std::make_unique<Actions::Gameplay::TargetObjectAction>(true))
      .Add(std::make_unique<Actions::Gameplay::ExploreAction>())
      .Add(std::make_unique<Actions::PipBoy::OpenInventoryAction>());
  g_moveActions.Add(std::make_unique<Actions::Gameplay::StopMoveAction>());
}

TESQuest *LookupQuest(uint32_t formId) {
  auto *form = TESForm::GetFormByNumericID(formId);
  return form && form->eFormType == _FormType::TESQuest ? static_cast<TESQuest *>(form) : nullptr;
}

std::string QuestName(TESQuest *quest) {
  const char *name = quest ? quest->strFullName.c_str() : nullptr;
  if (name && name[0])
    return name;
  return quest ? "Quest " + std::to_string(quest->GetFormID()) : "Unknown quest";
}

// The plugin that defines the quest: the form id's top byte is its load-order index into the data handler's file array
// (TESDataHandler::pFileArray, JG internal/Game/Bethesda/TESDataHandler.hpp; the same array is JIP GameData.h
// ModList::loadedMods, read by its GetNthModName). Unverified in game; empty when the index is out of range.
std::string QuestPluginFile(TESQuest *quest) {
  auto *data = quest ? TESDataHandler::GetSingleton() : nullptr;
  if (!data)
    return {};
  const uint32_t index = quest->GetFormID() >> 24;
  if (index >= data->uiCompiledFileCount || index >= std::size(data->pFileArray) || !data->pFileArray[index])
    return {};
  const char *name = data->pFileArray[index]->GetName();
  return name ? name : "";
}

// TESQuest::editorName (+0x64; vendored and JIP GameForms.h, JG TESQuest.hpp say quest editor IDs are kept in vanilla).
std::string QuestEditorId(TESQuest *quest) {
  const char *id = quest ? quest->editorName.c_str() : nullptr;
  return id ? id : "";
}

Quests::Category QuestCategory(TESQuest *quest) {
  return Quests::Classify(QuestPluginFile(quest), QuestEditorId(quest), Quests::MainQuestEditorIds());
}

std::string ObjectiveText(BGSQuestObjective *objective) {
  const char *text = objective ? objective->displayText.c_str() : nullptr;
  return text && text[0] ? text : "Unnamed objective";
}

bool IsInSameTravelSpace(TESObjectREFR *a, TESObjectREFR *b) {
  if (!a || !b)
    return false;
  auto *aCell = a->GetParentCell();
  auto *bCell = b->GetParentCell();
  if (!aCell || !bCell)
    return false;
  return aCell == bCell || (aCell->worldSpace && aCell->worldSpace == bCell->worldSpace);
}

std::string DoorLabel(TESObjectREFR *door) {
  const char *name = door ? door->GetFullName() : nullptr;
  return name && name[0] ? std::string("the door \"") + name + "\"" : "a door";
}

// The route's first step is a door whenever the objective lies in another area; the door is not the objective.
bool IsDoorStep(uint32_t stepFormId, const QuestSelection &route) { return stepFormId != route.targetFormId; }

// What Walker is told it is heading for. Naming the objective for a door step made Neuro believe the objective
// itself had been reached.
std::string StepDescription(TESObjectREFR *step, const QuestSelection &route) {
  if (!step || !IsDoorStep(step->GetFormID(), route))
    return route.description;
  return DoorLabel(step) + " that leads toward " + route.description;
}

// The door the engine's quest route says to take first to reach a target in another area.
TESObjectREFR *FindEntryDoor(BGSQuestObjective::Target *target) {
  if (!target || target->data.teleportLinks.IsEmpty() || !target->data.teleportLinks.pBuffer)
    return nullptr;
  auto *door = target->data.teleportLinks.GetAt(0).door;
  return door && !door->GetDeleted() ? door : nullptr;
}

std::string PlaceName(TESObjectREFR *ref) {
  auto *cell = ref ? ref->GetParentCell() : nullptr;
  const char *name = cell ? cell->fullName.GetFullName() : nullptr;
  return name ? name : "";
}

// Map markers the player can see on the world map (the Visible flag: MarkerData flags bit 0, JG MapMarkerData.hpp and
// JIP-LN-NVSE ExtraMapMarker). A marker is a reference to the base form 0x10 (JIP-LN-NVSE ln_fn_map_marker.h) carrying
// ExtraMapMarker; they may live in the grid cells or in the worldspace's persistent cell, so both are read.
// Which of the two actually holds them in FNV is unverified.
void CollectMarkers(PlayerCharacter *player, TESObjectCELL *cell, std::vector<Location::Marker> &markers) {
  std::unordered_set<uint32_t> seen;
  auto consider = [&](TESObjectREFR *ref) {
    if (!ref || !ref->baseForm || ref->baseForm->GetFormID() != 0x10 || ref->GetDeleted() ||
        !seen.insert(ref->GetFormID()).second)
      return;
    auto *extra = ref->extraDataList.GetExtraData<ExtraMapMarker>();
    auto *data = extra ? extra->pData : nullptr;
    if (!data || !data->IsVisible())
      return;
    const char *name = data->kLocationName.GetFullName();
    if (!name || !name[0])
      return;
    markers.push_back({name, Distance3D(player->GetPos(), ref->GetPos())});
  };
  WorldUtils::ForEachLoadedReference([&](TESObjectREFR *ref, TESObjectCELL *) { consider(ref); });
  auto *worldSpace = cell ? cell->GetWorldSpace() : nullptr;
  auto *persistent = worldSpace ? worldSpace->pPersistentCell : nullptr;
  for (auto *node = persistent ? persistent->objectList.GetHead() : nullptr; node; node = node->GetNext())
    consider(node->GetItem());
}

// Where the player is, as the engine-free place describer wants it. The marker walk only happens outdoors in a cell
// with no name of its own.
std::optional<Location::PlaceInput> ReadPlace() {
  auto *player = PlayerCharacter::GetSingleton();
  auto *cell = player ? player->GetParentCell() : nullptr;
  if (!cell)
    return std::nullopt;
  Location::PlaceInput input;
  input.interior = cell->IsInterior();
  auto *worldSpace = cell->GetWorldSpace();
  input.spaceId = input.interior || !worldSpace ? cell->GetFormID() : worldSpace->GetFormID();
  const char *name = cell->fullName.GetFullName();
  input.cellName = name ? name : "";
  if (input.cellName.empty() && !input.interior)
    CollectMarkers(player, cell, input.markers);
  return input;
}

BGSQuestObjective *FindObjective(uint32_t questFormId, uint32_t objectiveId) {
  auto *player = PlayerCharacter::GetSingleton();
  if (!player)
    return nullptr;
  for (auto iter = player->questObjectiveList.Begin(); !iter.End(); ++iter) {
    auto *objective = iter.Get();
    if (objective && objective->quest && objective->quest->GetFormID() == questFormId &&
        objective->objectiveId == objectiveId)
      return objective;
  }
  return nullptr;
}

// A target the objective currently points at: it exists, is enabled and its conditions hold.
bool IsUsableTarget(BGSQuestObjective::Target *target) {
  if (!target || !target->target || target->target->GetDeleted() || target->target->GetDisabled())
    return false;
  bool conditionResult = false;
  return target->conditions.Empty() || target->conditions.Evaluate(target->target, nullptr, &conditionResult, false);
}

// One thing Walker can head for to make progress on an objective: the target itself when it is in the player's area,
// otherwise the door that leads toward it.
struct QuestStep {
  BGSQuestObjective::Target *target = nullptr;
  TESObjectREFR *step = nullptr;
  bool sameSpace = false;
  float distance = 0.0f;
};

// Every usable target of the objective that has a way to it, in the order to try them: targets in the player's area
// first (closest first), then targets behind a door. A target in another area whose door is unknown is skipped, not a
// reason to stop looking. `preferredTargetId` restricts the list to that one target.
std::vector<QuestStep> CollectQuestSteps(BGSQuestObjective *objective, uint32_t preferredTargetId) {
  std::vector<QuestStep> steps;
  auto *player = PlayerCharacter::GetSingleton();
  if (!player || !objective)
    return steps;
  for (auto iter = objective->targets.Begin(); !iter.End(); ++iter) {
    auto *target = iter.Get();
    if (!IsUsableTarget(target) || (preferredTargetId && target->target->GetFormID() != preferredTargetId))
      continue;
    if (IsInSameTravelSpace(player, target->target)) {
      steps.push_back({target, target->target, true, Distance3D(player->GetPos(), target->target->GetPos())});
    } else if (auto *door = FindEntryDoor(target)) {
      steps.push_back({target, door, false, 0.0f});
    }
  }
  std::stable_sort(steps.begin(), steps.end(), [](const QuestStep &left, const QuestStep &right) {
    if (left.sameSpace != right.sameSpace)
      return left.sameSpace;
    return left.distance < right.distance;
  });
  return steps;
}

TESObjectREFR *ResolveQuestTarget(BGSQuestObjective *objective, uint32_t preferredTargetId) {
  const auto steps = CollectQuestSteps(objective, preferredTargetId);
  return steps.empty() ? nullptr : steps.front().step;
}

BGSQuestObjective::Target *FindObjectiveTarget(BGSQuestObjective *objective, uint32_t targetFormId) {
  if (!objective)
    return nullptr;
  for (auto iter = objective->targets.Begin(); !iter.End(); ++iter) {
    auto *target = iter.Get();
    if (!target || !target->target || target->target->GetFormID() != targetFormId)
      continue;
    bool conditionResult = false;
    if (!target->conditions.Empty() && !target->conditions.Evaluate(target->target, nullptr, &conditionResult, false))
      return nullptr;
    return target;
  }
  return nullptr;
}

void ActivateQuest(TESQuest *quest) {
  auto *player = PlayerCharacter::GetSingleton();
  if (!player || !quest || player->activeQuest == quest)
    return;
  player->activeQuest = quest;
  // FNV rebuilds tracked objective and teleport-link lists through this routine.
  // Proven by JIP-LN-NVSE/functions_jip/jip_fn_quest.h (GPL-3.0) and FalloutNVAccess (MIT).
  ThisCall<void>(0x60F110, quest, &player->questTargetList, &player->questObjectiveList);
}

// References the active quest objectives point at, and the doors on the way to targets in other areas.
std::unordered_set<uint32_t> CollectQuestTargetIds() {
  std::unordered_set<uint32_t> ids;
  auto *player = PlayerCharacter::GetSingleton();
  if (!player)
    return ids;
  for (auto iter = player->questObjectiveList.Begin(); !iter.End(); ++iter) {
    auto *objective = iter.Get();
    if (!objective || !objective->quest ||
        (objective->status & kObjectiveDisplayMask) != BGSQuestObjective::eQObjStatus_displayed ||
        (objective->quest->flags & kQuestFlagFinished))
      continue;
    for (auto targetIter = objective->targets.Begin(); !targetIter.End(); ++targetIter) {
      auto *target = targetIter.Get();
      if (!IsUsableTarget(target))
        continue;
      ids.insert(target->target->GetFormID());
      if (auto *door = FindEntryDoor(target))
        ids.insert(door->GetFormID());
    }
  }
  return ids;
}

std::vector<ObjectEntry> ScanObjects(float radius, const std::unordered_set<uint32_t> &questTargets = {}) {
  std::vector<ObjectEntry> objects;
  auto *player = PlayerCharacter::GetSingleton();
  if (!player)
    return objects;

  WorldUtils::ForEachLoadedReference([&](TESObjectREFR *ref, TESObjectCELL *cell) {
    if (ref == player)
      return;
    // Cheap checks first: this walks every loaded reference and naming one is a call into the engine.
    const Objects::Classification classification = WorldUtils::ClassifyObject(ref);
    if (classification.category == Objects::Category::None || !classification.interactable)
      return;
    const float distance = Distance3D(player->GetPos(), ref->GetPos());
    if (!std::isfinite(distance) || distance > radius)
      return;
    const char *name = ref->GetFullName();
    if (!name || !name[0])
      return;
    objects.push_back({{ref->GetFormID(), cell->GetFormID(), name},
                       0,
                       distance,
                       classification.category,
                       questTargets.contains(ref->GetFormID())});
  });

  std::sort(objects.begin(), objects.end(), [](const ObjectEntry &left, const ObjectEntry &right) {
    if (left.distance != right.distance)
      return left.distance < right.distance;
    return left.referenceFormId < right.referenceFormId;
  });
  return objects;
}

std::vector<QuestEntry> BuildQuestCatalogEntries() {
  std::vector<QuestEntry> quests;
  auto *player = PlayerCharacter::GetSingleton();
  if (!player)
    return quests;

  for (auto objectiveIter = player->questObjectiveList.Begin(); !objectiveIter.End(); ++objectiveIter) {
    auto *objective = objectiveIter.Get();
    if (!objective || !objective->quest ||
        (objective->status & kObjectiveDisplayMask) != BGSQuestObjective::eQObjStatus_displayed ||
        (objective->quest->flags & kQuestFlagFinished))
      continue;
    const std::string description = QuestName(objective->quest) + ": " + ObjectiveText(objective);
    const Quests::Category category = QuestCategory(objective->quest);
    for (auto targetIter = objective->targets.Begin(); !targetIter.End(); ++targetIter) {
      auto *target = targetIter.Get();
      if (!IsUsableTarget(target))
        continue;
      const bool sameSpace = IsInSameTravelSpace(player, target->target);
      const float distance = sameSpace ? Distance3D(player->GetPos(), target->target->GetPos()) : 0.0f;
      QuestEntry entry{
          {objective->quest->GetFormID(), objective->objectiveId, target->target->GetFormID(), description},
          0,
          objective->quest->priority,
          distance,
          sameSpace};
      if (!sameSpace) {
        entry.destinationName = PlaceName(target->target);
        if (auto *door = FindEntryDoor(target)) {
          entry.hasDoor = true;
          const char *doorName = door->GetFullName();
          entry.doorName = doorName ? doorName : "";
          if (IsInSameTravelSpace(player, door))
            entry.doorDistance = Distance3D(player->GetPos(), door->GetPos());
        }
      }
      entry.rank = Quests::CategoryRank(category.kind);
      quests.push_back(std::move(entry));
    }
  }

  // The same order query_quests shows them in (grouped by quest), so the ids read top to bottom.
  std::sort(quests.begin(), quests.end(), [](const QuestEntry &left, const QuestEntry &right) {
    return Quests::ListedBefore({left.rank, left.priority, left.questFormId, left.objectiveId, left.targetFormId},
                                {right.rank, right.priority, right.questFormId, right.objectiveId, right.targetFormId});
  });
  for (size_t index = 0; index < quests.size(); ++index)
    quests[index].id = static_cast<int>(index + 1);
  return quests;
}

// Says where the objective is and what it takes to get there. Distances are straight-line; for another area the
// distance is to the door, since the objective itself is somewhere beyond it.
std::string DescribeQuestLocation(const QuestEntry &entry) {
  std::ostringstream text;
  if (entry.sameTravelSpace) {
    text << "in your current area, " << Units::FormatDistance(entry.distance) << " away";
    return text.str();
  }
  text << "NOT in your current area";
  if (!entry.destinationName.empty())
    text << " (it is in " << entry.destinationName << ")";
  if (!entry.hasDoor) {
    text << ": you have to go to another area to reach it, but the door to use is not known";
    return text.str();
  }
  text << ": you have to enter a door to get there. The door"
       << (entry.doorName.empty() ? std::string() : " \"" + entry.doorName + "\"");
  if (entry.doorDistance >= 0.0f)
    text << " is " << Units::FormatDistance(entry.doorDistance) << " away from you";
  else
    text << " is not in your current area, so you need to travel to another area first";
  text << "; the objective itself is further, beyond it";
  return text.str();
}

std::string ValidQuestIds() {
  std::vector<int> ids;
  for (const auto &entry : g_quests)
    ids.push_back(entry.id);
  return Actions::FormatValidIds("quest", ids, "query_quests");
}

std::string ValidObjectIds() {
  std::vector<int> ids;
  for (const auto &entry : g_objects)
    ids.push_back(entry.id);
  return Actions::FormatValidIds("nearby object", ids, "query_nearby");
}

void ObserveQuests() {
  auto *player = PlayerCharacter::GetSingleton();
  if (!player)
    return;
  std::unordered_map<uint64_t, ObjectiveObservation> currentObjectives;
  std::unordered_map<uint32_t, uint8_t> currentQuestFlags;
  std::vector<std::string> notifications;

  for (auto iter = player->questObjectiveList.Begin(); !iter.End(); ++iter) {
    auto *objective = iter.Get();
    if (!objective || !objective->quest)
      continue;
    const uint32_t questId = objective->quest->GetFormID();
    const uint64_t key = (static_cast<uint64_t>(questId) << 32) | objective->objectiveId;
    ObjectiveObservation observation{objective->status, objective->quest->flags,
                                     QuestName(objective->quest) + ": " + ObjectiveText(objective)};
    currentObjectives.emplace(key, observation);
    currentQuestFlags[questId] = objective->quest->flags;

    if (!g_observationInitialized)
      continue;
    auto previous = g_objectiveObservations.find(key);
    if (previous == g_objectiveObservations.end()) {
      if ((observation.status & kObjectiveDisplayMask) == BGSQuestObjective::eQObjStatus_displayed)
        notifications.push_back("New quest objective: " + observation.description);
    } else if (!(previous->second.status & BGSQuestObjective::eQObjStatus_completed) &&
               (observation.status & BGSQuestObjective::eQObjStatus_completed)) {
      notifications.push_back("Quest objective completed: " + observation.description);
    }
  }

  if (g_observationInitialized) {
    auto reportFlagChange = [&](uint32_t questId, uint8_t previous, uint8_t flags) {
      auto *quest = LookupQuest(questId);
      if (!(previous & kQuestFlagCompleted) && (flags & kQuestFlagCompleted)) {
        notifications.push_back("Quest completed: " + QuestName(quest));
        _MESSAGE("Quest completed: %s (%08X)", QuestName(quest).c_str(), questId);
      }
      if (!(previous & kQuestFlagFailed) && (flags & kQuestFlagFailed)) {
        notifications.push_back("Quest failed: " + QuestName(quest));
        _MESSAGE("Quest failed: %s (%08X)", QuestName(quest).c_str(), questId);
      }
    };
    for (const auto &[questId, flags] : currentQuestFlags) {
      const auto previous = g_questFlags.find(questId);
      reportFlagChange(questId, previous != g_questFlags.end() ? previous->second : flags, flags);
    }
    // The engine may drop a finished quest's objectives together with the quest; its form still has the final flags.
    for (const auto &[questId, previousFlags] : g_questFlags) {
      if (currentQuestFlags.contains(questId))
        continue;
      auto *quest = LookupQuest(questId);
      _MESSAGE("Quest %08X left the objective list (flags %02X -> %02X)", questId, previousFlags,
               quest ? quest->flags : 0);
      if (quest)
        reportFlagChange(questId, previousFlags, quest->flags);
    }
  }

  g_objectiveObservations = std::move(currentObjectives);
  g_questFlags = std::move(currentQuestFlags);
  g_observationInitialized = true;
  if (!notifications.empty()) {
    std::ostringstream context;
    context << "## Quest updates";
    for (const auto &notification : notifications)
      context << "\n- " << notification;
    NeuroSDK::SendContext(context.str().c_str(), false);
  }
}

void ClearCurrentQuestRoute() {
  g_currentQuestRoute.reset();
  g_completedQuestStep = 0;
  g_questResolveTime = 0.0f;
}

bool IsQuestActiveInLog(uint32_t questFormId) {
  auto *player = PlayerCharacter::GetSingleton();
  auto *quest = LookupQuest(questFormId);
  if (!player || !quest || (quest->flags & kQuestFlagFinished))
    return false;
  for (auto iter = player->questObjectiveList.Begin(); !iter.End(); ++iter) {
    auto *objective = iter.Get();
    if (objective && objective->quest == quest &&
        (objective->status & kObjectiveDisplayMask) == BGSQuestObjective::eQObjStatus_displayed)
      return true;
  }
  return false;
}

Quests::QuestOverviewInput ReadQuestOverview(TESQuest *quest) {
  Quests::QuestOverviewInput overview;
  if (!quest)
    return overview;
  overview.questFormId = quest->GetFormID();
  overview.questName = QuestName(quest);
  overview.category = QuestCategory(quest).label;

  auto *player = PlayerCharacter::GetSingleton();
  if (!player)
    return overview;

  std::unordered_set<std::string> seenCompleted;
  std::unordered_set<std::string> seenActive;
  for (auto iter = player->questObjectiveList.Begin(); !iter.End(); ++iter) {
    auto *objective = iter.Get();
    if (!objective || objective->quest != quest)
      continue;
    const uint32_t displayStatus = objective->status & kObjectiveDisplayMask;
    if ((displayStatus & BGSQuestObjective::eQObjStatus_displayed) == 0)
      continue;
    const std::string text = ObjectiveText(objective);
    if ((displayStatus & BGSQuestObjective::eQObjStatus_completed) != 0) {
      if (seenCompleted.insert(text).second)
        overview.completedObjectives.push_back(text);
    } else if (seenActive.insert(text).second) {
      overview.activeObjectives.push_back(text);
    }
  }
  return overview;
}

std::string CurrentObjectiveHighlight(uint32_t questFormId) {
  if (g_currentQuestRoute && g_currentQuestRoute->questFormId == questFormId) {
    if (auto *objective = FindObjective(g_currentQuestRoute->questFormId, g_currentQuestRoute->objectiveId))
      return ObjectiveText(objective);
  }
  if (g_selectedObjective && g_selectedObjective->questFormId == questFormId) {
    if (auto *objective = FindObjective(g_selectedObjective->questFormId, g_selectedObjective->objectiveId);
        objective && (objective->status & kObjectiveDisplayMask) == BGSQuestObjective::eQObjStatus_displayed)
      return ObjectiveText(objective);
  }
  return {};
}

Quests::CourseChangeController::SwitchInput BuildSwitchInput(uint32_t targetQuestId) {
  const uint32_t routeQuestId = g_currentQuestRoute ? g_currentQuestRoute->questFormId : 0;
  const uint32_t followedId = g_courseChange.FollowedQuestFormId();
  return {.currentRouteQuestId = routeQuestId,
          .followedQuestStillActive = followedId != 0 && IsQuestActiveInLog(followedId),
          .targetQuestId = targetQuestId,
          .gameplayBlocked = g_gameplayBlocked || Menus::PipBoyHandler::IsExecuting(),
          .forceOutstanding = Actions::ActionWindow::ForceOutstanding()};
}

bool RevalidateQuestTarget(const QuestSelection &selection, std::string &error) {
  if (!ValidateQuestAction(error))
    return false;
  auto *objective = FindObjective(selection.questFormId, selection.objectiveId);
  auto *target = LookupReference(selection.targetFormId);
  auto *quest = LookupQuest(selection.questFormId);
  if (!quest || (quest->flags & kQuestFlagFinished) || !objective || !target ||
      !FindObjectiveTarget(objective, selection.targetFormId) ||
      (objective->status & kObjectiveDisplayMask) != BGSQuestObjective::eQObjStatus_displayed) {
    error = "That quest target is no longer active. Run query_quests again.";
    return false;
  }
  return true;
}

void CloseConfirmWindow() {
  if (g_confirmWindow && g_confirmWindow->Cancel())
    g_confirmWindow.reset();
}

void ApplyQuestSelection(const QuestSelection &selection, bool sendContext) {
  auto *quest = LookupQuest(selection.questFormId);
  if (!quest)
    return;
  auto *player = PlayerCharacter::GetSingleton();
  const uint32_t previousQuestId = player && player->activeQuest ? player->activeQuest->GetFormID() : 0;
  const std::string previousQuestName = player && player->activeQuest ? QuestName(player->activeQuest) : std::string{};
  const bool stoppedRoute =
      g_currentQuestRoute.has_value() || (Walker::IsActive() && Walker::GetOwner() == Walker::Owner::Quest);
  if (Walker::IsActive() && Walker::GetOwner() == Walker::Owner::Quest)
    Walker::Stop();
  ClearCurrentQuestRoute();
  g_selectedObjective = selection;
  ActivateQuest(quest);
  if (sendContext) {
    const std::string context =
        Quests::FormatSelectQuestMessage(previousQuestId, previousQuestName, stoppedRoute, selection.questFormId,
                                         QuestName(quest), selection.description);
    NeuroSDK::SendContext(context.c_str(), true);
  }
}

void ProcessQuestConfirmation(bool gameplayBlocked) {
  if (g_confirmWindow && g_confirmWindow->GetState() == Actions::ActionWindow::State::Ended)
    g_confirmWindow.reset();
  if (g_confirmWindow && g_confirmWindow->GetState() == Actions::ActionWindow::State::Closing)
    CloseConfirmWindow();

  if (!g_courseChange.HasPendingConfirmation()) {
    const uint32_t routeQuestId = g_currentQuestRoute ? g_currentQuestRoute->questFormId : 0;
    const uint32_t followedId = g_courseChange.FollowedQuestFormId();
    g_courseChange.ClearStaleFollowedIfInactive(followedId != 0 && IsQuestActiveInLog(followedId), routeQuestId);
    return;
  }

  if (Actions::ActionRegistry::Get().HasPendingResult("confirm_quest_change"))
    return;

  const uint32_t oldId = g_courseChange.PendingOldQuestFormId();
  const bool oldActive =
      (g_currentQuestRoute && g_currentQuestRoute->questFormId == oldId) || IsQuestActiveInLog(oldId);
  std::string ignored;
  const bool targetValid =
      g_pendingConfirmSelection.has_value() && RevalidateQuestTarget(*g_pendingConfirmSelection, ignored);
  const auto tick = g_courseChange.EvaluatePendingState(oldActive, targetValid,
                                                        gameplayBlocked || Menus::PipBoyHandler::IsExecuting());
  if (tick.outcome != Quests::CourseChangeController::TickOutcome::None) {
    g_pendingConfirmSelection.reset();
    CloseConfirmWindow();
    _MESSAGE("Quest change confirmation ended (outcome=%d)", static_cast<int>(tick.outcome));
    if (!tick.contextMessage.empty())
      NeuroSDK::SendContext(tick.contextMessage.c_str(), true);
  }
}

void ProcessWalkerEvents() {
  for (auto &event : Walker::TakeEvents()) {
    // CombatHandler closes in on its target constantly; only a failed approach is worth telling Neuro about. The
    // engagement that asked for the walk ends on it and puts the reason into its own stop message.
    if (event.owner == Walker::Owner::Combat) {
      if (event.type != Walker::EventType::Failed)
        continue;
      if (CombatHandler::ReportApproachFailure(
              WalkerLogic::DescribeFailure(event.reason, event.description, event.detail)))
        continue;
    }
    if (event.owner == Walker::Owner::Quest) {
      if (event.type == Walker::EventType::Completed)
        g_completedQuestStep = event.targetFormId;
      else if (event.type == Walker::EventType::Failed)
        ClearCurrentQuestRoute();
    }
    if (event.owner == Walker::Owner::Exploration && event.type == Walker::EventType::Completed) {
      g_recentExploration.push_back(event.targetFormId);
      if (g_recentExploration.size() > kRecentExplorationLimit)
        g_recentExploration.erase(g_recentExploration.begin());
    }

    std::string message;
    bool silent = true;
    switch (event.type) {
    case Walker::EventType::Failed:
      message = WalkerLogic::DescribeFailure(event.reason, event.description, event.detail);
      silent = false;
      break;
    case Walker::EventType::Progress:
      // A long walk would otherwise be silent after "Started": remind her where it stands.
      message = WalkerLogic::DescribeProgress(event.owner == Walker::Owner::Quest,
                                              event.owner == Walker::Owner::Exploration, event.description,
                                              event.walkedDistance, event.walkSeconds, event.remainingDistance);
      silent = false;
      break;
    case Walker::EventType::Paused:
      message = WalkerLogic::DescribePause(event.description, event.detail);
      break;
    case Walker::EventType::Started:
    case Walker::EventType::Completed:
      message = std::move(event.message);
      if (event.owner == Walker::Owner::Quest && g_currentQuestRoute &&
          IsDoorStep(event.targetFormId, *g_currentQuestRoute)) {
        const std::string door = DoorLabel(LookupReference(event.targetFormId));
        if (event.type == Walker::EventType::Started)
          message = "Heading to " + door + " to enter another area. The objective itself, " +
                    g_currentQuestRoute->description + ", is beyond it.";
        else
          message = "Reached and used " + door + ". That was only the door on the way: the objective " +
                    g_currentQuestRoute->description + " is NOT done yet, and the route continues on its own.";
      }
      break;
    }
    NeuroSDK::SendContext(message.c_str(), silent);
  }
}

// A "You are now ..." line when the place changed and stayed changed (see Location::PlaceTracker). Only runs while
// gameplay is unblocked, so a load screen or a door transition is over before the line is considered.
void ObservePlace() {
  const auto now = std::chrono::steady_clock::now();
  if (now < g_nextPlaceObservation)
    return;
  g_nextPlaceObservation = now + kPlaceObservationInterval;
  const float elapsed = g_lastPlaceObservation.time_since_epoch().count() == 0
                            ? 0.0f
                            : std::min(std::chrono::duration<float>(now - g_lastPlaceObservation).count(), 2.0f);
  g_lastPlaceObservation = now;
  const auto place = ReadPlace();
  if (!place)
    return;
  if (auto line = g_place.Update(*place, elapsed)) {
    _MESSAGE("Location: %s", line->c_str());
    NeuroSDK::SendContext(line->c_str(), false);
  }
}

// The unprompted "you see" summary (todo 28). Quiet while a menu is up (the caller), during a fight, while a force is
// outstanding or the Pip-Boy is being driven; the memory of what was seen follows the space (interior cell or
// worldspace), so a door or a load starts it over.
void ObserveSurroundings() {
  const auto now = std::chrono::steady_clock::now();
  if (now < g_nextSeeObservation)
    return;
  g_nextSeeObservation = now + kSeeObservationInterval;
  auto *player = PlayerCharacter::GetSingleton();
  auto *cell = player ? player->GetParentCell() : nullptr;
  if (!cell || player->GetDead() || CombatHandler::IsInCombat() || CombatHandler::IsEngaged() ||
      Actions::ActionWindow::ForceOutstanding() || Menus::PipBoyHandler::IsExecuting())
    return;
  const float elapsed = g_lastSeeObservation.time_since_epoch().count() == 0
                            ? 0.0f
                            : std::min(std::chrono::duration<float>(now - g_lastSeeObservation).count(), 5.0f);
  g_lastSeeObservation = now;

  auto *worldSpace = cell->GetWorldSpace();
  const uint32_t space = cell->IsInterior() || !worldSpace ? cell->GetFormID() : worldSpace->GetFormID();
  if (space != g_seeSpace) {
    g_seeSpace = space;
    g_see.Reset();
  }

  std::vector<Context::SeenObject> inRange;
  for (const auto &entry : ScanObjects(kSeeRadius, CollectQuestTargetIds())) {
    if (Context::IsNotable(entry.category, entry.questTarget))
      inRange.push_back({entry.referenceFormId, entry.category, entry.name, entry.distance, entry.questTarget});
  }
  if (auto message = g_see.Update(inRange, elapsed)) {
    _DMESSAGE("You-see push (%s)", message->silent ? "silent" : "quest target");
    NeuroSDK::SendContext(message->text.c_str(), message->silent);
  }
}

void ContinueCurrentQuest() {
  if (!g_currentQuestRoute)
    return;
  auto *player = PlayerCharacter::GetSingleton();
  auto *quest = LookupQuest(g_currentQuestRoute->questFormId);
  if (!player || !quest || player->activeQuest != quest) {
    ClearCurrentQuestRoute();
    return;
  }
  auto *objective = FindObjective(g_currentQuestRoute->questFormId, g_currentQuestRoute->objectiveId);
  if (!objective || (quest->flags & kQuestFlagFinished) ||
      (objective->status & kObjectiveDisplayMask) != BGSQuestObjective::eQObjStatus_displayed) {
    ClearCurrentQuestRoute();
    return;
  }
  auto *target = ResolveQuestTarget(objective, g_currentQuestRoute->targetFormId);
  if (!target) {
    g_questResolveTime += TimeUtils::FrameSeconds();
    if (g_questResolveTime >= kQuestResolveTimeout) {
      NeuroSDK::SendContext(
          ("Could not resolve the next route step for " + g_currentQuestRoute->description + ".").c_str(), false);
      ClearCurrentQuestRoute();
    }
    return;
  }
  g_questResolveTime = 0.0f;
  if (target->GetFormID() == g_completedQuestStep)
    return;
  if (Walker::IsActive() && Walker::GetOwner() != Walker::Owner::Quest)
    return;
  if (!Walker::IsActive() || Walker::GetTargetFormId() != target->GetFormID()) {
    g_completedQuestStep = 0;
    const Walker::Intent intent =
        Walker::CanInteract(target->GetFormID()) ? Walker::Intent::Interact : Walker::Intent::Move;
    if (!Walker::Start(target->GetFormID(), intent, Walker::Owner::Quest,
                       StepDescription(target, *g_currentQuestRoute))) {
      NeuroSDK::SendContext(
          ("Could not start the next route step for " + g_currentQuestRoute->description + ".").c_str(), false);
      ClearCurrentQuestRoute();
    }
  }
}

} // namespace

void Process(bool gameplayBlocked) {
  g_gameplayBlocked = gameplayBlocked;
  if (!g_ready || !PlayerCharacter::GetSingleton()) {
    g_worldActions.Unregister();
    g_questActions.Unregister();
    g_moveActions.Unregister();
    CloseConfirmWindow();
    return;
  }
  BuildActions();
  // Menus are meaningful availability boundaries, not a reason to expose unusable world actions.
  // Quest inspection/selection remains useful in menus; unchanged frames send no registration messages.
  g_worldActions.Sync(!gameplayBlocked);
  g_questActions.Register();
  g_moveActions.Register();
  ProcessQuestConfirmation(gameplayBlocked);
  ProcessWalkerEvents();
  if (gameplayBlocked)
    return;
  ObservePlace();
  ObserveSurroundings();
  // Quest state is compared against the previous snapshot, so a sparse sample loses no transitions.
  const auto now = std::chrono::steady_clock::now();
  if (now >= g_nextQuestObservation) {
    ObserveQuests();
    g_nextQuestObservation = now + kQuestObservationInterval;
  }
  ContinueCurrentQuest();
}

void SetReady(bool ready) {
  g_ready = ready;
  if (!ready)
    Reset();
}

bool IsReady() { return g_ready && PlayerCharacter::GetSingleton(); }

bool ValidateQuestAction(std::string &error) {
  if (!g_ready || !PlayerCharacter::GetSingleton()) {
    error = "Quest actions are unavailable until a game is loaded.";
    return false;
  }
  return true;
}

bool ValidateGameplayAction(std::string &error) {
  if (!ValidateQuestAction(error))
    return false;
  if (g_gameplayBlocked || Menus::PipBoyHandler::IsExecuting()) {
    error = "Gameplay actions are unavailable while a menu is open. Finish or close the current menu first.";
    return false;
  }
  return true;
}

void Reset(bool connectionLost) {
  // Unbind immediately; on disconnect startup clears server state, so abandon without queuing spurious unregisters.
  if (connectionLost) {
    g_worldActions.Abandon();
    g_questActions.Abandon();
    g_moveActions.Abandon();
  } else {
    g_worldActions.Unregister();
    g_questActions.Unregister();
    g_moveActions.Unregister();
  }
  if (g_confirmWindow) {
    if (connectionLost)
      g_confirmWindow->Abandon();
    else
      g_confirmWindow->Release();
    g_confirmWindow.reset();
  }
  g_courseChange.Reset();
  g_questOverviews.Reset();
  g_pendingConfirmSelection.reset();
  g_gameplayBlocked = true;
  g_quests.clear();
  g_objects.clear();
  ClearCurrentQuestRoute();
  g_recentExploration.clear();
  g_selectedObjective.reset();
  g_objectiveObservations.clear();
  g_questFlags.clear();
  g_observationInitialized = false;
  g_nextQuestObservation = {};
  g_place.Reset();
  g_nextPlaceObservation = {};
  g_lastPlaceObservation = {};
  g_see.ResetAll();
  g_seeSpace = 0;
  g_nextSeeObservation = {};
  g_lastSeeObservation = {};
}

std::string BuildGreeting() {
  if (!IsReady())
    return {};
  std::string location;
  if (const auto place = ReadPlace())
    location = "You are currently " + Location::DescribePlace(*place) + ".";
  return Context::BuildGreeting(location);
}

std::string BuildFreshStatus() {
  if (!g_ready || !PlayerCharacter::GetSingleton())
    return {};

  constexpr size_t kMaxObjectivesListed = 5;
  std::ostringstream status;
  status << "## Status after reconnecting\n"
         << "Your connection to the game was restored. Anything that happened while you were disconnected was not "
            "reported to you; this is where things stand now.";
  status << "\n\n" << BuildGreeting();
  status << "\n\n" << CombatHandler::BuildPlayerStatus();

  // Names only: this must not rebuild the query_quests catalog, whose ids Neuro may already be using.
  status << "\n\n## Active quest objectives";
  size_t listed = 0;
  size_t total = 0;
  auto *player = PlayerCharacter::GetSingleton();
  for (auto iter = player->questObjectiveList.Begin(); !iter.End(); ++iter) {
    auto *objective = iter.Get();
    if (!objective || !objective->quest ||
        (objective->status & kObjectiveDisplayMask) != BGSQuestObjective::eQObjStatus_displayed ||
        (objective->quest->flags & kQuestFlagFinished))
      continue;
    ++total;
    if (listed < kMaxObjectivesListed) {
      status << "\n- " << QuestName(objective->quest) << ": " << ObjectiveText(objective);
      ++listed;
    }
  }
  if (total == 0)
    status << "\n- None.";
  else if (total > listed)
    status << "\n- and " << (total - listed) << " more (use query_quests)";
  return status.str();
}

namespace {

// The quest already selected in the Pip-Boy (`player->activeQuest`), for the top line of query_quests. The objective is
// the one Neuro picked with select_quest if it is still displayed, otherwise the quest's only displayed objective;
// with several and no pick it is left out rather than guessed. Also carries what select_quest picked (to tag its list
// entry) and whether the quest route is running.
std::optional<Quests::SelectedQuest> ReadSelectedQuest() {
  auto *player = PlayerCharacter::GetSingleton();
  auto *quest = player ? player->activeQuest : nullptr;
  if (!quest || (quest->flags & kQuestFlagFinished))
    return std::nullopt;

  const uint32_t questFormId = quest->GetFormID();
  Quests::SelectedQuest selected{QuestName(quest), {}, questFormId};
  selected.routeRunning = g_currentQuestRoute && g_currentQuestRoute->questFormId == questFormId;
  if (g_selectedObjective && g_selectedObjective->questFormId == questFormId)
    selected.chosen = Quests::Chosen{g_selectedObjective->objectiveId, g_selectedObjective->targetFormId};
  BGSQuestObjective *only = nullptr;
  size_t displayed = 0;
  for (auto iter = player->questObjectiveList.Begin(); !iter.End(); ++iter) {
    auto *objective = iter.Get();
    if (!objective || objective->quest != quest ||
        (objective->status & kObjectiveDisplayMask) != BGSQuestObjective::eQObjStatus_displayed)
      continue;
    if (g_selectedObjective && g_selectedObjective->questFormId == quest->GetFormID() &&
        g_selectedObjective->objectiveId == objective->objectiveId) {
      selected.objective = ObjectiveText(objective);
      return selected;
    }
    only = objective;
    ++displayed;
  }
  if (displayed == 1)
    selected.objective = ObjectiveText(only);
  return selected;
}

} // namespace

Actions::PreparedAction PrepareQueryQuests() {
  std::string error;
  if (!ValidateQuestAction(error))
    return Actions::PreparedAction::Failure(std::move(error));
  auto catalog = BuildQuestCatalogEntries();
  std::vector<Quests::Row> rows;
  rows.reserve(catalog.size());
  std::unordered_set<uint64_t> listedObjectives;
  const auto objectiveKey = [](uint32_t questFormId, uint32_t objectiveId) {
    return (static_cast<uint64_t>(questFormId) << 32) | objectiveId;
  };
  // One category per quest, and one log line per quest so the main-quest editor IDs can be collected in game (todo 04).
  std::unordered_map<uint32_t, Quests::Category> categories;
  const auto categoryOf = [&categories](TESQuest *quest) -> const Quests::Category & {
    const uint32_t formId = quest ? quest->GetFormID() : 0;
    auto found = categories.find(formId);
    if (found != categories.end())
      return found->second;
    const Quests::Category category = QuestCategory(quest);
    _DMESSAGE("Quest %08X \"%s\" editor=%s plugin=%s priority=%u category=%s", formId, QuestName(quest).c_str(),
              QuestEditorId(quest).c_str(), QuestPluginFile(quest).c_str(), quest ? quest->priority : 0u,
              category.label.c_str());
    return categories.emplace(formId, category).first->second;
  };
  for (const auto &entry : catalog) {
    auto *quest = LookupQuest(entry.questFormId);
    rows.push_back({{entry.rank, entry.priority, entry.questFormId, entry.objectiveId, entry.targetFormId},
                    QuestName(quest),
                    categoryOf(quest).label,
                    ObjectiveText(FindObjective(entry.questFormId, entry.objectiveId)),
                    entry.id,
                    DescribeQuestLocation(entry)});
    listedObjectives.insert(objectiveKey(entry.questFormId, entry.objectiveId));
  }

  // Displayed objectives with no usable target (no map marker) have no catalog entry; list them without an id so
  // Neuro still sees the whole quest.
  if (auto *player = PlayerCharacter::GetSingleton()) {
    for (auto iter = player->questObjectiveList.Begin(); !iter.End(); ++iter) {
      auto *objective = iter.Get();
      if (!objective || !objective->quest ||
          (objective->status & kObjectiveDisplayMask) != BGSQuestObjective::eQObjStatus_displayed ||
          (objective->quest->flags & kQuestFlagFinished))
        continue;
      const uint32_t questFormId = objective->quest->GetFormID();
      if (!listedObjectives.insert(objectiveKey(questFormId, objective->objectiveId)).second)
        continue;
      const Quests::Category &category = categoryOf(objective->quest);
      rows.push_back(
          {{Quests::CategoryRank(category.kind), objective->quest->priority, questFormId, objective->objectiveId, 0},
           QuestName(objective->quest),
           category.label,
           ObjectiveText(objective),
           0,
           {}});
    }
  }

  std::string listing = Quests::BuildQuestListing(ReadSelectedQuest(), std::move(rows));
  return Actions::PreparedAction::Success(
      [catalog = std::move(catalog)]() mutable { g_quests = std::move(catalog); },
      Actions::Revalidator([](std::string &revalidationError) { return ValidateQuestAction(revalidationError); }),
      std::move(listing));
}

bool ValidateQuestSelection(int id, QuestSelection &selection, std::string &error) {
  if (!ValidateQuestAction(error))
    return false;
  auto entry = std::find_if(g_quests.begin(), g_quests.end(), [id](const QuestEntry &quest) { return quest.id == id; });
  if (entry == g_quests.end()) {
    error = ValidQuestIds();
    return false;
  }
  selection = *entry;
  return RevalidateQuestSelection(selection, error);
}

bool RevalidateQuestSelection(const QuestSelection &selection, std::string &error) {
  if (!RevalidateQuestTarget(selection, error))
    return false;
  const auto decision = g_courseChange.EvaluateSwitch(BuildSwitchInput(selection.questFormId));
  if (decision == Quests::CourseChangeController::SwitchDecision::RejectPendingConfirmation ||
      decision == Quests::CourseChangeController::SwitchDecision::RejectForceBusy ||
      decision == Quests::CourseChangeController::SwitchDecision::RejectMenuOpen) {
    error = Quests::CourseChangeController::RejectionMessage(decision);
    return false;
  }
  return true;
}

void SelectQuest(const QuestSelection &selection) {
  auto *quest = LookupQuest(selection.questFormId);
  if (!quest)
    return;

  const auto switchInput = BuildSwitchInput(selection.questFormId);
  const auto decision = g_courseChange.EvaluateSwitch(switchInput);
  if (decision == Quests::CourseChangeController::SwitchDecision::Immediate) {
    g_courseChange.ClearStaleFollowedIfInactive(switchInput.followedQuestStillActive, switchInput.currentRouteQuestId);
    ApplyQuestSelection(selection, true);
    return;
  }
  if (decision != Quests::CourseChangeController::SwitchDecision::NeedConfirmation) {
    const std::string reason = Quests::CourseChangeController::RejectionMessage(decision);
    if (!reason.empty())
      NeuroSDK::SendContext(("## Quest change\n" + reason).c_str(), false);
    return;
  }

  const uint32_t oldQuestId =
      g_currentQuestRoute ? g_currentQuestRoute->questFormId : g_courseChange.FollowedQuestFormId();
  auto *oldQuest = LookupQuest(oldQuestId);
  if (!oldQuest) {
    g_courseChange.ClearStaleFollowedIfInactive(false, 0);
    ApplyQuestSelection(selection, true);
    return;
  }

  const bool oldRouteRunning = g_currentQuestRoute && g_currentQuestRoute->questFormId == oldQuestId;
  Quests::CourseChangeController::ConfirmationRequest request;
  request.oldQuestFormId = oldQuestId;
  request.oldOverview = ReadQuestOverview(oldQuest);
  request.oldObjective = CurrentObjectiveHighlight(oldQuestId);
  request.oldRouteRunning = oldRouteRunning;
  request.newQuestFormId = selection.questFormId;
  request.newOverview = ReadQuestOverview(quest);
  request.newObjective = ObjectiveText(FindObjective(selection.questFormId, selection.objectiveId));
  request.newDescription = selection.description;

  const auto prompt = g_courseChange.BeginConfirmation(request);
  g_pendingConfirmSelection = selection;

  g_confirmWindow = std::make_unique<Actions::ActionWindow>();
  g_confirmWindow->Add(std::make_unique<Actions::Gameplay::ConfirmQuestChangeAction>(prompt.generation))
      .SetForce(prompt.query, prompt.state, NeuroSDK::ActionPriority::Medium, /*ephemeralContext=*/false);
  if (!g_confirmWindow->Register()) {
    _WARNING("Failed to register confirm_quest_change window (old=%08X new=%08X)", oldQuestId, selection.questFormId);
    g_courseChange.AbortPendingConfirmation();
    g_pendingConfirmSelection.reset();
    if (g_confirmWindow->GetState() != Actions::ActionWindow::State::Closing)
      g_confirmWindow.reset();
    NeuroSDK::SendContext("## Quest change\nCould not ask for confirmation right now. Keeping your current quest.",
                          false);
    return;
  }

  // Both quests' Pip-Boy overviews were shown in the persistent confirmation state (todo 52 coordination).
  g_questOverviews.MarkShown(oldQuestId);
  g_questOverviews.MarkShown(selection.questFormId);
  _MESSAGE("Opened confirm_quest_change window (old=%08X new=%08X)", oldQuestId, selection.questFormId);
}

bool ValidateQuestChangeConfirmation(uint64_t generation, bool confirm, QuestChangeConfirmation &decision,
                                     std::string &error) {
  if (!ValidateQuestAction(error))
    return false;
  if (!g_courseChange.ValidatePending(generation, error) || !g_pendingConfirmSelection) {
    if (error.empty())
      error = "There is no active quest-change confirmation to answer.";
    return false;
  }
  if (confirm && !RevalidateQuestTarget(*g_pendingConfirmSelection, error))
    return false;
  decision = {.generation = generation, .confirm = confirm};
  return true;
}

bool RevalidateQuestChangeConfirmation(const QuestChangeConfirmation &decision, std::string &error) {
  QuestChangeConfirmation verified;
  return ValidateQuestChangeConfirmation(decision.generation, decision.confirm, verified, error);
}

void ExecuteQuestChangeConfirmation(const QuestChangeConfirmation &decision) {
  const uint32_t oldQuestId = g_courseChange.PendingOldQuestFormId();
  const bool oldRouteRunning = g_currentQuestRoute && g_currentQuestRoute->questFormId == oldQuestId;
  const std::optional<QuestSelection> target = g_pendingConfirmSelection;
  const auto result = g_courseChange.Resolve(decision.generation, decision.confirm, oldRouteRunning);
  g_pendingConfirmSelection.reset();
  if (!result.valid)
    return;
  if (result.accepted && target) {
    ApplyQuestSelection(*target, false);
    _MESSAGE("Confirmed quest change to %08X (%s)", target->questFormId, target->description.c_str());
  } else {
    _MESSAGE("Declined quest change; keeping %08X", oldQuestId);
  }
  if (!result.contextMessage.empty())
    NeuroSDK::SendContext(result.contextMessage.c_str(), true);
}

bool PrepareCurrentQuest(QuestSelection &selection, std::string &error) {
  if (!ValidateGameplayAction(error))
    return false;
  auto *player = PlayerCharacter::GetSingleton();
  auto *quest = player ? player->activeQuest : nullptr;
  if (!quest) {
    error = "No quest is currently selected. Use query_quests and select_quest first.";
    return false;
  }
  if (quest->flags & kQuestFlagFinished) {
    error = "The currently selected quest is already completed or failed.";
    return false;
  }

  // A quest can have several displayed objectives. The objective Neuro picked with select_quest is tried first (and
  // inside it the target she picked), then the others in the engine's order; the first one with a way to it wins.
  const bool hasChosen = g_selectedObjective && g_selectedObjective->questFormId == quest->GetFormID();
  std::vector<BGSQuestObjective *> objectives;
  for (auto objectiveIter = player->questObjectiveList.Begin(); !objectiveIter.End(); ++objectiveIter) {
    auto *objective = objectiveIter.Get();
    if (objective && objective->quest == quest &&
        (objective->status & kObjectiveDisplayMask) == BGSQuestObjective::eQObjStatus_displayed)
      objectives.push_back(objective);
  }
  if (hasChosen) {
    std::stable_partition(objectives.begin(), objectives.end(), [&](BGSQuestObjective *objective) {
      return objective->objectiveId == g_selectedObjective->objectiveId;
    });
  }
  for (auto *objective : objectives) {
    auto steps = CollectQuestSteps(objective, 0);
    if (hasChosen && objective->objectiveId == g_selectedObjective->objectiveId) {
      std::stable_partition(steps.begin(), steps.end(), [&](const QuestStep &step) {
        return step.target->target->GetFormID() == g_selectedObjective->targetFormId;
      });
    }
    if (steps.empty())
      continue;
    selection = {quest->GetFormID(), objective->objectiveId, steps.front().target->target->GetFormID(),
                 QuestName(quest) + ": " + ObjectiveText(objective)};
    return true;
  }

  error = objectives.empty() ? "The currently selected quest has no active objective."
                             : "The current quest objective has no reachable target.";
  return false;
}

bool RevalidateCurrentQuest(const QuestSelection &selection, std::string &error) {
  if (!ValidateGameplayAction(error))
    return false;
  auto *player = PlayerCharacter::GetSingleton();
  auto *quest = LookupQuest(selection.questFormId);
  if (!player || !quest || player->activeQuest != quest) {
    error = "The currently selected quest changed before execution.";
    return false;
  }
  if (!RevalidateQuestTarget(selection, error)) {
    error = "The current quest objective is no longer active.";
    return false;
  }
  auto *objective = FindObjective(selection.questFormId, selection.objectiveId);
  if (!ResolveQuestTarget(objective, selection.targetFormId)) {
    error = "The current quest objective no longer has a reachable route.";
    return false;
  }
  return true;
}

bool InterruptQuestRoute(WalkerLogic::Command command) {
  if (!g_currentQuestRoute || !WalkerLogic::EndsQuestRoute(command))
    return false;
  const std::string description = g_currentQuestRoute->description;
  // The route first: ContinueCurrentQuest() would restart the walk to the quest target on the next frame otherwise.
  ClearCurrentQuestRoute();
  if (Walker::IsActive() && Walker::GetOwner() == Walker::Owner::Quest)
    Walker::Stop(); // releases every held input
  _MESSAGE("Quest route interrupted by another command (%d): %s", static_cast<int>(command), description.c_str());
  NeuroSDK::SendContext(WalkerLogic::DescribeRouteInterrupted(description).c_str(), true);
  return true;
}

void DoCurrentQuest(const QuestSelection &selection) {
  ClearCurrentQuestRoute();
  g_currentQuestRoute = selection;
  auto *objective = FindObjective(selection.questFormId, selection.objectiveId);
  auto *target = ResolveQuestTarget(objective, selection.targetFormId);
  const Walker::Intent intent =
      target && Walker::CanInteract(target->GetFormID()) ? Walker::Intent::Interact : Walker::Intent::Move;
  if (!target ||
      !Walker::Start(target->GetFormID(), intent, Walker::Owner::Quest, StepDescription(target, selection))) {
    NeuroSDK::SendContext(("Could not begin following " + selection.description + ".").c_str(), false);
    ClearCurrentQuestRoute();
    return;
  }

  auto *quest = LookupQuest(selection.questFormId);
  g_courseChange.OnFollowStarted(selection.questFormId, QuestName(quest));
  if (quest && !g_questOverviews.HasShown(selection.questFormId)) {
    const std::string overview = Quests::FormatQuestOverview(ReadQuestOverview(quest));
    if (NeuroSDK::SendContext(overview.c_str(), true))
      g_questOverviews.MarkShown(selection.questFormId);
  }
}

Actions::PreparedAction PrepareQueryNearby(int page, const std::string &search) {
  std::string error;
  if (!ValidateGameplayAction(error))
    return Actions::PreparedAction::Failure(std::move(error));
  auto scanned = ScanObjects(kNearbyRadius, CollectQuestTargetIds());
  std::vector<Objects::Candidate> candidates;
  candidates.reserve(scanned.size());
  for (const auto &entry : scanned)
    candidates.push_back({entry.referenceFormId, entry.category, entry.distance, entry.questTarget});
  Objects::Rank(candidates, candidates.size());

  // Every ranked object keeps an id, not only the page shown: ids follow the ranking, so the same surroundings give
  // the same ids on every page and in every search, and an id from page 2 or a search result stays usable.
  std::vector<ObjectEntry> catalog;
  catalog.reserve(candidates.size());
  for (const auto &candidate : candidates) {
    auto found = std::find_if(scanned.begin(), scanned.end(),
                              [&](const ObjectEntry &entry) { return entry.referenceFormId == candidate.formId; });
    catalog.push_back(std::move(*found));
    catalog.back().id = static_cast<int>(catalog.size());
  }

  std::vector<Nearby::Entry> entries;
  entries.reserve(catalog.size());
  for (const auto &entry : catalog)
    entries.push_back({entry.name, Objects::CategoryName(entry.category)});
  const auto selected = Nearby::Select(entries, search);
  const auto shown = Nearby::PageSlice(selected, page);

  std::ostringstream context;
  context << "## Nearby objects";
  if (catalog.empty()) {
    context << "\n- None found in the loaded area.";
  } else if (selected.empty()) {
    context << "\n- " << Nearby::NoMatchNote(search);
  } else if (shown.empty()) {
    context << "\n- " << Nearby::MissingPageNote(page, selected.size(), search);
  } else {
    for (const size_t index : shown) {
      const auto &entry = catalog[index];
      context << "\n- `" << entry.id << "` - **" << Objects::CategoryName(entry.category) << "** - " << entry.name
              << " - " << Units::FormatDistance(entry.distance) << (entry.questTarget ? " - quest target" : "");
    }
    const std::string note = Nearby::ListingNote(page, selected.size(), search);
    if (!note.empty())
      context << "\n\n" << note;
  }
  return Actions::PreparedAction::Success(
      [catalog = std::move(catalog)]() mutable { g_objects = std::move(catalog); },
      Actions::Revalidator([](std::string &revalidationError) { return ValidateGameplayAction(revalidationError); }),
      context.str());
}

bool ValidateObjectSelection(int id, ObjectSelection &selection, std::string &error) {
  if (!ValidateGameplayAction(error))
    return false;
  auto entry =
      std::find_if(g_objects.begin(), g_objects.end(), [id](const ObjectEntry &object) { return object.id == id; });
  if (entry == g_objects.end()) {
    error = ValidObjectIds();
    return false;
  }
  selection = *entry;
  return RevalidateObjectSelection(selection, error);
}

bool RevalidateObjectSelection(const ObjectSelection &selection, std::string &error) {
  if (!ValidateGameplayAction(error))
    return false;
  auto *player = PlayerCharacter::GetSingleton();
  auto *ref = LookupReference(selection.referenceFormId);
  if (!player || !ref || !ref->GetParentCell() || ref->GetParentCell()->GetFormID() != selection.cellFormId ||
      !IsInSameTravelSpace(player, ref) || Distance3D(player->GetPos(), ref->GetPos()) > kExploreRadius) {
    error = selection.name + " is no longer available in the current area.";
    return false;
  }
  return true;
}

namespace {
// Walker refused a command the action had already accepted; Neuro hears why it never started.
void ReportStartFailure(const std::string &what) {
  NeuroSDK::SendContext(("Could not start " + what + ".").c_str(), false);
}
} // namespace

void StartObjectAction(const ObjectSelection &selection, Walker::Intent intent) {
  InterruptQuestRoute(intent == Walker::Intent::Interact ? WalkerLogic::Command::InteractWithObject
                                                         : WalkerLogic::Command::MoveToObject);
  if (!Walker::Start(selection.referenceFormId, intent, Walker::Owner::Object, selection.name))
    ReportStartFailure("moving to " + selection.name);
}

bool PrepareExploration(ObjectSelection &selection, std::string &error) {
  if (!ValidateGameplayAction(error))
    return false;
  auto candidates = ScanObjects(kExploreRadius);
  std::erase_if(candidates, [](const ObjectEntry &entry) {
    return entry.distance < kExploreMinimumDistance || std::find(g_recentExploration.begin(), g_recentExploration.end(),
                                                                 entry.referenceFormId) != g_recentExploration.end();
  });
  if (candidates.empty()) {
    error = "No unexplored interesting objects are available in the loaded area.";
    return false;
  }

  const size_t variedCandidateCount = std::min<size_t>(candidates.size(), 12);
  g_randomState = g_randomState * 1664525u + 1013904223u;
  const auto &candidate = candidates[g_randomState % variedCandidateCount];
  selection = candidate;
  return RevalidateObjectSelection(selection, error);
}

void StartExploration(const ObjectSelection &selection) {
  InterruptQuestRoute(WalkerLogic::Command::Explore);
  if (!Walker::Start(selection.referenceFormId, Walker::Intent::Move, Walker::Owner::Exploration, selection.name))
    ReportStartFailure("exploring toward " + selection.name);
}

bool PrepareStopMove(MoveStop &stop, std::string &error) {
  if (!ValidateQuestAction(error))
    return false;
  if (Walker::IsActive() && Walker::GetOwner() == Walker::Owner::Combat) {
    // The engagement would send her straight back; walking and attacking are separate verbs.
    error = "You are closing in on a target to fight it. Use stop_attack to stop fighting instead.";
    return false;
  }
  if (!Walker::IsActive() && !g_currentQuestRoute) {
    error = "You are not moving toward anything right now.";
    return false;
  }
  stop.owner = Walker::IsActive() ? Walker::GetOwner() : Walker::Owner::Quest;
  stop.targetFormId = Walker::IsActive() ? Walker::GetTargetFormId() : 0;
  stop.description = Walker::IsActive() ? Walker::GetDescription() : g_currentQuestRoute->description;
  return true;
}

bool RevalidateStopMove(const MoveStop &stop, std::string &error) {
  MoveStop current;
  if (!PrepareStopMove(current, error))
    return false;
  if (current.owner != stop.owner || current.targetFormId != stop.targetFormId) {
    error = "Your movement changed before it could be stopped. Call stop_move again if you still want to stop.";
    return false;
  }
  return true;
}

void StopMove(const MoveStop &stop) {
  // The route must go first: ContinueCurrentQuest() restarts Walker for the next step every frame otherwise.
  ClearCurrentQuestRoute();
  Walker::Stop();
  _MESSAGE("Movement stopped on request (owner %d, target %08X)", static_cast<int>(stop.owner), stop.targetFormId);
  NeuroSDK::SendContext(("## Movement\nYou stopped moving" +
                         (stop.description.empty() ? std::string() : " toward " + stop.description) + ".")
                            .c_str(),
                        true);
}

} // namespace GameplayHandler
