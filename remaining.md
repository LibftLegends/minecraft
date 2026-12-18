# ft_minecraft: Remaining Work

Evaluation of the repo against the ft_minecraft v2.2 subject ("Pimp My World").
Date: 2026-12-18. Method: static code reading only. Nothing was built or run,
so "Done" means "the code exists", not "verified working". Re-verify after a
clean build and `make test`.

## 0. Fix first: Libft submodule mismatch

- The superproject records Libft at `72d1f97c` (Dec 9).
- The checked-out copy is `010ba901` (Aug 30), an older Libft `main`. This is
  the `M Libft` in `git status`.
- The APIs differ: the recorded version has `voxel_*` modules with lighting and
  shadow helpers, and the checked-out one has `terrain_*`.
- Resolved 2026-12-18: `git submodule update --init Libft` checked out
  `72d1f97c`, the tip of `origin/agent/compression-analytics-cardgame-scripting`.
  Libft `main` (`010ba901`) is an ancestor of it, so `main` is the stale branch.
- Fixed 2026-12-18: `.gitmodules` now has
  `branch = agent/compression-analytics-cardgame-scripting` (it was `main`).
  `tools/update_libft.sh` and `update_libft.cmd` read the branch from there, so
  `--remote` no longer moves Libft back to the older `main`. Your teammate must
  pull it, then run `git submodule sync -- Libft`.
- Libft's `origin` now matches `.gitmodules`
  (`git@github.com:LibftLegends/Libft.git`). It was `https://github.com/Adyem/Libft`.
  `git ls-remote` over SSH works.
- Open decision: when the agent branch is merged into Libft `main`, point
  `.gitmodules` back at `main`.
- Libft fixes are committed locally as `13f4dbd8` on Libft's agent branch, and
  this repo's `cba46b3` bumps the pointer to it. **Neither is pushed.** Push
  Libft first, then this repo. Otherwise the pointer references a commit that
  doesn't exist on the remote and a fresh clone breaks.
- Baseline build and tests: see section 5. The build passes on macOS; Linux is
  unverified; 3 validators still fail.
- All findings below were checked against the recorded commit (`72d1f97c`).

## 1. Mandatory part

Legend: Done / Partial / Missing / Not wired.

### World

| Requirement | Status | Notes |
|---|---|---|
| On-demand generation | Done | Chunk streamer and async generation worker. |
| >= 5,000,000 cubes on XZ | Partial | `WorldScaleValidator` passes, but it only samples chunks within +-512 (+-8192 blocks, a 16384-wide span). That is about 268M columns of area, but not 5M blocks of distance. No explicit world-limit handling found. |
| >= 5 unique biomes | **Missing** | Only Plains, Hills, Desert, Snow and Mountains exist. `MILESTONES.md` claims Canyon, Swamp, Sequoia, Savanna and Island placeholders, but they are not in `voxel_biome`. |
| Smooth biome transitions | Partial | Weighted blending of height and tree chance across biomes. Needs a visual check once new biomes exist. |
| Rivers and lakes | Partial | River and lake config and surface-water code exist. Meandering quality is unverified. |
| Cave entrances visible from the surface | Partial | Rooms have an `entrance` chance. Not confirmed visually. |
| Wormhole-style caves | **Missing** | Current caves are 3D noise plus room cells, not tunnel worms. |
| Ore clusters | Done | `voxel_place_ore_vein` with depth ranges and per-rule vein sizes. |
| Flowers and mushrooms | Done | Red and yellow flowers, red and brown mushrooms. |
| Procedural trees with per-tree variation | **Missing** | Trees come from fixed `voxel_tree_template` blocks. No per-instance height, width, shape or leaf-density variation. |
| Monsters that spawn and chase | **Missing** | Spawner store, entity store, loot catalog and animal simulation exist. `src/README.md` says "Mob AI … not implemented yet". No chase logic found. |
| 3D clouds | **Missing** | Zero references in the codebase. |
| Break, pick up and place blocks | Done | `BlockInteractor`, item store, pickup transaction, edit history with undo/redo. |
| Persistent edits | Done | WVC1 per-world chunk store, plus the session snapshot. Verify crash-atomicity separately. |

### Rendering (OpenGL 3.3, `src/gpur/`)

The shaders total about 200 lines.

| Requirement | Status | Notes |
|---|---|---|
| Render distance >= 260 | **Missing** | The default in `Settings.cpp` is 160. |
| Directional lighting | Partial | Voxel sky and block light, plus fixed per-face shade constants. No sun direction. |
| Shadows | **Missing** | `shadow.frag` is only a blob under entities. No shadow map. |
| SSAO | **Missing** | Zero references. |
| Far fog | **Missing** | Zero references. |
| Transparent water | Partial | Water is flat color with alpha 0.6 (block id 8). No refraction or depth tint. |
| Sky shader | Partial | Flat two-color gradient. No sun, no day/night. |
| Underwater visuals | **Missing** | A `tint` shader exists, but I found no underwater filter or reduced-visibility fog. |
| Runs at 1080p+, no resolution reduction | Unverified | Check the window and framebuffer setup. |
| >= 25 FPS floor | Unverified | Re-measure after adding the effects above. |

