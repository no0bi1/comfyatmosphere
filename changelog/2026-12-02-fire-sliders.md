# Lamps: a slider for each kind of fire

## What changed

- **Torch Light's tooltip listed four things on one slider.** Now each has its own: **Torch Light** (torches), **Brazier Light**,
  **Campfire Light** (campfires, fire pits, bonfires and fireplaces) and **Carried Torch Light** (the torches NPCs carry, the
  game's own lights). They are on the Lamps page, under Lantern Light.
- **Each is independent.** Torch Light now covers torches alone; the other three start at 23, as Torch Light does by default.
  A Torch Light you set earlier no longer moves braziers, campfires or carried torches: set those too.
- `[lamps] brazierLight`, `campfireLight` and `carriedLight` (0..2, default 0.23); CVars `comfyBrazierLight`,
  `comfyCampfireLight`, `comfyCarriedLight`.
- A fire found only by its flames counts as a torch. A fire that is none of these (a fireplace the files name differently) keeps
  Torch Light.

## Not tested in the game

Written without a Windows toolchain: not compiled, not run. At the defaults every fire looks as it did, unless you had changed Torch Light. Check that each slider moves
only its own fire.
