#include "TestFramework.hpp"
#include "utils/ControlPath.hpp"
#include <limits>

using UIUtils::EqualsAsciiIgnoreCase;
using UIUtils::HasParentPath;
using UIUtils::LeafName;
using UIUtils::MatchesTileId;
using UIUtils::TileIsAvailable;

TEST("control path: LeafName extracts the final segment across slash styles") {
  CHECK(LeafName("NOGLOW_BRANCH/TM_Background/TM_depth_rect/TM_close_button") == "TM_close_button");
  CHECK(LeafName("NOGLOW_BRANCH\\CM_ButtonRect\\CM_ExitButton") == "CM_ExitButton");
  CHECK(LeafName("exit_menu") == "exit_menu");
  CHECK(LeafName("book_background/book_exit/") == "book_exit");
  CHECK(LeafName("///") == "");
  CHECK(LeafName("") == "");
}

TEST("control path: HasParentPath distinguishes nested paths from bare tile names") {
  CHECK(HasParentPath("NOGLOW_BRANCH/TM_close_button"));
  CHECK(HasParentPath("book_background\\book_exit"));
  CHECK(HasParentPath("a/b/"));
  CHECK(!HasParentPath("exit_menu"));
  CHECK(!HasParentPath("exit_menu/"));
  CHECK(!HasParentPath("///"));
  CHECK(!HasParentPath(""));
}

TEST("control path: EqualsAsciiIgnoreCase matches tile names regardless of case") {
  CHECK(EqualsAsciiIgnoreCase("TM_close_button", "tm_close_button"));
  CHECK(EqualsAsciiIgnoreCase("NOGLOW_BRANCH", "noglow_branch"));
  CHECK(EqualsAsciiIgnoreCase("BM_ButtonB", "BM_BUTTONB"));
  CHECK(!EqualsAsciiIgnoreCase("TM_close_button", "TM_close_butto"));
  CHECK(!EqualsAsciiIgnoreCase("TM_close_button", "TM_next_button"));
  CHECK(!EqualsAsciiIgnoreCase("TM_1", "TM_2"));
}

TEST("control path: MatchesTileId requires finite exact integer float values") {
  CHECK(MatchesTileId(3.0f, 3));
  CHECK(MatchesTileId(31.0f, 31));
  CHECK(MatchesTileId(0.0f, 0));
  CHECK(!MatchesTileId(3.5f, 3));
  CHECK(!MatchesTileId(4.0f, 3));
  CHECK(!MatchesTileId(std::numeric_limits<float>::quiet_NaN(), 3));
  CHECK(!MatchesTileId(std::numeric_limits<float>::infinity(), 3));
}

TEST("control path: TileIsAvailable treats absent traits as enabled and zero as unavailable") {
  CHECK(TileIsAvailable(std::nullopt, std::nullopt));
  CHECK(TileIsAvailable(1.0f, 1.0f));
  CHECK(TileIsAvailable(std::nullopt, 1.0f));
  CHECK(TileIsAvailable(1.0f, std::nullopt));
  CHECK(!TileIsAvailable(0.0f, 1.0f));
  CHECK(!TileIsAvailable(1.0f, 0.0f));
  CHECK(!TileIsAvailable(0.0f, std::nullopt));
  CHECK(!TileIsAvailable(std::nullopt, 0.0f));
}
