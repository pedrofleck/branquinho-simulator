#!/usr/bin/env python3
"""
Generate street-lamp placements along the main asphalt road network
(`splatmap_0.png` R channel) into `data/terrain/lightpoles.txt` with stable IDs
and a verification preview `data/terrain/lightpoles_preview.png`.

Only uses Python stdlib + numpy + Pillow (reusing helpers from normalize_asphalt.py).
"""

from __future__ import annotations

import argparse
import math
import sys
import time
from pathlib import Path
from typing import List, Optional, Tuple

import numpy as np
from PIL import Image, ImageDraw

# Allow importing sibling module tools/normalize_asphalt.py
sys.path.insert(0, str(Path(__file__).resolve().parent))
import normalize_asphalt as na  # noqa: E402

DEFAULT_OUTPUT = Path("data/terrain/lightpoles.txt")
DEFAULT_PREVIEW = Path("data/terrain/lightpoles_preview.png")


def smooth_3x3(arr: np.ndarray) -> np.ndarray:
    p = np.pad(arr, 1, mode="edge")
    return (
        1.0 * p[:-2, :-2] + 2.0 * p[:-2, 1:-1] + 1.0 * p[:-2, 2:]
        + 2.0 * p[1:-1, :-2] + 4.0 * p[1:-1, 1:-1] + 2.0 * p[1:-1, 2:]
        + 1.0 * p[2:, :-2] + 2.0 * p[2:, 1:-1] + 1.0 * p[2:, 2:]
    ) / 16.0


def bilinear_sample(grid: np.ndarray, x_m: float, z_m: float, sx: float, sy: float) -> float:
    h, w = grid.shape
    fx = max(0.0, min(float(w - 1), x_m / sx))
    fz = max(0.0, min(float(h - 1), z_m / sy))
    x0 = min(w - 2, max(0, int(math.floor(fx))))
    z0 = min(h - 2, max(0, int(math.floor(fz))))
    tx = fx - x0
    tz = fz - z0
    v0 = float(grid[z0, x0]) * (1.0 - tx) + float(grid[z0, x0 + 1]) * tx
    v1 = float(grid[z0 + 1, x0]) * (1.0 - tx) + float(grid[z0 + 1, x0 + 1]) * tx
    return v0 * (1.0 - tz) + v1 * tz


def resample_uniform_xy(xy: np.ndarray, is_loop: bool, step_m: float = 1.0) -> np.ndarray:
    arr = np.vstack([xy, xy[0:1]]) if is_loop else xy
    if len(arr) < 2:
        return xy.copy()
    diffs = np.diff(arr, axis=0)
    cum = np.concatenate([[0.0], np.cumsum(np.hypot(diffs[:, 0], diffs[:, 1]))])
    total = float(cum[-1])
    if total < 1e-4:
        return xy[:1].copy()
    n_samples = max(2 if not is_loop else 4, int(round(total / step_m)) + 1)
    s_new = np.linspace(0.0, total, n_samples, endpoint=not is_loop)
    return np.column_stack([np.interp(s_new, cum, arr[:, 0]), np.interp(s_new, cum, arr[:, 1])])


