# Lamps: the lights the glow draws no longer swap in and out as the camera turns

## What changed

- **The lights have a memory.** `LampsGather` took the nearest lights afresh every frame and dropped a light the moment it left
  the view, so turning the camera swapped distant lamps in and out and they flickered. Each light is now tracked by its world
  position (the nearest within 1 yard is the same light).
- **A held light keeps its place.** A light drawn last frame ranks as if 0.67 times as far, so a rival has to be clearly nearer
  to take its place in the list (and in a crowded tile, where the farthest go out).
- **Every change is a fade.** A light fades in and out over 0.4 s along a smoothstep, including when it leaves the view or the
  list. After a map change or a gap over 1 s everything appears at once.
- The idea is Luxvelum's local-light stabiliser (hysteresis and fades); the code is new.

## Not tested in the game

Written without a Windows toolchain: not compiled. Check `comfyatmos.log` is clean, then turn the camera across distant lamps.
`[lamps] hideMargin` is unchanged (0.4). The lamp hide test's ramp (earlier on this branch) is a separate change.
