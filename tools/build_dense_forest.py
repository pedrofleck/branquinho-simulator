import math
import os
import random
import shutil
import numpy as np
from PIL import Image

REPO_ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
TERRAIN_DIR = os.path.join(REPO_ROOT, "data", "terrain")
WORLD_W = 1930.0
WORLD_H = 1703.0


def compute_metric_dist_from_mask(seed_mask, world_w, world_h, max_iters=24):
    """Fast vectorized 8-neighbor chamfer distance in meters using pure NumPy."""
    h, w = seed_mask.shape
    sx = world_w / float(w)
    sy = world_h / float(h)
    sd = math.hypot(sx, sy)

    dist = np.where(seed_mask, 0.0, 1e6).astype(np.float32)
    for _ in range(max_iters):
        p = np.pad(dist, 1, mode="edge")
        cand = np.minimum(
            np.minimum(p[0:h, 1:w+1] + sy, p[2:h+2, 1:w+1] + sy),
            np.minimum(p[1:h+1, 0:w] + sx, p[1:h+1, 2:w+2] + sx),
        )
        diag = np.minimum(
            np.minimum(p[0:h, 0:w] + sd, p[0:h, 2:w+2] + sd),
            np.minimum(p[2:h+2, 0:w] + sd, p[2:h+2, 2:w+2] + sd),
        )
        dist = np.minimum(dist, np.minimum(cand, diag))
    return dist


def extract_contour_ribbons(band_mask, world_w, world_h, min_points=3, max_gap_m=18.0, step_m=12.0):
    """Groups active pixels of a thin band/contour into ordered polylines."""
    h, w = band_mask.shape
    ys, xs = np.where(band_mask)
    if len(xs) == 0:
        return []

    # Subsample on a spatial grid of ~step_m to keep polylines clean
    cell_x = max(1, int(round(step_m / (world_w / float(w)))))
    cell_y = max(1, int(round(step_m / (world_h / float(h)))))

    pts = []
    for gy in range(0, h, cell_y):
        for gx in range(0, w, cell_x):
            sub = band_mask[gy:gy + cell_y, gx:gx + cell_x]
            if not sub.any():
                continue
            sy_l, sx_l = np.where(sub)
            py = gy + float(sy_l.mean())
            px = gx + float(sx_l.mean())
            wx = (px / float(w - 1) - 0.5) * world_w
            wz = (py / float(h - 1) - 0.5) * world_h
            pts.append((wx, wz))

    if len(pts) < min_points:
        return []

    # Greedy nearest-neighbor chaining into smooth polylines
    unused = set(range(len(pts)))
    ribbons = []
    max_gap2 = max_gap_m * max_gap_m

    while unused:
        # Start from an extreme/endpoint if possible
        start = min(unused, key=lambda idx: pts[idx][0] + pts[idx][1])
        unused.remove(start)
        chain = [pts[start]]

        # Extend forward
        while True:
            lx, lz = chain[-1]
            best_i = -1
            best_d2 = max_gap2
            for idx in unused:
                dx = pts[idx][0] - lx
                dz = pts[idx][1] - lz
                d2 = dx * dx + dz * dz
                if d2 < best_d2:
                    best_d2 = d2
                    best_i = idx
            if best_i < 0:
                break
            unused.remove(best_i)
            chain.append(pts[best_i])

        # Extend backward from chain[0]
        while True:
            fx, fz = chain[0]
            best_i = -1
            best_d2 = max_gap2
            for idx in unused:
                dx = pts[idx][0] - fx
                dz = pts[idx][1] - fz
                d2 = dx * dx + dz * dz
                if d2 < best_d2:
                    best_d2 = d2
                    best_i = idx
            if best_i < 0:
                break
            unused.remove(best_i)
            chain.insert(0, pts[best_i])

        if len(chain) >= min_points:
            ribbons.append(chain)

    return ribbons


