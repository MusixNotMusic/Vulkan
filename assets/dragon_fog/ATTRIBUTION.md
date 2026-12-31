# Dragon Fog asset attribution

`assets/dragon_fog/` contains two derived/procedural runtime assets:

- `dragon_sdf.v3d` — V3D1, 128×68×96, R8 signed-distance volume built offline
  from `assets/xyzrgb_dragon/xyzrgb_dragon.model` by `tools/build_dragon_sdf.py`.
  That mesh is converted from the user-supplied classic Stanford Dragon scan
  `xyzrgb_dragon.obj` (Stanford 3D Scanning Repository, Stanford University
  Computer Graphics Laboratory; see `assets/xyzrgb_dragon/ATTRIBUTION.md` for
  source and terms). Signed distances cover the domain
  `(-1.22, -0.06, -0.86) .. (1.22, 1.12, 0.86)` in the Y-up model's local space
  (the dragon is placed on the 0.16 m plinth), normalised to `[-0.15, +0.15]`
  metres (positive inside, 0 outside the range) and stored as 8-bit values.
  The volume is used only for sphere-traced soft volumetric shadows, camera
  ray termination, self-shadowing and ambient occlusion in
  `shaders/dragon_fog_scene.glsl`.
- `gallery_sky.png` — 1024×512 sRGB equirect dark-gallery backdrop generated
  procedurally by `tools/build_dragon_fog_sky.py` with NumPy and Pillow (CC0).

The lighting, fog ray march, SDF volume builder, plinth geometry, procedural
bronze/porcelain/jade materials, orbit camera, HUD and shader implementation
are original work in this repository. No book code or other external textures
beyond the attributed Stanford dragon scan are included.
