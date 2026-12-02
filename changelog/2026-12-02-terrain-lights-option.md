# Lamps: an option to switch off the game's point lights on the terrain

## What changed

- **`[lamps] terrainLights`** (1 by default, so nothing changes). At 0 the client's point and spot lights are switched
  off round the terrain's draws (fixed pipeline, FVF 0x12, lighting on) and on again after them. The sun's directional
  light stays. Lamps still read those lights for the draw before they go off, so they place the lights as before.
  Set it with `/atmos lamps.terrainLights 0`.

## Why

A bright square or diamond on the ground under a torch carrier (a dwarf with a torch in Gadgetzan), which grows as the
session goes on and is gone after a restart. It also shows with comfyatmos unloaded, with `[lamps] enabled 0`, and `MaxLights`
1..3 made no difference. The client lights the terrain's vertices with up to three point lights per chunk, so a light
shows as a square. Our own light on surfaces is per pixel and round, and still lights the ground.

## Not tested in the game

Written without a Windows toolchain. Stand by a torch carrier at night with the square showing, run
`/atmos lamps.terrainLights 0`, and check the square goes and the ground still gets our round light. If terrain looks
too dark, or other fixed-function draws changed, set it back to 1.

## In-game controls (same day)

- **Game Terrain Lights** (Lamps page, `comfyTerrainLights`): the box for `[lamps] terrainLights`. Ticked is the game's
  behaviour; unticked switches its point lights off for the terrain's draws.
- **Game Terrain Shadows** (Shadows page, `comfyGameTerrainShadows`, `[sunshadows] gameTerrainShadows`): unticked, the
  addon holds the client's `mapShadows` at 0 while the effects are on, as before. Ticked, it stops holding it and gives
  back what it saved, if it ever held it. If `mapShadows` is already 0 in `Config.wtf`, the box does not turn the
  shadows on: set `/script SetCVar("mapShadows", 1)` too.
