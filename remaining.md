# ft_minecraft: Remaining Work

Evaluation of the repo against the ft_minecraft v2.2 subject ("Pimp My World").
Date: 2026-12-18. Method: static code reading only. Nothing was built or run,
so "Done" means "the code exists", not "verified working". Re-verify after a
clean build and `make test`.

## Status, 2026-12-22

Since the evaluation, the World, Rendering, Camera and movement, Sound,
Interface and Animations lists below were implemented, one commit per item.
Every item has a validator or a CPU check (`--validate-all`, run through
`scripts/validate_clean.sh`, fails only on `lighting-harness`, as expected).
**Nothing was looked at or listened to on a real screen or speaker for the
later items**: the game was launched once (shaders compiled and linked, one
frame captured) before shadows, SSAO, the held arm, sound and the overlay
changes, and the rest was checked by compile, `glslc` syntax checks, CPU
previews and numbers. Treat "Done" as "implemented and numerically checked".

Still open:

- **Multiplayer** is the largest missing piece: the protocol library exists
  but is not wired into the game (no `--host` or `--connect`, no remote
  players). The player list, player model and animations are ready for it.
- **Measure the 25 FPS floor** at 1080p and 260 blocks with `--perf-test` on a
  real GPU; shadows, SSAO and the larger world add work per frame.
- **Look at it**: water, underwater, shadows, SSAO, clouds, the held arm, the
  overlay, and listen to the music and effects (volumes and tuning are guesses).
- **Linux** build and the ALSA streaming path are unverified (ALSA was only
  compile-checked against stub headers); Windows has no streaming backend.
- **Bonus** items (section 2): all done and committed one by one except the
  nether portal and the online map, which were left out on purpose. Each row
  in section 2 says what was built, what its validator (`--validate-blocks`,
  `-fluids`, `-plants`, `-crafting`, `-bow`, `-villages`, `-stereo`) checks and
  what is not done. Not done inside them: furnace smelting from the crafting
  screen, arrows stuck in blocks, villager doors, beds and breeding.
- Libft has several local commits not yet pushed (player list control, new
  blocks, `voxel_grow_tree`, inventory control); the rest of this work is
  committed in this repository, and pushing is left to you.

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
  this repo's `cba46b3` bumps the pointer to it. Libft's `13f4dbd8` is pushed
  (2026-12-18). **This repo is not pushed yet.** Until it is, teammates and
  fresh clones still get the old pointer and the macOS build errors.
- Baseline build and tests: see section 5. The build passes on macOS; Linux is
  unverified; one validator (`lighting-harness`) fails, which the lighting doc
  says is expected.
- All findings below were checked against the recorded commit (`72d1f97c`).

## 1. Mandatory part

Legend: Done / Partial / Missing / Not wired.

### World

| Requirement | Status | Notes |
|---|---|---|
| On-demand generation | Done | Chunk streamer and async generation worker. |
| >= 5,000,000 cubes on XZ | **Done** | The playable world is +-5,000,000 blocks on X and Z (10,000,000 across), set by `WorldCoordinates::WORLD_LIMIT_BLOCKS`. Past it the player meets an invisible wall (`PlayerCollision::move_player_axis`). Rendering is camera-relative so float precision stays exact at the edge. `world-scale` checks generation, determinism, streaming, precision and the wall at the corners. |
| >= 5 unique biomes | **Done** | Ten biomes: Plains, Hills, Desert, Snow, Mountains plus Canyon (stepped mesas cut by winding gorges), Swamp (mud flats flooding into pools), Sequoia Forest (podzol, tall redwoods), Savanna (flat, acacias) and Island (archipelago with beaches and palms). Chosen by climate (continentalness, temperature, humidity, relief), so neighbours are plausible; each covers about 6 to 18% of the world for any seed. Spawn is always plains or hills. The default config now has real sea. `biomes` validator checks it. |
| Smooth biome transitions | **Done** | Heights blend by distance to neighbouring biome sites; block types at borders are chosen from smooth noise, so a border is wavy patches instead of salt and pepper. Measured over 520,000 columns on 13 lines across the world: at 1,814 biome-border crossings no step is above 4 blocks and the steepest step anywhere is 11 (a canyon terrace riser). The `biomes` validator checks this on a sample. |
| Rivers and lakes | **Done** | Rivers and lakes are carved into the terrain and the sea fill floods them. Rivers follow warped noise contours, so they meander and run on as continuous channels of an even width (main rivers about 14 blocks, branches about 7), flow into the sea, and fade out in the highlands. Lakes are round bowls. Spawn is always dry. The `biomes` validator checks for long thin river-like and compact lake-like water bodies and a dry spawn. |
| Cave entrances visible from the surface | **Done** | Tunnels may break through the surface inside sparse entrance zones, opening natural cave mouths (roughly 15 to 30 per 640x640 block window, most of them substantial). Most lead straight into the main tunnel network. Never under water. The `caves` validator checks that entrances exist and connect. |
| Wormhole-style caves | **Done** | Winding round tunnels from the crossing of two 3D noise fields, in two systems that branch into one large connected network (about 5% of the underground is air). Rooms and ravines remain. Ores sit in the rock the tunnels cut through. Chunk generation costs about 1.1 ms (was 0.6 ms). |
| Ore clusters | Done | `voxel_place_ore_vein` with depth ranges and per-rule vein sizes. |
| Flowers and mushrooms | Done | Red and yellow flowers, red and brown mushrooms. |
| Procedural trees with per-tree variation | **Done** | Every tree is built from parameters drawn from its own seed: height, trunk girth (one by one or two by two), crown size and shape, leaf density, lean and branching. Oak, birch and thick big oaks (plains, hills), pines, redwoods up to 34 blocks, acacias with a bent trunk, swamp trees with roots and hanging leaves, palms, cacti. One-block jitter off the planting grid. The `biomes` validator checks the variety in a sequoia forest. |
| Monsters that spawn and chase | Done | `HostileMobSimulation` (zombie, creeper, skeleton, spider): spawn 20–38 blocks from the player in the dark underground and occasionally on the surface, capped at 12 nearby, despawn beyond ~88 blocks. Proximity aggro, chase with gravity, 1-block hops and swimming, melee/ranged attacks with line of sight and cooldown, creeper fuse and blast (no terrain damage). Blocky animated models drawn by `GpuEntityRenderer` (compile-checked; previewed with a CPU rasteriser). No day/night cycle yet, so no sunlight burning. Software renderer does not draw them. `--validate-hostile-mobs`. |
| 3D clouds | Done | `CloudField` builds blocky slabs (12-block cells, 4 thick, y=200) from two octaves of seeded noise, with only visible faces emitted; `GpuCloudRenderer` draws them drifting along +X at 1.6 blocks/s with a depth prepass (no double blending), distance fade, and camera-relative offsets in double precision. Rebuilt only when the camera moves >6 cells. Software renderer does not draw them; GL output is compile-checked and the geometry was previewed with a CPU rasteriser. `--validate-clouds`. |
| Break, pick up and place blocks | Done | `BlockInteractor`, item store, pickup transaction, edit history with undo/redo. |
| Persistent edits | Done | WVC1 per-world chunk store, plus the session snapshot. Verify crash-atomicity separately. |

