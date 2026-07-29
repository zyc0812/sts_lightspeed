# game-ai-rl safe bridge

This fork contains an isolated Python extension for the `game-ai-rl` simulator
evaluation. It is not a replacement for the original `slaythespire` binding.

## B4 first-combat-action scope

The `game_ai_rl_sts_bridge` module exports only `BridgeSession`. The first
implementation supports:

- `reset(character="IRONCLAD", ascension=0, seed_control=...)`;
- `current()` without advancing simulator state or RNG;
- `step(expected_step_index, action_id)` for the synthetic Neow intro;
- stale, unknown, and repeated-action rejection without state mutation;
- idempotent `close()`;
- an immutable, visible-only opening decision with one synthetic Neow intro
  action matching the live backend's first decision;
- a second immutable decision containing four structured Neow options;
- execution of the fixed-seed `THREE_SMALL_POTIONS:NONE` option only;
- an immutable `combat_reward` decision containing three structured potion
  rewards plus their current `choose` actions and `proceed`;
- guarded, index-zero claiming of all three reviewed potion rewards, including
  reward reindexing, visible potion slots, and cross-screen potion actions;
- guarded `proceed` after all reviewed rewards are collected, producing an
  immutable `map` decision with the two reachable first-floor nodes;
- execution of only the reviewed fixed-seed `choose:0` map action, which maps
  to the x=1 monster node;
- exact validation of the floor, room, encounter, potion inventory, and
  private `BattleContext` before returning a combat decision;
- a visible-only first-turn combat snapshot containing the player, Cultist,
  hand, canonicalized draw-pile contents, empty discard/exhaust piles, and 12
  structured legal actions;
- execution of only the reviewed `play:0:target:0` Strike through the core
  battle card queue and action loop;
- exact validation of the resulting first-turn decision: two energy, four
  cards in hand, one Strike in discard, an unchanged draw-pile composition,
  and the Cultist at 45 HP.

The returned decision uses these versions:

- `sts-bridge/1`;
- `game-ai-rl.observation/1.0`;
- `game-ai-rl.action/1.0`.

All nested mappings are Python `mappingproxy` objects and all sequences are
tuples. They are detached copies and never reference the private
`GameContext`. The module does not bind the raw game or battle contexts, seed,
RNGs, draw order, action queues, agents, search outputs, internal action bits,
or direct state mutation helpers.

`result()` remains intentionally absent. Other Neow choices, nonzero current
reward indices, potion use/discard, the second map route, map return, and every
combat action other than the one reviewed initial Strike deliberately return
`unsupported_phase`. After that Strike, every remaining combat action is again
non-executable. The private `BattleContext` is owned by `BridgeSession` and is
never exposed to Python. The bridge does not execute a choice until that exact
next screen has a reviewed serializer and invariant guard.

The safe target still does not link `src/sim` or any search implementation.
The core card manager's assertion-only search-stack logging dependency was
removed while retaining its assertions and local battle-state diagnostics.
The game context's invalid Dead Adventurer assertion now prints a local error
instead of the simulator-wide context dump, removing its Debug-build dependency
on `src/sim/PrintHelpers.cpp` while preserving the assertion.
Five core translation units now include the standard `<algorithm>` header they
directly require; this is needed by GCC 15 and does not change game rules.

## Build and smoke test

Configure against Python 3.12 with pybind11's modern FindPython mode, build the
safe target, and run its dedicated smoke target:

```bash
cmake -S . -B /tmp/sts-lightspeed-bridge-b4-first-action-build \
  -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
  -DPYBIND11_FINDPYTHON=ON \
  -DPython_EXECUTABLE=/path/to/game-ai-rl/.venv/bin/python \
  -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/sts-lightspeed-bridge-b4-first-action-build \
  --target game-ai-rl-safe-bridge-smoke --parallel 4
```

The smoke test checks the fixed-seed opening, four-option, three-potion reward,
reward reindexing, filled potion slots, cross-screen actions, map summaries,
the reviewed x=1 route, first-floor Cultist context, canonical draw pile, and
the complete 12-action first-combat boundary. It then executes only the
reviewed Strike and checks the exact energy, hand, discard, monster HP, and
11-action next decision. It also checks recursive immutability; stale, unknown,
repeated, and unsupported action rejection; failure atomicity; module and
session `dir()` surfaces; lifecycle errors; and dynamic symbols. It stops
before a second combat action and does not read save files or invoke an
upstream agent.
