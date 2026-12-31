#pragma once

// ---------------------------------------------------------------------------
// Hot-reloadable application interface.
//
// Scene projects are compiled into DLLs (for example solar_system.dll) and
// selected by the shared runner with --project <id>. The engine owns the window,
// Vulkan device, textures and renderer; a project only produces CPU-side scene
// data, which makes swapping the DLL at runtime safe.
//
// The same table (fw::AppEntryPoints) can also be linked directly into a
// separate executable that embeds a project without a DLL.
//
// All structs below are POD-like and cross the DLL boundary; keep the layout
// stable and bump FW_APP_ABI_VERSION when it changes.
// ---------------------------------------------------------------------------

#include <cstdint>

inline constexpr uint32_t FW_APP_ABI_VERSION = 7;
inline constexpr uint32_t FW_MAX_MESHES_PER_FRAME = 64;
inline constexpr uint32_t FW_MAX_LABELS_PER_FRAME = 32;
inline constexpr uint32_t FW_MAX_OVERLAYS_PER_FRAME = 12;
inline constexpr uint32_t FW_MAX_SHADOW_CASTERS = 16;
inline constexpr uint32_t FW_INVALID_TEXTURE = 0xFFFFFFFFu;

namespace fw {

enum class LogLevel : int32_t {
    Info = 0,
    Warn = 1,
    Error = 2,
};

enum TextureFlags : uint32_t {
    TEXTURE_SRGB = 1u << 0,
    TEXTURE_CLAMP = 1u << 1,
    // Header-prefixed R8 volume ("V3D1", width, height, depth, then tightly
    // packed 8-bit voxels: x fastest, then y, then z). Creates a 3D texture
    // with a box-filtered mip chain (sampled via textureLod).
    TEXTURE_VOLUME = 1u << 2,
};

enum MaterialFlags : uint32_t {
    MATERIAL_UNLIT = 1u << 0,
    MATERIAL_TRANSPARENT = 1u << 1,
    MATERIAL_RING = 1u << 2,
    MATERIAL_ADDITIVE = 1u << 3,
    MATERIAL_RECEIVES_RING_SHADOW = 1u << 4,
    // Metallic-roughness PBR (Cook-Torrance GGX). The mesh's textureId must be
    // a pair bound with EngineApi::attachAuxTexture(): binding 0 = base color
    // (sRGB) with roughness in alpha, binding 1 = tangent-space normal (RGB,
    // linear) with metallic in alpha. pc.roughness / pc.metallic act as
    // multipliers on the packed texture channels.
    MATERIAL_PBR = 1u << 5,
    // Screen-space overlay (depth test and depth write disabled, alpha blend)
    // drawn after all other scene geometry, e.g. for skeleton visualisation.
    MATERIAL_OVERLAY = 1u << 6,
    // Dielectric PBR transmission (BTDF) material. Combined with MATERIAL_PBR:
    // mesh texture binding 0 RGB = surface albedo (sRGB), A = thickness map
    // (linear, 0..1) instead of roughness; mesh.roughness is a scalar. Binding 1
    // RGB = tangent normal, A = metallic. baseColor.rgb = volume attenuation
    // color, baseColor.a = global transmission multiplier. The shader computes
    // a GGX BRDF reflection lobe plus a refractive GGX/BTDF transmission lobe
    // with Fresnel split, roughness-blurred refraction, chromatic dispersion and
    // Beer-Lambert volume attenuation over thickness * thicknessScale.
    MATERIAL_PBR_TRANSMISSIVE = 1u << 7,
    // Optional modifier for MATERIAL_PBR_TRANSMISSIVE: output only the
    // transmitted BTDF term (no BRDF reflection/diffuse), useful to inspect the
    // transmission lobe in isolation.
    MATERIAL_PBR_BTDF_ONLY = 1u << 8,
    // Subsurface scattering (BSSRDF) material, combined with MATERIAL_PBR.
    // Reuses the transmissive material inputs: texture RGB = surface albedo,
    // A = thickness map; roughness scalar; baseColor.rgb = subsurface scattering
    // color; transmission = subsurface scattering strength; attenuationDistance
    // = diffusion/absorption length; thicknessScale scales the thickness map;
    // ior drives dielectric Fresnel energy split. The shader replaces the
    // standard diffuse BRDF with wrapped multi-scattering diffusion plus
    // thickness-modulated forward/back translucency (BSSRDF approximation).
    MATERIAL_PBR_BSSRDF = 1u << 9,
    // Procedural water pool surface (combined with MATERIAL_PBR, opaque depth
    // surface; interior is ray-traced analytically in scene.frag):
    //   baseColor.rgb = water absorption/scattering tint
    //   baseColor.a   = BTDF refraction weight (0/1)
    //   specular      = BRDF surface reflection weight (0/1)
    //   transmission  = BSSRDF volume scattering weight (0/1)
    //   roughness     = water specular roughness
    //   ior           = water index of refraction (1.333)
    //   attenuationDistance = water visible absorption depth in metres
    MATERIAL_PBR_WATER_POOL = 1u << 10,
    // Underwater pool wall/floor tiles drawn with MATERIAL_PBR (analytic mosaic
    // tiles, caustics, camera-path water absorption + optional BSSRDF in-scatter
    // in scene.frag; hidden behind the opaque water surface from above, visible
    // when the camera enters the water). Reuses the water pool fields:
    //   baseColor.rgb = water absorption tint, transmission = BSSRDF weight,
    //   attenuationDistance = absorption depth.
    MATERIAL_PBR_POOL_TILES = 1u << 11,
    // Procedural DSDF (Dirac-delta scattering distribution) glass cup with
    // water on a table, traced by a camera-facing full-screen quad in
    // scene.frag (gcShadeGlassCupScene). Every dielectric boundary contributes
    // a delta reflection (BRDF) and/or delta refraction (BTDF) lobe weighted
    // by exact Fresnel, with total internal reflection, Beer-Lambert
    // absorption, optional dispersion and iterative multi-interface paths.
    // Field mapping:
    //   textureId (set 1 binding 0) = equirect studio environment (sRGB)
    //   aux texture (binding 1)     = table wood albedo (sRGB) + roughness alpha
    //   baseColor.rgb = water absorption tint, baseColor.a = water fill 0..1
    //   specular      = DSDF mode: 0 full, 1 delta-BRDF only, 2 delta-BTDF only
    //   transmission  = water volume scattering weight (0..1)
    //   ior           = glass index of refraction
    //   thicknessScale = glass absorption density multiplier
    //   attenuationDistance = water absorption distance (m)
    //   dispersion    = RGB spectral dispersion strength (0..0.05)
    MATERIAL_PBR_GLASS_DSDF = 1u << 12,
    // GPU-traversed runtime BVH ray-traced gallery (bvh_scene), rendered by a
    // camera-facing full-screen quad in scene.frag (bvhShadeScene). The App
    // builds the scene + SAH BVH on the CPU and uploads the packed node /
    // primitive / material / light arrays as a dynamic RGBA8 2D texture:
    //   textureId (set 1 binding 0) = packed BVH scene data (dynamic 2D, 256x256)
    //   specular = render mode: 0 full ray tracing (BVH), 1 direct lighting +
    //              shadows only, 2 full ray tracing with brute-force traversal
    //   baseColor.a = supersampling count (1..4 samples per pixel)
    //   roughness = shadow quality: 0 performance (1 tap, no orb shadows),
    //               1 balanced (2 taps, no orb shadows), 2 quality (4 taps + orb shadows)
    //   metallic = accelerator selector: 0 SAH BVH, 1 DDA uniform grid,
    //              2 octree, 3 sparse VDB-style grid, 4 SDF sphere tracing.
    //              Renderer picks the matching compile-time specialized
    //              scene_accelN.frag pipeline for this draw.
    //   skyParams.x (output.time) = animation time for pulsing emitters
    MATERIAL_PBR_BVH_SCENE = 1u << 13,
    // PBR Book Chapter 8 sampling comparison scene (pbr_sampling): a fixed
    // analytic Cornell-style room (colored walls, ceiling area light, diffuse
    // sphere + glossy reflection sphere) ray-traced by a camera-facing
    // full-screen quad in scene.frag / sampling_scene.glsl. The image is split
    // into eight tiles (4x2) comparing Monte Carlo / low-discrepancy sampling
    // strategies on the exact same scene, camera, materials and sample budget:
    // Uniform Random, Stratified, Halton, Sobol, Hammersley, Cosine Hemisphere,
    // Area Light NEE, MIS (Balance Heuristic).
    // Field mapping:
    //   baseColor.a = samples per pixel (SPP, 1 / 4 / 16 / 64)
    //   specular    = view mode: 0 = 4x2 comparison grid, 1..8 = solo method
    //   roughness   = deterministic sample seed (rounded to uint)
    MATERIAL_PBR_SAMPLING_SCENE = 1u << 14,
    // PBRT Chapter 10 ray-differential texture filtering demo
    // (ray_differentials): a camera-facing full-screen quad traces an analytic
    // texel test gallery (textured room + mirror sphere + dielectric glass
    // sphere) with ray differentials propagated through specular reflection
    // and transmission (refraction) surfaces and sampled through textureGrad.
    // Field mapping:
    //   textureId (set 1 binding 0) = 512x512 RGBA8 dynamic pattern texture (mips)
    //   specular = view mode: 0 ray differentials ON (textureGrad),
    //              1 OFF (LOD 0), 2 differential footprint / mip-LOD heat-map,
    //              3 anisotropic filtered lookup (rdFilteredTexture)
    //   roughness = unused (reserved)
    MATERIAL_PBR_RAYDIFF_SCENE = 1u << 15,
    // PBRT Chapter 10 texture coordinate generation demo (texture_mapping):
    // four analytic studio scenes selected by pc.specular:
    //   0 UVMapping          - rotated cube with explicit per-face 0..1 UVs
    //   1 PlanarMapping      - sphere projected along -Z onto the XY plane
    //   2 SphericalMapping   - sphere spherical (theta/phi) wrap with seam/poles
    //   3 CylindricalMapping - cylinder cylindrical side wrap + planar caps
    // Field mapping:
    //   textureId = 512x512 RGBA8 test-pattern dynamic texture (mips, repeat)
    //   specular  = mapping scene 0..3
    MATERIAL_PBR_TEXMAPPING_SCENE = 1u << 16,
    // PBRT Chapter 10.4 image texture demo (image_texture):
    // 1024x1024 ornamental tile image with an 11-level mip chain.
    // Field mapping:
    //   textureId = 1024x1024 RGBA8 dynamic image texture (mips enabled)
    //   specular  = view: 0 2x2 comparison grid, 1 Point, 2 Bilinear,
    //               3 Trilinear, 4 EWA (maxAnisotropy 8), 5 Footprint Debug
    //   roughness = wrap mode: 0 Repeat, 1 Clamp, 2 Black
    //   metallic  = image texture scale (float)
    //   emissive  = invert flag (> 0.5)
    //   transmission = floor bump mapping flag (> 0.5 enables PBRT 10.5.4
    //                  bump mapping from the height field stored in alpha)
    MATERIAL_PBR_IMAGETEX_SCENE = 1u << 17,
    // PBRT Chapter 10.5.4 bump-mapped complex multi-tier floor demo (bump_floor):
    //   textureId  = colour atlas (2048x2048, 2x2 tileable panels) with an aux
    //                data atlas attached via attachAuxTexture carrying
    //                R = height, G = cavity, B = roughness, A = metallic
    //   specular   = view: 0 Lit PBR, 1 Height field, 2 Shading normal debug
    //   roughness  = bump mapping flag (> 0.5 enabled)
    //   orbit camera is driven by mouse drag / wheel / Space auto-rotate
    MATERIAL_PBR_BUMPFLOOR_SCENE = 1u << 18,
    // PBRT Chapter 11.1 volume scattering processes demo (dragon_fog):
    // the Stanford xyzrgb_dragon scan (249,882 triangles, converted from the
    // user-supplied xyzrgb_dragon.obj) lit by a spotlight through fog.
    // The dragon, stone plinth and gallery floor use MATERIAL_PBR |
    // MATERIAL_PBR_DRAGONFOG_SCENE; an additive full-screen quad uses
    // MATERIAL_TRANSPARENT | MATERIAL_ADDITIVE | MATERIAL_PBR_DRAGONFOG_FOG.
    // The dragon's signed-distance volume is bound to scene-set binding 1
    // (uCloudVolume) through FrameOutput::volumeAuxTextureId (cloud disabled).
    // Field mapping for MATERIAL_PBR_DRAGONFOG_SCENE (mesh draws):
    //   textureId    = optional dragon albedo/crease texture (0 = white;
    //                  procedural patina is always applied)
    //   specular     = mesh kind: 0 dragon, 1 gallery floor, 2 plinth
    //   roughness    = dragon material preset: 0 gilded bronze, 1 porcelain,
    //                  2 jade
    //   metallic     = effective view: 0 final, 1 single scattering only,
    //                  2 fog off
    //   transmission = fog density scale (matches the fog pass)
    // Field mapping for MATERIAL_PBR_DRAGONFOG_FOG (full-screen additive quad):
    //   specular     = effective view: 0 final, 1 single scattering only,
    //                  2 fog off
    //   roughness    = fog density scale (e.g. 1.0)
    //   emissive     = Henyey-Greenstein anisotropy g (-0.9 .. 0.9)
    //   transmission = primary ray-march sample count (24 .. 96)
    // The spotlight position is FrameOutput::lightPosition, its colour is
    // lightColor, and its radiant intensity is carried in cloudMistStrength
    // (scene.pbrFog.z) so the sky pass gets no extra sun glow.
    MATERIAL_PBR_DRAGONFOG_SCENE = 1u << 19,
    MATERIAL_PBR_DRAGONFOG_FOG = 1u << 20,
};

// Interleaved vertex, matching the scene pipeline in engine/src/Renderer.cpp.
//   location 0: position
//   location 1: normal
//   location 2: color (multiplied with the material base color)
//   location 3: uv
struct Vertex {
    float position[3] = {0.0f, 0.0f, 0.0f};
    float normal[3] = {0.0f, 0.0f, 1.0f};
    float color[3] = {1.0f, 1.0f, 1.0f};
    float uv[2] = {0.0f, 0.0f};
};

// Windows virtual-key codes are used directly (e.g. 'W', VK_SPACE, VK_F5).
struct Input {
    float mouseX = 0.0f;
    float mouseY = 0.0f;
    float scrollDelta = 0.0f;
    uint8_t keys[256] = {};        // held down this frame
    uint8_t keyPressed[256] = {};  // transitioned to down this frame
    uint8_t mouseButtons[8] = {};  // 0 = left, 1 = right, 2 = middle, 3/4 = X1/X2
};

struct FrameInfo {
    float deltaTime = 0.0f;  // seconds, clamped to avoid huge steps
    float totalTime = 0.0f;  // seconds since engine start
    uint32_t width = 0;
    uint32_t height = 0;
    Input input;
};

// One draw call. All pointers are only valid for the duration of fwAppFrame();
// the engine copies the data immediately.
struct MeshDraw {
    const Vertex* vertices = nullptr;
    uint32_t vertexCount = 0;
    const uint32_t* indices = nullptr;
    uint32_t indexCount = 0;
    float model[16] = {};  // column-major
    uint32_t textureId = 0;  // 0 = built-in white texture
    uint32_t materialFlags = 0;
    float baseColor[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    float specular = 0.2f;
    float emissive = 1.0f;
    float roughness = 0.35f;
    // Multiplier on the packed metallic channel for MATERIAL_PBR (set 1.0 to
    // use the texture value as-is). Ignored by the legacy shading path.
    float metallic = 0.0f;
    // --- ABI v7: PBR transmission / BTDF parameters -------------------------
    // Used by MATERIAL_PBR_TRANSMISSIVE. For that material:
    //   baseColor.rgb = volume attenuation color (at attenuationDistance)
    //   texture RGB   = surface albedo (sRGB), texture A = thickness map
    //   roughness     = scalar roughness (texture alpha is the thickness map)
    //   transmission  = global transmission multiplier (0 = opaque BRDF only)
    float transmission = 1.0f;
    float ior = 1.5f;
    float thicknessScale = 1.0f;       // metres at thickness map = 1
    float attenuationDistance = 1.0f;  // metres at attenuationColor
    float dispersion = 0.0f;           // chromatic dispersion strength (0..0.1)
    float transmissionRoughness = 0.0f; // 0 = sharp refraction, 1 = frosted
    // Analytic sun shadow caster. Set radius to 0 to disable.
    float shadowCenter[3] = {0.0f, 0.0f, 0.0f};
    float shadowRadius = 0.0f;
};

// Text label anchored in world space. The engine projects it to the screen.
struct LabelDraw {
    float position[3] = {0.0f, 0.0f, 0.0f};
    float color[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    float sizePx = 20.0f;  // at 800p; scaled with the window height
    const char* text = nullptr;  // UTF-8
};

// Screen-space text. x/y are normalized [0,1] from the top-left corner.
struct OverlayText {
    const char* text = nullptr;  // UTF-8
    float x = 0.0f;
    float y = 0.0f;
    float sizePx = 18.0f;  // at 800p; scaled with the window height
    float color[4] = {1.0f, 1.0f, 1.0f, 1.0f};
};

// Volumetric cloud layer rendered by a full-screen sky pass that replaces the
// regular sky pass. `variant` selects the shader:
//   0 = cloud.frag: WDAS cloud density volume (Beer-Lambert extinction,
//       dual-lobe Henyey-Greenstein phase, sun ray-march, multi-scattering,
//       decoupled in-/out-scattering controls and an internal volumetric
//       emission core that lights the surrounding cloud). Variant 0 field
//       meanings (ABI-compatible reuse of existing fields):
//         coverage             in-scattering coefficient multiplier (σs scale)
//         density              base density multiplier
//         baseAltitude         internal emission (Emission) intensity 0..4
//         topAltitude          emission palette index (0 amber, 1 cyan, 2 violet)
//         wind                 out-scattering / extinction multiplier (σt scale)
//         silver               forward-scattering silver-lining boost
//         steps / lightSteps   primary / sun-shadow march samples
//   1 = rdr2_clouds.frag: procedural RDR2-style clouds (SIGGRAPH 2019) +
//       physically based sky/atmosphere (Hillaire, EGSR 2020):
//       dynamic 2D weather map (FrameOutput::weatherTextureId -> scene-set
//       binding 4, RGBA8 coverage / cloud type / wetness / shear), Perlin-
//       Worley shape volume (skyTextureId, RGBA V4D1), Worley detail volume
//       (FrameOutput::volumeAuxTextureId, RGBA V4D1), curved altitude shell,
//       checkerboard planet ground, static atmosphere LUT atlas
//       (CloudSettings::atmosphereLutTextureId -> scene-set binding 3), and a
//       dynamic Sky-View LUT rendered each frame by sky_view_lut.frag into
//       scene-set binding 2. Variant 1 field meanings:
//         coverage    global coverage scale (1.0 = weather map as authored)
//         density     extinction multiplier
//         baseAltitude / topAltitude  cloud layer shell altitudes (m)
//         wind        wind / evolution speed multiplier
//         noiseScale  weather map world scale (tiles per metre, e.g. 1/9000)
//         detail      high-frequency erosion strength (e.g. 0.22)
//         silver      forward-scattering silver-lining boost
//         steps / lightSteps  primary / sun-shadow march sample counts
//         atmosphereLutTextureId  RGBA16F "H2D1" transmittance + multiscatter LUT
struct CloudSettings {
    uint32_t enabled = 0;
    float coverage = 0.55f;       // v0: in-scatter σs multiplier; v1: coverage scale
    float density = 1.0f;         // density / extinction multiplier
    float baseAltitude = 1100.0f; // v0: internal emission intensity; v1: shell base (m)
    float topAltitude = 4000.0f;  // v0: emission palette (0..2); v1: shell top (m)
    float wind = 1.0f;            // v0: out-scatter σt multiplier; v1: wind speed
    float noiseScale = 1.0f / 18000.0f; // variant 1: weather map world scale
    float detail = 0.35f;         // variant 1: erosion strength
    float silver = 1.0f;          // forward-scattering silver-lining boost
    float steps = 36.0f;          // primary ray-march samples (clamped in shader)
    float lightSteps = 5.0f;      // sun-shadow ray-march samples
    // Kept in the former 20-byte padding slot so the struct layout stays
    // ABI v4 compatible (offset/size of variant/halfRes unchanged).
    float padding[4] = {};
    // variant 1: optional RGBA16F "H2D1" static atmosphere LUT atlas
    // (transmittance + multiple scattering, bound to scene-set binding 3).
    uint32_t atmosphereLutTextureId = 0;
    uint32_t variant = 0;         // 0 = cloud.frag (WDAS), 1 = rdr2_clouds.frag, 2 = rdr2_clouds_v2 temporal pipeline
    // variant 1 only: when 1, the cloud pass renders into a half-resolution
    // RGBA16F offscreen target and cloud_composite.frag performs a full-res
    // depth-aware (alpha = distance key) bilateral upsample. Falls back to the
    // full-res rdr2_clouds.frag pipeline when the offscreen target or the
    // composite pipeline is unavailable.
    uint32_t halfRes = 0;

