#!/usr/bin/env python3
"""Generate static physically-based atmosphere LUTs for the rdr2_clouds scene.

Implements the Earth atmosphere model and lookup tables from
"A Scalable and Production Ready Sky and Atmosphere Rendering Technique"
(S. Hillaire, EGSR 2020 / Computer Graphics Forum 39(4)):

  * Medium (Table 1, radii 6360/6460 km, exponential/tent density profiles):
      Rayleigh scattering (5.802, 13.558, 33.1)e-6 1/m, scale height 8 km
      Mie scattering 3.996e-6 1/m + absorption 4.40e-6 1/m, scale height 1.2 km
      Ozone absorption (0.650, 1.881, 0.085)e-6 1/m,
          density max(0, 1 - |h - 25 km| / 15 km)
  * Transmittance LUT 256x64 (Bruneton 2017 parameterisation, 64-step offline
    march for extra accuracy; the paper uses 40 real-time steps).
  * Multiple-scattering LUT 32x32 storing Psi_ms (Eqs. 5-10, 64 uniform
    sphere directions, 2nd-order isotropic scattering with infinite geometric
    bounce series F_ms = 1 / (1 - f_ms)).

Both tables are packed into a single RGBA16F atlas `assets/rdr2_clouds/atmosphere_lut.h2d`
(512x64):

    transmittance LUT : x in [0, 256),  y in [0, 64)
    multiscatter LUT  : x in [256, 288), y in [0, 32)

File format H2D1: 4-byte magic "H2D1", uint32 width, uint32 height, then tightly
packed RGBA float16 rows (row 0 = v = 0), little-endian.

Requires NumPy:  python tools/generate_atmosphere_luts.py [--preview out.png]
"""
from __future__ import annotations

import argparse
import struct
import time
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "assets" / "rdr2_clouds"

ATLAS_W, ATLAS_H = 512, 64
TRANS_W, TRANS_H = 256, 64
MS_W, MS_H = 32, 32
MS_X = 256

# Atmosphere constants (kilometres / inverse kilometres) from Table 1.
RG = 6360.0
RT = 6460.0
H_R = 8.0
H_M = 1.2
BETA_R = np.array([0.005802, 0.013558, 0.033100], dtype=np.float64)
BETA_MS = 0.003996
BETA_MA = 0.00440
BETA_ME = BETA_MS + BETA_MA
BETA_O = np.array([0.000650, 0.001881, 0.000085], dtype=np.float64)
GROUND_ALBEDO = 0.3

PI = np.pi
H_GEO = np.sqrt(RT * RT - RG * RG)


def medium_sigma(alt):
    """Return (sigma_s RGB, sigma_t RGB) arrays for altitudes in km."""
    alt = np.asarray(alt, dtype=np.float64)
    d_r = np.exp(-alt / H_R)
    d_m = np.exp(-alt / H_M)
    d_o = np.clip(1.0 - np.abs(alt - 25.0) / 15.0, 0.0, 1.0)
    sig_s = d_r[..., None] * BETA_R + (d_m[..., None] * BETA_MS)
    sig_t = (d_r[..., None] * BETA_R + d_m[..., None] * BETA_ME + d_o[..., None] * BETA_O)
    return sig_s, sig_t


def ray_top_distance(r, mu):
    """Distance from radius r along cos-zenith mu to the top of atmosphere."""
    disc = r * r * (mu * mu - 1.0) + RT * RT
    return -r * mu + np.sqrt(np.maximum(disc, 0.0))


def ground_blocked(r, mu):
    """True when a ray at radius r, cos-zenith mu hits the planet first."""
    rr = np.maximum(r - RG, 0.0) * (r + RG)  # r^2 - RG^2 without cancellation
    disc = r * r * mu * mu - rr
    return (mu < 0.0) & (disc >= 0.0)


def transmittance_forward_uv(r, mu):
    """LutTransmittanceParamsToUv: (r, cos zenith) -> uv in [0,1]^2."""
    rho = np.sqrt(np.maximum((r - RG) * (r + RG), 0.0))
    disc = r * r * (mu * mu - 1.0) + RT * RT
    d = np.maximum(0.0, -r * mu + np.sqrt(np.maximum(disc, 0.0)))
    d_min = RT - r
    d_max = rho + H_GEO
    x_mu = (d - d_min) / np.maximum(d_max - d_min, 1.0e-9)
    x_r = rho / H_GEO
    return np.stack([x_mu, x_r], axis=-1)


