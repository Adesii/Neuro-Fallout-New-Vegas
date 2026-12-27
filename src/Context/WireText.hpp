#pragma once

#include <string>
#include <string_view>

// Outgoing game text is normalized to printable ASCII before leaving the plugin. Fallout: New Vegas stores UI and item
// strings in Windows-1252 (the English game's code page; an assumption, see todo 40's notes), whereas Neuro's own text
// and SDK character names arrive as UTF-8. Valid UTF-8 is read as UTF-8 and everything else as Windows-1252; each
// character is folded to its nearest ASCII spelling ("ae" for æ, straight quotes for curly ones) so names stay simple
// for Neuro and stay consistent with NameSearch. JSON string escaping itself is owned by libneurosdk (todo 49).
// Engine-free, tested in tests/WireTextTests.cpp.
namespace WireText {

// Printable ASCII plus \n, \r and \t; other control characters are dropped, or kept with `keepControls` (for a JSON
// writer that escapes them itself).
std::string ToAscii(std::string_view text, bool keepControls = false);

} // namespace WireText
