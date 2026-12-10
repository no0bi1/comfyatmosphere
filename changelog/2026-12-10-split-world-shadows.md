# World / Object Shadows split into parts (2026-12-10)

All World Shadows (was World / Object Shadows, `[sunshadows] world`) stays as the master switch. Under it, four boxes choose which
parts of the world cast shadows (Shadows page; all default on):

- **Terrain Shadows** (`comfySunShadowsTerrain`, `[sunshadows] terrain`): hills and mountains. Off, they also stop
  shading through `terrainShade`.
- **Building Shadows** (`comfySunShadowsBuildings`, `buildings`).
- **Tree Shadows** (`comfySunShadowsTrees`, `trees`): trees and bushes (the leaf maps' models).
- **Doodad Shadows** (`comfySunShadowsDoodads`, `doodads`): every other model, such as fences, rocks and barrels.

Like `world`, they leave a part out of the near and middle maps only; the far map is the volumetric light's and
keeps everything. Not compiled or run in this session (no Windows toolchain here): build and check in game.
