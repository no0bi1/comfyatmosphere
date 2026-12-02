# Names over units' heads: the fog, light and glow leave them alone

## What changed

- **The names are drawn after the effects.** The client draws the names over units' heads in the world, after the models,
  as glyph quads (no shaders, format 0x142, the 256 x 256 A4R4G4B4 font texture, alpha blended, depth test and depth
  writes on). They wrote depth, so the volumetric light and fog, the lamps' glow, the sun shadows and Night Darkness took
  each letter for a surface at the unit's head and fogged, lit or darkened it, and the client's glow blurred it.
- **Now** that draw is held back (`nametext.cpp`), and made again after every pass, before the first UI draw, on the
  finished image with the world's depth still bound: a name is still hidden by what stands in front of it.
- `[general] nameText = 0` puts the names back where the client draws them.

## Not tested in the game

Written without a Windows toolchain: not compiled, not run. The draw is found by what the probe of 2026-12-02 showed (draw 53
of that frame), not by reading the text. If names vanish, or show through walls, set `nameText = 0` and report which.
Names missing in a frame the passes do not run in (no world end found) are expected and rare.
