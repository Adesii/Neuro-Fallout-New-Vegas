"""CLI runner for the deterministic neuro-FNV E2E test suite."""

from __future__ import annotations

import argparse
import asyncio
import os
from pathlib import Path
import sys
import time
import traceback

from tools.e2e.config import load_config
from tools.e2e.harness import E2EHarness
from tools.e2e.test_container_looting import CASES, E2ECase


async def _run_suite(config_path: Path, name_filter: str | None, connect_timeout: float) -> int:
    config = load_config(config_path)
    selected: list[E2ECase] = [
        case for case in CASES if not name_filter or name_filter.lower() in case.name.lower()
    ]
    if not selected:
        print(f"No E2E cases match filter {name_filter!r}. Available: {[c.name for c in CASES]}", file=sys.stderr)
        return 2

    harness = E2EHarness(config)
    print(
        f"Starting Neuro mock server on ws://{config.neuro_host}:{config.neuro_port} "
        f"and connecting to TestBridge on {config.bridge_host}:{config.bridge_port}..."
    )
    await harness.start(connect_timeout=connect_timeout)

    passed = 0
    failed = 0
    try:
        for case in selected:
            start_cursor = harness.neuro.cursor()
            t0 = time.monotonic()
            print(f"[RUN ] {case.name}", flush=True)
            try:
                await case.fn(harness)
                elapsed = time.monotonic() - t0
                print(f"[PASS] {case.name} ({elapsed:.2f}s)", flush=True)
                passed += 1
            except Exception as exc:
                elapsed = time.monotonic() - t0
                print(f"[FAIL] {case.name} ({elapsed:.2f}s): {exc}", flush=True)
                traceback.print_exc()
                diag = await harness.format_diagnostics(start_cursor)
                print(diag, flush=True)
                failed += 1
    finally:
        await harness.stop()

    print(f"\nE2E summary: {passed} passed, {failed} failed ({len(selected)} total)")
    return 0 if failed == 0 else 1


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Run deterministic neuro-FNV E2E tests against a running FNV instance.")
    parser.add_argument(
        "--config",
        type=Path,
        default=Path(os.environ.get("NEURO_FNV_E2E_CONFIG", "tools/e2e/fixtures/looting.local.json")),
        help="Path to the E2E fixture config JSON (default: $NEURO_FNV_E2E_CONFIG or tools/e2e/fixtures/looting.local.json).",
    )
    parser.add_argument(
        "--filter",
        dest="name_filter",
        default=None,
        help="Optional case-insensitive substring filter for test case names.",
    )
    parser.add_argument(
        "--connect-timeout",
        type=float,
        default=45.0,
        help="Seconds to wait for FNV TestBridge + NeuroSDK WebSocket connection (default: 45).",
    )
    args = parser.parse_args(argv)
    if not args.config.is_file():
        print(
            f"Config file not found: {args.config}\n"
            f"Copy tools/e2e/fixtures/looting.example.json to {args.config} and fill in your base save, "
            f"chest reference, and verified item FormIDs.",
            file=sys.stderr,
        )
        return 2
    return asyncio.run(_run_suite(args.config, args.name_filter, args.connect_timeout))


if __name__ == "__main__":
    raise SystemExit(main())
