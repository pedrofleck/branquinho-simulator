"""
Raise the dam road along Lagoa do Vale in data/vale_processed.png so it sits
flush with Ponte #11's deck, with smooth longitudinal and lateral transitions
and zero elevation change on water pixels.

Pure numpy + Pillow (no scipy required).
"""

import argparse
import os
import shutil
import numpy as np
from PIL import Image, ImageDraw

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
HM_PATH = os.path.join(ROOT, "data", "vale_processed.png")
BACKUP_PATH = os.path.join(ROOT, "data", "vale_processed.pre_dam_lift.png")
SP0_PATH = os.path.join(ROOT, "data", "terrain", "splatmap_0.png")
SP1_PATH = os.path.join(ROOT, "data", "terrain", "splatmap_1.png")

WORLD_W = 1930.0
WORLD_H = 1703.0
WORLD_X_MIN = -965.0
WORLD_Z_MIN = -851.5
ELEV_MIN = 33.0
ELEV_SPAN = 104.043

BRIDGE_X = -135.61
BRIDGE_Z = 194.85
BRIDGE_OLD_Y_OFFSET = 0.37
BRIDGE_OLD_TERRAIN_Y = 45.4704  # baseline reference
BRIDGE_ORIGIN_WORLD_Y = 45.8404  # 45.4704 + 0.37

# Dam road centerline polyline (world X, Z)
DAM_POLYLINE = [
    (-152.0, 180.0),
    (-135.61, 194.85),
    (-10.0, 279.0),
    (10.0, 286.5),
    (35.0, 286.0),
    (60.0, 282.5),
    (95.0, 281.5),
]