    // --- ABI v6: RDR2-style clouds v2 (variant 2) --------------------------
    // Variant 2 always renders the cloud pass at half resolution into an
    // RGBA16F raw target, resolves it through a per-frame-slot temporal
    // reprojection/accumulation pass (history is two frames old, matching the
    // engine's two-frame-in-flight slots), and composites it full-res with the
    // same depth-aware Catmull-Rom filter as v1. Set temporalEnabled = 0 to
    // bypass history accumulation (the temporal pass then passes the current
    // frame through unchanged).
    uint32_t temporalEnabled = 1;
    // Non-zero for one frame asks the renderer to invalidate both temporal
    // history slots (teleport, preset switch, scene reset, ...).
    uint32_t historyReset = 0;
    // Weight of the new sample when blending with reprojected history.
    // Clamped by the engine to [0.01, 1.0]; 1.0 is equivalent to no history.
    float temporalBlend = 0.12f;
    // Debug visualisation rendered by the v2 temporal/composite passes:
    //   0 = off, 1 = history accept/reject mask, 2 = signed distance key.
    uint32_t debugView = 0;
};

struct FrameOutput {
    float clearColor[4] = {0.01f, 0.012f, 0.02f, 1.0f};
    float viewProj[16] = {};  // column-major
    float cameraPosition[3] = {0.0f, 0.0f, 0.0f};
    float time = 0.0f;
    float lightPosition[3] = {0.0f, 0.0f, 0.0f};
    float lightIntensity = 1.0f;
    float lightColor[3] = {1.0f, 0.96f, 0.9f};
    float exposure = 1.0f;
    float ambientColor[3] = {0.012f, 0.017f, 0.03f};
    float padding0 = 0.0f;
    uint32_t skyTextureId = 0;
    // Optional second 3D volume bound to scene-set binding 1 (uCloudVolume).
    // Binds whenever a valid texture id is supplied, even with clouds disabled
    // (e.g. dragon_fog's signed-distance dragon volume); when zero, clouds use
    // this or skyTextureId as before (rdr2_clouds Worley detail noise).
    uint32_t volumeAuxTextureId = 0;
    // Optional dynamic 2D weather map (RGBA8, repeat sampler) bound to scene-set
    // binding 4 and sampled by rdr2_clouds.frag. Create ids with
    // EngineApi::createDynamicTexture2D and refresh them with
    // EngineApi::updateDynamicTexture2D (the upload is deferred to the frame
    // command buffer). 0 falls back to the white texture.
    uint32_t weatherTextureId = 0;

