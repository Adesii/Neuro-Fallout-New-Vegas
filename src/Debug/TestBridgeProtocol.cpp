#include "TestBridgeProtocol.hpp"
#include "json.h"
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iomanip>
#include <sstream>

namespace TestBridge::Protocol {
namespace {

const json_object_element_s *FindElement(const json_object_s *object, std::string_view key) {
  if (!object)
    return nullptr;
  for (const auto *element = object->start; element; element = element->next) {
    if (element->name && std::string_view(element->name->string, element->name->string_size) == key)
      return element;
  }
  return nullptr;
}

bool ReadString(const json_object_s *object, std::string_view key, std::string &out) {
  const auto *element = FindElement(object, key);
  const auto *str = element ? json_value_as_string(element->value) : nullptr;
  if (!str)
    return false;
  out.assign(str->string, str->string_size);
  return true;
}

bool ReadOptionalUint32(const json_object_s *object, std::string_view key, uint32_t &out, std::string &error) {
  const auto *element = FindElement(object, key);
  if (!element || element->value->type == json_type_null)
    return true;
  const auto *num = json_value_as_number(element->value);
  if (!num) {
    error = std::string(key) + " must be a non-negative integer.";
    return false;
  }
  uint32_t parsed = 0;
  const char *end = num->number + num->number_size;
  const auto res = std::from_chars(num->number, end, parsed);
  if (res.ec != std::errc() || res.ptr != end) {
    error = std::string(key) + " must be a valid non-negative integer.";
    return false;
  }
  out = parsed;
  return true;
}

bool ReadOptionalFloat(const json_object_s *object, std::string_view key, std::optional<float> &out,
                       std::string &error) {
  const auto *element = FindElement(object, key);
  if (!element || element->value->type == json_type_null)
    return true;
  const auto *num = json_value_as_number(element->value);
  if (!num) {
    error = std::string(key) + " must be a finite number.";
    return false;
  }
  float parsed = 0.0f;
  const char *end = num->number + num->number_size;
  const auto res = std::from_chars(num->number, end, parsed);
  if (res.ec != std::errc() || res.ptr != end || !std::isfinite(parsed)) {
    error = std::string(key) + " must be a finite number.";
    return false;
  }
  out = parsed;
  return true;
}

bool IsControlChar(unsigned char ch) { return ch < 0x20 || ch == 0x7F; }

bool ParseConsoleEntry(json_value_s *value, ConsoleCommand &out, std::string &error) {
  if (auto *str = json_value_as_string(value)) {
    std::string line(str->string, str->string_size);
    if (line.empty()) {
      error = "Console command must not be empty.";
      return false;
    }
    for (unsigned char ch : line) {
      if (ch == '\r' || ch == '\n') {
        error = "Console command must be a single line.";
        return false;
      }
    }
    out = {.line = std::move(line), .targetFormId = std::nullopt};
    return true;
  }

  auto *obj = json_value_as_object(value);
  if (!obj) {
    error = "Each console command must be a string or {cmd, ref?} object.";
    return false;
  }

  std::string line;
  if (!ReadString(obj, "cmd", line) || line.empty()) {
    error = "Console command object requires a non-empty string 'cmd'.";
    return false;
  }
  for (unsigned char ch : line) {
    if (ch == '\r' || ch == '\n') {
      error = "Console command must be a single line.";
      return false;
    }
  }

  std::optional<uint32_t> targetFormId;
  if (const auto *refElem = FindElement(obj, "ref")) {
    if (refElem->value->type != json_type_null) {
      const auto *refStr = json_value_as_string(refElem->value);
      if (!refStr) {
        error = "Console command 'ref' must be a hex FormID string.";
        return false;
      }
      uint32_t formId = 0;
      if (!ParseFormIdHex(std::string_view(refStr->string, refStr->string_size), formId)) {
        error = "Console command 'ref' is not a valid non-zero hex FormID.";
        return false;
      }
      targetFormId = formId;
    }
  }

  out = {.line = std::move(line), .targetFormId = targetFormId};
  return true;
}

} // namespace

std::optional<uint16_t> ParsePort(const char *envValue) {
  if (!envValue || envValue[0] == '\0')
    return std::nullopt;
  const std::string_view sv(envValue);
  uint32_t port = 0;
  const auto res = std::from_chars(sv.data(), sv.data() + sv.size(), port);
  if (res.ec != std::errc() || res.ptr != sv.data() + sv.size())
    return std::nullopt;
  if (port < 1 || port > 65535)
    return std::nullopt;
  return static_cast<uint16_t>(port);
}

bool ParseFormIdHex(std::string_view text, uint32_t &out) {
  if (text.size() >= 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X'))
    text.remove_prefix(2);
  if (text.empty() || text.size() > 8)
    return false;
  uint32_t parsed = 0;
  const auto res = std::from_chars(text.data(), text.data() + text.size(), parsed, 16);
  if (res.ec != std::errc() || res.ptr != text.data() + text.size() || parsed == 0)
    return false;
  out = parsed;
  return true;
}

bool IsSafeEditorId(std::string_view text) {
  if (text.empty() || text.size() > 128)
    return false;
  for (unsigned char ch : text) {
    const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '_';
    if (!ok)
      return false;
  }
  return true;
}

bool IsSafeSaveName(std::string_view name) {
  if (name.empty() || name.size() > 200)
    return false;
  if (name.find("..") != std::string_view::npos)
    return false;
  for (unsigned char ch : name) {
    if (IsControlChar(ch) || ch == '"' || ch == '\\' || ch == '/' || ch == ';' || ch == '\'')
      return false;
  }
  return true;
}

std::string BuildLoadGameCommand(std::string_view saveName) { return "LoadGame \"" + std::string(saveName) + "\""; }

std::string FormatFormIdHex(uint32_t formId) {
  char buf[16];
  std::snprintf(buf, sizeof(buf), "%08X", formId);
  return std::string(buf);
}

Vec3 ComputeSpawnPosition(Vec3 origin, float yawRadians, uint32_t distance, uint32_t direction) {
  const float d = static_cast<float>(distance);
  switch (direction) {
  case 0: // front
    return ComputeLocalOffsetPosition(origin, yawRadians, d, 0.0f, 0.0f);
  case 1: // back
    return ComputeLocalOffsetPosition(origin, yawRadians, -d, 0.0f, 0.0f);
  case 2: // left
    return ComputeLocalOffsetPosition(origin, yawRadians, 0.0f, -d, 0.0f);
  case 3: // right
    return ComputeLocalOffsetPosition(origin, yawRadians, 0.0f, d, 0.0f);
  default:
    return origin;
  }
}

Vec3 ComputeLocalOffsetPosition(Vec3 origin, float yawRadians, float forward, float right, float up) {
  const float s = std::sin(yawRadians);
  const float c = std::cos(yawRadians);
  // FNV yaw is clockwise from +Y: forward = (sin, cos), right = (cos, -sin).
  const float dx = s * forward + c * right;
  const float dy = c * forward - s * right;
  return {origin.x + dx, origin.y + dy, origin.z + up};
}

float ComputeWorldYawDegrees(float yawRadians, float relativeYawDeg) {
  constexpr float kRadToDeg = 180.0f / 3.14159265358979323846f;
  float deg = std::fmod(yawRadians * kRadToDeg + relativeYawDeg, 360.0f);
  if (deg < 0.0f)
    deg += 360.0f;
  return deg;
}

bool ParseRequest(std::string_view line, Request &out, std::string &error) {
  if (line.empty()) {
    error = "Empty request.";
    return false;
  }
  auto *root = json_parse(line.data(), line.size());
  if (!root) {
    error = "Invalid JSON.";
    return false;
  }

  struct Guard {
    json_value_s *ptr;
    ~Guard() { std::free(ptr); }
  } guard{root};

  const auto *obj = json_value_as_object(root);
  if (!obj) {
    error = "Request must be a JSON object.";
    return false;
  }

  std::string op;
  if (!ReadString(obj, "op", op)) {
    error = "Missing string field 'op'.";
    return false;
  }

  out = {};
  if (op == "ping") {
    out.op = Op::Ping;
    return true;
  }
  if (op == "load_save") {
    out.op = Op::LoadSave;
    if (!ReadString(obj, "name", out.saveName)) {
      error = "load_save requires string field 'name'.";
      return false;
    }
    if (!IsSafeSaveName(out.saveName)) {
      error = "Unsafe or empty save name.";
      return false;
    }
    return true;
  }
  if (op == "console") {
    out.op = Op::Console;
    const auto *commandsElem = FindElement(obj, "commands");
    const auto *array = commandsElem ? json_value_as_array(commandsElem->value) : nullptr;
    if (!array || array->length == 0) {
      error = "console requires a non-empty array 'commands'.";
      return false;
    }
    out.commands.reserve(array->length);
    for (auto *elem = array->start; elem; elem = elem->next) {
      ConsoleCommand parsed;
      if (!ParseConsoleEntry(elem->value, parsed, error))
        return false;
      out.commands.push_back(std::move(parsed));
    }
    return true;
  }
  if (op == "set_start_menu_auto") {
    out.op = Op::SetStartMenuAuto;
    const auto *enabledElem = FindElement(obj, "enabled");
    if (!enabledElem || (!json_value_is_true(enabledElem->value) && !json_value_is_false(enabledElem->value))) {
      error = "set_start_menu_auto requires boolean field 'enabled'.";
      return false;
    }
    out.enabled = json_value_is_true(enabledElem->value);
    return true;
  }
  if (op == "spawn") {
    out.op = Op::Spawn;
    std::string formStr;
    if (!ReadString(obj, "form", formStr) || formStr.empty()) {
      error = "spawn requires non-empty string field 'form' (hex FormID or Editor ID).";
      return false;
    }
    uint32_t formId = 0;
    if (ParseFormIdHex(formStr, formId)) {
      out.spawn.formId = formId;
    } else if (IsSafeEditorId(formStr)) {
      out.spawn.editorId = std::move(formStr);
    } else {
      error = "spawn 'form' must be a valid hex FormID or ASCII Editor ID.";
      return false;
    }
    if (!ReadOptionalUint32(obj, "distance", out.spawn.distance, error))
      return false;
    if (!ReadOptionalUint32(obj, "direction", out.spawn.direction, error))
      return false;
    if (out.spawn.direction > 3) {
      error = "spawn 'direction' must be 0 (front), 1 (back), 2 (left), or 3 (right).";
      return false;
    }
    std::optional<float> forward;
    std::optional<float> right;
    std::optional<float> up;
    if (!ReadOptionalFloat(obj, "forward", forward, error) || !ReadOptionalFloat(obj, "right", right, error) ||
        !ReadOptionalFloat(obj, "up", up, error))
      return false;
    if (forward || right || up) {
      out.spawn.hasOffsets = true;
      out.spawn.forward = forward.value_or(0.0f);
      out.spawn.right = right.value_or(0.0f);
      out.spawn.up = up.value_or(0.0f);
    }
    if (!ReadOptionalFloat(obj, "yaw_deg", out.spawn.yawDeg, error))
      return false;
    if (!ReadOptionalFloat(obj, "scale", out.spawn.scale, error))
      return false;
    if (out.spawn.scale && (*out.spawn.scale <= 0.0f || *out.spawn.scale > 20.0f)) {
      error = "spawn 'scale' must be > 0 and <= 20.";
      return false;
    }
    return true;
  }

  error = "Unknown op: " + op;
  return false;
}

std::string EscapeJson(std::string_view text) {
  std::string out;
  out.reserve(text.size() + 8);
  for (unsigned char ch : text) {
    switch (ch) {
    case '"':
      out += "\\\"";
      break;
    case '\\':
      out += "\\\\";
      break;
    case '\b':
      out += "\\b";
      break;
    case '\f':
      out += "\\f";
      break;
    case '\n':
      out += "\\n";
      break;
    case '\r':
      out += "\\r";
      break;
    case '\t':
      out += "\\t";
      break;
    default:
      if (ch < 0x20) {
        char buf[8];
        std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(ch));
        out += buf;
      } else {
        out.push_back(static_cast<char>(ch));
      }
      break;
    }
  }
  return out;
}

std::string FormatError(std::string_view message) {
  return "{\"ok\":false,\"error\":\"" + EscapeJson(message) + "\"}\n";
}

std::string FormatOk(std::string_view extraFieldsJson) {
  if (extraFieldsJson.empty())
    return "{\"ok\":true}\n";
  return "{\"ok\":true," + std::string(extraFieldsJson) + "}\n";
}

std::string FormatPing(const PingState &state) {
  std::ostringstream os;
  os << std::fixed << std::setprecision(2);
  os << "{\"ok\":true"
     << ",\"ready\":" << (state.ready ? "true" : "false")
     << ",\"neuro_connected\":" << (state.neuroConnected ? "true" : "false")
     << ",\"start_menu_auto\":" << (state.startMenuAuto ? "true" : "false") << ",\"top_menu\":" << state.topMenu
     << ",\"cell\":\"" << EscapeJson(state.cellName) << "\""
     << ",\"held_keys\":" << state.heldKeys;
  if (state.hasPlayerPos) {
    os << ",\"player_pos\":[" << state.x << "," << state.y << "," << state.z << "]";
  } else {
    os << ",\"player_pos\":null";
  }
  os << "}\n";
  return os.str();
}

std::string FormatConsoleResults(const std::vector<ConsoleOutcome> &results) {
  bool allOk = true;
  for (const auto &r : results) {
    if (!r.ok) {
      allOk = false;
      break;
    }
  }
  std::ostringstream os;
  os << "{\"ok\":" << (allOk ? "true" : "false") << ",\"results\":[";
  for (size_t i = 0; i < results.size(); ++i) {
    if (i > 0)
      os << ",";
    os << "{\"ok\":" << (results[i].ok ? "true" : "false");
    if (!results[i].error.empty())
      os << ",\"error\":\"" << EscapeJson(results[i].error) << "\"";
    os << "}";
  }
  os << "]}\n";
  return os.str();
}

std::string FormatSpawnResult(const SpawnOutcome &outcome) {
  std::ostringstream os;
  os << std::fixed << std::setprecision(2);
  os << "{\"ok\":true"
     << ",\"ref\":\"" << FormatFormIdHex(outcome.refFormId) << "\""
     << ",\"name\":\"" << EscapeJson(outcome.name) << "\""
     << ",\"pos\":[" << outcome.x << "," << outcome.y << "," << outcome.z << "]}\n";
  return os.str();
}

} // namespace TestBridge::Protocol