### Rendering (OpenGL 3.3, `src/gpur/`)

The shaders total about 200 lines.

| Requirement | Status | Notes |
|---|---|---|
| Render distance >= 260 | **Done** | The chunk cache grew from radius 12 to 17 (35x35 = 1,225 slots, 272 blocks) and `CHUNK_COUNT` now derives from it. The default and the settings slider run 14 to 272 blocks (default 260). The adaptive strategy may still lower it when frames are slow. `visible-distance` streams and checks 260 blocks (797 chunks). Frame time at 260 is not yet measured on a real GPU. |
| Directional lighting | **Done** | The fixed per-face shade table is gone. The world vertex shader shades each face from its normal and the sun direction: ambient that favours upward faces, the sun's direct light scaled by daylight, and a faint moonlight at night, on top of the voxel sky and block light. Faces turned to a low sun glow at dawn and dusk. `GpuAtmosphere::face_shade` mirrors the GLSL and `--validate-sky` checks it (top vs bottom, sun-facing vs away, night vs day). Not seen on a real GPU yet. |
| Shadows | **Done, untested on a GPU** | Real sun shadow map: `GpuShadowMap` is a 2048x2048 depth texture rendered from the sun every frame over a 160 block square around the camera (about 0.08 blocks per texel), with its centre snapped to whole texels so edges do not shimmer. Terrain within about 210 blocks casts, including chunks behind the camera that were uploaded earlier. The world shader splits face lighting into ambient and sun parts and removes the sun part where the map says the point is shadowed (3x3 hardware-filtered lookup, normal-offset and polygon-offset bias, fades out near the map edge). Off when the sun is low or the camera is under water. Chunks never seen by the camera are not uploaded, so they cast no shadow; mobs and the player cast none; the old blob under the player remains. `--validate-sky` checks the matrix (centred, covers the near ground, depth direction, no shimmer for a moving camera); GLSL syntax-checked. Not run in a GL context since it was added, so framebuffer completeness and the look of the shadows are unconfirmed. |
| SSAO | **Done, untested on a GPU** | A full-screen pass after the opaque geometry (terrain and mobs). It rebuilds view-space positions from the captured depth buffer, takes the surface normal from the position's screen-space slope, samples a 20 tap cosine hemisphere (0.9 block radius, spun per pixel by interleaved gradient noise) and multiplies the colour already drawn by the open fraction. Fades out between 28 and 70 blocks so it never darkens the fog. Water is drawn after it, so water is not occluded. `FT_VOX_SSAO=0` turns it off. There is no blur, so expect fine grain. `--validate-sky` checks that the depth reconstruction inverts the real projection; GLSL syntax-checked. Not run in a GL context, so the look and cost are unconfirmed. |
| Far fog | **Done** | The world shader (terrain and water) and the entity shader blend to the atmosphere's fog colour, the horizon colour of the sky, from 55% to 96% of the render distance, so the edge of the loaded chunks never shows and the fog follows the time of day. Clouds dim and warm with the day. `--validate-sky` checks the fog range and colours; GLSL syntax-checked with `glslc`. Not seen on a real GPU yet. |
| Transparent water | **Done** | The flat alpha 0.6 is gone. `GpuSceneDepth` copies the depth buffer after the opaque pass and the water shader measures how much water each view ray crosses: shallow water is clear and turquoise, deep water absorbs to dark blue and turns opaque. Animated wave normals (four sines that tile every 64 blocks, so they stay exact far from the origin), Schlick fresnel reflecting the sky colours, and a sun glint. Also fixes a bug where the water flushed with the shadow or entity shader still bound. No refraction offset. `--validate-sky` checks the depth linearisation against the real projection; GLSL syntax-checked with `glslc`. The game was launched once and the shaders compiled, linked and drew terrain, sky and fog, but the water itself has not been looked at. |
| Sky shader | **Done** | `GpuAtmosphere` models a 20 minute day (sun path, daylight, twilight, zenith and horizon colours, fog colour). The sky fragment shader rebuilds each pixel's world-space view direction from the camera basis (`GpuMvpBuilder::view_basis`) and draws a zenith to horizon gradient, a sun disc and halo, a warm sunrise and sunset glow, a moon and stars. The night also darkens the world's sky light (`u_sky_darkening`, up to 11 levels). `FT_VOX_DAY_FRACTION=0..1` pins the time of day. Shader maths was checked with a CPU port and rendered at several times of day; GLSL syntax-checked with `glslc`. `--validate-sky`. |
| Underwater visuals | **Done** | When the eye is in a water block (`GpuWorldRenderer::is_underwater`, shared with the HUD tint) the world pass switches to a 30 block blue-green fog that darkens with the daylight above, the sky is painted in the same colour, the water surface is drawn from below (culling off, normal flipped), and a light blue wash goes on top. `--validate-sky` checks the fog range, hue and night behaviour. No caustics or underwater light shafts. Not seen on a real GPU. |
| Runs at 1080p+, no resolution reduction | Done (by code) | The renderer draws at the window's own size with no render scaling. The launch menu offers 720p, 1080p and 4K; the default is now 1080p (it was 720p). The game was captured once at 1920x1080. |
| >= 25 FPS floor | Unverified | Not measured. Heavy new work per frame: a 2048 shadow pass over up to a few hundred chunks, a 20 tap SSAO pass and a depth copy at full resolution, with 800+ chunks at the 260 block distance. The adaptive render distance can still lower the distance if frames are slow. Measure with `--perf-test` on a real GPU. |