def transmittance_inverse_uv(x_mu, x_r):
    """UvToLutTransmittanceParams: uv -> (radius r, cos zenith mu)."""
    rho = H_GEO * x_r
    r = np.sqrt(rho * rho + RG * RG)
    d_min = RT - r
    d_max = rho + H_GEO
    d = d_min + x_mu * (d_max - d_min)
    mu = np.where(d > 1.0e-9, (H_GEO * H_GEO - rho * rho - d * d) / (2.0 * r * np.maximum(d, 1.0e-9)), 1.0)
    return r, np.clip(mu, -1.0, 1.0)


def bilinear_lut(lut, u, v):
    """Texture-style bilinear lookup in a (H, W, 3) LUT with clamped borders.

    u, v are in parameter space [0,1], where texel centers sit at (i+0.5)/W.
    """
    h, w = lut.shape[0], lut.shape[1]
    u = np.clip(u, 0.5 / w, 1.0 - 0.5 / w)
    v = np.clip(v, 0.5 / h, 1.0 - 0.5 / h)
    x = u * w - 0.5
    y = v * h - 0.5
    x0 = np.clip(np.floor(x).astype(np.int32), 0, w - 1)
    y0 = np.clip(np.floor(y).astype(np.int32), 0, h - 1)
    x1 = np.clip(x0 + 1, 0, w - 1)
    y1 = np.clip(y0 + 1, 0, h - 1)
    fx = np.clip(x - x0, 0.0, 1.0)[..., None]
    fy = np.clip(y - y0, 0.0, 1.0)[..., None]
    c00 = lut[y0, x0]
    c10 = lut[y0, x1]
    c01 = lut[y1, x0]
    c11 = lut[y1, x1]
    return (c00 * (1.0 - fx) + c10 * fx) * (1.0 - fy) + (c01 * (1.0 - fx) + c11 * fx) * fy


def generate_transmittance_lut(steps=64):
    x_mu, x_r = np.meshgrid((np.arange(TRANS_W) + 0.5) / TRANS_W, (np.arange(TRANS_H) + 0.5) / TRANS_H,
                            indexing="xy")
    # meshgrid(indexing='xy') yields arrays shaped (TRANS_H, TRANS_W): rows = v.
    r, mu = transmittance_inverse_uv(x_mu, x_r)
    t_top = ray_top_distance(r, mu)
    blocked = ground_blocked(r, mu)

    # Integrate optical depth along the ray to the atmosphere top. A quadratic
    # distance distribution concentrates samples near the dense lower layers.
    t_end = np.maximum(t_top, 0.0)
    u_edges = (np.arange(steps + 1, dtype=np.float64) / steps)
    # Blend uniform and quadratic sampling: quadratic near the start handles
    # the 1.2 km Mie scale height, while uniform spacing keeps long grazing
    # paths sampled through the bulk of the atmosphere.
    s_edges = 0.65 * u_edges * u_edges + 0.35 * u_edges
    t_edges = t_end[..., None] * s_edges
    t_mid = 0.5 * (t_edges[..., :-1] + t_edges[..., 1:])
    dt = t_edges[..., 1:] - t_edges[..., :-1]

    # radius along ray: sqrt(r^2 + 2 r mu t + t^2)
    r2 = r * r
    rad = np.sqrt(np.maximum(r2[..., None] + 2.0 * r[..., None] * mu[..., None] * t_mid +
                             t_mid * t_mid, 0.0))
    alt = np.maximum(rad - RG, 0.0)
    _, sig_t = medium_sigma(alt)
    tau = np.sum(sig_t * dt[..., None], axis=-2)
    trans = np.exp(-tau)
    trans[blocked] = 0.0
    return trans.astype(np.float64)


def fibonacci_sphere(count):
    idx = np.arange(count, dtype=np.float64) + 0.5
    z = 1.0 - 2.0 * idx / count
    rr = np.sqrt(np.maximum(1.0 - z * z, 0.0))
    golden = PI * (3.0 - np.sqrt(5.0))
    phi = golden * idx
    # Local frame: +Y is up.
    return np.stack([rr * np.cos(phi), z, rr * np.sin(phi)], axis=-1)


