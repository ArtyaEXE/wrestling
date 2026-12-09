# WWF WrestleMania (arcade, 1995) on our own C++ engine

The repository builds two executables. `wwf_game` is the standalone game (no reference CPU): it is what you play, and both launchers run it. `wwf_engine` is the reference build used by the comparative tests, not the game to launch. The engine runs translated Midway game code alongside handwritten C++; we check gameplay against the original frame by frame.
Docs are in Russian: start with [docs/handoff/HANDOFF.md](docs/handoff/HANDOFF.md) (state, plan, how to build and verify), then
the latest entry of [docs/handoff/JOURNAL.md](docs/handoff/JOURNAL.md).

## Quick start from a clean clone

### Install

- Windows 10/11 x64, Git, Python 3.13 or newer (the translator and the checks are Python).
- Visual Studio Build Tools 2022 with the "Desktop development with C++" workload: it brings MSVC, CMake and Ninja.

### Dependencies (third_party/ — not in git)

The pinned commits are listed in [docs/STATUS.md](docs/STATUS.md), section "Закреплённые источники". Place them here:

- `third_party/SDL2-2.30.9/` — SDL2 2.30.9 development package (`SDL2-devel-2.30.9-VC.zip` from the SDL releases):
  `include/`, `lib/x64/` (SDL2.lib, SDL2.dll) and `cmake/` must be at that path.
- `third_party/orig/` — `historicalsource/wwf-wrestlemania` at commit `1280555b4d041dd025198c8e85ed14b4c1c91cfb`,
  a copy of the repository without `.git` (the `.ASM` sources at the root and `IMG/` are needed).

### Game data

- No ROMs are in the repository. The graphics tables are built from `third_party/orig/IMG` during the CMake build.
- On Windows, CMake fetches the pinned libcurl source and links the relay transport into the game. TLS uses the Windows certificate store. The download is cached in the build tree.
- Sound is optional for the first run. Without the extracted files the game is silent: pass `--no-sound` (or leave
  `build/sounds` empty). To have sound, put `sounds.txt` and the `*.wav` files, already extracted from the owner's own
  sound ROMs, into `build/sounds/`. The extraction itself is done once with `dcsrip` from the recomp tools
  (see [docs/STATUS.md](docs/STATUS.md)); that tooling is not needed to build or play.
- Settings, records and the quick save live in `build/game/` (`wwf.cmos`, `quick.state`, `display.txt`) and are kept
  between runs.

### Build

```
tools\build_game.cmd
```

It configures and builds `build/game/wwf_game.exe` (the standalone game, no reference CPU) and copies `SDL2.dll` next to it.
The reference `wwf_engine.exe` used by the comparative tests is a separate target of the same build tree:

```
cmake --build build\game --target wwf_engine
```

`tools\build_engine.cmd notest` builds the development/test tree in `build/engine` (kept apart from `build/game`).

### Run

- `Play Engine.cmd` — the normal launcher; runs `build/game/wwf_game.exe`.
- `"Play Dev.cmd" FRAME STATE` — the dev mode on the same EXE: `--dev --start-state FRAME STATE` (quote the name: it has a space).
  Space pauses and resumes; F6 advances exactly one frame while paused (auto-repeat while holding is filtered out);
  the window title shows the frame, both players' input, health, fighter mode and animation.
  A snapshot is the FWM3 format. `--save-state FRAME FILE` and `--snapshot FRAME FILE` work in a `--headless` run
  (`--save-state` writes the state at FRAME, `--snapshot` the state before it); in the game window F7 saves `quick.state`.
  The shortest way to a live match from power-on: run the launcher headless with the test's start/punch inputs and
  save the state as `match.state` (the launcher already works in `build\game`, so the file lands there, no folder
  needs to be created), then open that state in the dev launcher:

```
"Play Engine.cmd" --headless 1201 --save-state 1200 match.state --input 300,5,start1 --input 400,5,punch1 --input 500,4,punch1 --input 850,4,punch1 --input 1000,2450,punch1,8
"Play Dev.cmd" 1200 build\game\match.state
```

  Alternatively, build the tests (`tools\build_engine.cmd`) and run the CMake target `check_match_outcomes_no_modules`;
  it leaves a match snapshot at `build\engine\tests\benches\match_outcomes\clock-running.state` (frame 1200).

  `--dev-pause FRAME --dev-step N` pauses at a frame and walks N frames without a keyboard; `--dev-test` drives the
  Space/F6 sequence through SDL events (a self-check).

### Checks

- `python tools\fastcheck.py --game` — the gameplay comparison against the reference (41 scenarios from power-on).
- `tools\build_engine.cmd` — the development build and CTest.
- The reference build for comparisons: `cmake --build build\game --target wwf_engine`.