Debug aids in the GPU renderer, all inert unless set: `FT_VOX_DAY_FRACTION` (pin the time of day), `FT_VOX_VIEW="dx,dy,dz,yaw,pitch"` (render from an offset viewpoint) and `FT_VOX_CAPTURE_PATH` with `FT_VOX_CAPTURE_SECONDS` (write one frame to a PPM). A `--auto-start` session ends by itself after about ten seconds, so keep the capture delay short.

### Camera and movement

| Requirement | Status | Notes |
|---|---|---|
| WASD, jump, mouse look | Done | |
| Walk about 1 cube/s, sprint about 2 cubes/s | **Done** | `Camera::WALK_SPEED` is 1.0 block/s (it was 4.0). Sprint is 2x, started by double-tapping forward (`SprintTracker`, 0.35 s window, lasts until forward is released) since the Libft controls have no sprint key. Water still halves it. `--validate-camera-speed` checks 1, 2 and 20 blocks/s through `Camera::update`, that `PlayerMovement::effective_speed` agrees, and the double-tap rules. Hostile mobs now outrun a walking player (zombie 1.6) but not a sprinting one (2.0). |
| Toggleable fly mode (x20 speed) | **Done** | The `B` key (the old boost toggle) now switches `Camera::flying`. Flying has no gravity, moves 20 blocks/s along the view direction (looking down dives, looking up climbs, strafing ignores pitch), Space climbs straight up, and solid blocks still stop the player. Leaving fly mode zeroes the vertical speed so the player simply falls. `--validate-player-movement` drives the real controller on generated terrain for hover, level speed, strafe, climb, 45 degree dive, up and down by back-pedalling, no falling into the ground, and falling after fly mode ends. |
| Gravity and block collisions | Done | `PlayerMovement`, `src/physics/`. |
| Swim and dive | **Done** | Swimming is half the walking speed (0.5 blocks/s, sprint included). A swimmer with the head under water follows the view like a flyer: swim forward while looking down to dive (up to 1.2 blocks/s), look up to surface, Space swims straight up, and with no input they sink slowly (0.4 blocks/s). Vertical speed eases towards its target instead of accelerating freely. Ladders and stepping out of the water at a ledge are unchanged. `--validate-player-movement` builds a pool of water in the sky and checks the sink, swim speed, dive, surface, jump and that a swimmer never outruns a walker. No breath or drowning. |

### Sound

