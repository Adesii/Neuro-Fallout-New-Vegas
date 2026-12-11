#include "Context/MenuContext.hpp"
#include "TestFramework.hpp"
#include <string>
#include <string_view>

namespace {

void CheckStateFirstAndNoActionHowTo(std::string_view text) {
  CHECK(text.find("not in gameplay") != std::string_view::npos);
  CHECK(text.find("unavailable until you close it") != std::string_view::npos);

  constexpr const char *kForbiddenActionNames[] = {
      "loot_item",       "loot_all",     "query_items",    "query_own_items", "stow_away_item",
      "close_container", "close_pipboy", "open_inventory", "equip_item",      "unequip_item",
      "use_item",        "drop_item",    "close_barter",   "close_lockpick",  "close_",
  };
  for (const char *forbidden : kForbiddenActionNames)
    CHECK(text.find(forbidden) == std::string_view::npos);
}

} // namespace

TEST("menu context: container opened formats non-empty listing state-first") {
  const std::string listing = "2 item stacks.\n\n- `1` - Caps x10\n- `2` - Stimpak x1";
  const std::string text = Context::FormatContainerOpened("Metal Box", false, listing);

  CHECK(text.rfind("## Container opened\n", 0) == 0);
  CHECK(text.find("You opened Metal Box and are now inside its menu, not in gameplay.") != std::string::npos);
  CHECK(text.find("It is empty.") == std::string::npos);
  const auto headerPos = text.find("## Container opened");
  const auto contentsPos = text.find("\n\n## Container contents: Metal Box\n");
  CHECK(contentsPos != std::string::npos);
  CHECK(headerPos < contentsPos);
  CHECK(text.find(listing, contentsPos) != std::string::npos);
  CheckStateFirstAndNoActionHowTo(text);
}

TEST("menu context: empty container opened reports empty in the opening state paragraph") {
  const std::string text = Context::FormatContainerOpened("Desk", true, "Empty.");

  CHECK_EQ(text, std::string("## Container opened\nYou opened Desk and are now inside its menu, not in gameplay. It "
                             "is empty. Movement and world actions are unavailable until you close it."));
  CHECK(text.find("## Container contents") == std::string::npos);
  CheckStateFirstAndNoActionHowTo(text);
}

TEST("menu context: blank or empty container title falls back to a container") {
  const std::string emptyTitleNonEmpty = Context::FormatContainerOpened("", false, "1 item stack.\n\n- `1` - Caps x5");
  CHECK(emptyTitleNonEmpty.find("You opened a container and are now inside its menu, not in gameplay.") !=
        std::string::npos);
  CHECK(emptyTitleNonEmpty.find("## Container contents: a container\n") != std::string::npos);
  CheckStateFirstAndNoActionHowTo(emptyTitleNonEmpty);

  const std::string whitespaceTitleEmpty = Context::FormatContainerOpened("   \t ", true, "Empty.");
  CHECK(whitespaceTitleEmpty.find(
            "You opened a container and are now inside its menu, not in gameplay. It is empty.") != std::string::npos);
  CheckStateFirstAndNoActionHowTo(whitespaceTitleEmpty);
}

TEST("menu context: Pip-Boy inventory opened formats non-empty and empty listings state-first") {
  const std::string listing = "1 item stack.\n\n- `1` - Stimpak x2";
  const std::string nonEmpty = Context::FormatPipBoyInventoryOpened(false, listing);

  CHECK(nonEmpty.rfind("## Pip-Boy inventory opened\n", 0) == 0);
  CHECK(nonEmpty.find("You opened your Pip-Boy inventory and are now inside its menu, not in gameplay.") !=
        std::string::npos);
  CHECK(nonEmpty.find("Your inventory is empty.") == std::string::npos);
  const auto contentsPos = nonEmpty.find("\n\n## Your inventory: Pip-Boy\n");
  CHECK(contentsPos != std::string::npos);
  CHECK(nonEmpty.find(listing, contentsPos) != std::string::npos);
  CheckStateFirstAndNoActionHowTo(nonEmpty);

  const std::string empty = Context::FormatPipBoyInventoryOpened(true, "Empty.");
  CHECK_EQ(empty, std::string("## Pip-Boy inventory opened\nYou opened your Pip-Boy inventory and are now inside its "
                              "menu, not in gameplay. Your inventory is empty. Movement and world actions are "
                              "unavailable until you close it."));
  CHECK(empty.find("## Your inventory: Pip-Boy") == std::string::npos);
  CheckStateFirstAndNoActionHowTo(empty);
}

TEST("menu context: Pip-Boy Stats and Data tabs report state-first without item or action names") {
  const std::string stats = Context::FormatPipBoyTabOpened("Stats");
  CHECK_EQ(stats, std::string("## Pip-Boy opened\nYou are now inside your Pip-Boy (Stats tab), not in gameplay. "
                              "Movement and world actions are unavailable until you close it. This tab has no item "
                              "actions; only closing the Pip-Boy is available here."));
  CheckStateFirstAndNoActionHowTo(stats);

  const std::string data = Context::FormatPipBoyTabOpened("Data");
  CHECK_EQ(data, std::string("## Pip-Boy opened\nYou are now inside your Pip-Boy (Data tab), not in gameplay. "
                             "Movement and world actions are unavailable until you close it. This tab has no item "
                             "actions; only closing the Pip-Boy is available here."));
  CheckStateFirstAndNoActionHowTo(data);
}

TEST("menu context: stub menu opened reports state-first without action names") {
  const std::string barter = Context::FormatStubMenuOpened("barter");
  CHECK_EQ(barter, std::string("## Barter menu opened\nYou are now inside the barter menu, not in gameplay. Movement "
                               "and world actions are unavailable until you close it. Controls for this menu are not "
                               "implemented yet, so you can only close it."));
  CheckStateFirstAndNoActionHowTo(barter);
}
