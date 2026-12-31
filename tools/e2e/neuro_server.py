"""Local Neuro-SDK WebSocket server for deterministic E2E tests."""

from __future__ import annotations

import asyncio
from dataclasses import dataclass, field
import json
import re
import time
from typing import Any, Callable, Iterable
import uuid

import websockets
from websockets.asyncio.server import Server, ServerConnection


NEARBY_LINE_RE = re.compile(
    r"^- `(?P<id>\d+)` - \*\*(?P<category>[^*]+)\*\* - (?P<name>.+?) - (?P<distance>[^-]+?)(?: - quest target)?$"
)
ITEM_LINE_RE = re.compile(
    r"^- `(?P<index>\d+)` - (?P<name>.+?) x(?P<count>\d+)(?P<equipped> \(equipped\))?$"
)
ENEMY_LINE_RE = re.compile(
    r"^- `(?P<id>\d+)` - \*\*(?P<disposition>[^*]+)\*\* - (?P<name>.+?) - health (?P<health>[^-]+?) - "
    r"(?P<distance>[^-]+?) away - (?P<los>clear line of sight|no line of sight \(behind cover or a wall\))"
    r"(?: - wielding (?P<weapon>.+?))?(?P<targeting> - targeting you)?$"
)


@dataclass(frozen=True)
class NearbyEntry:
    id: int
    category: str
    name: str
    distance: str


@dataclass(frozen=True)
class ListedItemEntry:
    index: int
    name: str
    count: int
    equipped: bool = False


@dataclass(frozen=True)
class EnemyEntry:
    id: int
    disposition: str
    name: str
    health: str
    distance: str
    line_of_sight: bool
    weapon: str = ""
    targeting_player: bool = False


@dataclass(frozen=True)
class SdkEvent:
    seq: int
    timestamp: float
    direction: str  # "c2s" or "s2c"
    command: str
    payload: dict[str, Any]


@dataclass(frozen=True)
class ActionResult:
    id: str
    success: bool
    message: str


def parse_nearby_objects(text: str) -> list[NearbyEntry]:
    """Parse `## Nearby objects` markdown lines produced by GameplayHandler."""
    entries: list[NearbyEntry] = []
    for raw_line in text.splitlines():
        match = NEARBY_LINE_RE.match(raw_line.strip())
        if not match:
            continue
        entries.append(
            NearbyEntry(
                id=int(match.group("id")),
                category=match.group("category").strip(),
                name=match.group("name").strip(),
                distance=match.group("distance").strip(),
            )
        )
    return entries


def parse_item_listing(text: str) -> list[ListedItemEntry]:
    """Parse item listing markdown lines produced by Inventory::FormatItemPage."""
    entries: list[ListedItemEntry] = []
    for raw_line in text.splitlines():
        match = ITEM_LINE_RE.match(raw_line.strip())
        if not match:
            continue
        entries.append(
            ListedItemEntry(
                index=int(match.group("index")),
                name=match.group("name").strip(),
                count=int(match.group("count")),
                equipped=bool(match.group("equipped")),
            )
        )
    return entries


def parse_enemies(text: str) -> list[EnemyEntry]:
    """Parse `## Nearby enemies` markdown lines produced by CombatHandler::PrepareQueryEnemies."""
    entries: list[EnemyEntry] = []
    for raw_line in text.splitlines():
        match = ENEMY_LINE_RE.match(raw_line.strip())
        if not match:
            continue
        entries.append(
            EnemyEntry(
                id=int(match.group("id")),
                disposition=match.group("disposition").strip(),
                name=match.group("name").strip(),
                health=match.group("health").strip(),
                distance=match.group("distance").strip(),
                line_of_sight=match.group("los") == "clear line of sight",
                weapon=(match.group("weapon") or "").strip(),
                targeting_player=bool(match.group("targeting")),
            )
        )
    return entries