def main():
    trees_txt = os.path.join(TERRAIN_DIR, "trees.txt")
    backup_txt = os.path.join(TERRAIN_DIR, "trees.pre_dense.txt")
    if os.path.isfile(trees_txt) and not os.path.isfile(backup_txt):
        shutil.copy2(trees_txt, backup_txt)
        print(f"Backed up {trees_txt} -> {backup_txt}")

    src_trees = backup_txt if os.path.isfile(backup_txt) else trees_txt

    gw, gh = 1024, 1024
    valid_mask = np.array(Image.open(os.path.join(TERRAIN_DIR, "valid_mask.png")).convert("L").resize((gw, gh), Image.Resampling.NEAREST)) > 16
    sp0 = np.array(Image.open(os.path.join(TERRAIN_DIR, "splatmap_0.png")).convert("RGBA").resize((gw, gh), Image.Resampling.NEAREST))
    sp1 = np.array(Image.open(os.path.join(TERRAIN_DIR, "splatmap_1.png")).convert("RGBA").resize((gw, gh), Image.Resampling.NEAREST))

    asphalt_mask = (sp0[:, :, 0] >= 115) | (sp0[:, :, 1] >= 115)
    forest_mask = (sp1[:, :, 0] >= 115) & valid_mask & (~asphalt_mask)
    blocked_mask = asphalt_mask | (sp1[:, :, 2] >= 115) | (sp1[:, :, 3] >= 115) | (~valid_mask)

    # Distance in meters *inside* forest_mask from its outer boundary
    dist_inside_forest = compute_metric_dist_from_mask(~forest_mask, WORLD_W, WORLD_H, max_iters=12)

    # 1. Keep existing trees that are OUTSIDE the closed forest area
    kept_trees = []
    if os.path.isfile(src_trees):
        with open(src_trees, "r", encoding="utf-8") as f:
            for line in f:
                s = line.strip()
                if not s or s.startswith("#"):
                    continue
                parts = s.split()
                if len(parts) < 5:
                    continue
                wx, wy, wz, sc, yaw = float(parts[0]), float(parts[1]), float(parts[2]), float(parts[3]), float(parts[4])
                px = int(round((wx / WORLD_W + 0.5) * (gw - 1)))
                pz = int(round((wz / WORLD_H + 0.5) * (gh - 1)))
                if not (0 <= px < gw and 0 <= pz < gh):
                    continue
                if blocked_mask[pz, px]:
                    continue
                if forest_mask[pz, px]:
                    continue  # Forest area will be rebuilt cleanly (dense 0..4m outer rim only)
                kept_trees.append((wx, wy, wz, sc, yaw))

    # 2. Populate dense frontal band in forest_mask: 0.5m <= dist_inside_forest <= 4.0m
    front_band = forest_mask & (dist_inside_forest >= 0.5) & (dist_inside_forest <= 4.0)
    ys_f, xs_f = np.where(front_band)
    rng = random.Random(42)
    idxs = list(range(len(xs_f)))
    rng.shuffle(idxs)

    # Spatial hash for minimum spacing (~3.5 m)
    min_spacing = 3.5
    cell_sz = min_spacing
    grid_occ = {}
    new_forest_trees = []

    for i in idxs:
        px = int(xs_f[i])
        pz = int(ys_f[i])
        wx = (px / float(gw - 1) - 0.5) * WORLD_W + rng.uniform(-0.8, 0.8)
        wz = (pz / float(gh - 1) - 0.5) * WORLD_H + rng.uniform(-0.8, 0.8)
        cx = int(math.floor(wx / cell_sz))
        cz = int(math.floor(wz / cell_sz))

        too_close = False
        for dz_c in (-1, 0, 1):
            for dx_c in (-1, 0, 1):
                for ox, oz in grid_occ.get((cx + dx_c, cz + dz_c), ()):
                    if (wx - ox) ** 2 + (wz - oz) ** 2 < min_spacing ** 2:
                        too_close = True
                        break
                if too_close:
                    break
            if too_close:
                break
        if too_close:
            continue

        grid_occ.setdefault((cx, cz), []).append((wx, wz))
        sc = rng.uniform(0.85, 1.25)
        yaw = rng.uniform(0.0, 2.0 * math.pi)
        new_forest_trees.append((wx, 0.0, wz, sc, yaw))

    all_trees = kept_trees + new_forest_trees
    with open(trees_txt, "w", encoding="utf-8") as f:
        f.write("# Arvores 3D (faixa frontal densa na mata + arvores urbanas)\n")
        for wx, wy, wz, sc, yaw in all_trees:
            f.write(f"{wx:.2f} {wy:.2f} {wz:.2f} {sc:.3f} {yaw:.4f}\n")
    print(f"OK: trees.txt rebuilt -> {len(kept_trees)} non-forest + {len(new_forest_trees)} dense-front = {len(all_trees)} total")

    # 3. Build treelines:
    # Full perimeter of valid_mask (~10m inset) to cover 100% of map borders only
    vm_padded = np.pad(valid_mask, 1, mode="constant", constant_values=False)
    dist_outside = compute_metric_dist_from_mask(~vm_padded, WORLD_W, WORLD_H, max_iters=14)[1:-1, 1:-1]
    border_band = valid_mask & (dist_outside >= 7.0) & (dist_outside <= 12.0)
    border_ribbons = extract_contour_ribbons(border_band, WORLD_W, WORLD_H, min_points=3, max_gap_m=32.0, step_m=18.0)

    out_tl = os.path.join(TERRAIN_DIR, "treelines.txt")
    with open(out_tl, "w", encoding="utf-8") as f:
        f.write("# Treelines (paredes de mata fechada apenas nas bordas do mapa)\n")
        f.write("# Formato:\n")
        f.write("#   TREELINE <height_m>\n")
        f.write("#     <world_x> <world_z>\n")
        for r in border_ribbons:
            f.write("TREELINE 26.0\n")
            for wx, wz in r:
                f.write(f"  {wx:.2f} {wz:.2f}\n")

    print(f"OK: treelines.txt rebuilt -> {len(border_ribbons)} border ribbons only")


if __name__ == "__main__":
    main()
