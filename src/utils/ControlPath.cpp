#include "ControlPath.hpp"
#include <cmath>

namespace UIUtils {
namespace {

unsigned char ToAsciiLower(unsigned char ch) {
  if (ch >= 'A' && ch <= 'Z')
    return static_cast<unsigned char>(ch | 0x20);
  return ch;
}

std::string_view TrimTrailingSlashes(std::string_view path) {
  while (!path.empty() && (path.back() == '/' || path.back() == '\\'))
    path.remove_suffix(1);
  return path;
}

} // namespace

std::string_view LeafName(std::string_view path) {
  path = TrimTrailingSlashes(path);
  const size_t sep = path.find_last_of("/\\");
  return sep == std::string_view::npos ? path : path.substr(sep + 1);
}

bool HasParentPath(std::string_view path) {
  path = TrimTrailingSlashes(path);
  const size_t sep = path.find_last_of("/\\");
  return sep != std::string_view::npos && sep + 1 < path.size();
}

bool EqualsAsciiIgnoreCase(std::string_view a, std::string_view b) {
  if (a.size() != b.size())
    return false;
  for (size_t i = 0; i < a.size(); ++i) {
    if (ToAsciiLower(static_cast<unsigned char>(a[i])) != ToAsciiLower(static_cast<unsigned char>(b[i])))
      return false;
  }
  return true;
}

bool MatchesTileId(float value, int targetId) { return std::isfinite(value) && value == static_cast<float>(targetId); }

bool TileIsAvailable(std::optional<float> visible, std::optional<float> target) {
  return (!visible || *visible != 0.0f) && (!target || *target != 0.0f);
}

} // namespace UIUtils
