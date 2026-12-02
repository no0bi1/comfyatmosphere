# Lamps: a slider for each kind of fire

## What changed

- **Torch Light's tooltip listed four things on one slider.** Now each has its own: **Torch Light** (torches), **Brazier Light**,
  **Campfire Light** (campfires, fire pits, bonfires and fireplaces) and **Carried Torch Light** (the torches NPCs carry, the
  game's own lights). They are on the Lamps page, under Lantern Light.
- **The three new ones are a share of Torch Light**, in percent, and start at 100, so a Torch Light you set before looks the
  same for every fire. Torch Light is still the base: move it and all four move; move a new one and only its fire changes.
- `[lamps] brazierLight`, `campfireLight` and `carriedLight` (0..2, 1 = as bright as the torches); CVars `comfyBrazierLight`,
  `comfyCampfireLight`, `comfyCarriedLight`.
- A fire found only by its flames counts as a torch. A fire that is none of these (a fireplace the files name differently) keeps
  Torch Light.

## Not tested in the game

Written without a Windows toolchain: not compiled, not run. At the defaults nothing should change. Check that each slider moves
only its own fire.
