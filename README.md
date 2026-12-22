# ft_minecraft

The repository is now the base for **`ft_minecraft`**, the follow-up project:
diverse biomes, rivers, caves with ore clusters, monsters, multiplayer, and
advanced rendering (lighting, shadows, SSAO, fog). The active task list,
owner-tagged milestones, and bonus scope are in
[MILESTONES.md](MILESTONES.md) — that is now the source of truth for
day-to-day work.

The prototype is built around Libft DUMB for window/input glue and Libft
Voxel/Game modules for chunk storage, deterministic terrain data, and mesh
generation.

## Current Focus

Building `ft_minecraft` on top of the working `ft_vox` engine. See
[MILESTONES.md](MILESTONES.md) for the full plan; in short:

- lock shared contracts (persistence format, network protocol, entity state)
  before splitting off into parallel tracks;
- Track A (bvangene): world/biome overhaul, caves & ore clusters, vegetation,
  player mechanics (sprint/fly/swim), monsters, and the gameplay bonus
  features (growing plants, crafting, bow & arrow, villages, nether portal,
  water simulation);
- Track B (rperez-t): persistence, advanced rendering (lighting, shadows,
  SSAO, fog, clouds), server-authoritative multiplayer netcode, interface
  and audio, and cross-platform packaging.

## Build

Current build command:

```sh
make
```

GNU Make 3.81 or newer is supported. GNU Make 4.0 and newer may optionally
use `--output-sync=target` for grouped parallel output.

The parent Makefile includes Libft's flattened GNU Make graph, so a parallel
build can schedule ft_vox and Libft object files through the same job pool.
Useful validation commands are:

```sh
make -j2 all
make plan
make --trace -j2 all
make -j2 tests
make test
```

The public build and test targets first perform a read-only Make planning pass
and report how many stale source targets require rebuilding. Minecraft and
Libft work are grouped separately, with Libft broken down by module. The real
build then prints concise compile, archive, and link messages while preserving
compiler diagnostics. The planning pass uses the same flattened dependency
graph as the build. Successful compiles print session-local `completed/total`
counts for the active Minecraft or Libft module, and successful Libft archives
print a session-wide archive `completed/total` count. The counters are seeded
by the plan and do not scan object directories or use repository-wide state.
The initial compile count is the number of targets Make considered stale when
the plan ran, not the number of files currently present. Archive and link work
are counted separately. Public targets do one read-only plan pass and then one
combined graph build; this small planning overhead replaces repeated per-module
stale checks and is particularly valuable on Windows. If a source or header
changes between the plan and the build, the actual Make graph remains
authoritative and the live counters are informational.

`make test` runs the complete headless validator set. It does not launch the
interactive game; use `make all` and run `./ft_vox` separately for that.

The trace for a no-op build should contain no compiler, archiver, linker, or
recursive `make -C Libft` command. Use `make clean` for native objects and
`make fclean` when the selected in-tree Libft configuration should also be
removed.
For build-system diagnostics that intentionally bypass the summary wrapper,
use `make internal-all` or `make internal-tests`.

Native ft_vox objects and linker response files are stored under
configuration-specific directories in `build/`. Debug and test executables
are in `build/bin/`. The normal and analytics game executables are built at
the project root. Runtime analytics and validator reports are in `build_logs/`.
Changing compiler flags, optimization, debug, coverage, LTO, or
feature-detection inputs therefore cannot reuse incompatible objects from a
previous configuration.

Submodule initialization:

```sh
make submodule_init
```

Submodule update:

```sh
make submodule_update
```

Clean build files:

```sh
make fclean
```

## Platforms

The game builds with GNU Make and a C++17 compiler on macOS, Linux and
Windows. `make doctor` checks that this machine has what it needs and prints
the install command for what is missing; `make check-portability` checks that
the game's own sources hold no platform-specific code (all of that belongs in
Libft's `Compatebility` module).

| | macOS | Linux | Windows |
|---|---|---|---|
| Compiler | Xcode command line tools (`xcode-select --install`) | `g++` (`build-essential`) | MSYS2 MinGW 64-bit `g++` |
| Libraries | `brew install pkg-config freetype` | `libx11-dev libxext-dev libxi-dev libgl1-mesa-dev libasound2-dev zlib1g-dev libfreetype-dev pkg-config` | `pacman -S make mingw-w64-x86_64-gcc mingw-w64-x86_64-pkgconf mingw-w64-x86_64-freetype mingw-w64-x86_64-zlib`, plus Git for Windows (the Makefile uses its bash) |
| Window and input | Cocoa | X11 | Win32 |
| Sound | AudioToolbox | ALSA | waveOut |

FreeType is optional (without it the interface uses a built-in bitmap font;
`scripts/install_freetype.sh` builds a local copy). A missing ALSA only leaves
the Linux build without sound output.

Verified: macOS (Apple silicon), build, `make tests` and the validators.
**Not verified yet**: the Linux and Windows builds. `.github/workflows/build.yml`
builds and tests on all three (Windows is allowed to fail while it is
unproven), and `Dockerfile.linux` does the same in a container:

```sh
docker build -f Dockerfile.linux -t ft_minecraft .
docker run --rm ft_minecraft
```

`scripts/run_validators.sh` runs every headless validator one at a time from a
scratch directory with its own empty `saves/`; `scripts/validate_clean.sh`
does the same for a single flag or `--validate-all`.

## Controls

| Key | Does |
|---|---|
| `W` `A` `S` `D` (`Z` `Q` `S` `D` on AZERTY) or arrows | walk; double-tap forward to sprint |
| Mouse | look |
| `Space` | jump, swim up |
| `B` | toggle flying |
| Left button | mine, hit |
| Right button | place the chosen block, open a villager's trade screen; with a bow in hand, hold to draw and let go to shoot |
| Middle button | choose the block you are looking at |
| `E` | inventory and crafting screen (wear or hold items, craft by hand or at a workbench) |
| `M` | statistics overlay |
| `Tab` | list of players |
| `Enter` | settings |
| `Esc` | back to the main menu |

For the active `ft_minecraft` plan and milestones, see [MILESTONES.md](MILESTONES.md).
