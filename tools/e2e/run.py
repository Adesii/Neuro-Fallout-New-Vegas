"""CLI runner for the deterministic neuro-FNV E2E test suite."""

from __future__ import annotations

import argparse
import asyncio
import os
from pathlib import Path
import sys
import time
import traceback

from tools.e2e.config import E2EConfig, load_config
from tools.e2e.harness import E2ECase, E2EHarness
from tools.e2e.test_combat_and_vats import CASES as COMBAT_CASES
from tools.e2e.test_container_looting import CASES as CONTAINER_CASES
from tools.e2e.test_idle_and_reminders import CASES as IDLE_CASES
from tools.e2e.test_navigation_and_stance import CASES as NAV_CASES
from tools.e2e.test_pipboy_inventory import CASES as PIPBOY_CASES
from tools.e2e.test_protocol_resilience import CASES as PROTOCOL_CASES
from tools.e2e.test_stub_menus import CASES as STUB_MENU_CASES


CASES: list[E2ECase] = [
    *CONTAINER_CASES,
    *PIPBOY_CASES,
    *IDLE_CASES,
    *NAV_CASES,
    *COMBAT_CASES,
    *PROTOCOL_CASES,
    *STUB_MENU_CASES,
]


async def _run_suite(config: E2EConfig, name_filter: str | None, connect_timeout: float) -> int:
    selected: list[E2ECase] = [
        case for case in CASES if not name_filter or name_filter.lower() in case.name.lower()
    ]
    if not selected:
        print(f"No E2E cases match filter {name_filter!r}. Available: {[c.name for c in CASES]}", file=sys.stderr)
        return 2

    harness = E2EHarness(config)
    print(
        f"Starting Neuro mock server on ws://{config.neuro_host}:{config.neuro_port} "
        f"and connecting to TestBridge on {config.bridge_host}:{config.bridge_port} "
        f"(base save: {config.base_save!r})..."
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
    parser = argparse.ArgumentParser(
        description="Run deterministic neuro-FNV E2E tests against a running FNV instance."
    )
    parser.add_argument(
        "--save",
        default=os.environ.get("NEURO_FNV_E2E_SAVE"),
        help="Name of the shared empty-box base save (e.g. e2e_empty_box). No config file required when set.",
    )
    parser.add_argument(
        "--config",
        type=Path,
        default=Path(os.environ["NEURO_FNV_E2E_CONFIG"]) if "NEURO_FNV_E2E_CONFIG" in os.environ else None,
        help="Optional JSON config file for custom ports, log_path, or item/container FormID overrides.",
    )
    parser.add_argument(
        "--bridge-port",
        type=int,
        default=int(os.environ.get("NEURO_FNV_E2E_PORT", "8765")),
        help="TestBridge TCP port (default: $NEURO_FNV_E2E_PORT or 8765).",
    )
    parser.add_argument(
        "--neuro-port",
        type=int,
        default=8766,
        help="Local Neuro mock WebSocket server port (default: 8766).",
    )
    parser.add_argument(
        "--log",
        type=Path,
        default=None,
        help="Optional path to neuro-fnv.log for automatic failure excerpts.",
    )
    parser.add_argument(
        "--filter",
        dest="name_filter",
        default=None,
        help="Optional case-insensitive substring filter for test case names (e.g. pipboy, combat, container_looting).",
    )
    parser.add_argument(
        "--list",
        action="store_true",
        help="List all available E2E test cases (respecting --filter) and exit without connecting to FNV.",
    )
    parser.add_argument(
        "--connect-timeout",
        type=float,
        default=45.0,
        help="Seconds to wait for FNV TestBridge + NeuroSDK WebSocket connection (default: 45).",
    )
    args = parser.parse_args(argv)

    if args.list:
        selected = [c for c in CASES if not args.name_filter or args.name_filter.lower() in c.name.lower()]
        for case in selected:
            doc = (case.fn.__doc__ or "").strip().splitlines()[0] if case.fn.__doc__ else ""
            print(f"{case.name}" + (f"  - {doc}" if doc else ""))
        print(f"\n{len(selected)} test case(s) listed ({len(CASES)} total).")
        return 0

    if args.config is not None:
        if not args.config.is_file():
            print(f"Config file not found: {args.config}", file=sys.stderr)
            return 2
        config = load_config(args.config)
        if args.save:
            config = E2EConfig(
                base_save=args.save,
                bridge_host=config.bridge_host,
                bridge_port=config.bridge_port,
                neuro_host=config.neuro_host,
                neuro_port=config.neuro_port,
                log_path=args.log or config.log_path,
                looting=config.looting,
            )
    elif args.save:
        config = E2EConfig(
            base_save=args.save,
            bridge_port=args.bridge_port,
            neuro_port=args.neuro_port,
            log_path=args.log,
        )
    else:
        print(
            "Specify --save <empty_box_save_name> (e.g. --save e2e_empty_box) or --config <file.json>.",
            file=sys.stderr,
        )
        return 2

    return asyncio.run(_run_suite(config, args.name_filter, args.connect_timeout))


if __name__ == "__main__":
    raise SystemExit(main())