def generate_multiscatter_lut(trans_lut, steps=24, sphere_samples=64):
    u_col, v_row = np.meshgrid((np.arange(MS_W) + 0.5) / MS_W, (np.arange(MS_H) + 0.5) / MS_H,
                               indexing="xy")
    sun_cos = np.clip(2.0 * u_col - 1.0, -1.0, 1.0)  # (H, W)
    h = v_row * (RT - RG)
    r = RG + h

    m = MS_H * MS_W
    sun_cos = sun_cos.reshape(m)
    sun_theta = np.arccos(sun_cos)
    sun_dir = np.stack([np.sin(sun_theta), sun_cos, np.zeros_like(sun_cos)], axis=-1)  # (M,3)
    r = r.reshape(m)
    h = h.reshape(m)
    dirs = fibonacci_sphere(sphere_samples)  # (D,3)

    # Ray origins P = (0, r, 0); ray dirs from the fixed sphere quadrature.
    rd = dirs[None, :, :]  # (1,D,3)
    r_md = r[:, None]  # (M,1)
    b = r_md * rd[..., 1]  # (M,D) = P . dir
    rr = np.maximum(r_md - RG, 0.0) * (r_md + RG)  # r^2 - RG^2

    disc_top = b * b + (RT * RT - r_md * r_md)
    t_top = -b + np.sqrt(np.maximum(disc_top, 0.0))
    disc_g = b * b - rr
    hits_g = (disc_g >= 0.0) & (b < 0.0)
    t_g = np.where(hits_g, -b - np.sqrt(np.maximum(disc_g, 0.0)), np.inf)
    hits_g &= (t_g > 0.0) & (t_g < t_top)
    t_end = np.where(hits_g, t_g, t_top)
    t_end = np.maximum(t_end, 0.0)  # (M,D)

    # Midpoint quadrature in distance, more samples near the origin.
    u_edges = np.arange(steps + 1, dtype=np.float64) / steps
    s_edges = 0.7 * u_edges * u_edges + 0.3 * u_edges
    t_edges = t_end[..., None] * s_edges[None, None, :]
    t_mid = 0.5 * (t_edges[..., :-1] + t_edges[..., 1:])
    dt = t_edges[..., 1:] - t_edges[..., :-1]

    # Positions P + dir * t for each (M, D, N, 3).
    dx = rd[0, :, 0][None, :, None]
    dy = rd[0, :, 1][None, :, None]
    dz = rd[0, :, 2][None, :, None]
    px = dx * t_mid
    py = r_md[..., None] + dy * t_mid
    pz = dz * t_mid
    rad2 = px * px + py * py + pz * pz
    rad = np.sqrt(np.maximum(rad2, 1.0e-12))
    alt = np.maximum(rad - RG, 0.0)

    sig_s, sig_t = medium_sigma(alt)  # (M,D,N,3)
    step_t = np.exp(-sig_t * dt[..., None])
    # Energy-conserving integration of a constant source over the step.
    integrate = (1.0 - step_t) / np.maximum(sig_t, 1.0e-12)

    # Sun transmittance at sample points via the transmittance LUT.
    up_x = px / rad
    up_y = py / rad
    up_z = pz / rad
    mu_s = up_x * sun_dir[:, None, None, 0] + up_y * sun_dir[:, None, None, 1] + up_z * sun_dir[:, None, None, 2]
    rr_m = np.maximum(alt, 0.0) * (2.0 * RG + np.maximum(alt, 0.0))
    disc_sun = (rad * mu_s) ** 2 - rr_m
    shadowed = (mu_s < 0.0) & (disc_sun >= 0.0)
    san_u = transmittance_forward_uv(rad, np.clip(mu_s, -1.0, 1.0))
    t_sun = bilinear_lut(trans_lut, san_u[..., 0], san_u[..., 1])
    t_sun = np.where(shadowed[..., None], 0.0, t_sun)

    # Accumulate single-scattering with isotropic phase (Eq. 6) and the
    # scattered energy fraction L_f (Eq. 8).
    t_view = np.ones((m, sphere_samples, 3), dtype=np.float64)
    l_scat = np.zeros((m, sphere_samples, 3), dtype=np.float64)
    l_f = np.zeros((m, sphere_samples, 3), dtype=np.float64)
    iso = 1.0 / (4.0 * PI)
    for j in range(steps):
        st = step_t[..., j, :]  # (M,D,3)
        integ = integrate[..., j, :]
        src = sig_s[..., j, :] * iso * t_sun[..., j, :]  # 1/(km sr)
        l_scat += t_view * src * integ
        l_f += t_view * sig_s[..., j, :] * integ
        t_view *= st

    # Ground reflection: diffuse albedo, sun visibility evaluated at the hit.
    if np.any(hits_g):
        tg = np.where(hits_g, t_end, 0.0)
        gx = dx[..., 0] * tg
        gy = r_md + dy[..., 0] * tg
        gz = dz[..., 0] * tg
        gr = np.sqrt(np.maximum(gx * gx + gy * gy + gz * gz, 1.0e-12))
        gnx, gny, gnz = gx / gr, gy / gr, gz / gr
        g_mu = gnx * sun_dir[:, None, 0] + gny * sun_dir[:, None, 1] + gnz * sun_dir[:, None, 2]
        g_mu_pos = np.clip(g_mu, 0.0, 1.0)
        g_u = transmittance_forward_uv(np.full_like(gr, RG), np.clip(g_mu_pos, 0.0, 1.0))
        g_t_sun = bilinear_lut(trans_lut, g_u[..., 0], g_u[..., 1])
        g_rad = (GROUND_ALBEDO / PI) * g_t_sun * np.where(hits_g, g_mu_pos, 0.0)[..., None]
        l_scat += np.where(hits_g[..., None], t_view * g_rad, 0.0)

    l2nd = np.mean(l_scat, axis=1)  # (M,3), 1/sr
    f_ms = np.mean(l_f, axis=1)  # (M,3)
    f_ms = np.clip(f_ms, 0.0, 0.98)
    psi_ms = l2nd / (1.0 - f_ms)
    return psi_ms.reshape(MS_H, MS_W, 3)


