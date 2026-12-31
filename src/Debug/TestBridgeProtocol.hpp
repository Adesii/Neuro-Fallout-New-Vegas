#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace TestBridge::Protocol {

enum class Op {
  Ping,
  LoadSave,
  Console,
  SetStartMenuAuto,
  Spawn,
};

struct ConsoleCommand {
  std::string line;
  std::optional<uint32_t> targetFormId;
};

struct SpawnRequest {
  // Either a numeric base FormID (when formId is set) or an Editor ID string (when editorId is non-empty).
  std::optional<uint32_t> formId;
  std::string editorId;
  uint32_t distance = 140; // ~2 m in game units (69.99 units/m), used when explicit offsets are omitted
  uint32_t direction = 0;  // FNV PlaceAtMe direction: 0=front, 1=back, 2=left, 3=right
  // Optional explicit local offsets (in game units) relative to player position and yaw.
  bool hasOffsets = false;
  float forward = 0.0f;
  float right = 0.0f;
  float up = 0.0f;
  // Optional yaw offset in degrees relative to player facing (applied via SetAngle Z).
  std::optional<float> yawDeg;
  // Optional uniform scale (0 < scale <= 20, applied via SetScale).
  std::optional<float> scale;
};

struct Request {
  Op op = Op::Ping;
  std::string saveName;
  std::vector<ConsoleCommand> commands;
  bool enabled = false;
  SpawnRequest spawn;
};

struct PingState {
  bool ready = false;
  bool neuroConnected = false;
  bool startMenuAuto = true;
  uint32_t topMenu = 0;
  std::string cellName;
  int heldKeys = 0;
  bool hasPlayerPos = false;
  float x = 0.0f;
  float y = 0.0f;
  float z = 0.0f;
};

struct ConsoleOutcome {
  bool ok = false;
  std::string error;
};

struct SpawnOutcome {
  uint32_t refFormId = 0;
  std::string name;
  float x = 0.0f;
  float y = 0.0f;
  float z = 0.0f;
};

struct Vec3 {
  float x = 0.0f;
  float y = 0.0f;
  float z = 0.0f;
};

// Computes world position offset from an anchor along FNV's clockwise-from-+Y yaw (radians).
// direction: 0=front, 1=back, 2=left, 3=right.
Vec3 ComputeSpawnPosition(Vec3 origin, float yawRadians, uint32_t distance, uint32_t direction);

// Computes world position from explicit local (forward, right, up) offsets in game units relative to origin and yaw.
Vec3 ComputeLocalOffsetPosition(Vec3 origin, float yawRadians, float forward, float right, float up);

// Computes normalized [0, 360) world yaw in degrees from player yaw (radians) + relative offset (degrees).
float ComputeWorldYawDegrees(float yawRadians, float relativeYawDeg);

// Parses a TCP port from an environment variable string. Returns nullopt if unset, empty, or outside 1..65535.
std::optional<uint16_t> ParsePort(const char *envValue);

// Parses a 1..8 hex digit FormID (with optional 0x/0X prefix). Rejects empty, zero, or non-hex input.
bool ParseFormIdHex(std::string_view text, uint32_t &out);

// Validates a base-form Editor ID (ASCII letters, digits, underscore).
bool IsSafeEditorId(std::string_view text);

// Rejects empty names, quotes, path traversal, backslashes, and control characters so LoadGame "<name>" cannot inject
// extra commands or escape the saves directory.
bool IsSafeSaveName(std::string_view name);

std::string BuildLoadGameCommand(std::string_view saveName);
std::string FormatFormIdHex(uint32_t formId);

// Parses one newline-stripped JSON request line.
bool ParseRequest(std::string_view line, Request &out, std::string &error);

std::string EscapeJson(std::string_view text);
std::string FormatError(std::string_view message);
std::string FormatOk(std::string_view extraFieldsJson = {});
std::string FormatPing(const PingState &state);
std::string FormatConsoleResults(const std::vector<ConsoleOutcome> &results);
std::string FormatSpawnResult(const SpawnOutcome &outcome);

} // namespace TestBridge::Protocol
