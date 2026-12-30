#pragma once

#include <optional>
#include <string_view>

namespace UIUtils {

// Returns the final path segment after '/' or '\\' (ignoring trailing slashes), or empty if none exists.
std::string_view LeafName(std::string_view path);

// True when `path` contains a separator before its leaf segment (i.e. specifies parent containers).
bool HasParentPath(std::string_view path);

// Locale-independent ASCII case-insensitive equality matching FNV tile-name lookup semantics.
bool EqualsAsciiIgnoreCase(std::string_view a, std::string_view b);

// True when a tile's float `kTileValue_id` value represents the exact integer `targetId`.
bool MatchesTileId(float value, int targetId);

// Visible and targetable check matching FNV's default-true semantics when either trait is absent.
bool TileIsAvailable(std::optional<float> visible, std::optional<float> target);

} // namespace UIUtils
