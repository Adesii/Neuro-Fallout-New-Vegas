#include "Context/StatusReminder.hpp"
#include <algorithm>

namespace Context {
namespace {

std::string_view TrimAsciiWhitespace(std::string_view text) {
  constexpr std::string_view kWhitespace = " \t\r\n";
  const size_t start = text.find_first_not_of(kWhitespace);
  if (start == std::string_view::npos)
    return {};
  const size_t end = text.find_last_not_of(kWhitespace);
  return text.substr(start, end - start + 1);
}

} // namespace

void StatusReminder::Reset() {
  m_status.clear();
  m_elapsed = 0.0f;
  m_sinceLastReminder = kMinGap;
  m_sentForStatus = false;
}

void StatusReminder::NotifyActivity() { m_elapsed = 0.0f; }

std::optional<std::string> StatusReminder::Update(float dt, std::string_view status) {
  dt = std::max(0.0f, dt);
  m_sinceLastReminder += dt;

  const std::string_view trimmed = TrimAsciiWhitespace(status);
  if (trimmed.empty()) {
    m_status.clear();
    m_elapsed = 0.0f;
    m_sentForStatus = false;
    return std::nullopt;
  }

  if (trimmed != m_status) {
    m_status = std::string(trimmed);
    m_elapsed = 0.0f;
    m_sentForStatus = false;
  }

  m_elapsed += dt;
  const float target = m_sentForStatus ? kRepeatInterval : kFirstInterval;
  if (m_elapsed >= target && m_sinceLastReminder >= kMinGap) {
    m_sentForStatus = true;
    m_elapsed = 0.0f;
    m_sinceLastReminder = 0.0f;
    return "## Status\n" + m_status;
  }
  return std::nullopt;
}

} // namespace Context
