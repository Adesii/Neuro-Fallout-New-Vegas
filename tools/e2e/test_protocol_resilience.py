"""Tier 3 deterministic E2E tests for NeuroSDK transport & reconnect resilience (todos #32, #49)."""

from __future__ import annotations

import asyncio
import json

from tools.e2e.harness import E2ECase, E2EHarness
from tools.e2e.neuro_server import parse_nearby_objects
from tools.e2e.scene import SceneObject


GAMEPLAY_ACTIONS = {"query_nearby", "search_nearby", "move_to_object"}


async def test_disconnect_mid_walk_reconnects_cleanly(harness: E2EHarness) -> None:
    """Drop WebSocket mid-walk -> verify zero stuck DirectInput keys, automatic reconnect (~10 s), and FreshStatus."""
    await harness.reset_to_empty_box(expected_actions=GAMEPLAY_ACTIONS)
    await harness.build_scene([SceneObject(form="metal_box", forward_m=10.0, alias="box")])

    q_res = await harness.neuro.call_action("query_nearby", {})
    if not q_res.success:
        raise AssertionError(f"query_nearby failed: {q_res.message}")
    nearby = parse_nearby_objects(q_res.message)
    boxes = [e for e in nearby if e.name.lower() == "metal box"]
    if not boxes:
        raise AssertionError(f"Expected Metal Box in query_nearby; got {nearby}")

    before_move = harness.neuro.cursor()
    move_res = await harness.neuro.call_action("move_to_object", {"id": boxes[0].id})
    if not move_res.success:
        raise AssertionError(f"move_to_object failed: {move_res.message}")
    await harness.neuro.wait_for_context(
        contains="Moving to Metal Box.",
        silent=True,
        after_cursor=before_move,
        timeout=10.0,
    )

    # Sever the WebSocket mid-walk (simulating a Neuro server restart/crash).
    before_drop = harness.neuro.cursor()
    await harness.neuro.disconnect()
    await asyncio.sleep(0.5)

    # ResetAutomation must immediately release all scripted DirectInput keys (todo #32).
    await harness.assert_clean_input()

    # NeuroSDK::kReconnectDelay is 10 s; wait for automatic reconnection and FreshStatus.
    await harness.neuro.wait_for_connection(timeout=25.0)
    await harness.neuro.wait_for_context(
        contains="## Status after reconnecting",
        silent=False,
        after_cursor=before_drop,
        timeout=15.0,
    )
    await harness.neuro.wait_for_actions(GAMEPLAY_ACTIONS, timeout=15.0)

    # Verify the reconnected session serves actions normally.
    after_res = await harness.neuro.call_action("query_nearby", {})
    if not after_res.success:
        raise AssertionError(f"query_nearby after reconnect failed: {after_res.message}")
    await harness.assert_clean_input()


async def test_utf8_payload_speech_finished_and_unknown_command(harness: E2EHarness) -> None:
    """Send speech_finished, unknown actions/reregister_all, and UTF-8 action data without breaking the connection (todo #49)."""
    await harness.reset_to_empty_box(expected_actions=GAMEPLAY_ACTIONS)
    start_cursor = harness.neuro.cursor()

    # 1. Raw S2C speech_finished and unknown command (libneurosdk must drain/ignore cleanly without dropping socket).
    await harness.neuro.send_raw(json.dumps({"command": "speech_finished", "data": {}}))
    await harness.neuro.send_raw(json.dumps({"command": "actions/reregister_all"}))
    await asyncio.sleep(0.3)

    # 2. Action with non-ASCII UTF-8 characters in its JSON data payload.
    utf8_res = await harness.neuro.call_action("search_nearby", {"search": "café naïve — box"})
    if not utf8_res.success:
        raise AssertionError(f"UTF-8 search_nearby failed: {utf8_res.message}")

    # 3. Connection must have stayed alive (no reconnect startup) and still respond cleanly.
    if not harness.neuro.connected:
        raise AssertionError("NeuroSDK WebSocket disconnected after S2C speech_finished/unknown/UTF-8 payloads")
    reconnects = [
        ev for ev in harness.neuro.events_since(start_cursor) if ev.direction == "c2s" and ev.command == "startup"
    ]
    if reconnects:
        raise AssertionError(f"Unexpected reconnect startup after protocol resilience checks: {reconnects}")

    check_res = await harness.neuro.call_action("query_nearby", {})
    if not check_res.success:
        raise AssertionError(f"Follow-up query_nearby failed: {check_res.message}")
    await harness.assert_clean_input()


CASES: list[E2ECase] = [
    E2ECase("protocol.disconnect_mid_walk_reconnects_cleanly", test_disconnect_mid_walk_reconnects_cleanly),
    E2ECase(
        "protocol.utf8_payload_speech_finished_and_unknown_command",
        test_utf8_payload_speech_finished_and_unknown_command,
    ),
]