def smoothstep(t: np.ndarray) -> np.ndarray:
    t = np.clip(t, 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


def edt_1d_parabola(f: np.ndarray) -> np.ndarray:
    """Felzenszwalb & Huttenlocher 1D squared Euclidean distance transform."""
    n = len(f)
    d = np.empty(n, dtype=np.float64)
    v = np.zeros(n, dtype=np.int32)
    z = np.empty(n + 1, dtype=np.float64)
    k = 0
    v[0] = 0
    z[0] = -1e18
    z[1] = 1e18
    for q in range(1, n):
        while True:
            r = v[k]
            s = ((f[q] + q * q) - (f[r] + r * r)) / (2.0 * q - 2.0 * r)
            if s <= z[k]:
                k -= 1
            else:
                break
        k += 1
        v[k] = q
        z[k] = s
        z[k + 1] = 1e18
    k = 0
    for q in range(n):
        while z[k + 1] < q:
            k += 1
        r = v[k]
        d[q] = (q - r) * (q - r) + f[r]
    return d


def edt_exact(mask: np.ndarray) -> np.ndarray:
    """Exact 2D Euclidean distance (in pixels) to True cells of `mask`."""
    h, w = mask.shape
    inf = 1e12
    f = np.where(mask, 0.0, inf)
    # Transform columns
    g = np.empty_like(f)
    for x in range(w):
        g[:, x] = edt_1d_parabola(f[:, x])
    # Transform rows
    out = np.empty_like(f)
    for y in range(h):
        out[y, :] = edt_1d_parabola(g[y, :])
    return np.sqrt(np.maximum(out, 0.0))


def dist_to_polyline(wx: np.ndarray, wz: np.ndarray, pts: list) -> np.ndarray:
    min_d2 = np.full(wx.shape, 1e18, dtype=np.float64)
    for i in range(len(pts) - 1):
        ax, az = pts[i]
        bx, bz = pts[i + 1]
        dx = bx - ax
        dz = bz - az
        len2 = dx * dx + dz * dz
        t = ((wx - ax) * dx + (wz - az) * dz) / len2
        t = np.clip(t, 0.0, 1.0)
        px = ax + t * dx
        pz = az + t * dz
        d2 = (wx - px) ** 2 + (wz - pz) ** 2
        min_d2 = np.minimum(min_d2, d2)
    return np.sqrt(min_d2)


def blur_5tap(arr: np.ndarray, passes: int = 1) -> np.ndarray:
    """Separable 5-tap [1, 4, 6, 4, 1] / 16 Gaussian-like smoothing."""
    out = arr.astype(np.float64, copy=True)
    for _ in range(passes):
        p = np.pad(out, ((0, 0), (2, 2)), mode="edge")
        out = (p[:, :-4] + 4.0 * p[:, 1:-3] + 6.0 * p[:, 2:-2] + 4.0 * p[:, 3:-1] + p[:, 4:]) / 16.0
        p = np.pad(out, ((2, 2), (0, 0)), mode="edge")
        out = (p[:-4, :] + 4.0 * p[1:-3, :] + 6.0 * p[2:-2, :] + 4.0 * p[3:-1, :] + p[4:, :]) / 16.0
    return out


def bilinear_height(hm_meters: np.ndarray, wx: float, wz: float) -> float:
    h, w = hm_meters.shape
    fx = (wx - WORLD_X_MIN) / WORLD_W * (w - 1)
    fz = (wz - WORLD_Z_MIN) / WORLD_H * (h - 1)
    x0 = int(np.floor(fx))
    z0 = int(np.floor(fz))
    tx = fx - x0
    tz = fz - z0
    x1 = min(x0 + 1, w - 1)
    z1 = min(z0 + 1, h - 1)
    h00 = hm_meters[z0, x0]
    h10 = hm_meters[z0, x1]
    h01 = hm_meters[z1, x0]
    h11 = hm_meters[z1, x1]
    return float((1.0 - tz) * ((1.0 - tx) * h00 + tx * h10) + tz * ((1.0 - tx) * h01 + tx * h11))


def main():
    parser = argparse.ArgumentParser(description="Raise dam road heightmap to match Ponte #11.")
    parser.add_argument("--target-y", type=float, default=47.32, help="Target road elevation in meters (default: 47.32)")
    parser.add_argument("--restore", action="store_true", help="Restore data/vale_processed.png from backup")
    parser.add_argument("--preview", type=str, default=None, help="Optional path to save diagnostic preview PNG")
    args = parser.parse_args()

    if args.restore:
        if not os.path.exists(BACKUP_PATH):
            raise FileNotFoundError(f"Backup not found: {BACKUP_PATH}")
        shutil.copy2(BACKUP_PATH, HM_PATH)
        print(f"Restored {HM_PATH} from {BACKUP_PATH}")
        return

    if not os.path.exists(BACKUP_PATH):
        shutil.copy2(HM_PATH, BACKUP_PATH)
        print(f"Created backup: {BACKUP_PATH}")

    hm_raw = np.array(Image.open(BACKUP_PATH), dtype=np.float64)
    h_hm, w_hm = hm_raw.shape
    hm_m = ELEV_MIN + (hm_raw / 65535.0) * ELEV_SPAN

    sp0 = np.array(Image.open(SP0_PATH))
    sp1 = np.array(Image.open(SP1_PATH))
    h_sp, w_sp = sp0.shape[:2]

    # Local ROI: X in [-185, 115], Z in [150, 325]
    x0 = max(0, int(np.floor((-185.0 - WORLD_X_MIN) / WORLD_W * (w_hm - 1))))
    x1 = min(w_hm, int(np.ceil((115.0 - WORLD_X_MIN) / WORLD_W * (w_hm - 1))) + 1)
    z0 = max(0, int(np.floor((150.0 - WORLD_Z_MIN) / WORLD_H * (h_hm - 1))))
    z1 = min(h_hm, int(np.ceil((325.0 - WORLD_Z_MIN) / WORLD_H * (h_hm - 1))) + 1)

    xs_px = np.arange(x0, x1)
    zs_px = np.arange(z0, z1)
    wx_1d = WORLD_X_MIN + xs_px / (w_hm - 1) * WORLD_W
    wz_1d = WORLD_Z_MIN + zs_px / (h_hm - 1) * WORLD_H
    wx_grid, wz_grid = np.meshgrid(wx_1d, wz_1d)

    xs_sp = np.clip(np.round(xs_px / (w_hm - 1) * (w_sp - 1)).astype(int), 0, w_sp - 1)
    zs_sp = np.clip(np.round(zs_px / (h_hm - 1) * (h_sp - 1)).astype(int), 0, h_sp - 1)
    sp0_roi = sp0[np.ix_(zs_sp, xs_sp)]
    sp1_roi = sp1[np.ix_(zs_sp, xs_sp)]

    asph = sp0_roi[:, :, 0] >= 115
    water = sp1_roi[:, :, 2] >= 80

    dist_poly = dist_to_polyline(wx_grid, wz_grid, DAM_POLYLINE)
    asph_dam = asph & (dist_poly <= 12.0)

    dist_road = edt_exact(asph_dam)
    dist_water = edt_exact(water)

    # Lateral embankment weight
    w_bank = 1.0 - smoothstep((dist_road - 1.5) / 10.0)
    w_water_guard = smoothstep((dist_water - 1.5) / 4.5)
    w_lat = np.where(
        dist_road <= 1.5,
        np.where(dist_water > 1.5, 1.0, 0.0),
        w_bank * w_water_guard,
    )

    # Longitudinal fade at west and east ends
    w_west = smoothstep((wx_grid - (-158.0)) / 14.0)
    w_east = 1.0 - smoothstep((wx_grid - 60.0) / 30.0)
    w_long = w_west * w_east

    y_old_roi = hm_m[z0:z1, x0:x1]
    target_y = args.target_y

    w = w_lat * w_long
    w = blur_5tap(w, passes=4)
    pin_mask = asph_dam & (wx_grid >= -136.5) & (wx_grid <= 40.0) & (dist_water > 1.5)
    w = np.where(pin_mask, 1.0, w)
    w = blur_5tap(w, passes=2)
    w = np.where(pin_mask, 1.0, w)
    w = np.where(dist_water <= 1.5, 0.0, np.clip(w, 0.0, 1.0))

    delta = w * np.maximum(0.0, target_y - y_old_roi)
    y_new_roi = y_old_roi + delta
    hm_m_new = hm_m.copy()
    hm_m_new[z0:z1, x0:x1] = y_new_roi

    # Quantize back to uint16
    hm_u16 = np.clip(np.round((hm_m_new - ELEV_MIN) / ELEV_SPAN * 65535.0), 0, 65535).astype(np.uint16)
    Image.fromarray(hm_u16, mode="I;16").save(HM_PATH)

    # Verification stats
    old_bridge_y = bilinear_height(hm_m, BRIDGE_X, BRIDGE_Z)
    new_bridge_y = bilinear_height(hm_m_new, BRIDGE_X, BRIDGE_Z)
    # Also compute exact quantized heightmap for final verification
    hm_verify = ELEV_MIN + (hm_u16.astype(np.float64) / 65535.0) * ELEV_SPAN
    new_bridge_y_q = bilinear_height(hm_verify, BRIDGE_X, BRIDGE_Z)
    new_y_offset = BRIDGE_ORIGIN_WORLD_Y - new_bridge_y_q

    water_max_dy = np.max(np.abs(hm_verify[z0:z1, x0:x1][water] - y_old_roi[water]))
    upper_road_mask = asph & (wz_grid < 175.0)
    upper_max_dy = np.max(np.abs(hm_verify[z0:z1, x0:x1][upper_road_mask] - y_old_roi[upper_road_mask])) if np.any(upper_road_mask) else 0.0

    print(f"Saved: {HM_PATH}")
    print(f"Target dam road Y: {target_y:.3f} m (bridge deck at {BRIDGE_ORIGIN_WORLD_Y + 1.50:.4f} m)")
    print(f"Ponte #11 terrain Y: {old_bridge_y:.4f} m -> {new_bridge_y_q:.4f} m")
    print(f"Recommended Ponte #11 y_offset in props.txt: {new_y_offset:.2f} (exact {new_y_offset:.4f})")
    print(f"Water max |dY|: {water_max_dy:.6f} m")
    print(f"Upper NW road (Z < 175) max |dY|: {upper_max_dy:.6f} m")

    print("\nLongitudinal centerline profile (every 10 m in X):")
    prev_y = None
    for wx in range(-155, 96, 10):
        col_idx = int(np.argmin(np.abs(wx_1d - wx)))
        rows = np.where(asph_dam[:, col_idx])[0]
        if len(rows) > 0:
            rmid = int(np.round(rows.mean()))
            yo = y_old_roi[rmid, col_idx]
            yn = hm_verify[z0 + rmid, x0 + col_idx]
            wz_val = wz_1d[rmid]
            grade_str = ""
            if prev_y is not None:
                grade = (yn - prev_y) / 10.0 * 100.0
                grade_str = f"  grade={grade:+5.1f}%"
            prev_y = yn
            print(f"  X={wx:4d}, Z={wz_val:5.1f}: old={yo:6.2f}m -> new={yn:6.2f}m (dY={yn-yo:+5.2f}m){grade_str}")

    if args.preview:
        dy_vis = hm_verify[z0:z1, x0:x1] - y_old_roi
        h_roi, w_roi = dy_vis.shape
        # Colorize: grayscale elevation + green->yellow->red deltaY + blue water + white asphalt outline
        base = np.clip((hm_verify[z0:z1, x0:x1] - 42.0) / 14.0, 0.0, 1.0) * 140.0
        rgb = np.stack([base, base, base], axis=-1)
        # Delta overlay
        dnorm = np.clip(dy_vis / 2.0, 0.0, 1.0)
        mask_d = dy_vis > 0.01
        rgb[mask_d, 0] = np.clip(rgb[mask_d, 0] + 220 * dnorm[mask_d], 0, 255)
        rgb[mask_d, 1] = np.clip(rgb[mask_d, 1] + 180 * (1.0 - 0.4 * dnorm[mask_d]), 0, 255)
        rgb[water] = [30, 110, 220]
        # Asphalt border tint
        rgb[asph_dam, 0] = np.clip(rgb[asph_dam, 0] * 0.6 + 100, 0, 255)
        rgb[asph & ~asph_dam] = [180, 70, 70]

        im = Image.fromarray(rgb.astype(np.uint8))
        draw = ImageDraw.Draw(im)
        bx = int(round((BRIDGE_X - wx_1d[0])))
        bz = int(round((BRIDGE_Z - wz_1d[0])))
        draw.ellipse([(bx - 4, bz - 4), (bx + 4, bz + 4)], fill=(0, 255, 0), outline=(255, 255, 255))
        draw.text((bx + 6, bz - 6), "Ponte#11", fill=(0, 255, 0))
        os.makedirs(os.path.dirname(os.path.abspath(args.preview)), exist_ok=True)
        im.save(args.preview)
        print(f"Saved preview: {args.preview}")


if __name__ == "__main__":
    main()
