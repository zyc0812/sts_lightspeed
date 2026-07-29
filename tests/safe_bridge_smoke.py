#!/usr/bin/env python3
"""B4 first-combat-action smoke and privacy checks for game_ai_rl_sts_bridge."""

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
    assert public_session_names == {"close", "current", "reset", "step"}, (
        public_session_names
    )
    assert not hasattr(session, "__dict__")
    expect_error("session_not_reset", session.current)
    expect_error("session_not_reset", session.step, 0, "choose:0")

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
    assert not hasattr(session, "result")

    expect_error("unknown_action", session.step, 0, "choose:99")
    assert session.current() == decision

    options_decision = session.step(0, "choose:0")
    assert options_decision["step_index"] == 1
    assert options_decision["phase"] == "event"
    assert options_decision["state"]["screen"]["event_id"] == "NEOW"
    assert options_decision["state"]["screen"]["stage"] == "options"

    options = options_decision["state"]["screen"]["options"]
    assert len(options) == 4
    assert [option["choice_index"] for option in options] == [0, 1, 2, 3]
    assert options == (
        {
            "choice_index": 0,
            "option_id": "RANDOM_COLORLESS:NONE",
            "bonus_id": "RANDOM_COLORLESS",
            "drawback_id": "NONE",
            "enabled": True,
        },
        {
            "choice_index": 1,
            "option_id": "THREE_SMALL_POTIONS:NONE",
            "bonus_id": "THREE_SMALL_POTIONS",
            "drawback_id": "NONE",
            "enabled": True,
        },
        {
            "choice_index": 2,
            "option_id": "RANDOM_COLORLESS_2:TEN_PERCENT_HP_LOSS",
            "bonus_id": "RANDOM_COLORLESS_2",
            "drawback_id": "TEN_PERCENT_HP_LOSS",
            "enabled": True,
        },
        {
            "choice_index": 3,
            "option_id": "BOSS_RELIC:LOSE_STARTER_RELIC",
            "bonus_id": "BOSS_RELIC",
            "drawback_id": "LOSE_STARTER_RELIC",
            "enabled": True,
        },
    )
    assert options_decision["legal_actions"] == tuple(
        {
            "action_id": f"choose:{index}",
            "kind": "choose",
            "arguments": {"choice_index": index},
        }
        for index in range(4)
    )
    assert_safe_tree(options_decision)

    expect_error("stale_action", session.step, 0, "choose:0")
    assert session.current() == options_decision
    expect_error("unknown_action", session.step, 1, "choose:99")
    assert session.current() == options_decision
    expect_error("unsupported_phase", session.step, 1, "choose:0")
    assert session.current() == options_decision

    reward_decision = session.step(1, "choose:1")
    assert reward_decision["step_index"] == 2
    assert reward_decision["phase"] == "combat_reward"
    reward_state = reward_decision["state"]
    assert reward_state["player"] == state["player"]
    assert reward_state["deck"] == state["deck"]
    assert all(potion["id"] is None for potion in reward_state["potions"])
    assert reward_state["screen"] == {
        "source": "NEOW",
        "rewards": (
            {
                "choice_index": 0,
                "reward_type": "potion",
                "potion_id": "HeartOfIron",
                "can_claim": True,
            },
            {
                "choice_index": 1,
                "reward_type": "potion",
                "potion_id": "Fruit Juice",
                "can_claim": True,
            },
            {
                "choice_index": 2,
                "reward_type": "potion",
                "potion_id": "ElixirPotion",
                "can_claim": True,
            },
        ),
        "can_proceed": True,
    }
    assert reward_decision["legal_actions"] == (
        {
            "action_id": "choose:0",
            "kind": "choose",
            "arguments": {"choice_index": 0},
        },
        {
            "action_id": "choose:1",
            "kind": "choose",
            "arguments": {"choice_index": 1},
        },
        {
            "action_id": "choose:2",
            "kind": "choose",
            "arguments": {"choice_index": 2},
        },
        {"action_id": "proceed", "kind": "proceed", "arguments": {}},
    )
    assert_safe_tree(reward_decision)

    expect_error("stale_action", session.step, 1, "choose:1")
    assert session.current() == reward_decision
    expect_error("unknown_action", session.step, 2, "choose:99")
    assert session.current() == reward_decision
    expect_error("unsupported_phase", session.step, 2, "choose:1")
    assert session.current() == reward_decision
    expect_error("invalid_action", session.step, 2, "proceed")
    assert session.current() == reward_decision

    first_claim = session.step(2, "choose:0")
    assert first_claim["step_index"] == 3
    assert [potion["id"] for potion in first_claim["state"]["potions"]] == [
        "Heart Of Iron",
        None,
        None,
    ]
    assert [
        reward["potion_id"]
        for reward in first_claim["state"]["screen"]["rewards"]
    ] == ["Fruit Juice", "ElixirPotion"]
    assert [action["action_id"] for action in first_claim["legal_actions"]] == [
        "discard_potion:0",
        "choose:0",
        "choose:1",
        "proceed",
    ]
    assert_safe_tree(first_claim)
    expect_error("stale_action", session.step, 2, "choose:0")
    assert session.current() == first_claim

    second_claim = session.step(3, "choose:0")
    assert second_claim["step_index"] == 4
    assert [potion["id"] for potion in second_claim["state"]["potions"]] == [
        "Heart Of Iron",
        "Fruit Juice",
        None,
    ]
    assert [
        reward["potion_id"]
        for reward in second_claim["state"]["screen"]["rewards"]
    ] == ["ElixirPotion"]
    assert [action["action_id"] for action in second_claim["legal_actions"]] == [
        "discard_potion:0",
        "use_potion:1",
        "discard_potion:1",
        "choose:0",
        "proceed",
    ]
    assert_safe_tree(second_claim)

    third_claim = session.step(4, "choose:0")
    assert third_claim["step_index"] == 5
    assert [potion["id"] for potion in third_claim["state"]["potions"]] == [
        "Heart Of Iron",
        "Fruit Juice",
        "Elixir Potion",
    ]
    assert third_claim["state"]["screen"]["rewards"] == ()
    assert [action["action_id"] for action in third_claim["legal_actions"]] == [
        "discard_potion:0",
        "use_potion:1",
        "discard_potion:1",
        "discard_potion:2",
        "proceed",
    ]
    assert_safe_tree(third_claim)
    expect_error("unknown_action", session.step, 5, "choose:0")
    assert session.current() == third_claim
    expect_error("unsupported_phase", session.step, 5, "use_potion:1")
    assert session.current() == third_claim

    map_decision = session.step(5, "proceed")
    assert map_decision["step_index"] == 6
    assert map_decision["phase"] == "map"
    assert map_decision["state"]["map"]["current_node"] is None
    assert map_decision["state"]["screen"] == {
        "options": (
            {"choice_index": 0, "x": 1, "y": 0, "room": "MONSTER"},
            {"choice_index": 1, "x": 3, "y": 0, "room": "MONSTER"},
        ),
    }
    assert [action["action_id"] for action in map_decision["legal_actions"]] == [
        "discard_potion:0",
        "use_potion:1",
        "discard_potion:1",
        "discard_potion:2",
        "choose:0",
        "choose:1",
        "return",
    ]
    assert_safe_tree(map_decision)
    expect_error("stale_action", session.step, 5, "proceed")
    assert session.current() == map_decision
    expect_error("unknown_action", session.step, 6, "choose:99")
    assert session.current() == map_decision
    expect_error("unsupported_phase", session.step, 6, "choose:1")
    assert session.current() == map_decision
    expect_error("unsupported_phase", session.step, 6, "return")
    assert session.current() == map_decision
    expect_error("unsupported_phase", session.step, 6, "use_potion:1")
    assert session.current() == map_decision

    combat_decision = session.step(6, "choose:0")
    assert combat_decision["step_index"] == 7
    assert combat_decision["phase"] == "combat"
    assert combat_decision["state"]["run"] == {
        "character": "IRONCLAD",
        "ascension": 0,
        "act": 1,
        "floor": 1,
        "boss": "SLIME_BOSS",
    }
    assert combat_decision["state"]["player"] == {
        "hp": 80,
        "max_hp": 80,
        "gold": 99,
        "keys": {"ruby": False, "emerald": False, "sapphire": False},
        "energy": 3,
        "block": 0,
    }
    assert combat_decision["state"]["map"]["current_node"] == {
        "x": 1,
        "y": 0,
        "room": "MONSTER",
    }
    combat_potions = combat_decision["state"]["potions"]
    assert [potion["id"] for potion in combat_potions] == [
        "Heart Of Iron",
        "Fruit Juice",
        "Elixir Potion",
    ]
    assert all(potion["can_use"] for potion in combat_potions)
    assert all(potion["can_discard"] for potion in combat_potions)
    assert not any(potion["requires_target"] for potion in combat_potions)

    combat = combat_decision["state"]["screen"]
    assert combat["encounter_id"] == "CULTIST"
    assert combat["turn"] == 1
    assert combat["player"] == {
        "hp": 80,
        "max_hp": 80,
        "energy": 3,
        "block": 0,
    }
    assert combat["monsters"] == (
        {
            "monster_index": 0,
            "id": "CULTIST",
            "hp": 51,
            "max_hp": 51,
            "block": 0,
            "is_gone": False,
            "half_dead": False,
            "targetable": True,
            "intent_id": "CULTIST_INCANTATION",
            "base_damage": None,
            "adjusted_damage": None,
            "attack_count": None,
        },
    )
    assert [card["id"] for card in combat["hand"]] == [
        "STRIKE_RED",
        "STRIKE_RED",
        "BASH",
        "DEFEND_RED",
        "DEFEND_RED",
    ]
    assert all(card["is_playable"] for card in combat["hand"])
    assert [card["id"] for card in combat["draw_pile"]] == [
        "DEFEND_RED",
        "DEFEND_RED",
        "STRIKE_RED",
        "STRIKE_RED",
        "STRIKE_RED",
    ]
    assert combat["discard_pile"] == ()
    assert combat["exhaust_pile"] == ()
    assert len(combat["hand"]) + len(combat["draw_pile"]) == 10

    combat_action_ids = [
        action["action_id"] for action in combat_decision["legal_actions"]
    ]
    assert combat_action_ids == [
        "play:0:target:0",
        "play:1:target:0",
        "play:2:target:0",
        "play:3",
        "play:4",
        "end_turn",
        "use_potion:0",
        "discard_potion:0",
        "use_potion:1",
        "discard_potion:1",
        "use_potion:2",
        "discard_potion:2",
    ]
    assert len(combat_action_ids) == len(set(combat_action_ids))
    assert_safe_tree(combat_decision)
    assert session.current() == combat_decision
    expect_error("stale_action", session.step, 6, "choose:0")
    assert session.current() == combat_decision
    expect_error("unknown_action", session.step, 7, "play:99")
    assert session.current() == combat_decision
    for action_id in combat_action_ids[1:]:
        expect_error("unsupported_phase", session.step, 7, action_id)
        assert session.current() == combat_decision

    post_strike_decision = session.step(7, "play:0:target:0")
    assert post_strike_decision["step_index"] == 8
    assert post_strike_decision["phase"] == "combat"
    assert post_strike_decision["state"]["run"] == combat_decision["state"]["run"]
    assert post_strike_decision["state"]["player"] == {
        "hp": 80,
        "max_hp": 80,
        "gold": 99,
        "keys": {"ruby": False, "emerald": False, "sapphire": False},
        "energy": 2,
        "block": 0,
    }
    assert post_strike_decision["state"]["map"] == combat_decision["state"]["map"]
    assert post_strike_decision["state"]["potions"] == combat_potions

    post_strike = post_strike_decision["state"]["screen"]
    assert post_strike["encounter_id"] == "CULTIST"
    assert post_strike["turn"] == 1
    assert post_strike["player"] == {
        "hp": 80,
        "max_hp": 80,
        "energy": 2,
        "block": 0,
    }
    assert post_strike["monsters"] == (
        {
            "monster_index": 0,
            "id": "CULTIST",
            "hp": 45,
            "max_hp": 51,
            "block": 0,
            "is_gone": False,
            "half_dead": False,
            "targetable": True,
            "intent_id": "CULTIST_INCANTATION",
            "base_damage": None,
            "adjusted_damage": None,
            "attack_count": None,
        },
    )
    assert [card["id"] for card in post_strike["hand"]] == [
        "STRIKE_RED",
        "BASH",
        "DEFEND_RED",
        "DEFEND_RED",
    ]
    assert all(card["is_playable"] for card in post_strike["hand"])
    assert post_strike["draw_pile"] == combat["draw_pile"]
    assert [card["id"] for card in post_strike["discard_pile"]] == ["STRIKE_RED"]
    assert post_strike["exhaust_pile"] == ()
    assert (
        len(post_strike["hand"])
        + len(post_strike["draw_pile"])
        + len(post_strike["discard_pile"])
        == 10
    )

    post_strike_action_ids = [
        action["action_id"] for action in post_strike_decision["legal_actions"]
    ]
    assert post_strike_action_ids == [
        "play:0:target:0",
        "play:1:target:0",
        "play:2",
        "play:3",
        "end_turn",
        "use_potion:0",
        "discard_potion:0",
        "use_potion:1",
        "discard_potion:1",
        "use_potion:2",
        "discard_potion:2",
    ]
    assert len(post_strike_action_ids) == len(set(post_strike_action_ids))
    assert_safe_tree(post_strike_decision)
    assert session.current() == post_strike_decision
    expect_error("stale_action", session.step, 7, "play:0:target:0")
    assert session.current() == post_strike_decision
    expect_error("unknown_action", session.step, 8, "play:99")
    assert session.current() == post_strike_decision
    for action_id in post_strike_action_ids:
        expect_error("unsupported_phase", session.step, 8, action_id)
        assert session.current() == post_strike_decision

    unsupported_seed = bridge.BridgeSession()
    unsupported_seed.reset("IRONCLAD", 0, 3)
    unsupported_options = unsupported_seed.step(0, "choose:0")
    assert unsupported_options["state"]["screen"]["options"][1]["bonus_id"] != (
        "THREE_SMALL_POTIONS"
    )
    expect_error("unsupported_phase", unsupported_seed.step, 1, "choose:1")
    assert unsupported_seed.current() == unsupported_options
    unsupported_seed.close()

    session.close()
    session.close()
    expect_error("closed_session", session.current)
    expect_error("closed_session", session.reset, "IRONCLAD", 0, 1)
    expect_error("closed_session", session.step, 8, "end_turn")

    print(
        "safe bridge smoke passed:",
        f"phase={post_strike_decision['phase']}",
        f"actions={len(post_strike_decision['legal_actions'])}",
        f"potions={sum(potion['id'] is not None for potion in post_strike_decision['state']['potions'])}",
        f"encounter={post_strike['encounter_id']}",
        f"turn={post_strike['turn']}",
        f"energy={post_strike['player']['energy']}",
        f"hand={len(post_strike['hand'])}",
        f"draw={len(post_strike['draw_pile'])}",
        f"discard={len(post_strike['discard_pile'])}",
        f"monster_hp={post_strike['monsters'][0]['hp']}",
    )


if __name__ == "__main__":
    main()
