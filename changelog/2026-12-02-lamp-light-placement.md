# Lamps: each light sits where the model is drawn, at its flame or its glass

## What changed

All of it happens once, when a lamp's model file is read (`M2Load` in `src/mapm2.cpp`), before any light is placed.
The method comes from Lumenveil's `tools/lamp_extract/m2_lights.cpp`; the code is new, for this client's model version.

- **The model's resting pose.** A model file keeps its vertices and particle emitters where they were built, and the bones
  of its idle animation (Stand) can move them. The light now takes every point after the bones: the first frame of
  Stand (or of the first animation if there is no Stand) gives each bone's matrix with its parents' (`M2AnimRead`,
  `M2AnimBone`, already used for the shadows' animation). Each vertex is the weighted mean of it moved by each of its
  up to four bones, and each emitter is moved by its own bone. The shadow map keeps the file's positions.
- **The glass.** The largest submesh drawn unlit (render flag 0x1) whose texture names a light (GLOW, LIGHT, LAMP,
  LANTERN, FLARE, FIRE, FLAME, CANDLE, TORCH, not SHAFT, BEAM or SKYLIGHT), else the largest unlit one, gives the
  lamp's glass (`M2Model::glassPts`).
- **The order.** A model taken by its name now places its light at the first of: its flame emitters, its additive glow
  quads (blend 3 or 4), its glass, any small blended quad, its other emitters, the top of its box (or its body if it is
  tall). Before, it was its quads, else its emitters. A model taken by its flames alone still uses only those.
- **Stray points.** A point more than 4 yards outside the box of the posed vertices is pulled back to the box's edge
  (Lumenveil's `ClampFlamesIntoModel`): some emitters sit far off the model, on a rig bone.
- **The probe.** F12 now lists each light within 20 yards from the files and the game objects, with its model and
  which step placed it: `map terrain:   file light ... , <model>, placed by <step>`. A game object's line in the log
  says `placed by` too.

## Not certain

- **Not tested in the game.** The loader compiles under g++ (syntax only); `mapterrain.cpp` needs the CI build.
- **Bone numbering.** A vertex's bone indices are taken as naming bones directly, as the animated-doodad test in
  `M2Load` already takes them. If they go through the bone lookup instead, the posed positions are wrong; the
  probe's `placed by` and a lamp that moved the wrong way would show it.
- **Beyond Lumenveil.** Lumenveil poses only emitters and the model's own lights. Posing the vertices too, so glow quads
  and glass follow the bones, is new here.
- **The resting pose only.** A lantern that swings keeps its light at the first frame of Stand.
- **The order changes some lamps.** A lamp with no flame emitter and no additive quad now lights from its glass, not its
  small blended quads or emitters.