def write_h2d(path: Path, rgba: np.ndarray) -> None:
    h, w, channels = rgba.shape
    assert channels == 4
    data = np.clip(rgba, 0.0, 60000.0).astype("<f2")
    with open(path, "wb") as fp:
        fp.write(b"H2D1")
        fp.write(struct.pack("<II", w, h))
        fp.write(data.tobytes())


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--preview", type=str, default="", help="optional PNG preview path")
    parser.add_argument("--sphere-samples", type=int, default=64)
    parser.add_argument("--ms-steps", type=int, default=24)
    args = parser.parse_args()

    start = time.time()
    print("transmittance LUT 256x64 ...", flush=True)
    trans = generate_transmittance_lut(steps=64)
    print(f"  T range [{trans.min():.4f}, {trans.max():.4f}]  ({time.time() - start:.1f}s)", flush=True)

    print(f"multiple-scattering LUT 32x32 ({args.sphere_samples} dirs, {args.ms_steps} steps) ...",
          flush=True)
    psi = generate_multiscatter_lut(trans, steps=args.ms_steps, sphere_samples=args.sphere_samples)
    print(f"  Psi max {psi.max():.5f}, mean {psi.mean():.5f}  ({time.time() - start:.1f}s)", flush=True)

    atlas = np.zeros((ATLAS_H, ATLAS_W, 4), dtype=np.float64)
    atlas[0:TRANS_H, 0:TRANS_W, :3] = trans
    atlas[0:TRANS_H, 0:TRANS_W, 3] = 1.0
    atlas[0:MS_H, MS_X:MS_X + MS_W, :3] = psi
    atlas[0:MS_H, MS_X:MS_X + MS_W, 3] = 1.0

    OUT.mkdir(parents=True, exist_ok=True)
    out_path = OUT / "atmosphere_lut.h2d"
    write_h2d(out_path, atlas)
    print(f"wrote {out_path} ({out_path.stat().st_size / 1024.0:.1f} KiB) in {time.time() - start:.1f}s")

    if args.preview:
        try:
            from PIL import Image
        except ImportError:
            print("Pillow not available; skipping preview")
            return
        # Simple tonemapped preview: transmittance LUT and scaled multiple-scattering LUT.
        prev = np.zeros((TRANS_H, TRANS_W + MS_W, 3), dtype=np.float32)
        prev[:, :TRANS_W] = trans.astype(np.float32)
        prev[:MS_H, TRANS_W:] = np.clip((psi.astype(np.float32) * 20.0), 0.0, 1.0)
        Image.fromarray((np.clip(prev, 0, 1) * 255.0 + 0.5).astype(np.uint8)).save(args.preview)
        print(f"preview saved: {args.preview}")


if __name__ == "__main__":
    main()
