# game-ai-rl safe bridge

This fork contains an isolated Python extension for the `game-ai-rl` simulator
evaluation. It is not a replacement for the original `slaythespire` binding.

## B3 reward-lifecycle scope

The `game_ai_rl_sts_bridge` module exports only `BridgeSession`. The first
implementation supports:

- `reset(character="IRONCLAD", ascension=0, seed_control=...)`;
- `current()` without advancing simulator state or RNG;
- `step(expected_step_index, action_id)` for the synthetic Neow intro;
- stale, unknown, and repeated-action rejection without state mutation;
- idempotent `close()`;
- an immutable, visible-only opening decision with one synthetic Neow intro
  action matching the live backend's first decision;
- a second immutable decision containing four structured Neow options.
- execution of the fixed-seed `THREE_SMALL_POTIONS:NONE` option only;
- an immutable `combat_reward` decision containing three structured potion
  rewards plus their current `choose` actions and `proceed`;
- guarded, index-zero claiming of all three reviewed potion rewards, including
  reward reindexing, visible potion slots, and cross-screen potion actions;
- guarded `proceed` after all reviewed rewards are collected, producing an
  immutable `map` decision with the two reachable first-floor nodes.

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
reward indices, potion use/discard, and map actions deliberately return
`unsupported_phase`. The bridge does not execute a choice until that exact next
screen has a reviewed serializer.

## Build and smoke test

Configure against Python 3.12 with pybind11's modern FindPython mode, build the
safe target, and run its dedicated smoke target:

```bash
cmake -S . -B /tmp/sts-lightspeed-bridge-b3-lifecycle-build \
  -DPYBIND11_FINDPYTHON=ON \
  -DPython_EXECUTABLE=/home/zyc59/projects/slaythespiremodel/game-ai-rl/.venv/bin/python \
  -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/sts-lightspeed-bridge-b3-lifecycle-build \
  --target game-ai-rl-safe-bridge-smoke --parallel 4
```

The smoke test checks the fixed-seed opening, four-option, three-potion reward,
reward reindexing, filled potion slots, cross-screen actions, and map summaries;
recursive immutability; stale/unknown/repeated/unsupported action rejection;
failure atomicity; module and session `dir()` surfaces; lifecycle errors; and
dynamic symbols. It stops before selecting a map node and does not read save
files or invoke an upstream agent.