    // Optional volumetric cloud sky (cloud.frag / rdr2_clouds.frag).
    CloudSettings cloud;

    // --- ABI v4: PBR environment + cloud-mist integration ---
    // Hemispheric ambient for MATERIAL_PBR: sky irradiance for up-facing
    // normals and bounce irradiance (e.g. a cloud sea) for down-facing ones.
    // Linear HDR values; tone mapped together with direct light.
    float pbrSkyAmbient[3] = {0.20f, 0.30f, 0.48f};
    float padding2 = 0.0f;
    float pbrGroundAmbient[3] = {0.34f, 0.38f, 0.46f};
    float padding3 = 0.0f;
    // Local cloud-deck mist for MATERIAL_PBR (only when cloud.enabled != 0).
    // cloudMistStrength <= 0 disables it. World-space, meters.
    float cloudMistHeight = 0.0f;     // Y of the cloud deck surface
    float cloudMistThickness = 1.0f;  // vertical transition thickness
    float cloudMistStrength = 0.0f;   // 0..1 fog density scale
    float cloudMistPad = 0.0f;
    // Multiplicative colour tint for the sky texture pass (sky.frag), e.g. a
    // warm dusk grade. Default white leaves existing scenes unchanged.
    float skyTint[3] = {1.0f, 1.0f, 1.0f};
    float skyTintPad = 0.0f;