| Requirement | Status | Notes |
|---|---|---|
| Per-biome ambient music with crossfade | **Done** | `Music.cpp` makes up the music as it plays (no recordings): each of the ten biomes has its own key, scale, tempo, busyness and instrument (plains, hills, canyon plucks; snow and island bells; mountains, swamp and sequoia slow pads; desert and savanna with a drone), played as a random walk over the scale with chord pads and a stereo echo. It is deterministic and the same whatever block size the audio is pulled in. `MusicEngine` follows the biome under the player (`voxel_get_biome_index`), waits 1.5 s in a new biome before changing (so border flapping never switches) and then crossfades over 4 s, equal-power, never stacking a second crossfade on a running one. Master volume applies to music too. `--validate-audio` checks profiles, loudness, determinism, block-size independence, snow brighter than mountains, savanna busier than mountains, dwell and flapping, equal-power fade, no clicks and release of the old music. Not listened to; the tuning (volume 0.3, scales, tempos) will want a human ear. |
| Footsteps, attack and swim sounds | **Done** | There are no audio files: `SoundBank` synthesises 20 effects from noise and tones (seven surface footsteps plus landing, swim stroke, splash in and out, player swing, hit and hurt, zombie groan and attack, creeper fuse, explosion, skeleton shot, spider hiss), deterministic and normalised. `MovementSounds` decides when the player makes noise: a step every 0.9 blocks (so about every 0.9 s walking, every 0.45 s sprinting), a thud after falls faster than 5 blocks/s, a splash entering and leaving water, a stroke every 1.1 s while swimming; none while flying or standing still. `GameAudio` picks the footstep from the block underfoot (grass, dirt, stone, sand, snow, gravel, wood), plays the player's swing and hit when they strike a mob, and plays hostile attacks at the attacker's position (zombie, skeleton, spider; the creeper's blast as an explosion) plus a hurt sound. Mob groans and the creeper's fuse hiss are synthesised but not triggered yet. `--validate-audio` checks the sounds, the step cadence, landings, water events and the block and attack mappings. Not listened to. |
| Distance-based volume | **Done (engine)** | `src/audio/` is a software mixer (`AudioMixer`: 48 voices, loops, pitch, glide-limited gain and pan so nothing clicks, soft limiter) behind `AudioSystem`, which streams to the platform device through the new `ft_sound_device::start_stream()` (CoreAudio and ALSA; the device opens only for real play, never headless, and a missing device just means silence). `SpatialAudio` fades a positional sound to nothing at 48 blocks (full volume within 2) and pans it from the listener's yaw; the camera is the listener. Sound effects and music still have to be fed in (next rows). `--validate-audio` checks the mixer, fades, panning and limiter without a device. Streaming was run on this Mac with silent samples (real-time rate); ALSA was only compile-checked against stub headers. Windows has no streaming backend. Also fixed a Libft allocator bug that made Apple's audio queue crash on open. |

### Multiplayer

| Requirement | Status | Notes |
|---|---|---|
| Protocol and replication code | Done (library only) | `src/network/` has 74 files: join/leave, chunk sync, edit broadcast, entity updates, chat, ping, repair, light deltas. It uses Libft Networking `message_transport`. |
| Actually usable in the game | **Not wired** | `WorldReplicationTransportPump` and the server and client classes are instantiated only by the validators. There's no `--host` or `--connect`, and no remote players are rendered. |
| >= 4 concurrent players | **Not wired** | |
| Players visible and animated | Partial | A player model with walk and attack animation exists and is drawn for any PLAYER entity (see Animations). Remote players only show up once multiplayer is wired into the game and replicates players into the entity store; there is no name tag yet. |
| Synced block edits | Partial | The protocol supports it. End-to-end is untested. |
| Synced entities and monsters | Partial | `EntityUpdate` message exists. Monsters now exist locally in the entity store; multiplayer sync of them is unverified. |

### Interface

| Requirement | Status | Notes |
|---|---|---|
| FPS, triangles, cubes and chunks, toggled | **Done** | The overlay shows FPS and frame time, visible and loaded chunks, triangles and cubes drawn, render distance, position, speed, biome, seed, RAM and VRAM. It is now toggled with the `M` key (Libft's `FT_DUMB_CONTROL_SETTINGS`, which the game did not use) as well as from the settings menu. Triangles and cubes come from what the GPU actually drew last frame: each uploaded mesh is analysed once (`mesh_stats_of`; cubes are counted by mapping the mesher's merged quads back to the blocks behind them), and the visible-chunk counter, which always read 0 on the GPU path, now works. The overlay buffer grew to fit the two new lines and the world-size line was corrected. `--validate-interface` checks 1 block = 1 cube and 12 triangles, a 4x4 slab = 16 cubes, a solid 3x3x3 = 26, a hollow shell = 98, water counted, an empty mesh = 0, and that every overlay line fits and the counters are drawn. Not seen on screen. |
| Connected player list, toggled | **Done (UI); fed by multiplayer later** | `Tab` toggles a list (Libft got a new `FT_DUMB_CONTROL_PLAYER_LIST` control: Tab on macOS and X11, VK_TAB on Windows; Windows untested). `PlayerRoster` keeps the local player first and then remote players in join order with name and ping (`add`, `remove`, `update_ping`, 16 players maximum, the local player cannot leave); the overlay draws a `PLAYERS 3/16` header and one line per player, below the statistics or alone when those are hidden. The game currently feeds it only the local player because multiplayer is not wired into the game (see the Multiplayer section): when it is, the network join, leave and ping events only have to call the roster. `--validate-interface` checks the roster rules and text and that the list is drawn, sized and placed correctly. Not seen on screen. |

### Animations

- Basic walk and attack animations: **Done.** `EntityModel` builds blocky models for the player, zombie,
  creeper, skeleton and spider, drawn by `GpuEntityRenderer`. Legs (and a
  player's or skeleton's arms) swing in a walk cycle locked to the walking
  speed; a zombie holds its arms out and flails when it hits, a skeleton
  raises its bow arms, a player chops with the right arm, a creeper swells and
  flashes white while its fuse burns, the dead topple over (spiders flip onto
  their backs), idle players breathe. Everything is camera-relative so it stays
  exact far from the origin, and brightness follows the light level. The
  player model is drawn for any PLAYER entity in the entity store (never the
  camera's own body), so remote players appear and animate once multiplayer
  fills the store. `--validate-animation` checks every kind's size and stance,
  that idle holds still, the walk cycle repeats exactly, attacks differ from
  idling, the dead lie down, brightness, turning and the creeper's swell and
  flash. The player's own arm is held in the lower right of the view
  (`FirstPersonArm`): a sleeve and a hand that thrust forward and across towards
  the middle for 0.32 s on every primary press, hit or miss (a press during a
  swing is ignored), and bob with the stride while walking on the ground, fading
  in and out with the walking speed. It is drawn last, after clearing the depth
  buffer so it never sinks into a wall, lit by the light at the eye, and hidden
  when the player is dead. The validator checks its placement, size, distance
  from the near plane, the swing's height gain and timing, the return to rest,
  the bob (none standing or falling) and that it follows the camera's axes.
  Previewed with a CPU rasteriser; not seen in game.

## 2. Bonus

The subject only evaluates bonus if the mandatory part is perfect.

| Bonus | Status | Notes |
|---|---|---|
| Villages | **Done** | **Villages are part of the generated world** (`VillageGenerator`, run by the chunk worker right after a chunk's terrain and trees, before lighting). The world is cut into regions of 12 by 12 chunks and 55 % of the regions have a village, placed by a hash of the world seed and the region only, so every chunk can tell by itself whether it belongs to one (3 by 3 chunks, never two villages within 4 chunks of each other) and builds its own share without looking at its neighbours. A village has a **plaza with a well** (stone ring, two blocks of water, four log posts, a plank roof, four lamp posts with torches), a **road** (dirt path; sandstone in the desert) through the middle in both directions, **houses** (cobblestone base, plank walls, log corner posts, glass windows, an open doorway with a path to the road, a pyramid roof of planks, cobblestone or hay, a workbench, furnace or bookshelf and a torch inside), **large houses** (bigger, with a chimney), **libraries** (bookshelves all round and a workbench), **smithies** (open sheds with two furnaces and a workbench), **farms** (farmland, mixed ripe and young wheat and a water channel), **gardens** (flowers, a bench, lamps) and **haystacks**. Each plot is levelled onto its own ground (cut and filled, trees cleared) and skipped where the land is under water or steeper than four blocks, so a village on a coast or mountain has gaps instead of floating walls; the surface decides the look (grass: oak and cobblestone, sand: sandstone, snow: pine posts and snow roofs). **Villagers** (`EntityState::Kind::VILLAGER`, `VillagerSimulation`): when the player comes within 120 blocks of a village whose nine chunks are loaded, it gets five villagers by its doors and around the well (none if villagers already live there, so loading a saved game does not duplicate them); they walk for a few seconds, stop, and walk again, climbing a block up or down but never off ledges or into water, never beyond 26 blocks from the village centre, turn to face a player who comes close, mutter now and then (new sound) and can be hurt and killed (an emerald now and then). They look like robed villagers with a long nose, and the trade shows in the clothes (the farmer's straw hat, the blacksmith's apron, the mason's cap, the librarian's white robe). **Trading**: right-click a villager within 3.5 blocks to open the trade screen; the farmer, librarian, blacksmith and mason each buy a lot of something common for one emerald (wheat, paper, coal and iron bars, stone) and sell for emeralds (bread, apples, cooked beef; bookshelves, ink; arrows, iron bars; glass, cobblestone, torches); a trade is all or nothing (items taken and given together, rolled back on any failure, game saved after). `--validate-villages` checks the placement rules and that villages never touch, every chunk's build on flat, wet, steep and sandy land (and that it is exactly repeatable), the doorways, roads, farms and the well block by block, the villager spots, the trade tables, the trade itself and its rollback, the trade screen, the villager model and sounds, and with the real world generator that the village is in the world, that villagers appear, wander, stay home and are not duplicated on reload. Not seen on screen (a CPU preview of a generated village looked right). Not done: doors that open (the doorways are open), beds, villager breeding or hiding at night, iron golems, trade levels or price changes, zombie sieges, village chests with loot; existing saved worlds only get villages in chunks that are generated from now on. |
| Crafting | **Done (hand and workbench)** | Press `E` for the **inventory and crafting screen** (new Libft control `FT_DUMB_CONTROL_INVENTORY`: E on macOS and X11, `E` on Windows; Windows untested). It shows what is worn (click to take off), what is carried with quantities and weight (click a tool, weapon or armour to wear or hold it, e.g. the bow; click a block to choose it for placing), and the recipes the player knows: the hand recipes always, plus the workbench recipes while a workbench is within 6 blocks. Craftable recipes come first and are green; picking a recipe lists each ingredient with `have/need` (tag groups read `Any planks`, `Any log`) and the CRAFT button runs the same journalled craft transaction as everything else (`WorldItemCraftTransaction`, station checked by the local authorizer and the chunk revision). Equip and unequip go through `WorldEquipmentLoadoutTransaction`. All item names come from the new `ItemNames` (table for tools, food, materials, cards; block items from the block registry). The game stands still while the screen is open; `E` or Escape closes it. The screen's data lives in `InventoryScreenModel` (built by `InventoryScreenBuilder`, testable without a window); `GameSession::build_inventory_screen` and `apply_inventory_request` connect it to the game. `--validate-crafting` checks names, recipe lists, ingredients, the workbench gate, crafting and equipping through the real transactions, and the scene's click handling. **Not done:** furnace smelting (the processing transaction only accepts an authenticated network actor, there is no local path), paper mill and card press stations, stack splitting and drag and drop, a hotbar. Not seen on screen. |
| Water simulation | **Done** | `FluidSimulation` makes water and lava flow. The state lives in the blocks (source 8 or 4; flowing water 7 down to 1, flowing lava 3 down to 1). Cells that may have changed (any block edit, through a new `World::set_block_change_observer`) are re-evaluated in synchronous steps every 0.25 s, so results never depend on visit order: a fluid falls into open cells at full strength, spreads sideways one level thinner per block when it rests on solid ground or a source, dries up level by level when cut off, makes a new source between two sources over solid ground, washes plants away but not torches or walls, and water meeting lava makes obsidian (lava source) or cobblestone; lava moves every fourth step, three blocks at most. Changes are applied per chunk in one batch with one terrain write (`World::apply_fluid_updates`) and do not use the capped saved-override list. Fluid left flowing in a chunk is woken when the chunk comes in range (only sections whose palette holds flowing fluid are scanned). Flowing water shoves swimmers downhill, lava burns (4 damage at first touch, then every half second), flowing water counts as water for swimming, the underwater view and farmland hydration, and liquids now draw their sides where they meet air. `--validate-fluids` checks all of it on a synthetic grid and on the real world. Flowing blocks are drawn as full cubes, not lowered surfaces; not seen on screen. |
| Growing plants | **Done** | Wheat and paper reeds already matured (`advance_nearby_crop_growth`: hydration, light, per-chunk deadlines, saved); my earlier note that there was no growth tick was wrong. Added: **saplings** (oak, birch, pine) that grow into the tree of their own species, built by the same code as the world's trees (`voxel_grow_tree` in Libft), so every sapling grows a different tree (big oaks sometimes); they need dirt, grass, podzol or coarse dirt under them, light 9 or more and room for the trunk (leaves settle around obstacles, a blocked sapling retries with a different shape), wither without soil, and wait for unloaded chunks. On average a sapling takes 60 s. **Grass** spreads to bare dirt that has light and grass beside it (about 24 random spots a second near the player) and turns back to dirt when a solid block is put on top of it. **Leaves drop saplings** (oak, birch and pine; about one leaf in eight, alongside the existing apples and pears; the loot hash was also mixed properly). Growth is written per chunk in one batch without using the capped override list; saplings in newly loaded chunks are found by palette scan. `--validate-plants` covers all of it on a synthetic grid and in the real world. Growth speed is a guess; not seen on screen. |
| Bow and arrow | **Done** | Equip the bow (inventory screen, `E`), then **hold the right mouse button to draw and let go to shoot** (`BowDraw`): a pull under 0.15 s is cancelled, a full draw takes 1 s, the arrow's power is `(f*f+2f)/3` of the pull, and the launch transaction carries it in the length of the aim vector, so speed (1.25 blocks per step at full power) and damage (bow attack 5 times the power, at least 1) both scale, with old full-power records unchanged; one arrow is used per shot, and the bow wears one point. The held bow is drawn in first person (bent limbs, string that pulls back toward you, an arrow once drawn, both hands) and arrows in flight are drawn as shaft, head and feathers pointing along their path, slid between the fixed 20-a-second flight steps so they are smooth at any frame rate (`ProjectileClock`). **The old hit test was broken** (mobs were found by their feet within 0.55 blocks and then tested again at chest height, so almost nothing could be hit); arrows now test against a box per mob kind. Arrows hurt and kill mobs (loot is dropped), drop as arrow items where they land (pick them up again) and no longer need frame-rate-dependent steps. **Skeletons shoot arrows** (every 1.8 s within 16 blocks and in sight, aimed at you with a little lift and spread, 3 damage) instead of hitting from afar; their arrows ignore other mobs, hurt only you (armour and shield apply; a shield blocks arrows coming from the skeleton's side) and leave no item. New sounds: the bow creaking while drawn, the string loosed (louder for a harder pull), an arrow hitting a mob and one hitting a block, plus the skeleton's shot. `--validate-bow` checks the draw rules, the power in the launch transaction (including refusals), flight, hits, kills, landing drops, monster arrows (past other mobs, miss a dead or distant player), skeleton shots, the arrow and held-bow models and the sounds. Not seen on screen; the drawn-bow pose was only checked with a CPU preview. Not done: arrows stuck in blocks or mobs as a visual, flame or other arrow types, bow enchantments, a crosshair or HUD arrow count (the inventory screen shows arrows). |
| Nether portal | Missing | |
| Cross-platform | **Prepared, only macOS verified** | The Makefile already had Windows and Linux branches and the game's own sources hold no platform code (`make check-portability` enforces it: no hard-coded `/tmp` or home paths, no POSIX-only headers or calls, no platform `#if` outside a short allow-list with reasons; two validators of mine used `/tmp` and now use `std::filesystem::temp_directory_path()`). **Link lines fixed** (found by reading Libft's own test link line, never built): Linux now also links `-lasound` (Libft's ALSA sound device, probed so a missing ALSA only warns), `-ldl` and `-pthread`; Windows now also links `-lwinmm` (Libft's waveOut device). The new inventory key (`E`) is mapped in all three Libft control backends (macOS keycode 14, X11 `XK_e`, Win32 `'E'`). New: `make doctor` (`scripts/doctor.sh`: compiler, make, C++17, Libft submodule, FreeType, zlib, X11/Xext/Xi/GL/ALSA or Xcode tools or Git bash, with the install command for what is missing), `scripts/run_validators.sh` (every headless validator one by one in a scratch tree), `.github/workflows/build.yml` (Linux, macOS and Windows/MSYS2: doctor, portability check, build, tests, validators; Windows may fail), `Dockerfile.linux` with `.dockerignore`, and a Platforms and Controls section in the README with the packages for each system. **Nothing but macOS was built or run**: the Docker daemon is not reachable from this sandbox, and there is no Linux or Windows machine here. The risks I know of: GCC's `-Wuseless-cast` and `-Wmaybe-uninitialized` (only on Linux and Windows, with `-Werror`) may flag casts and variables in code written here and clang cannot check them; Windows has no streaming test; the Windows job is the least likely to pass first time. |
| Stereo sound | **Done** | The mixer already produced stereo (equal-power pan, stereo music with panned notes and echo); it now hears with two ears. Every sound that comes from a place in the world (`AudioSystem::play_at`, i.e. mob attacks, arrows, villagers) is a **binaural voice**: the ear turned away from the source hears it later by the **interaural time difference** (Woodworth: 0 in front, 0.66 ms, about 29 samples, at the side; each ear reads the sound at its own position, also for pitched and looping voices), and duller (a one-pole low-pass per ear, darker for the far ear by up to 0.45 of the pan), a **head shadow**; sounds from **behind** are up to 15 % quieter and a little duller; **air takes the highs** of distant sounds (cutoff from 18 kHz down to 700 Hz as darkness goes from 0 to 1, beginning at three times the reference distance); and sounds **through rock** are up to 55 % quieter and 0.65 darker: `GameAudio` walks the line from the listener to the source every half block in the real world and counts the solid cells (four blocks or more is fully muffled). Turning the head turns the image (yaw), a source close to the head stays centred. Sounds with no place (footsteps, the bow, UI) stay plain stereo as before, so nothing existing changed. New: mobs make their own sounds from where they are (zombies groan every ten seconds or so, spiders hiss, a creeper's fuse hisses when it is lit, villagers mutter), besides the attack sounds. `--validate-stereo` checks the delay formula and sign on both sides, the filters, the front/back and distance rules, occlusion maths, the mixer's two channels (click arrival times 29 samples apart, brightness of each ear, plain voices unchanged, filtering adds no energy), the same noise through `AudioSystem` from the right, left, ahead, behind and through rock, and occlusion and mob sounds in a real world. Not heard through real speakers or headphones; the delays and filters are fixed guesses of an average head.
| Online map (Dynmap-like) | Missing | |

## 3. Risks

1. **Scope drift.** About 28k lines are validators, 6.5k are the card-game
   "World Loom" regeneration system, and there are save catalogs, join leases
   and backup journals. None of this is in the subject, and the missing
   mandatory items (fog, clouds, SSAO, audio, AI) are small by comparison.
2. **Stale docs.** The `MILESTONES.md` checkboxes don't match the code (only M0
   is checked). It references `remaining.md`, which didn't exist until now. The
   README and roadmap say in places that no builds or tests were run. They had
   not been: the build was broken under clang, and some validator fixtures were
   stale (section 5).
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
7. Heavy GPU work: shadow map, SSAO, 3D clouds. (All three are written. Shadow map and SSAO have not been run in a GL context.)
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

### Tests: `--validate-all` builds; 1 validator fails (expected)

**Run the validators from a clean directory.** A `saves/` folder in the working
directory (from earlier runs or from playing) can make `world-revision` fail at
`wheat-seed-find-chunk`. `scripts/validate_clean.sh [flags]` runs them from a
scratch directory that links to the repository but has its own empty `saves/`;
with it `--validate-all` fails only on `lighting-harness`. The repository's own
`saves/` was left untouched.

`./build/bin/automated_tests --validate-all` (or `gmake test`): all validators
pass except `lighting-harness`. Three full runs in a row gave the same result.

Fixed in this pass (all were stale fixtures or races in tests, not product bugs):

- `regeneration-cards`: the expiry test expected any changed epoch to be
  rejected. The contract (host clock, see `RegenerationCardSession.cpp` and the
  roadmap) is that a later retry replays the first result and only an earlier
  epoch is rejected. The legacy v5 and v1 snapshot fixtures are built by cutting
  sections from a current snapshot; they now also drop the v10 choice-cache
  section, so they match the current layout.
- `world-revision`: the Volatile Stabilizer fixture scanned a fixed window for
  a grass site. With this seed the window is a snow biome, so there was none
  and the result depended on what had run earlier. It now waits for the whole
  window and builds its own crop and paper-reed sites when the terrain has none.
- `block-edit` (failed about 1 run in 5): `validate_solid_neighbor_geometry`
  asserted on the neighbour's published light right after its mesh revision
  changed, but a geometry preview can publish before the light settles. It now
  waits for the boundary to go idle first. The assertions are unchanged.
  Result: 25 of 25 runs pass.

Still failing, and documented as expected:

- `lighting-harness` fails the same 5 of 22 scenarios every run:
  `simultaneous-opposite-border-edits`, `emissive-level-7`, `emissive-level-15`,
  `latency-gates` and `publication-invariants`, plus the allocation-failure sweep
  (14 of 14 attempts fail). `docs/lighting_implementation_remaining.md` says
  this: "The focused matrix is expected to fail until the production lighting
  path passes its oracle, publication, latency, and incremental-scan gates", and
  "The run still correctly fails on production queue drainage, border/oracle
  convergence, stale-light publication, allocation rollback, and strict latency
  percentiles". It is an acceptance test for unfinished lighting work, not a
  regression, and the doc says not to loosen thresholds or skip rows. I left it
  alone. `make test` stays red until that work is done; decide whether to keep
  it in `validate-all`.

The casts in section 5's build fixes are value-preserving, so none of this comes
from them.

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

### Commit and push state (2026-12-18)

Nothing from the world work is pushed yet. Push Libft first, then this repo:

```sh
git -C Libft push origin agent/compression-analytics-cardgame-scripting
git push
```

- Libft (`agent/compression-analytics-cardgame-scripting`): 5 world commits plus
  a merge of the teammate's upstream commit `7be2c2f1` ("Cover Basic, Errno, CMA
  and SCMA contracts ..."), which touched no file I changed. The push is a plain
  fast-forward.
- This repo (`rperez-t`): the commits after `6dcb26f`, with the Libft pointer on
  the merge commit.

## 6. World generation notes (2026-12-18)

- **Sea:** in the built-in ten-biome world every column below sea level (72)
  now holds water, so oceans, islands and flooded swamps exist. Seabeds and
  shores use sand. Custom configs (other biome counts) keep the old behaviour.
- **Spawn safety:** the climate is pulled towards temperate flat land within
  250 blocks of the origin and fades out by 700, so spawn is never sea, snow,
  desert or mountains.
- **Existing saves:** worlds saved before this change keep their old terrain
  (saved chunks are reloaded as they are), so you will see seams where old and
  new terrain meet. Validators that reuse a world name across runs can also pick
  up stale terrain from `saves/`; `world-revision` now derives its seed from the
  generator config signature so it starts fresh after a generator change. Run
  the suite from a clean directory to mimic a fresh checkout.
- **Generator version:** `VOXEL_GENERATOR_VERSION` is still 14. Bumping it would
  mark existing saves as incompatible; left for the team to decide.
- **Libft tests:** Libft's full test build does not compile on this macOS
  toolchain (an unrelated `test_buffer_byte_buffer_lifecycle.cpp` include
  problem). The voxel tests were built and run through a small stand-in runner:
  150 pass; the one failure (`test_voxel_json_file_failure_hooks_are_transactional`)
  needs Libft's real file-failure injection hooks that the stand-in stubs out.
- **Trees:** the new biome trees are small hand-made templates (32-block cap)
  placed on a regular 4x4 grid, which looks artificial. Per-tree variation is a
  separate item on this list.
- **Rivers and lakes:** carved in `voxel_apply_waterways` for the built-in world.
  The old river and lake fill (which only flooded existing dips) is now unused
  there. Within 48 blocks of the origin terrain is lifted to at least 3 blocks
  above the sea (easing back by 128), so the spawn point is dry.
- **Caves:** the two worm systems cost about 0.5 ms more per chunk on a worker
  thread. Tunnel mouths are stored as air in the saved chunk like any block;
  existing saves keep their old caves.
- **Trees:** the earlier fixed templates remain only for custom configs and are
  no longer used by the built-in world. Tree density per biome is set in the
  default config (for example plains 10%, hills 24%, sequoia 72%).
