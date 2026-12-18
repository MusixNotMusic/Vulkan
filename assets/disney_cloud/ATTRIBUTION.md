# WDAS Cloud Data Set attribution

The `volumetric_clouds` scene project renders a real volumetric cloud model from
the **Walt Disney Animation Studios (WDAS) Cloud Data Set**, not a procedural
cloud approximation.

| | |
| --- | --- |
| Work | Walt Disney Animation Studios Cloud Data Set (`wdas_cloud.vdb` and lower-resolution variants, Hyperion / Mitsuba reference renders) |
| Copyright | © 2017 Disney Enterprises, Inc. |
| Repository | https://github.com/datalad-datasets/disneyanimation-cloud |
| Original archive | https://assets.disneyanimation.com/wdas_cloud.zip |
| License | **Creative Commons Attribution-ShareAlike 3.0 Unported (CC BY-SA 3.0)** — https://creativecommons.org/licenses/by-sa/3.0/ (legal code: https://creativecommons.org/licenses/by-sa/3.0/legalcode) |
| Reference photograph | The volumetric cloud model used for reference is a photograph by **Kevin Udy**, Colorado Clouds Blog: https://coclouds.com/436/cumulus/2012-07-26/ — licensed under **CC BY-SA 3.0** |

## Files and modifications

- `assets/disney_cloud/wdas_cloud_eighth_density.r8v` is a **modified** copy of
  the density grid from `wdas_cloud/wdas_cloud_eighth.vdb` (eighth-resolution
  variant, 10,032,545 bytes in the original archive).
  - Source grid: OpenVDB `density` grid, active-voxel bounding box
    `(-131,-41,-179)..(118,128,127)`, converted to a dense
    `250 x 170 x 307` float grid and cropped to that bounding box.
  - Stored as a tiny header (`"V3D1"` + `uint32 width, height, depth`) followed
    by tightly packed 8-bit `R8` voxels (x fastest, then y, then z), gamma/sqrt
    encoded as `sqrt(density) * 255`. The engine generates box-filtered 3D mip
    levels at upload time.
  - Converter: `tools/convert_disney_cloud.py` (requires Python + OpenVDB).
  - Downloader: `tools/download_disney_cloud.py` (fetches only selected members
    from the archive over HTTP Range requests).
- The release package also contains this attribution file and
  `THIRD_PARTY_NOTICES.txt`; the `volumetric_clouds` HUD displays the credit line.
- `wdas_cloud_hyperion_render.png` and `wdas_cloud_mitsuba_scene.png` from the
  archive were used only as local visual references during development and are
  not part of the release package.
- `shaders/cloud.frag` and `projects/volumetric_clouds/src/App.cpp` are original
  rendering / interaction code written for this project; the cloud density data
  itself remains under CC BY-SA 3.0.

## License summary (informative)

You are free to share (copy and redistribute the material in any medium or
format) and adapt (remix, transform, and build upon the material) for any
purpose, even commercially, under these terms:

- **Attribution** — give appropriate credit to Disney Enterprises, Inc. (and
  Kevin Udy for the reference photograph), provide a link to the license, and
  indicate if changes were made.
- **ShareAlike** — if you remix, transform, or build upon the material, you must
  distribute your contributions under the same license as the original.

The adapted volume shipped here (`wdas_cloud_eighth_density.r8v`) is likewise
distributed under CC BY-SA 3.0. The full legal text is available at
https://creativecommons.org/licenses/by-sa/3.0/legalcode.