def main() -> None:
    parser = argparse.ArgumentParser(description="Generate street-lamp placements along main asphalt roads")
    parser.add_argument("--spacing", type=float, default=42.0, help="Spacing between poles in meters (default: 42.0)")
    parser.add_argument("--curb-offset", type=float, default=0.65, help="Base offset outside curb in meters (default: 0.65)")
    parser.add_argument("--min-pole-dist", type=float, default=24.0, help="Min distance between same-side poles in meters (default: 24.0)")
    parser.add_argument("--junction-clearance", type=float, default=14.0, help="Min distance from intersections in meters (default: 14.0)")
    parser.add_argument("--scale", type=float, default=0.50, help="Pole scale factor (default: 0.50)")
    parser.add_argument("--output", type=Path, default=DEFAULT_OUTPUT, help="Output lightpoles.txt path")
    parser.add_argument("--preview", type=Path, default=DEFAULT_PREVIEW, help="Output preview PNG path")
    args = parser.parse_args()

    t0 = time.perf_counter()

    if not na.DEFAULT_SPLAT0.exists() or not na.DEFAULT_SPLAT1.exists():
        raise FileNotFoundError(f"Missing {na.DEFAULT_SPLAT0} or {na.DEFAULT_SPLAT1}")

    s0 = np.asarray(Image.open(na.DEFAULT_SPLAT0).convert("RGBA"), dtype=np.uint8)
    s1 = np.asarray(Image.open(na.DEFAULT_SPLAT1).convert("RGBA"), dtype=np.uint8)
    h, w, _ = s0.shape
    sx = na.WORLD_W_M / float(w)
    sy = na.WORLD_H_M / float(h)
    half_w = na.WORLD_W_M * 0.5
    half_h = na.WORLD_H_M * 0.5

    valid = (s0.astype(np.int32).sum(axis=-1) + s1.astype(np.int32).sum(axis=-1)) > 5
    mask = (s0[..., 0] >= na.ASPHALT_ISO_U8) & valid

    # Distance transform inside & outside asphalt (in meters)
    edt_in = na.compute_metric_edt(mask, sx, sy)
    edt_out = na.compute_metric_edt(~mask, sx, sy)
    sdf_m = (edt_out - edt_in).astype(np.float32)

    # Smooth SDF for stable curb-normal gradient
    sdf_sm = smooth_3x3(sdf_m)
    gx = np.zeros_like(sdf_sm)
    gz = np.zeros_like(sdf_sm)
    gx[:, 1:-1] = (sdf_sm[:, 2:] - sdf_sm[:, :-2]) / (2.0 * sx)
    gx[:, 0] = (sdf_sm[:, 1] - sdf_sm[:, 0]) / sx
    gx[:, -1] = (sdf_sm[:, -1] - sdf_sm[:, -2]) / sx
    gz[1:-1, :] = (sdf_sm[2:, :] - sdf_sm[:-2, :]) / (2.0 * sy)
    gz[0, :] = (sdf_sm[1, :] - sdf_sm[0, :]) / sy
    gz[-1, :] = (sdf_sm[-1, :] - sdf_sm[-2, :]) / sy

    # Erode valid mask by 4 px so poles never spawn at the world boundary cliff
    valid_eroded = valid.copy()
    for _ in range(4):
        ve = valid_eroded.copy()
        ve[1:-1, 1:-1] &= valid_eroded[:-2, 1:-1] & valid_eroded[2:, 1:-1] & valid_eroded[1:-1, :-2] & valid_eroded[1:-1, 2:]
        ve[0, :] = False; ve[-1, :] = False; ve[:, 0] = False; ve[:, -1] = False
        valid_eroded = ve

    # Extract road centerline graph
    holes_removed = ~na.filter_small_components(~mask, min_area=25, connectivity=4)
    clean_mask = na.filter_small_components(holes_removed, min_area=50, connectivity=8)
    skel = na.zhang_suen_thinning(clean_mask)
    edges_by_id, _, junction_pts = na.extract_and_pair_road_graph(skel, edt_in, sx, sy, prune_factor=1.8)

    # Load trees for clearance check
    trees: List[Tuple[float, float, float, float, float, str]] = []
    if na.DEFAULT_TREES.exists():
        with na.DEFAULT_TREES.open("r", encoding="utf-8") as f:
            for raw_ln in f:
                ln = raw_ln.strip()
                if not ln or ln.startswith("#"):
                    continue
                parts = ln.split()
                if len(parts) >= 5:
                    wx, wy, wz, sc, yaw = map(float, parts[:5])
                    trees.append((wx + half_w, wz + half_h, wx, wy, wz, ln))

    def has_parallel_asphalt(cx: float, cz: float, nx: float, nz: float, r_local: float) -> bool:
        d = r_local + 3.0
        while d <= r_local + 28.0:
            px = int(round((cx + nx * d) / sx))
            pz = int(round((cz + nz * d) / sy))
            if 0 <= px < w and 0 <= pz < h and mask[pz, px]:
                return True
            d += 2.0
        return False

    def snap_and_validate(
        cx: float,
        cz: float,
        nx: float,
        nz: float,
        r_local: float,
    ) -> Optional[Tuple[float, float, float, float, float]]:
        """
        Snap candidate from centerline + (r_local + curb_offset)*N to exact curb_offset,
        validate orientation, overhang, terrain materials, and junction clearance.
        Returns (px_m, pz_m, in_x, in_z, rot_deg) or None.
        """
        px = cx + nx * (r_local + args.curb_offset)
        pz = cz + nz * (r_local + args.curb_offset)

        for _ in range(8):
            s_val = bilinear_sample(sdf_m, px, pz, sx, sy)
            err = s_val - args.curb_offset
            if abs(err) < 0.05:
                break
            vx = bilinear_sample(gx, px, pz, sx, sy)
            vz = bilinear_sample(gz, px, pz, sx, sy)
            gn = math.hypot(vx, vz)
            if gn < 1e-4:
                break
            step = max(-1.5, min(1.5, -err / gn))
            px += (vx / gn) * step
            pz += (vz / gn) * step

        if px < 4.0 or px > na.WORLD_W_M - 4.0 or pz < 4.0 or pz > na.WORLD_H_M - 4.0:
            return None

        s_final = bilinear_sample(sdf_m, px, pz, sx, sy)
        if s_final < 0.35 or s_final > 1.80:
            return None

        vx = bilinear_sample(gx, px, pz, sx, sy)
        vz = bilinear_sample(gz, px, pz, sx, sy)
        gn = math.hypot(vx, vz)
        if gn < 1e-4:
            return None

        # Inward vector points from curb INTO asphalt (-grad(sdf))
        in_x = -vx / gn
        in_z = -vz / gn

        # Verify lamp head overhangs asphalt (lightpole.obj arm reaches 3.71 * scale = 1.855m along +Z)
        arm_reach = 3.71 * args.scale
        hx = px + arm_reach * in_x
        hz = pz + arm_reach * in_z
        if bilinear_sample(sdf_m, hx, hz, sx, sy) >= -0.15:
            return None

        # Junction clearance check
        jc2 = args.junction_clearance * args.junction_clearance
        for jx, jz in junction_pts:
            if (px - jx) ** 2 + (pz - jz) ** 2 < jc2:
                return None

        # Material / boundary validity check at base
        ix = max(0, min(w - 1, int(round(px / sx))))
        iz = max(0, min(h - 1, int(round(pz / sy))))
        if not valid_eroded[iz, ix]:
            return None
        if s0[iz, ix, 1] >= 80 or s1[iz, ix, 2] >= 80 or s1[iz, ix, 3] >= 80:
            return None

        rot_rad = math.atan2(in_x, in_z)
        rot_deg = math.degrees(rot_rad) % 360.0
        return (px, pz, in_x, in_z, rot_deg)

    placed_poles: List[Tuple[float, float, float, float, float]] = []

    def is_far_enough(px: float, pz: float, in_x: float, in_z: float) -> bool:
        for ox, oz, oix, oiz, _ in placed_poles:
            d = math.hypot(px - ox, pz - oz)
            dot = in_x * oix + in_z * oiz
            req = args.min_pole_dist if dot > -0.3 else 16.0
            if d < req:
                return False
        return True

    def nearest_tree_dist(px: float, pz: float) -> float:
        if not trees:
            return 1e9
        best = 1e9
        for tx_m, tz_m, *_ in trees:
            d = math.hypot(px - tx_m, pz - tz_m)
            if d < best:
                best = d
        return best

    # Sort chains longest-first so major avenues get priority placement
    sorted_eids = sorted(edges_by_id.keys(), key=lambda eid: na.chain_length_m(edges_by_id[eid]["pts"]), reverse=True)

    for eid in sorted_eids:
        e = edges_by_id[eid]
        loop = e["loop"]
        xy_raw = np.asarray(e["pts"], dtype=np.float64)[:, :2]
        rdp_v = na.rdp_simplify_chain(xy_raw, loop, 2.6)
        xy_smooth = na.apply_bezier_fillets(rdp_v, loop)
        xy = resample_uniform_xy(xy_smooth, loop, step_m=1.0)
        n = len(xy)
        if n < 6:
            continue

        # Build cumulative arc-length
        diffs = np.diff(xy, axis=0)
        cum = np.concatenate([[0.0], np.cumsum(np.hypot(diffs[:, 0], diffs[:, 1]))])
        total_len = float(cum[-1])
        if total_len < args.spacing * 0.55:
            continue

        # Determine dominant road type along the chain
        sample_s = np.arange(0.5 * args.spacing, total_len - 0.25 * args.spacing, args.spacing)
        for s_idx, s_val in enumerate(sample_s):
            idx = int(np.searchsorted(cum, s_val))
            idx = max(1, min(n - 2, idx))
            cx, cz = float(xy[idx, 0]), float(xy[idx, 1])

            tang = xy[min(n - 1, idx + 2)] - xy[max(0, idx - 2)]
            tlen = float(np.hypot(tang[0], tang[1]))
            if tlen < 1e-6:
                continue
            tx, tz = float(tang[0] / tlen), float(tang[1] / tlen)
            nr_x, nr_z = -tz, tx
            nl_x, nl_z = tz, -tx

            r_local = max(3.5, bilinear_sample(edt_in, cx, cz, sx, sy))
            has_r = has_parallel_asphalt(cx, cz, nr_x, nr_z, r_local)
            has_l = has_parallel_asphalt(cx, cz, nl_x, nl_z, r_local)

            sides_to_try: List[Tuple[float, float, float]] = []
            if has_r and not has_l:
                sides_to_try.append((nl_x, nl_z, 0.0))
            elif has_l and not has_r:
                sides_to_try.append((nr_x, nr_z, 0.0))
            elif (not has_r) and (not has_l) and (2.0 * r_local >= 15.0):
                # Wide undivided avenue: both sides staggered by spacing / 2
                sides_to_try.append((nr_x, nr_z, 0.0))
                sides_to_try.append((nl_x, nl_z, 0.5 * args.spacing))
            else:
                sides_to_try.append((nr_x, nr_z, 0.0))

            for snx, snz, s_offset in sides_to_try:
                s_use = s_val + s_offset
                if s_use >= total_len - 0.25 * args.spacing:
                    continue
                uidx = max(1, min(n - 2, int(np.searchsorted(cum, s_use))))
                ucx, ucz = float(xy[uidx, 0]), float(xy[uidx, 1])
                utang = xy[min(n - 1, uidx + 2)] - xy[max(0, uidx - 2)]
                utlen = float(np.hypot(utang[0], utang[1]))
                if utlen < 1e-6:
                    continue
                utx, utz = float(utang[0] / utlen), float(utang[1] / utlen)
                ur_local = max(3.5, bilinear_sample(edt_in, ucx, ucz, sx, sy))

                # Recompute side normal consistent with snx, snz
                unr_x, unr_z = -utz, utx
                if unr_x * snx + unr_z * snz < 0:
                    unr_x, unr_z = -unr_x, -unr_z

                cand = snap_and_validate(ucx, ucz, unr_x, unr_z, ur_local)
                if cand is None:
                    continue
                px, pz, in_x, in_z, rot_deg = cand
                if not is_far_enough(px, pz, in_x, in_z):
                    continue

                # Check tree proximity; nudge +/- 3m along tangent if too close
                if nearest_tree_dist(px, pz) < 1.2:
                    nudged = None
                    for delta in (3.0, -3.0, 5.0, -5.0):
                        nc = snap_and_validate(ucx + utx * delta, ucz + utz * delta, unr_x, unr_z, ur_local)
                        if nc is not None and is_far_enough(nc[0], nc[1], nc[2], nc[3]) and nearest_tree_dist(nc[0], nc[1]) >= 1.2:
                            nudged = nc
                            break
                    if nudged is not None:
                        cand = nudged

                placed_poles.append(cand)

    # Remove any trees still within 1.0m of a placed pole base
    trees_removed = 0
    if trees and na.DEFAULT_TREES.exists():
        kept_tree_lines: List[str] = []
        for tx_m, tz_m, _, _, _, raw_ln in trees:
            too_close = False
            for px, pz, *_ in placed_poles:
                if (px - tx_m) ** 2 + (pz - tz_m) ** 2 < 1.0:
                    too_close = True
                    break
            if too_close:
                trees_removed += 1
            else:
                kept_tree_lines.append(raw_ln)
        if trees_removed > 0:
            with na.DEFAULT_TREES.open("w", encoding="utf-8", newline="\n") as f:
                f.write(f"# {len(kept_tree_lines)} tree instances: world_x world_y world_z scale yaw\n")
                for ln in kept_tree_lines:
                    f.write(ln + "\n")

    # Write data/terrain/lightpoles.txt
    args.output.parent.mkdir(parents=True, exist_ok=True)
    with args.output.open("w", encoding="utf-8", newline="\n") as f:
        f.write(f"# {len(placed_poles)} light poles: id world_x world_z rotation_y_deg scale\n")
        for idx, (px, pz, _, _, rot_deg) in enumerate(placed_poles, start=1):
            wx = px - half_w
            wz = pz - half_h
            f.write(f"{idx} {wx:.2f} {wz:.2f} {rot_deg:.2f} {args.scale:.2f}\n")

    # Render preview image
    if na.DEFAULT_SAT.exists():
        sat = Image.open(na.DEFAULT_SAT).convert("RGB").resize((w, h), Image.Resampling.BILINEAR)
        base = (np.asarray(sat, dtype=np.float32) * 0.40).astype(np.float32)
    else:
        base = np.full((h, w, 3), 25.0, dtype=np.float32)
    base[mask] = base[mask] * 0.35 + np.array([40.0, 175.0, 80.0], dtype=np.float32) * 0.65
    prev_img = Image.fromarray(np.clip(np.round(base), 0, 255).astype(np.uint8), mode="RGB")
    draw = ImageDraw.Draw(prev_img)
    for px, pz, in_x, in_z, _ in placed_poles:
        x0 = px / sx
        y0 = pz / sy
        x1 = (px + in_x * 6.0) / sx
        y1 = (pz + in_z * 6.0) / sy
        draw.line([(x0, y0), (x1, y1)], fill=(255, 140, 30), width=2)
        draw.ellipse([x0 - 2.5, y0 - 2.5, x0 + 2.5, y0 + 2.5], fill=(255, 240, 60))

    args.preview.parent.mkdir(parents=True, exist_ok=True)
    prev_img.save(args.preview)

    elapsed = time.perf_counter() - t0
    print(f"Done in {elapsed:.2f}s")
    print(f"  Generated poles    : {len(placed_poles)} -> {args.output}")
    print(f"  Trees nudged/clean : removed {trees_removed} overlapping trees from {na.DEFAULT_TREES}")
    print(f"  Preview saved to   : {args.preview}")


if __name__ == "__main__":
    main()
