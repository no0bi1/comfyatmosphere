# Lamps: a lamp that loses its tile slot fades out instead of vanishing

## What changed

- **The cause of the flicker.** A tile draws at most 32 lights, nearest first, and a light that does not fit is left out of
  all its tiles at once. A probe in Booty Bay at night had 79 lights in view and 18 left out for full tiles. As the camera
  turned, which 18 changed from frame to frame, so distant lamps and the light they cast on the walls snapped on and off.
- **Fade instead of cut.** New lights are admitted into all but 4 places of a tile, nearest first, as before. A light that
  was drawn and is no longer admitted keeps one of the last 4 places while its colour eases down over 0.35 s, then goes. A
  light admitted again eases back up. Glow and surface light fade on their own.
- Lights are known frame to frame by their place in the world (the nearest within 1 yard).
- A tile now takes 28 new lights, not 32, plus up to 4 fading out. `[lamps] maxLights` still caps the total.

## Not tested in the game

Written without a Windows toolchain: not built. The new block was syntax-checked on its own with stub types. Turn the camera
across a crowded street at night: distant lamps should fade, not blink. `lampglow: ... left out for full tiles` in the F12
log should still show how many lights did not fit.

## Follow-up: lamps pulsed instead of blinking

- The first version faded every swap, but a lamp that only just fit still traded places with one that only just missed on
  every frame, so both pulsed. A light admitted last frame now ranks as if 1.5 times nearer when a tile is filled, so a rival
  has to be clearly nearer to take its place.

## Follow-up: the glow no longer has a per-tile cap

- The recording showed a lamp missing for seconds with the camera still, then fading in as soon as the camera moved a
  little: it was one of the lights left out for full tiles (18 of 79 in the Booty Bay probe), and the fades only made the
  swaps gentler. The glow is added (`ONE, ONE`), so a tile's lights can be split over several draws and give the same sum.
  A tile now takes up to three draws of the glow, 32 lights each (96 in all); a light goes into the first draw it fits whole.
- The light on surfaces is multiplied in and cannot be split that way, so it keeps the cap and the fades above.
- Extra draws are made only in tiles that need them.

## Not tested in the game

Not built (no Windows toolchain); the placing code was syntax-checked on its own. After a rebuild, the F12 line
`N left out for full tiles` should be near 0 for the glow in a crowded street, and distant lamps should hold steady
as the camera turns.
