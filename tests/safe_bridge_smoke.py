#!/usr/bin/env python3
"""B1 smoke and privacy checks for game_ai_rl_sts_bridge."""

from __future__ import annotations

import importlib.util
import subprocess
import sys
from collections import Counter
from collections.abc import Mapping
from pathlib import Path
from types import MappingProxyType
from typing import Any

FORBIDDEN_KEYS = {
    "seed",
    "rng",
    "random_state",
    "draw_order",
    "uuid",
    "action_queue",
    "card_queue",
    "search",
    "tree",
    "value",
}
FORBIDDEN_EXPORTS = {
    "Agent",
    "BattleContext",
    "Card",
    "GameContext",
    "NNInterface",
    "Relic",
    "ScumSearchAgent2",
    "get_seed_long",
    "get_seed_str",
    "play",
}


def expect_error(expected: str, function: Any, *args: Any) -> None:
    try:
        function(*args)
    except (RuntimeError, ValueError) as error:
        assert expected in str(error), (expected, str(error))
    else:
        raise AssertionError(f"expected error containing {expected!r}")


def assert_safe_tree(value: Any, path: str = "$") -> None:
    if isinstance(value, Mapping):
        assert isinstance(value, MappingProxyType), path
        for key, item in value.items():
            assert isinstance(key, str), f"{path}: non-string key"
            assert key.lower() not in FORBIDDEN_KEYS, f"{path}.{key}: forbidden key"
            assert_safe_tree(item, f"{path}.{key}")
        return
    if isinstance(value, tuple):
        for index, item in enumerate(value):
            assert_safe_tree(item, f"{path}[{index}]")
        return
    assert value is None or isinstance(value, (bool, int, str)), (
        path,
        type(value).__name__,
    )


def load_module(module_path: Path) -> Any:
    spec = importlib.util.spec_from_file_location("game_ai_rl_sts_bridge", module_path)
    assert spec is not None and spec.loader is not None
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def check_symbols(module_path: Path) -> None:
    raw = subprocess.run(
        ["nm", "-D", "--defined-only", str(module_path)],
        check=True,
        capture_output=True,
        text=True,
    ).stdout
    demangled = subprocess.run(
        ["c++filt"],
        input=raw,
        check=True,
        capture_output=True,
        text=True,
    ).stdout
    assert "PyInit_game_ai_rl_sts_bridge" in raw
    for forbidden in FORBIDDEN_EXPORTS:
        assert forbidden not in demangled, f"unsafe dynamic symbol: {forbidden}"


def main() -> None:
    if len(sys.argv) != 2:
        raise SystemExit("usage: safe_bridge_smoke.py PATH_TO_EXTENSION")
    module_path = Path(sys.argv[1]).resolve()
    assert module_path.is_file(), module_path

    check_symbols(module_path)
    bridge = load_module(module_path)
    public_module_names = {name for name in dir(bridge) if not name.startswith("_")}
    assert public_module_names == {"BridgeSession"}, public_module_names
    assert FORBIDDEN_EXPORTS.isdisjoint(dir(bridge))

    session = bridge.BridgeSession()
    public_session_names = {name for name in dir(session) if not name.startswith("_")}
    assert public_session_names == {"close", "current", "reset"}, public_session_names
    assert not hasattr(session, "__dict__")
    expect_error("session_not_reset", session.current)

    invalid_character = bridge.BridgeSession()
    expect_error("unsupported_character", invalid_character.reset, "SILENT", 0, 1)
    invalid_character.close()

    invalid_ascension = bridge.BridgeSession()
    expect_error("unsupported_ascension", invalid_ascension.reset, "IRONCLAD", 1, 1)
    invalid_ascension.close()

    decision = session.reset("IRONCLAD", 0, 1)
    assert isinstance(decision, MappingProxyType)
    assert decision["bridge_protocol_version"] == "sts-bridge/1"
    assert decision["observation_schema_version"] == "game-ai-rl.observation/1.0"
    assert decision["action_schema_version"] == "game-ai-rl.action/1.0"
    assert decision["step_index"] == 0
    assert decision["phase"] == "event"

    state = decision["state"]
    assert state["run"]["character"] == "IRONCLAD"
    assert state["run"]["ascension"] == 0
    assert state["run"]["act"] == 1
    assert state["run"]["floor"] == 0
    assert state["run"]["boss"] in {"SLIME_BOSS", "THE_GUARDIAN", "HEXAGHOST"}
    assert state["player"] == {
        "hp": 80,
        "max_hp": 80,
        "gold": 99,
        "keys": {"ruby": False, "emerald": False, "sapphire": False},
    }
    assert Counter(card["id"] for card in state["deck"]) == {
        "STRIKE_RED": 5,
        "DEFEND_RED": 4,
        "BASH": 1,
    }
    assert [relic["id"] for relic in state["relics"]] == ["Burning Blood"]
    assert len(state["potions"]) == 3
    assert all(potion["id"] is None for potion in state["potions"])
    assert state["map"]["current_node"] is None
    assert state["map"]["visible_nodes"]
    assert state["map"]["visible_edges"]
    assert state["screen"]["event_id"] == "NEOW"
    assert state["screen"]["stage"] == "intro"
    assert state["screen"]["options"] == (
        {"choice_index": 0, "option_id": "CONTINUE", "enabled": True},
    )
    assert decision["legal_actions"] == (
        {
            "action_id": "choose:0",
            "kind": "choose",
            "arguments": {"choice_index": 0},
        },
    )
    assert_safe_tree(decision)

    try:
        decision["phase"] = "map"
    except TypeError:
        pass
    else:
        raise AssertionError("top-level decision is mutable")
    try:
        state["player"]["hp"] = 1
    except TypeError:
        pass
    else:
        raise AssertionError("nested player state is mutable")
    try:
        decision["legal_actions"][0]["arguments"]["choice_index"] = 1
    except TypeError:
        pass
    else:
        raise AssertionError("nested action arguments are mutable")

    current = session.current()
    assert current == decision
    assert current is not decision
    expect_error("session_already_reset", session.reset, "IRONCLAD", 0, 1)
    assert not hasattr(session, "step")
    assert not hasattr(session, "result")

    session.close()
    session.close()
    expect_error("closed_session", session.current)
    expect_error("closed_session", session.reset, "IRONCLAD", 0, 1)

    print(
        "safe bridge smoke passed:",
        f"phase={decision['phase']}",
        f"actions={len(decision['legal_actions'])}",
        f"deck={len(state['deck'])}",
        f"map_nodes={len(state['map']['visible_nodes'])}",
    )


if __name__ == "__main__":
    main()
