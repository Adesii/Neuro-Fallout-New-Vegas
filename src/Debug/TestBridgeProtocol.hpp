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
};

struct ConsoleCommand {
  std::string line;
  std::optional<uint32_t> targetFormId;
};

struct Request {
  Op op = Op::Ping;
  std::string saveName;
  std::vector<ConsoleCommand> commands;
  bool enabled = false;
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

// Parses a TCP port from an environment variable string. Returns nullopt if unset, empty, or outside 1..65535.
std::optional<uint16_t> ParsePort(const char *envValue);

// Parses a 1..8 hex digit FormID (with optional 0x/0X prefix). Rejects empty, zero, or non-hex input.
bool ParseFormIdHex(std::string_view text, uint32_t &out);

// Rejects empty names, quotes, path traversal, backslashes, and control characters so LoadGame "<name>" cannot inject
// extra commands or escape the saves directory.
bool IsSafeSaveName(std::string_view name);

std::string BuildLoadGameCommand(std::string_view saveName);

// Parses one newline-stripped JSON request line.
bool ParseRequest(std::string_view line, Request &out, std::string &error);

std::string EscapeJson(std::string_view text);
std::string FormatError(std::string_view message);
std::string FormatOk(std::string_view extraFieldsJson = {});
std::string FormatPing(const PingState &state);
std::string FormatConsoleResults(const std::vector<ConsoleOutcome> &results);

} // namespace TestBridge::Protocol
