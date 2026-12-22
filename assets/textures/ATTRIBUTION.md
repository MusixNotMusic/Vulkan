# Texture attribution

## Textures in this folder

The planet, moon, Sun, Saturn ring and Milky Way textures in this folder were
downloaded from **Solar System Scope**:

- Website: https://www.solarsystemscope.com/textures/
- Author: INOVE / Solar System Scope
- License: **Creative Commons Attribution 4.0 International (CC BY 4.0)**
  https://creativecommons.org/licenses/by/4.0/

Files:

| File | Usage |
| --- | --- |
| `2k_sun.jpg` | Sun |
| `2k_mercury.jpg` | Mercury |
| `2k_venus_surface.jpg` | Venus |
| `2k_earth_daymap.jpg` | Earth day map |
| `2k_earth_clouds.jpg` | Earth cloud layer (additive) |
| `2k_mars.jpg` | Mars |
| `2k_jupiter.jpg` | Jupiter |
| `2k_saturn.jpg` | Saturn |
| `2k_saturn_ring_alpha.png` | Saturn rings |
| `2k_uranus.jpg` | Uranus |
| `2k_neptune.jpg` | Neptune |
| `2k_moon.jpg` | Moon |
| `2k_stars_milky_way.jpg` | Star field |

The application displays this attribution in the HUD and README. If you
redistribute the project, keep the attribution and a link to the license.

Downloaded on 2026-12-01. Re-download with `tools/download_textures.ps1`.

---

# Volumetric cloud assets

The `volumetric_clouds` scene project renders the real **Walt Disney Animation
Studios Cloud Data Set** (via `assets/disney_cloud/`), not a procedural noise
atlas. The runtime volume is
`assets/disney_cloud/wdas_cloud_eighth_density.r8v` (250 x 170 x 307 R8 voxels
converted from `wdas_cloud_eighth.vdb`).

- Source: © 2017 Disney Enterprises, Inc., CC BY-SA 3.0
- Reference photograph: Kevin Udy, CC BY-SA 3.0
- Full attribution, modifications and license links:
  [`assets/disney_cloud/ATTRIBUTION.md`](../disney_cloud/ATTRIBUTION.md)

The scene's clear-sky backdrop, scattering and HUD are implemented in
`shaders/cloud.frag` and `projects/volumetric_clouds/src/App.cpp`.