### Camera and movement

| Requirement | Status | Notes |
|---|---|---|
| WASD, jump, mouse look | Done | |
| Walk about 1 cube/s, sprint about 2 cubes/s | **Missing** | There's one base speed (4.0) with a x20 `speed_boost`, which is the old ft_vox behavior. |
| Toggleable fly mode (x20 speed) | **Missing** | No fly flag found. The x20 boost is not a toggle. |
| Gravity and block collisions | Done | `PlayerMovement`, `src/physics/`. |
| Swim and dive | Partial | Water acceleration exists. Diving and slowed underwater movement are not confirmed. |

### Sound

| Requirement | Status | Notes |
|---|---|---|
| Per-biome ambient music with crossfade | **Missing** | No audio code in `src/`. Libft DUMB has `dumb_sound` and `sound_clip`, unused. |
| Footsteps, attack and swim sounds | **Missing** | |
| Distance-based volume | **Missing** | |

### Multiplayer

| Requirement | Status | Notes |
|---|---|---|
| Protocol and replication code | Done (library only) | `src/network/` has 74 files: join/leave, chunk sync, edit broadcast, entity updates, chat, ping, repair, light deltas. It uses Libft Networking `message_transport`. |
| Actually usable in the game | **Not wired** | `WorldReplicationTransportPump` and the server and client classes are instantiated only by the validators. There's no `--host` or `--connect`, and no remote players are rendered. |
| >= 4 concurrent players | **Not wired** | |
| Players visible and animated | **Missing** | No player model, no walk or attack animation. |
| Synced block edits | Partial | The protocol supports it. End-to-end is untested. |
| Synced entities and monsters | Partial | `EntityUpdate` message exists. Monsters themselves are missing. |

### Interface

| Requirement | Status | Notes |
|---|---|---|
| FPS, triangles, cubes and chunks, toggled | Partial | The FPS overlay exists in `DebugOverlayRenderer`. Confirm the triangle, cube and chunk counters and the toggle key. |
| Connected player list, toggled | **Missing** | |

### Animations

- Basic walk and attack animations: **Missing**. The roadmap says there is no
  rendered player model.

## 2. Bonus

The subject only evaluates bonus if the mandatory part is perfect.

| Bonus | Status | Notes |
|---|---|---|
| Villages | Missing | Appears only in design docs and the card system. |
| Crafting | Partial | `MinecraftRecipeCatalog`, item catalog and craft transaction exist. No crafting UI found. |
| Water simulation | Partial or unclear | Placement-based fluid sources exist (`WorldBlockEditor::replace_fluid_source`). Dynamic flow is not confirmed. |
| Growing plants | Partial | `WorldFarmlandTransaction` only. No growth tick. |
| Bow and arrow | Partial | Projectile simulation and launch transaction exist. They need monster health and hit logic. |
| Nether portal | Missing | |
| Cross-platform | Partial | The Makefile and `update_libft.cmd` handle Windows. Not verified. |
| Stereo sound | Missing | Needs the base audio first. |
| Online map (Dynmap-like) | Missing | |

## 3. Risks

1. **Scope drift.** About 28k lines are validators, 6.5k are the card-game
   "World Loom" regeneration system, and there are save catalogs, join leases
   and backup journals. None of this is in the subject, and the missing
   mandatory items (fog, clouds, SSAO, audio, AI) are small by comparison.
2. **Stale docs.** The `MILESTONES.md` checkboxes don't match the code (only M0
   is checked). It references `remaining.md`, which didn't exist until now. The
   README and roadmap say in places that no builds or tests were run. They had
   not been: the build was broken under clang and 3 validators fail (section 5).
3. **Crash disqualification.** Any crash fails the project, so `make test`
   needs to pass before trusting the current state.
4. **Naming.** The binary and Makefile still use `ft_vox`.

## 4. Suggested order

1. Fix the submodule, then build and run `make test` for a real baseline.
2. Cheap visible wins: fog, sprint/fly/swim split, render distance 260,
   underwater filter, player-list key, sun direction and a better sky.
3. Content: 5 or more biomes, tree variation, wormhole caves with surface
   entrances.
4. Monster chase AI and walk/attack animations (zombie first).
5. Wire the server and client into `Application` (`--host`, `--connect`) and
   render remote players. This is the biggest single item.
6. Audio: footsteps, hits, biome music with crossfade, distance attenuation.
7. Heavy GPU work: shadow map, SSAO, 3D clouds.
8. Performance pass against the 25 FPS floor at 1080p, then pick bonuses.

## 5. Baseline build and tests (2026-12-18, macOS arm64, Apple clang 21.0.0, Libft `72d1f97c`)

### Build: passes on macOS

`make -j6 all` and `gmake -j6 all` both build `ft_vox` and `ft_vox_analytics`
with `-Wall -Werror -Wextra -Wconversion ...` (flags unchanged). It first failed
with 118 errors, all from clang's `-Wconversion`, which includes
`-Wsign-conversion`. g++'s `-Wconversion` doesn't warn on sign conversion in
C++, so the Linux build was probably already clean. The repo and Libft changes:

