# Lamps: a lantern behind a wall no longer glows on the wall

## What changed

- **A lamp hidden behind a surface loses its glow.** The glow shader reads the depth at each lamp's place on screen.
  If what is drawn there is nearer than the lamp by more than `[lamps] hideMargin` (0.4 yards), a wall or plank is in
  front of it and its glow is dropped. A lamp off screen or behind the camera gets none of `through`'s extra run past
  the first surface, but keeps its glow: its fog still shows on screen.
- **Five depth reads, after Lumenveil's lamp visibility test.** The depth is read at the lamp and at four points
  round it, so a post, a leaf or a passing character that covers part of a lamp dims it instead of putting it out.
  The margin is 2% of the distance if that is more than 0.4. A hidden lamp keeps `[lamps] hiddenShare` (0.05) of its
  glow. The idea, not the code, is Lumenveil's.
- **A hidden lamp loses glow only on a surface just in front of it.** Pixels whose surface lies 0.5 to 3.5 yards in
  front of the lamp (the plank it sits behind) are cut. A character or tree far in front of a lamp, in line with it,
  does not dim it: the fog round the lamp still shows on every side, and the depth ends the line at the character.
- **Why 0.4.** A probe log showed a lantern 0.8 yards behind a plank with a glow of 0.25 on it, and lamps in plain
  view within 0.1 yards of the depth drawn at their pixel.
- **A slider for it.** Lamp Wall Margin, on the Atmosphere page under the lamp controls, in hundredths of a yard
  (40 = 0.4). 0 gives the old behaviour, as `[lamps] hideMargin = 0` does.

## Not tested in the game

Written without a Windows toolchain or an HLSL compiler: the shader has not been compiled. Check `comfyatmos.log` for
a `lampglow:` shader error, then look at the lantern behind the plank, and at a lamp in plain view.
