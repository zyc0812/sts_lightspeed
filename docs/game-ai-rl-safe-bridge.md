# game-ai-rl safe bridge

This fork contains an isolated Python extension for the `game-ai-rl` simulator
evaluation. It is not a replacement for the original `slaythespire` binding.

## B1 scope

The `game_ai_rl_sts_bridge` module exports only `BridgeSession`. The first
implementation supports:

- `reset(character="IRONCLAD", ascension=0, seed_control=...)`;
- `current()` without advancing simulator state or RNG;
- idempotent `close()`;
- an immutable, visible-only opening decision with one synthetic Neow intro
  action matching the live backend's first decision.

The returned decision uses these versions:

- `sts-bridge/1`;
- `game-ai-rl.observation/1.0`;
- `game-ai-rl.action/1.0`.

All nested mappings are Python `mappingproxy` objects and all sequences are
tuples. They are detached copies and never reference the private
`GameContext`. The module does not bind the raw game or battle contexts, seed,
RNGs, draw order, action queues, agents, search outputs, internal action bits,
or direct state mutation helpers.

`step()` and `result()` are intentionally absent in B1. The Neow intro action
will be implemented with stale and unknown action checks in B2.

## Build and smoke test

Configure against Python 3.12 with pybind11's modern FindPython mode, build the
safe target, and run its dedicated smoke target:

```bash
cmake -S . -B /tmp/sts-lightspeed-bridge-b1-build \
  -DPYBIND11_FINDPYTHON=ON \
  -DPython_EXECUTABLE=/home/zyc59/projects/slaythespiremodel/game-ai-rl/.venv/bin/python \
  -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/sts-lightspeed-bridge-b1-build \
  --target game-ai-rl-safe-bridge-smoke --parallel 4
```

The smoke test checks the fixed-seed opening summary, recursive immutability,
forbidden keys, module and session `dir()` surfaces, lifecycle errors, and
dynamic symbols. It does not read save files or invoke an upstream agent.