- **This repo (about 85 sites):** explicit casts for `int32_t` indices into
  vectors/arrays (`WorldChunk`, chunk scanner/worker/capture/streamer,
  `GpuGeometryBatch`, `GpuOverlayRenderer`, `VoxelRenderer`, validators) and
  iterator offsets in `GameSessionPersistence.cpp` (new `byte_iterator` helper).
  `ft_size_t` is `uint64_t`, so `%zu` became `FT_UINT64_DECIMAL_FORMAT`
  (correct on every platform, and no cast needed).
  Unused constants are `[[maybe_unused]]`; `light_step_start` is declared only
  under `DEBUG`, the one build that uses it.
- **Libft (uncommitted, see below):**
  - `Modules/Template/shared_ptr.hpp`: `uint32_t previous_error` ->
    `int32_t` (3 sites; `_last_error` and `set_error` are `int32_t`).
  - `Modules/Template/vector.hpp`: cast in `erase`.
  - `mk/global_graph.mk`: the release graph never built `.mm` objects, because
    `RELEASE_SOURCES` didn't include `MM_SOURCES`. macOS then failed to link
    (`ft_render_platform_*`, `ft_gpu_window::create` undefined).
- **Makefile:** the link rules used `$(file ...)`, which needs GNU Make 4.0+.
  macOS ships 3.81, which silently skipped it. A `write_response_file`
  fallback uses the shell on 3.81. Make 4+ behavior is unchanged.

### Tests: `--validate-all` builds, 3 validators still fail

Passing: collision, block-edit, camera-interaction, visible-distance
(`required=160`), terrain-determinism, world-scale, terrain-caves,
item-catalog, world-items, transaction-journal, async-worldgen.

Fixed: the `regeneration-cards` expiry test expected any changed epoch to be
rejected. The current contract (host clock, `RegenerationCardSession.cpp`
comment and roadmap) is that a later retry replays the first result and only an
earlier epoch is rejected. The test now checks that, including after restore.

Still failing (runtime behavior, not build issues). Four runs in a row:

- `regeneration-cards`, stage `legacy-v5-restore`: the "v5" snapshot fixture is
  made by cutting fixed byte ranges from a current snapshot, which matched the
  v6 layout. The format is now v10+, so the fixture is no longer a valid v5
  snapshot. It needs regenerating from a real v5 writer. This is not shown to
  be a product bug.
- `lighting-harness`: the same 5 of 22 scenarios fail every run:
  `simultaneous-opposite-border-edits` (error 7), `emissive-level-7`,
  `emissive-level-15`, `latency-gates` (error 59) and `publication-invariants`
  (error -3). Edits time out (`light_input` is ahead of `light_version`), and
  in some cases `scanned=0` and no light or mesh frame is ever produced. This
  looks like a real bug in the light/mesh publication path, not a build issue.
- `world-revision` is flaky (failed in 3 of 4 runs, passed in the first):
  the Volatile Stabilizer fixture scans a fixed window for a dirt or grass
  planting site after the streamer settles. Which chunks are loaded then varies
  between runs, so it fails at `paper-reed-find-dry-site` or
  `wheat-seed-find-chunk` (`FT_ERR_NOT_FOUND`). The fixture needs to wait for
  or load those chunks explicitly.

The casts in this section's fixes are value-preserving, so these failures
should predate them. I did not confirm with an A/B run, since the original
code doesn't compile here.

### Not verified: Linux

Docker was blocked in this session (permission denied on its socket) and this
Mac has no gcc. Linux uses `g++` with `-Wuseless-cast -Wmaybe-uninitialized`, so
casts were chosen to never be no-ops on Linux (`int32_t` -> `size_t`,
`uint64_t` -> `ptrdiff_t`; `PRIu64`-style macros instead of casts for
`ft_size_t`). Needs a real run. In a shell that can use Docker:

```sh
docker run --rm -v "$PWD":/src:ro ubuntu:24.04 bash -c '
  apt-get update -qq && apt-get install -y -qq g++ make pkg-config git rsync \
    libx11-dev libxext-dev libxi-dev libgl1-mesa-dev zlib1g-dev &&
  rsync -a --exclude build --exclude "*.a" --exclude "*.rsp" /src/ /work/ &&
  cd /work && make -j4 all && make -j4 test'
```

(The copy keeps Linux objects out of your macOS `build/` directories.)

### Commit and push state

- Libft: `13f4dbd8` ("Fix clang sign-conversion warnings and macOS release
  link") is committed locally on `agent/compression-analytics-cardgame-scripting`,
  1 commit ahead of `origin`. **Not pushed.** Pushing was blocked by the
  auto-mode permission check and needs your approval.
- This repo: `cba46b3` (build fixes, Makefile, `.gitmodules`, pointer bump to
  `13f4dbd8`, `remaining.md`) is committed on `rperez-t`. **Not pushed.**
  Push only after Libft is pushed.
- Until both are pushed, a fresh clone will not build on macOS.
