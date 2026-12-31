"""Client for the opt-in C++ TestBridge loopback TCP control channel."""

from __future__ import annotations

import asyncio
from dataclasses import dataclass
import json
import time
from typing import Any


class BridgeError(RuntimeError):
    """Raised when TestBridge rejects a request or returns an error."""


@dataclass(frozen=True)
class SpawnResponse:
    ref: str
    name: str
    pos: tuple[float, float, float]


@dataclass(frozen=True)
class PingResponse:
    ready: bool
    neuro_connected: bool
    start_menu_auto: bool
    top_menu: int
    cell: str
    held_keys: int
    player_pos: tuple[float, float, float] | None


class TestBridgeClient:
    """Async NDJSON client talking to src/Debug/TestBridge.cpp on 127.0.0.1."""

    def __init__(self, host: str = "127.0.0.1", port: int = 8765) -> None:
        self.host = host
        self.port = port
        self._reader: asyncio.StreamReader | None = None
        self._writer: asyncio.StreamWriter | None = None

    async def connect(self, timeout: float = 30.0) -> None:
        deadline = time.monotonic() + timeout
        last_err: Exception | None = None
        while True:
            try:
                remaining = max(0.5, deadline - time.monotonic())
                self._reader, self._writer = await asyncio.wait_for(
                    asyncio.open_connection(self.host, self.port),
                    timeout=min(remaining, 2.0),
                )
                return
            except (OSError, asyncio.TimeoutError) as exc:
                last_err = exc
                if time.monotonic() >= deadline:
                    raise TimeoutError(
                        f"Timed out after {timeout:.1f}s connecting to TestBridge at {self.host}:{self.port} "
                        f"(is FNV running with NEURO_FNV_E2E_PORT={self.port}?): {last_err}"
                    ) from exc
                await asyncio.sleep(0.25)

    async def close(self) -> None:
        if self._writer is not None:
            self._writer.close()
            try:
                await self._writer.wait_closed()
            except Exception:
                pass
        self._reader = None
        self._writer = None

    async def _request(self, payload: dict[str, Any], timeout: float = 30.0) -> dict[str, Any]:
        if self._reader is None or self._writer is None:
            await self.connect(timeout=timeout)
        assert self._reader is not None and self._writer is not None

        line = json.dumps(payload, separators=(",", ":")) + "\n"
        self._writer.write(line.encode("utf-8"))
        await self._writer.drain()

        raw = await asyncio.wait_for(self._reader.readline(), timeout=timeout)
        if not raw:
            await self.close()
            raise ConnectionError("TestBridge closed the connection unexpectedly")
        return json.loads(raw.decode("utf-8"))

    async def ping(self, timeout: float = 5.0) -> PingResponse:
        resp = await self._request({"op": "ping"}, timeout=timeout)
        if not resp.get("ok"):
            raise BridgeError(f"ping failed: {resp.get('error', resp)}")
        pos_raw = resp.get("player_pos")
        pos = (float(pos_raw[0]), float(pos_raw[1]), float(pos_raw[2])) if isinstance(pos_raw, list) and len(pos_raw) == 3 else None
        return PingResponse(
            ready=bool(resp.get("ready", False)),
            neuro_connected=bool(resp.get("neuro_connected", False)),
            start_menu_auto=bool(resp.get("start_menu_auto", True)),
            top_menu=int(resp.get("top_menu", 0)),
            cell=str(resp.get("cell", "")),
            held_keys=int(resp.get("held_keys", 0)),
            player_pos=pos,
        )

    async def set_start_menu_auto(self, enabled: bool, timeout: float = 5.0) -> None:
        resp = await self._request({"op": "set_start_menu_auto", "enabled": bool(enabled)}, timeout=timeout)
        if not resp.get("ok"):
            raise BridgeError(f"set_start_menu_auto failed: {resp.get('error', resp)}")

    async def load_save(self, save_name: str, timeout: float = 35.0) -> None:
        resp = await self._request({"op": "load_save", "name": save_name}, timeout=timeout)
        if not resp.get("ok"):
            raise BridgeError(f"load_save({save_name!r}) failed: {resp.get('error', resp)}")

    async def console(self, commands: list[str | dict[str, Any]], timeout: float = 15.0) -> list[dict[str, Any]]:
        resp = await self._request({"op": "console", "commands": commands}, timeout=timeout)
        results = resp.get("results", [])
        if not resp.get("ok"):
            raise BridgeError(f"console failed: {resp}")
        return results

    async def spawn(
        self,
        form: str,
        *,
        distance: int = 140,
        direction: int = 0,
        forward: float | None = None,
        right: float | None = None,
        up: float | None = None,
        yaw_deg: float | None = None,
        scale: float | None = None,
        timeout: float = 15.0,
    ) -> SpawnResponse:
        payload: dict[str, Any] = {"op": "spawn", "form": form}
        if forward is not None or right is not None or up is not None:
            if forward is not None:
                payload["forward"] = float(forward)
            if right is not None:
                payload["right"] = float(right)
            if up is not None:
                payload["up"] = float(up)
        else:
            payload["distance"] = int(distance)
            payload["direction"] = int(direction)
        if yaw_deg is not None:
            payload["yaw_deg"] = float(yaw_deg)
        if scale is not None:
            payload["scale"] = float(scale)

        resp = await self._request(payload, timeout=timeout)
        if not resp.get("ok"):
            raise BridgeError(f"spawn({form!r}) failed: {resp.get('error', resp)}")
        pos_raw = resp.get("pos", [0.0, 0.0, 0.0])
        pos = (float(pos_raw[0]), float(pos_raw[1]), float(pos_raw[2]))
        return SpawnResponse(ref=str(resp["ref"]), name=str(resp.get("name", "")), pos=pos)

    async def wait_ready(self, *, require_neuro: bool = True, timeout: float = 30.0) -> PingResponse:
        deadline = time.monotonic() + timeout
        last_ping: PingResponse | None = None
        while True:
            last_ping = await self.ping(timeout=min(5.0, max(1.0, deadline - time.monotonic())))
            if last_ping.ready and (not require_neuro or last_ping.neuro_connected):
                return last_ping
            if time.monotonic() >= deadline:
                raise TimeoutError(
                    f"Timed out after {timeout:.1f}s waiting for game ready (last ping: {last_ping})"
                )
            await asyncio.sleep(0.2)
