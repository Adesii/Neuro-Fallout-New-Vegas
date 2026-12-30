# 19 - Surgery and medical questionnaire menus

Status: open

Surgery menu (id 1054 `Surgery`, XML `surgerymenu.xml`; note `SurgeryMenu`/`BarberMenu` share 1036 with `RaceMenu`) and the character-creation medical questionnaire (id 1076, `MedicalQuestionnaire`). **Not stubbed**; surgery has a `close` control in the XML (`xbuttonb` -> `close`) that was not verified as a plain exit.

## Goal
Check which of these appear in normal play (doctors, the Goodsprings doctor intro/character creation), then give Neuro enough to
get through them (answer the questionnaire; treat or leave surgery).

## Notes
- **Coordinate with `todo/59-character-creation-screen.md`:** `RaceMenu` (id `1036`, handled by
  `CharacterEditorHandler`) is shared between initial character creation and Barber/Surgery modes (alongside `Surgery`,
  id `1054`). Whichever task is implemented first must verify how FNV distinguishes character creation, Barber, and
  Surgery modes and guard/dispatch cleanly so the two handlers never collide.

## Before starting
- Read `CLAUDE.md`; invoke the `neuro-fnv-actions` skill; read `docs/reference-research.md` (menu XML lives in the private
  extracts, see `.references`). Never invent control names, offsets or menu behaviour.
- This menu has **no stub** (see above): the game just pauses with no actions. Add a handler under `src/Menus/`, register it in `src/MenuHandler.cpp`, and make sure a way out (close/exit) exists first.
- Follow the menu-scoped `ActionWindow` pattern (see `SpecialAllocationHandler`, `ContainerHandler`), keep `close_*`
  available, and report what was verified versus assumed with a manual in-game checklist.