    // Optional planetary ring shadow (Saturn). Set strength to 0 to disable.
    float ringCenter[3] = {0.0f, 0.0f, 0.0f};
    float ringInnerRadius = 0.0f;
    float ringNormal[3] = {0.0f, 1.0f, 0.0f};
    float ringOuterRadius = 0.0f;
    float ringShadowStrength = 0.0f;
    float padding1[3] = {0.0f, 0.0f, 0.0f};

    uint32_t meshCount = 0;
    MeshDraw meshes[FW_MAX_MESHES_PER_FRAME];

    uint32_t labelCount = 0;
    LabelDraw labels[FW_MAX_LABELS_PER_FRAME];

    uint32_t overlayCount = 0;
    OverlayText overlays[FW_MAX_OVERLAYS_PER_FRAME];
};

// Services provided by the engine to the app DLL.
struct EngineApi {
    uint32_t abiVersion = FW_APP_ABI_VERSION;
    void* user = nullptr;
    void (*logMessage)(void* user, LogLevel level, const char* message) = nullptr;
    void (*setWindowTitle)(void* user, const char* title) = nullptr;
    const char* (*getGpuName)(void* user) = nullptr;
    const char* (*getAssetDirectory)(void* user) = nullptr;
    // Loads (and caches) an image. relativePath is resolved against the asset
    // directory. Returns a stable texture id, or FW_INVALID_TEXTURE on failure.
    uint32_t (*loadTexture)(void* user, const char* relativePath, uint32_t flags) = nullptr;
    // Binds auxTextureId to set 1 binding 1 of baseTextureId's descriptor set
    // (used by MATERIAL_PBR for the packed normal/metallic map). Returns
    // baseTextureId, or 0 on failure.
    uint32_t (*attachAuxTexture)(void* user, uint32_t baseTextureId, uint32_t auxTextureId) = nullptr;
    // Dynamic 2D texture services (ABI v5). createDynamicTexture2D allocates a
    // width x height RGBA8_UNORM texture with a repeat sampler and optionally
    // queues initialRgbaPixels (width*height*4 bytes) for upload. Returns the
    // stable texture id, or 0 on failure. updateDynamicTexture2D queues a full
    // surface update; the pixels are copied immediately into a staging buffer
    // and uploaded in the next rendered frame's command buffer.
    uint32_t (*createDynamicTexture2D)(void* user, uint32_t width, uint32_t height,
                                       const void* initialRgbaPixels) = nullptr;
    void (*updateDynamicTexture2D)(void* user, uint32_t textureId, const void* rgbaPixels) = nullptr;
};

struct AppInfo {
    const char* name = nullptr;
    uint32_t abiVersion = FW_APP_ABI_VERSION;
};

// Optional entry points for a project compiled directly into an executable.
// The runner uses the same table when it loads a scene project DLL.
struct AppEntryPoints {
    const AppInfo* (*getInfo)() = nullptr;
    bool (*init)(const EngineApi* api, void** outState) = nullptr;
    void (*frame)(void* state, const FrameInfo* info, FrameOutput* out) = nullptr;
    void (*shutdown)(void* state) = nullptr;
};

}  // namespace fw

// Entry points exported by the app DLL:
//
//   const fw::AppInfo* fwAppInfo();
//   bool fwAppInit(const fw::EngineApi* api, void** outState);
//   void fwAppFrame(void* state, const fw::FrameInfo* info, fw::FrameOutput* out);
//   void fwAppShutdown(void* state);
#if defined(_WIN32)
#define FW_APP_EXPORT extern "C" __declspec(dllexport)
#else
#define FW_APP_EXPORT extern "C" __attribute__((visibility("default")))
#endif
