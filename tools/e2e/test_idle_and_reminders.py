"""Tier 3 deterministic E2E tests for idle pokes and StatusReminder suppression (todos #06, #24, #40)."""

from __future__ import annotations

from tools.e2e.harness import E2ECase, E2EHarness
from tools.e2e.scene import catalog_item
from tools.e2e.test_container_looting import (
    _close_container_and_verify,
    _setup_and_open_spawned_chest,
)
from tools.e2e.test_pipboy_inventory import (
    _close_pipboy_and_verify,
    _setup_and_open_pipboy,
)


# IdlePoker::kFirstIntervalMin..kFirstIntervalMax is 6..10 s; allow a small margin for frame/timer jitter.
IDLE_POKE_TIMEOUT_S = 16.0


def _assert_no_status_reminders(harness: E2EHarness, since_cursor: int, context_label: str) -> None:
    status_msgs = [msg for _, msg in harness.neuro.contexts_since(since_cursor) if "## Status" in msg]
    if status_msgs:
        raise AssertionError(
            f"Expected zero '## Status' reminders while idle in {context_label}, but saw: {status_msgs}"
        )


async def test_container_open_idle_poke_without_status_reminder(harness: E2EHarness) -> None:
    """Leaving a container open triggers a container-specific non-silent idle poke and zero ## Status reminders."""
    cfg = harness.config.looting
    spawned, _ = await _setup_and_open_spawned_chest(harness, [(cfg.primary_item, 1)])
    after_open = harness.neuro.cursor()

    # kContainerPhrases always embed the container name (e.g. "Metal Box").
    expected_name = spawned.name or "container"
    poke_ev = await harness.neuro.wait_for_context(
        contains=expected_name,
        silent=False,
        after_cursor=after_open,
        timeout=IDLE_POKE_TIMEOUT_S,
    )
    poke_msg = str(poke_ev.payload["data"]["message"])
    if "## Status" in poke_msg:
        raise AssertionError(f"Expected container idle poke, not status reminder: {poke_msg!r}")

    _assert_no_status_reminders(harness, after_open, "container menu")
    await _close_container_and_verify(harness)
    await harness.assert_clean_input()


async def test_pipboy_open_idle_poke_without_status_reminder(harness: E2EHarness) -> None:
    """Leaving Pip-Boy inventory open triggers a Pip-Boy idle poke and zero ## Status reminders."""
    await _setup_and_open_pipboy(harness, [(catalog_item("stimpak"), 1)])
    after_open = harness.neuro.cursor()

    # kPipBoyInventoryPhrases all mention "Pip-Boy inventory".
    poke_ev = await harness.neuro.wait_for_context(
        contains="Pip-Boy inventory",
        silent=False,
        after_cursor=after_open,
        timeout=IDLE_POKE_TIMEOUT_S,
    )
    poke_msg = str(poke_ev.payload["data"]["message"])
    if "## Status" in poke_msg:
        raise AssertionError(f"Expected Pip-Boy idle poke, not status reminder: {poke_msg!r}")

    _assert_no_status_reminders(harness, after_open, "Pip-Boy inventory")
    await _close_pipboy_and_verify(harness)
    await harness.assert_clean_input()


CASES: list[E2ECase] = [
    E2ECase(
        "idle_reminders.container_open_idle_poke_without_status_reminder",
        test_container_open_idle_poke_without_status_reminder,
    ),
    E2ECase(
        "idle_reminders.pipboy_open_idle_poke_without_status_reminder",
        test_pipboy_open_idle_poke_without_status_reminder,
    ),
]
