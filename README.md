# WWF WrestleMania (arcade, 1995) on our own C++ engine

The engine runs translated Midway game code alongside handwritten C++. We check gameplay against the original frame by frame.

Start here: [docs/handoff/HANDOFF.md](docs/handoff/HANDOFF.md) (state, plan, how to build and verify), then the latest
entry of [docs/handoff/JOURNAL.md](docs/handoff/JOURNAL.md). Docs are in Russian.

- To play, build with `tools\build_game.cmd` and launch `Play Engine.cmd`. This uses `build/game`.
- For development, build with `tools\build_engine.cmd notest` (MSVC Build Tools 2022, Python 3). This uses `build/engine`.
- For the full gameplay comparison, run `python tools/fastcheck.py --game` from this directory. The current suite runs 41 scenarios from power-on.
- `third_party/` (original source, SDL2, tools) is not in git: pinned commits are listed in `docs/STATUS.md`.
- No ROMs here. Sound is extracted from the owner's own sound ROMs into `build/sounds`.
