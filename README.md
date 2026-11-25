# WWF WrestleMania (arcade, 1995) on our own C++ engine

The game is being rewritten into plain C++ from Midway's original source, checked frame by frame against the original.

Start here: [docs/handoff/HANDOFF.md](docs/handoff/HANDOFF.md) (state, plan, how to build and verify), then the latest
entry of [docs/handoff/JOURNAL.md](docs/handoff/JOURNAL.md). Docs are in Russian.

- Build: `tools\build_engine.cmd notest` (MSVC Build Tools 2022, Python 3). Run: `Play Engine.cmd`.
- Verify: `python tools/fastcheck.py --game --from 2400 --scenarios ...` (see HANDOFF, section 4).
- `third_party/` (original source, SDL2, tools) is not in git: pinned commits are listed in `docs/STATUS.md`.
- No ROMs here. Sound is extracted from the owner's own sound ROMs into `build/sounds`.