class NeuroMockServer:
    """In-process Neuro-SDK WebSocket server driving neuro-fnv.dll directly."""

    def __init__(
        self,
        host: str = "127.0.0.1",
        port: int = 8766,
        character_id: str = "neuro",
        display_name: str = "Neuro-sama",
    ) -> None:
        self.host = host
        self.port = port
        self.character_id = character_id
        self.display_name = display_name

        self._server: Server | None = None
        self._conn: ServerConnection | None = None
        self._events: list[SdkEvent] = []
        self._seq: int = 0
        self._registered_actions: dict[str, dict[str, Any]] = {}
        self._pending_results: dict[str, asyncio.Future[ActionResult]] = {}
        self._cond = asyncio.Condition()

    @property
    def url(self) -> str:
        return f"ws://{self.host}:{self.port}"

    @property
    def connected(self) -> bool:
        return self._conn is not None

    @property
    def registered_actions(self) -> set[str]:
        return set(self._registered_actions.keys())

    def cursor(self) -> int:
        return self._seq

    def events_since(self, cursor: int = 0) -> list[SdkEvent]:
        return [ev for ev in self._events if ev.seq > cursor]

    async def start(self) -> None:
        self._server = await websockets.serve(self._handle_client, self.host, self.port)
        sockets = self._server.sockets
        if sockets:
            self.port = sockets[0].getsockname()[1]

    async def stop(self) -> None:
        if self._conn is not None:
            try:
                await self._conn.close()
            except Exception:
                pass
            self._conn = None
        if self._server is not None:
            self._server.close()
            await self._server.wait_closed()
            self._server = None

    async def _record(self, direction: str, command: str, payload: dict[str, Any]) -> SdkEvent:
        async with self._cond:
            self._seq += 1
            ev = SdkEvent(
                seq=self._seq,
                timestamp=time.monotonic(),
                direction=direction,
                command=command,
                payload=payload,
            )
            self._events.append(ev)
            self._cond.notify_all()
            return ev

    async def _handle_client(self, websocket: ServerConnection) -> None:
        async with self._cond:
            if self._conn is not None and self._conn is not websocket:
                try:
                    await self._conn.close()
                except Exception:
                    pass
            self._conn = websocket
            self._registered_actions.clear()
            self._cond.notify_all()

        try:
            async for raw in websocket:
                if not isinstance(raw, str):
                    continue
                try:
                    msg = json.loads(raw)
                except json.JSONDecodeError:
                    await self._record("c2s", "<invalid-json>", {"raw": raw})
                    continue

                command = str(msg.get("command", ""))
                data = msg.get("data") if isinstance(msg.get("data"), dict) else {}

                if command == "startup":
                    async with self._cond:
                        self._registered_actions.clear()
                    await self._record("c2s", command, msg)
                    startup_reply = {
                        "command": "startup",
                        "data": {
                            "session": {
                                "sessionId": f"e2e-{uuid.uuid4().hex[:8]}",
                                "characterId": self.character_id,
                                "displayName": self.display_name,
                            }
                        },
                    }
                    await websocket.send(json.dumps(startup_reply))
                    await self._record("s2c", "startup", startup_reply)
                    continue

                if command == "actions/register":
                    actions = data.get("actions", [])
                    async with self._cond:
                        for action in actions:
                            if isinstance(action, dict) and isinstance(action.get("name"), str):
                                self._registered_actions[action["name"]] = action
                    await self._record("c2s", command, msg)
                    continue

                if command == "actions/unregister":
                    names = data.get("action_names", [])
                    async with self._cond:
                        for name in names:
                            if isinstance(name, str):
                                self._registered_actions.pop(name, None)
                    await self._record("c2s", command, msg)
                    continue

                if command == "action/result":
                    result = ActionResult(
                        id=str(data.get("id", "")),
                        success=bool(data.get("success", False)),
                        message=str(data.get("message") or ""),
                    )
                    await self._record("c2s", command, msg)
                    fut = self._pending_results.pop(result.id, None)
                    if fut is not None and not fut.done():
                        fut.set_result(result)
                    continue

                await self._record("c2s", command, msg)
        except websockets.ConnectionClosed:
            pass
        finally:
            async with self._cond:
                if self._conn is websocket:
                    self._conn = None
                    self._registered_actions.clear()
                    for fut in self._pending_results.values():
                        if not fut.done():
                            fut.set_exception(ConnectionError("Game WebSocket disconnected while awaiting action/result"))
                    self._pending_results.clear()
                    self._cond.notify_all()

    async def wait_for_connection(self, timeout: float = 30.0) -> None:
        deadline = time.monotonic() + timeout
        async with self._cond:
            while self._conn is None:
                remaining = deadline - time.monotonic()
                if remaining <= 0:
                    raise TimeoutError(
                        f"Timed out after {timeout:.1f}s waiting for neuro-fnv.dll to connect to {self.url}"
                    )
                try:
                    await asyncio.wait_for(self._cond.wait(), timeout=remaining)
                except asyncio.TimeoutError:
                    raise TimeoutError(
                        f"Timed out after {timeout:.1f}s waiting for neuro-fnv.dll to connect to {self.url}"
                    ) from None

    async def disconnect(self) -> None:
        if self._conn is not None:
            await self._conn.close()

    async def send_raw(self, text: str) -> None:
        if self._conn is None:
            raise ConnectionError("Cannot send raw message: no game client connected")
        await self._conn.send(text)
        await self._record("s2c", "<raw>", {"raw": text})

    async def wait_for_actions(self, required: Iterable[str], timeout: float = 15.0) -> set[str]:
        needed = set(required)
        deadline = time.monotonic() + timeout
        async with self._cond:
            while not needed.issubset(self._registered_actions.keys()):
                remaining = deadline - time.monotonic()
                if remaining <= 0:
                    missing = sorted(needed - set(self._registered_actions.keys()))
                    raise TimeoutError(
                        f"Timed out waiting for actions {missing}; currently registered: "
                        f"{sorted(self._registered_actions.keys())}"
                    )
                try:
                    await asyncio.wait_for(self._cond.wait(), timeout=remaining)
                except asyncio.TimeoutError:
                    missing = sorted(needed - set(self._registered_actions.keys()))
                    raise TimeoutError(
                        f"Timed out waiting for actions {missing}; currently registered: "
                        f"{sorted(self._registered_actions.keys())}"
                    ) from None
            return set(self._registered_actions.keys())

    async def wait_for_actions_absent(self, forbidden: Iterable[str], timeout: float = 15.0) -> set[str]:
        banned = set(forbidden)
        deadline = time.monotonic() + timeout
        async with self._cond:
            while banned.intersection(self._registered_actions.keys()):
                remaining = deadline - time.monotonic()
                if remaining <= 0:
                    still = sorted(banned.intersection(self._registered_actions.keys()))
                    raise TimeoutError(
                        f"Timed out waiting for actions {still} to unregister; currently registered: "
                        f"{sorted(self._registered_actions.keys())}"
                    )
                try:
                    await asyncio.wait_for(self._cond.wait(), timeout=remaining)
                except asyncio.TimeoutError:
                    still = sorted(banned.intersection(self._registered_actions.keys()))
                    raise TimeoutError(
                        f"Timed out waiting for actions {still} to unregister; currently registered: "
                        f"{sorted(self._registered_actions.keys())}"
                    ) from None
            return set(self._registered_actions.keys())

    async def wait_for_event(
        self,
        predicate: Callable[[SdkEvent], bool],
        *,
        after_cursor: int = 0,
        timeout: float = 15.0,
        description: str = "matching SDK event",
    ) -> SdkEvent:
        deadline = time.monotonic() + timeout
        checked = after_cursor
        async with self._cond:
            while True:
                for ev in self._events:
                    if ev.seq <= checked:
                        continue
                    checked = ev.seq
                    if predicate(ev):
                        return ev
                remaining = deadline - time.monotonic()
                if remaining <= 0:
                    raise TimeoutError(f"Timed out after {timeout:.1f}s waiting for {description}")
                try:
                    await asyncio.wait_for(self._cond.wait(), timeout=remaining)
                except asyncio.TimeoutError:
                    raise TimeoutError(f"Timed out after {timeout:.1f}s waiting for {description}") from None

    async def wait_for_context(
        self,
        *,
        contains: str | None = None,
        any_of: Iterable[str] | None = None,
        silent: bool | None = None,
        after_cursor: int = 0,
        timeout: float = 15.0,
    ) -> SdkEvent:
        needles = list(any_of) if any_of is not None else []

        def matches(ev: SdkEvent) -> bool:
            if ev.direction != "c2s" or ev.command != "context":
                return False
            data = ev.payload.get("data", {})
            if not isinstance(data, dict):
                return False
            msg = str(data.get("message", ""))
            if silent is not None and bool(data.get("silent")) != silent:
                return False
            if contains is not None and contains not in msg:
                return False
            if needles and not any(n in msg for n in needles):
                return False
            return True

        desc = f"context(contains={contains!r}, any_of={needles!r}, silent={silent!r})"
        return await self.wait_for_event(matches, after_cursor=after_cursor, timeout=timeout, description=desc)

    async def wait_for_force(
        self,
        *,
        action_names: Iterable[str] | None = None,
        state_contains: str | None = None,
        after_cursor: int = 0,
        timeout: float = 15.0,
    ) -> SdkEvent:
        required = set(action_names) if action_names is not None else set()

        def matches(ev: SdkEvent) -> bool:
            if ev.direction != "c2s" or ev.command != "actions/force":
                return False
            data = ev.payload.get("data", {})
            if not isinstance(data, dict):
                return False
            offered = set(str(n) for n in (data.get("action_names") or []))
            if required and not required.issubset(offered):
                return False
            if state_contains is not None and state_contains not in str(data.get("state") or ""):
                return False
            return True

        desc = f"actions/force(action_names={sorted(required)!r}, state_contains={state_contains!r})"
        return await self.wait_for_event(matches, after_cursor=after_cursor, timeout=timeout, description=desc)

    def contexts_since(self, cursor: int = 0) -> list[tuple[bool, str]]:
        """Return `(silent, message)` pairs for all game-to-server `context` events after `cursor`."""
        out: list[tuple[bool, str]] = []
        for ev in self.events_since(cursor):
            if ev.direction == "c2s" and ev.command == "context":
                data = ev.payload.get("data", {})
                if isinstance(data, dict):
                    out.append((bool(data.get("silent")), str(data.get("message", ""))))
        return out

    async def call_action(
        self,
        name: str,
        params: dict[str, Any] | None = None,
        *,
        timeout: float = 15.0,
    ) -> ActionResult:
        if self._conn is None:
            raise ConnectionError(f"Cannot call action '{name}': no game client connected")

        action_id = f"e2e-{uuid.uuid4().hex[:12]}"
        loop = asyncio.get_running_loop()
        fut: asyncio.Future[ActionResult] = loop.create_future()
        self._pending_results[action_id] = fut

        encoded_data = json.dumps(params) if params is not None else None
        payload = {
            "command": "action",
            "data": {
                "id": action_id,
                "name": name,
                "data": encoded_data,
            },
        }
        await self._conn.send(json.dumps(payload))
        await self._record("s2c", "action", payload)

        try:
            return await asyncio.wait_for(fut, timeout=timeout)
        except asyncio.TimeoutError:
            self._pending_results.pop(action_id, None)
            raise TimeoutError(f"Timed out after {timeout:.1f}s waiting for action/result for '{name}' ({action_id})") from None

    def format_transcript(self, since_cursor: int = 0, limit: int = 40) -> str:
        events = self.events_since(since_cursor)[-limit:]
        lines: list[str] = []
        for ev in events:
            arrow = "GAME->" if ev.direction == "c2s" else "TEST->"
            if ev.command == "context":
                data = ev.payload.get("data", {})
                silent = data.get("silent")
                msg = str(data.get("message", "")).replace("\n", "\\n")
                if len(msg) > 200:
                    msg = msg[:200] + "..."
                lines.append(f"  [{ev.seq:04d}] {arrow} context(silent={silent}): {msg}")
            elif ev.command == "actions/register":
                names = [a.get("name") for a in ev.payload.get("data", {}).get("actions", [])]
                lines.append(f"  [{ev.seq:04d}] {arrow} actions/register: {names}")
            elif ev.command == "actions/unregister":
                names = ev.payload.get("data", {}).get("action_names", [])
                lines.append(f"  [{ev.seq:04d}] {arrow} actions/unregister: {names}")
            elif ev.command == "action":
                data = ev.payload.get("data", {})
                lines.append(
                    f"  [{ev.seq:04d}] {arrow} action {data.get('name')} (id={data.get('id')}): {data.get('data')}"
                )
            elif ev.command == "action/result":
                data = ev.payload.get("data", {})
                msg = str(data.get("message", "")).replace("\n", "\\n")
                if len(msg) > 200:
                    msg = msg[:200] + "..."
                lines.append(
                    f"  [{ev.seq:04d}] {arrow} action/result(id={data.get('id')}, ok={data.get('success')}): {msg}"
                )
            else:
                lines.append(f"  [{ev.seq:04d}] {arrow} {ev.command}: {json.dumps(ev.payload)[:200]}")
        return "\n".join(lines) if lines else "  (no SDK events recorded)"
