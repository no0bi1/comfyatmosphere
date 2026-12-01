# Lamps: distant lamps no longer flicker as the camera turns

## What changed

- **The hide test's ramp scales with distance.** The blocked-to-open ramp in the lamp glow shader was a fixed 0.25 yards.
  For a far lamp the depth read at its place on screen jumps by yards between frames while the camera turns, so the glow
  snapped between full and `[lamps] hiddenShare`. The ramp is now as wide as the margin (0.4 yd, or 2% of the distance if
  more), never under 0.25.

## Not tested in the game

Written without a Windows toolchain or an HLSL compiler. Turn the camera across distant lamps and check they hold steady;
a lamp behind a plank should still lose its glow.
