#!/usr/bin/env python3
"""
Civil-engineered offline road-network normalization for Branquinho Simulator splatmaps.

Pipeline:
  1. Extract 1-px skeleton of `splatmap_0.png` R channel (`0_Asfalto_Principal`)
     with exact anisotropic metric Euclidean Distance Transform (1930m x 1703m),
     preserving narrow central medians (hole fill < 25 px).
  2. Collapse short junction stubs, prune boundary-noise spurs, pair collinear
     through-roads across T/X junctions (trimming pulled skeleton pixels on both
     sides to prevent V-notches), and re-center any unpaired T-junctions.
  3. Simplify each road centerline with Ramer-Douglas-Peucker + collinearity merge
     into exact straight-line spans, then insert G1 quadratic Bezier corner fillets.
  4. Assign one strictly constant half-width per road chain (with smooth 18m flare
     only where a narrower road joins a wider road).
  5. Rasterize per-chain exact capsule SDFs combined with a junction-local
     polynomial smooth-min field (rounding all 4 intersection corners while keeping
     parallel divided medians open), and encode with an unclipped linear SDF ramp
     centered at `kAsphaltIso = 0.45`.
  6. Filter `data/terrain/trees.txt` so no tree trunk sits on asphalt or curbs.

Only uses Python stdlib + numpy + Pillow.
"""

from __future__ import annotations

import argparse
import math
import shutil
import time
from collections import defaultdict
from pathlib import Path
from typing import Dict, List, Optional, Set, Tuple

import numpy as np
from PIL import Image

# World dimensions in meters (from TERRAIN_TECHNICAL_REFERENCE.md)
WORLD_W_M = 1930.0
WORLD_H_M = 1703.0

DEFAULT_SPLAT0 = Path("data/terrain/splatmap_0.png")
DEFAULT_SPLAT1 = Path("data/terrain/splatmap_1.png")
DEFAULT_TREES = Path("data/terrain/trees.txt")
DEFAULT_SAT = Path("data/satelite_2012_low.png")
DEFAULT_PREVIEW = Path("data/terrain/asphalt_normalize_preview.png")

ASPHALT_ISO = 0.45
ASPHALT_ISO_U8 = 115  # 0.45 * 255, matches kAsphaltIso = 0.45f in scene.cpp

NEIGHBORS_8 = [(-1, -1), (-1, 0), (-1, 1), (0, 1), (1, 1), (1, 0), (1, -1), (0, -1)]


def backup_path(p: Path) -> Path:
    return p.with_name(f"{p.stem}.backup{p.suffix}")


def ensure_backups(splat0: Path, splat1: Path, trees: Optional[Path] = None) -> Tuple[Path, Path, Optional[Path]]:
    b0 = backup_path(splat0)
    b1 = backup_path(splat1)
    if not b0.exists():
        shutil.copy2(splat0, b0)
        print(f"Created backup: {b0}")
    if not b1.exists():
        shutil.copy2(splat1, b1)
        print(f"Created backup: {b1}")
    bt: Optional[Path] = None
    if trees is not None and trees.exists():
        bt = backup_path(trees)
        if not bt.exists():
            shutil.copy2(trees, bt)
            print(f"Created backup: {bt}")
    return b0, b1, bt


def restore_backups(splat0: Path, splat1: Path, trees: Optional[Path] = None) -> None:
    b0 = backup_path(splat0)
    b1 = backup_path(splat1)
    if not b0.exists() or not b1.exists():
        raise FileNotFoundError(f"Backup files not found: {b0}, {b1}")
    shutil.copy2(b0, splat0)
    shutil.copy2(b1, splat1)
    print(f"Restored {splat0} and {splat1} from backups.")
    if trees is not None:
        bt = backup_path(trees)
        if bt.exists():
            shutil.copy2(bt, trees)
            print(f"Restored {trees} from backup.")


def filter_small_components(binary: np.ndarray, min_area: int, connectivity: int = 4) -> np.ndarray:
    """Remove connected components of `binary` with pixel area < `min_area`."""
    h, w = binary.shape
    padded = np.pad(binary, ((0, 0), (1, 1)), mode="constant", constant_values=False)
    diff = np.diff(padded.astype(np.int8), axis=1)
    starts = np.argwhere(diff == 1)
    ends = np.argwhere(diff == -1)

    n_runs = len(starts)
    if n_runs == 0:
        return binary.copy()

    run_y = starts[:, 0].astype(np.int32)
    run_x0 = starts[:, 1].astype(np.int32)
    run_x1 = ends[:, 1].astype(np.int32)
    run_len = (run_x1 - run_x0).astype(np.int32)

    parent = list(range(n_runs))

    def find(a: int) -> int:
        while parent[a] != a:
            parent[a] = parent[parent[a]]
            a = parent[a]
        return a

    def union(a: int, b: int) -> None:
        ra, rb = find(a), find(b)
        if ra != rb:
            if ra < rb:
                parent[rb] = ra
            else:
                parent[ra] = rb

    row_slices: List[Tuple[int, int]] = [(0, 0)] * h
    i = 0
    while i < n_runs:
        y = int(run_y[i])
        j = i + 1
        while j < n_runs and run_y[j] == y:
            j += 1
        row_slices[y] = (i, j)
        i = j

    diag_pad = 1 if connectivity == 8 else 0
    for y in range(1, h):
        p0, p1 = row_slices[y - 1]
        c0, c1 = row_slices[y]
        if p0 == p1 or c0 == c1:
            continue
        pi, ci = p0, c0
        while pi < p1 and ci < c1:
            px0, px1 = int(run_x0[pi]), int(run_x1[pi])
            cx0, cx1 = int(run_x0[ci]), int(run_x1[ci])
            if cx1 + diag_pad <= px0:
                ci += 1
            elif px1 + diag_pad <= cx0:
                pi += 1
            else:
                union(pi, ci)
                if px1 <= cx1:
                    pi += 1
                else:
                    ci += 1

    comp_area: Dict[int, int] = defaultdict(int)
    roots = [find(k) for k in range(n_runs)]
    for k, r in enumerate(roots):
        comp_area[r] += int(run_len[k])

    out = binary.copy()
    for k, r in enumerate(roots):
        if comp_area[r] < min_area:
            out[int(run_y[k]), int(run_x0[k]) : int(run_x1[k])] = False
    return out


def compute_metric_edt(mask: np.ndarray, sx: float, sy: float) -> np.ndarray:
    """Exact anisotropic Euclidean distance transform (in meters) to nearest False pixel."""
    h, w = mask.shape
    bg = ~mask

    ix = np.arange(w, dtype=np.int32)[None, :]
    last_bg_l = np.maximum.accumulate(np.where(bg, ix, -w), axis=1)
    d_left = ix - last_bg_l
    next_bg_r = (w - 1) - np.maximum.accumulate(np.where(bg[:, ::-1], ix, -w), axis=1)[:, ::-1]
    d_right = next_bg_r - ix
    d1_x = np.minimum(d_left, d_right).astype(np.float32)

    iy = np.arange(h, dtype=np.int32)[:, None]
    last_bg_u = np.maximum.accumulate(np.where(bg, iy, -h), axis=0)
    d_up = iy - last_bg_u
    next_bg_d = (h - 1) - np.maximum.accumulate(np.where(bg[::-1, :], iy, -h), axis=0)[::-1, :]
    d_down = next_bg_d - iy
    d1_y = np.minimum(d_up, d_down).astype(np.float32)

    upper_bound_m = float(np.max(np.minimum(d1_x * sx, d1_y * sy)))
    max_dy = int(np.ceil(upper_bound_m / sy)) + 1

    d1_x_sq = (d1_x * sx) ** 2
    d2 = d1_x_sq.copy()

    for dy in range(1, max_dy + 1):
        dy_sq = (dy * sy) ** 2
        d2[dy:, :] = np.minimum(d2[dy:, :], d1_x_sq[:-dy, :] + dy_sq)
        d2[:-dy, :] = np.minimum(d2[:-dy, :], d1_x_sq[dy:, :] + dy_sq)

    d2[bg] = 0.0
    return np.sqrt(d2)


def zhang_suen_thinning(mask: np.ndarray) -> np.ndarray:
    """Vectorized Zhang-Suen thinning followed by 1-pixel L-corner cleanup."""
    img = np.pad(mask.astype(np.uint8), 1, mode="constant", constant_values=0)

    while True:
        changed = False
        for step in (0, 1):
            p2 = img[:-2, 1:-1]
            p3 = img[:-2, 2:]
            p4 = img[1:-1, 2:]
            p5 = img[2:, 2:]
            p6 = img[2:, 1:-1]
            p7 = img[2:, :-2]
            p8 = img[1:-1, :-2]
            p9 = img[:-2, :-2]

            center = img[1:-1, 1:-1] == 1
            b = p2 + p3 + p4 + p5 + p6 + p7 + p8 + p9
            a = (
                ((p2 == 0) & (p3 == 1)).astype(np.uint8)
                + ((p3 == 0) & (p4 == 1)).astype(np.uint8)
                + ((p4 == 0) & (p5 == 1)).astype(np.uint8)
                + ((p5 == 0) & (p6 == 1)).astype(np.uint8)
                + ((p6 == 0) & (p7 == 1)).astype(np.uint8)
                + ((p7 == 0) & (p8 == 1)).astype(np.uint8)
                + ((p8 == 0) & (p9 == 1)).astype(np.uint8)
                + ((p9 == 0) & (p2 == 1)).astype(np.uint8)
            )
            if step == 0:
                cond = (p2 * p4 * p6 == 0) & (p4 * p6 * p8 == 0)
            else:
                cond = (p2 * p4 * p8 == 0) & (p2 * p6 * p8 == 0)

            remove = center & (b >= 2) & (b <= 6) & (a == 1) & cond
            if np.any(remove):
                img[1:-1, 1:-1][remove] = 0
                changed = True
        if not changed:
            break

    ys, xs = np.nonzero(img[1:-1, 1:-1])
    for y0, x0 in zip(ys, xs):
        y, x = int(y0) + 1, int(x0) + 1
        if img[y, x] == 0:
            continue
        p2, p3, p4, p5, p6, p7, p8, p9 = (
            img[y - 1, x], img[y - 1, x + 1], img[y, x + 1], img[y + 1, x + 1],
            img[y + 1, x], img[y + 1, x - 1], img[y, x - 1], img[y - 1, x - 1],
        )
        is_l = (
            (p2 and p4 and not p6 and not p8 and not p7)
            or (p4 and p6 and not p8 and not p2 and not p9)
            or (p6 and p8 and not p2 and not p4 and not p3)
            or (p8 and p2 and not p4 and not p6 and not p5)
        )
        if not is_l:
            continue
        ring = [p2, p3, p4, p5, p6, p7, p8, p9]
        trans = sum(1 for k in range(8) if ring[k] == 0 and ring[(k + 1) % 8] == 1)
        if trans == 1:
            img[y, x] = 0

    return img[1:-1, 1:-1] > 0


def chain_length_m(pts: List[Tuple[float, float, float]]) -> float:
    if len(pts) < 2:
        return 0.0
    arr = np.asarray(pts, dtype=np.float64)[:, :2]
    diffs = np.diff(arr, axis=0)
    return float(np.sum(np.hypot(diffs[:, 0], diffs[:, 1])))


def point_at_arc_dist(pts: List[Tuple[float, float, float]], from_start: bool, dist_m: float) -> np.ndarray:
    arr = np.asarray(pts, dtype=np.float64)[:, :2]
    if not from_start:
        arr = arr[::-1]
    if len(arr) < 2:
        return arr[0].copy()
    diffs = np.diff(arr, axis=0)
    seg = np.hypot(diffs[:, 0], diffs[:, 1])
    cum = np.concatenate([[0.0], np.cumsum(seg)])
    d = min(dist_m, float(cum[-1]))
    x = float(np.interp(d, cum, arr[:, 0]))
    z = float(np.interp(d, cum, arr[:, 1]))
    return np.array([x, z], dtype=np.float64)


def outgoing_tangent(pts: List[Tuple[float, float, float]], from_start: bool) -> np.ndarray:
    """Compute outgoing unit tangent averaged over [5m, 20m] from the endpoint."""
    arr = np.asarray(pts, dtype=np.float64)[:, :2]
    if not from_start:
        arr = arr[::-1]
    p0 = arr[0]
    diffs = np.diff(arr, axis=0)
    cum = np.concatenate([[0.0], np.cumsum(np.hypot(diffs[:, 0], diffs[:, 1]))])
    total = float(cum[-1])
    if total < 1e-4:
        return np.array([1.0, 0.0], dtype=np.float64)

    mask = (cum >= min(5.0, total * 0.4)) & (cum <= min(20.0, total))
    if np.any(mask):
        target = np.mean(arr[mask], axis=0)
    else:
        target = arr[-1]
    v = target - p0
    n = float(np.hypot(v[0], v[1]))
    if n < 1e-6:
        v = arr[min(len(arr) - 1, 1)] - p0
        n = float(np.hypot(v[0], v[1]))
    return v / max(n, 1e-8)


def interior_median_radius(pts: List[Tuple[float, float, float]], is_loop: bool) -> float:
    r = np.asarray([p[2] for p in pts], dtype=np.float64)
    if len(r) == 0:
        return 4.0
    if not is_loop and len(r) > 6:
        base_med = float(np.median(r))
        arr = np.asarray(pts, dtype=np.float64)[:, :2]
        diffs = np.diff(arr, axis=0)
        cum = np.concatenate([[0.0], np.cumsum(np.hypot(diffs[:, 0], diffs[:, 1]))])
        total = float(cum[-1])
        trim = 1.8 * base_med
        interior = r[(cum >= trim) & (cum <= total - trim)]
        if len(interior) >= 3:
            return float(np.median(interior))
        return float(np.percentile(r, 40))
    return float(np.median(r))


def trim_junction_pull(pts: List[Tuple[float, float, float]], trim_from_end: bool, trim_m: float) -> List[Tuple[float, float, float]]:
    """
    Remove skeleton points near a T/X junction that were pulled sideways toward the
    branching street, capped at 40% of the arm length and keeping >= 2 points.
    """
    n = len(pts)
    if n <= 3:
        return list(pts)

    arr = np.asarray(pts, dtype=np.float64)[:, :2]
    diffs = np.diff(arr, axis=0)
    seg = np.hypot(diffs[:, 0], diffs[:, 1])
    total = float(np.sum(seg))
    limit = min(trim_m, 0.40 * total)
    if limit <= 0.5:
        return list(pts)

    if trim_from_end:
        cum_from_end = np.concatenate([[0.0], np.cumsum(seg[::-1])])[::-1]
        keep_idx = [i for i in range(n) if cum_from_end[i] >= limit]
        if len(keep_idx) < 2:
            return list(pts[:2])
        return [pts[i] for i in keep_idx]
    else:
        cum_from_start = np.concatenate([[0.0], np.cumsum(seg)])
        keep_idx = [i for i in range(n) if cum_from_start[i] >= limit]
        if len(keep_idx) < 2:
            return list(pts[-2:])
        return [pts[i] for i in keep_idx]


def extract_and_pair_road_graph(
    skel: np.ndarray,
    edt_m: np.ndarray,
    sx: float,
    sy: float,
    prune_factor: float,
) -> Tuple[Dict[int, dict], List[Tuple[int, int, Tuple[float, float]]], List[Tuple[float, float]]]:
    """
    Extract road graph, collapse short junction stubs, prune spurs, merge deg-2 junctions,
    pair collinear through-roads across T/X junctions (trimming pulled skeleton pixels),
    and re-center remaining unpaired T-junctions.

    Returns:
      - edges_by_id: dict[eid -> {"n0": node, "n1": node, "pts": [...], "loop": bool}]
      - snap_links: list[(child_eid, parent_eid, junc_xy_m)]
      - junction_pts: list[(x_m, z_m)] of all intersection centers
    """
    pts = np.argwhere(skel)
    skel_set: Set[Tuple[int, int]] = {(int(y), int(x)) for y, x in pts}

    deg: Dict[Tuple[int, int], int] = {}
    nbrs: Dict[Tuple[int, int], List[Tuple[int, int]]] = {}
    for p in skel_set:
        y, x = p
        nl = [(y + dy, x + dx) for dy, dx in NEIGHBORS_8 if (y + dy, x + dx) in skel_set]
        nbrs[p] = nl
        deg[p] = len(nl)

    junc_pixels = {p for p, d in deg.items() if d >= 3}
    junc_id_of: Dict[Tuple[int, int], int] = {}
    junc_centroid: Dict[int, Tuple[float, float, float]] = {}

    jid = 0
    for jp in sorted(junc_pixels):
        if jp in junc_id_of:
            continue
        stack = [jp]
        cluster = []
        junc_id_of[jp] = jid
        while stack:
            cur = stack.pop()
            cluster.append(cur)
            for nb in nbrs[cur]:
                if nb in junc_pixels and nb not in junc_id_of:
                    junc_id_of[nb] = jid
                    stack.append(nb)
        cy = float(np.mean([p[0] for p in cluster]))
        cx = float(np.mean([p[1] for p in cluster]))
        cr = float(np.max([edt_m[p[0], p[1]] for p in cluster]))
        junc_centroid[jid] = (cx * sx, cy * sy, cr)
        jid += 1

    raw_edges: List[dict] = []
    visited_non_junc: Set[Tuple[int, int]] = set()
    visited_junc_pairs: Set[Tuple[int, int]] = set()
    end_uid = 0

    def pt_metric(p: Tuple[int, int]) -> Tuple[float, float, float]:
        return (p[1] * sx, p[0] * sy, float(edt_m[p[0], p[1]]))

    for jp in sorted(junc_pixels):
        j0 = junc_id_of[jp]
        for nb in nbrs[jp]:
            if nb in junc_id_of:
                j1 = junc_id_of[nb]
                if j0 != j1:
                    key = (min(j0, j1), max(j0, j1))
                    if key not in visited_junc_pairs:
                        visited_junc_pairs.add(key)
                        raw_edges.append({
                            "n0": ("junc", j0),
                            "n1": ("junc", j1),
                            "pts": [junc_centroid[j0], junc_centroid[j1]],
                            "loop": False,
                        })

    for jp in sorted(junc_pixels):
        j0 = junc_id_of[jp]
        for nb in nbrs[jp]:
            if nb in junc_pixels or nb in visited_non_junc:
                continue
            chain = [junc_centroid[j0]]
            prev = jp
            cur = nb
            while True:
                visited_non_junc.add(cur)
                chain.append(pt_metric(cur))
                c_nbrs = [n for n in nbrs[cur] if n != prev]
                j_hits = [n for n in c_nbrs if n in junc_pixels]
                if j_hits:
                    j1 = junc_id_of[j_hits[0]]
                    chain.append(junc_centroid[j1])
                    raw_edges.append({"n0": ("junc", j0), "n1": ("junc", j1), "pts": chain, "loop": False})
                    break
                next_candidates = [n for n in c_nbrs if n not in visited_non_junc]
                if not next_candidates:
                    raw_edges.append({"n0": ("junc", j0), "n1": ("end", end_uid), "pts": chain, "loop": False})
                    end_uid += 1
                    break
                prev = cur
                cur = next_candidates[0]

    for ep in sorted([p for p, d in deg.items() if d == 1 and p not in visited_non_junc]):
        if ep in visited_non_junc:
            continue
        start_node = ("end", end_uid)
        end_uid += 1
        chain = [pt_metric(ep)]
        visited_non_junc.add(ep)
        prev = None
        cur = ep
        while True:
            c_nbrs = [n for n in nbrs[cur] if n != prev and n not in visited_non_junc]
            if not c_nbrs:
                raw_edges.append({"n0": start_node, "n1": ("end", end_uid), "pts": chain, "loop": False})
                end_uid += 1
                break
            nxt = c_nbrs[0]
            if nxt in junc_pixels:
                j1 = junc_id_of[nxt]
                chain.append(junc_centroid[j1])
                raw_edges.append({"n0": start_node, "n1": ("junc", j1), "pts": chain, "loop": False})
                break
            visited_non_junc.add(nxt)
            chain.append(pt_metric(nxt))
            prev = cur
            cur = nxt

    for p in sorted(skel_set):
        if p in junc_pixels or p in visited_non_junc or deg[p] < 2:
            continue
        chain = [pt_metric(p)]
        visited_non_junc.add(p)
        prev = p
        cur = nbrs[p][0]
        while cur not in visited_non_junc:
            visited_non_junc.add(cur)
            chain.append(pt_metric(cur))
            c_nbrs = [n for n in nbrs[cur] if n != prev and n not in visited_non_junc]
            if not c_nbrs:
                break
            prev = cur
            cur = c_nbrs[0]
        if len(chain) >= 3:
            raw_edges.append({"n0": None, "n1": None, "pts": chain, "loop": True})

    next_eid = 0
    edges: Dict[int, dict] = {}
    for e in raw_edges:
        edges[next_eid] = e
        next_eid += 1

    # Collapse short junction-to-junction stubs
    while True:
        collapsed = False
        for eid, e in list(edges.items()):
            if e["loop"]:
                continue
            n0, n1 = e["n0"], e["n1"]
            if n0[0] == "junc" and n1[0] == "junc" and n0 != n1:
                r0 = junc_centroid[n0[1]][2]
                r1 = junc_centroid[n1[1]][2]
                thresh = max(10.0, 1.1 * min(r0, r1))
                if chain_length_m(e["pts"]) < thresh:
                    c0 = junc_centroid[n0[1]]
                    c1 = junc_centroid[n1[1]]
                    merged_c = (0.5 * (c0[0] + c1[0]), 0.5 * (c0[1] + c1[1]), max(c0[2], c1[2]))
                    junc_centroid[n0[1]] = merged_c
                    del edges[eid]
                    for oeid, oe in list(edges.items()):
                        if oe["loop"]:
                            continue
                        if oe["n0"] == n1:
                            oe["n0"] = n0
                            oe["pts"][0] = merged_c
                        if oe["n1"] == n1:
                            oe["n1"] = n0
                            oe["pts"][-1] = merged_c
                        if oe["n0"] == n0:
                            oe["pts"][0] = merged_c
                        if oe["n1"] == n0:
                            oe["pts"][-1] = merged_c
                        if oe["n0"] == oe["n1"] and chain_length_m(oe["pts"]) < thresh:
                            del edges[oeid]
                    collapsed = True
                    break
        if not collapsed:
            break

    # Prune dead-end spurs and merge degree-2 junctions
    while True:
        changed = False
        for eid in list(edges.keys()):
            e = edges[eid]
            if e["loop"]:
                continue
            n0, n1 = e["n0"], e["n1"]
            is_spur_0 = n0[0] == "end" and n1[0] == "junc"
            is_spur_1 = n1[0] == "end" and n0[0] == "junc"
            if is_spur_0 or is_spur_1:
                j_node = n1 if is_spur_0 else n0
                r_j = junc_centroid[j_node[1]][2]
                thresh = max(15.0, prune_factor * r_j)
                if chain_length_m(e["pts"]) < thresh:
                    del edges[eid]
                    changed = True

        node_to_eids: Dict[tuple, List[int]] = defaultdict(list)
        for eid, e in edges.items():
            if not e["loop"]:
                node_to_eids[e["n0"]].append(eid)
                node_to_eids[e["n1"]].append(eid)

        for node, eids in node_to_eids.items():
            if node[0] != "junc" or len(eids) != 2:
                continue
            i0, i1 = eids
            if i0 == i1:
                continue
            e0, e1 = edges[i0], edges[i1]
            pts0 = list(e0["pts"])
            pts1 = list(e1["pts"])
            other0 = e0["n1"] if e0["n0"] == node else e0["n0"]
            other1 = e1["n1"] if e1["n0"] == node else e1["n0"]
            if e0["n1"] != node:
                pts0.reverse()
            if e1["n0"] != node:
                pts1.reverse()
            merged_pts = pts0 + pts1[1:]
            is_loop = other0 == other1
            del edges[i0]
            del edges[i1]
            edges[next_eid] = {
                "n0": None if is_loop else other0,
                "n1": None if is_loop else other1,
                "pts": merged_pts,
                "loop": is_loop,
            }
            next_eid += 1
            changed = True
            break

        if not changed:
            break

    # Through-road pairing at degree >= 3 junctions
    merged_into: Dict[int, int] = {}
    raw_snap_links: List[Tuple[int, int, Tuple[float, float]]] = []
    junction_pts: List[Tuple[float, float]] = []

    def resolve_eid(eid: int) -> int:
        while eid in merged_into:
            eid = merged_into[eid]
        return eid

    node_to_inc: Dict[tuple, List[int]] = defaultdict(list)
    for eid, e in edges.items():
        if not e["loop"]:
            node_to_inc[e["n0"]].append(eid)
            node_to_inc[e["n1"]].append(eid)

    for node in sorted(node_to_inc.keys(), key=lambda n: (n[0], n[1])):
        if node[0] != "junc":
            continue
        inc_eids = node_to_inc[node]
        if len(inc_eids) < 3:
            continue

        jc = junc_centroid[node[1]]
        j_xy = (jc[0], jc[1])
        r_j = jc[2]

        active_inc: List[Tuple[int, bool, np.ndarray, float]] = []
        for raw_eid in inc_eids:
            eid = resolve_eid(raw_eid)
            if eid not in edges:
                continue
            e = edges[eid]
            if e["loop"]:
                continue
            if e["n0"] == node:
                t = outgoing_tangent(e["pts"], True)
                r_m = interior_median_radius(e["pts"], False)
                active_inc.append((eid, True, t, r_m))
            if e["n1"] == node:
                t = outgoing_tangent(e["pts"], False)
                r_m = interior_median_radius(e["pts"], False)
                active_inc.append((eid, False, t, r_m))

        seen_inc = set()
        uniq_inc = []
        for item in active_inc:
            k = (item[0], item[1])
            if k not in seen_inc:
                seen_inc.add(k)
                uniq_inc.append(item)

        if len(uniq_inc) < 3:
            continue

        junction_pts.append(j_xy)

        # Find best collinear pair within 18% width similarity
        best_score = 0.0
        best_pair = None
        for a_i in range(len(uniq_inc)):
            ea, sa, ta, ra = uniq_inc[a_i]
            for b_i in range(a_i + 1, len(uniq_inc)):
                eb, sb, tb, rb = uniq_inc[b_i]
                if ea == eb:
                    continue
                dot = float(np.dot(ta, tb))
                if dot >= -0.72:
                    continue
                if abs(ra - rb) > 0.18 * max(ra, rb):
                    continue
                if dot < best_score:
                    best_score = dot
                    best_pair = (a_i, b_i)

        if best_pair is None:
            # Unpaired junction (e.g. wide stem meeting narrow fork): re-center junction vertex
            # onto the line between ~10m out along the most collinear pair so the 3rd arm doesn't pull it.
            best_any = 0.0
            pair_any = None
            for a_i in range(len(uniq_inc)):
                for b_i in range(a_i + 1, len(uniq_inc)):
                    if uniq_inc[a_i][0] == uniq_inc[b_i][0]:
                        continue
                    dot = float(np.dot(uniq_inc[a_i][2], uniq_inc[b_i][2]))
                    if dot < -0.72 and dot < best_any:
                        best_any = dot
                        pair_any = (a_i, b_i)
            if pair_any is not None:
                ea, sa, _, _ = uniq_inc[pair_any[0]]
                eb, sb, _, _ = uniq_inc[pair_any[1]]
                pa10 = point_at_arc_dist(edges[ea]["pts"], sa, 10.0)
                pb10 = point_at_arc_dist(edges[eb]["pts"], sb, 10.0)
                ab = pb10 - pa10
                l2 = float(ab[0] * ab[0] + ab[1] * ab[1])
                if l2 > 1e-6:
                    j_arr = np.array(j_xy, dtype=np.float64)
                    t_proj = float(np.clip(np.dot(j_arr - pa10, ab) / l2, 0.0, 1.0))
                    new_j = pa10 + t_proj * ab
                    new_jc = (float(new_j[0]), float(new_j[1]), r_j)
                    junc_centroid[node[1]] = new_jc
                    for eid_u, s_u, _, _ in uniq_inc:
                        if s_u:
                            edges[eid_u]["pts"][0] = new_jc
                        else:
                            edges[eid_u]["pts"][-1] = new_jc
            continue

        a_i, b_i = best_pair
        ea, sa, _, _ = uniq_inc[a_i]
        eb, sb, _, _ = uniq_inc[b_i]
        e_a = edges[ea]
        e_b = edges[eb]

        pts_a = list(e_a["pts"])
        other_a = e_a["n1"] if sa else e_a["n0"]
        if sa:
            pts_a.reverse()

        pts_b = list(e_b["pts"])
        other_b = e_b["n1"] if sb else e_b["n0"]
        if not sb:
            pts_b.reverse()

        # Trim pulled skeleton pixels within 1.5 * r_j on both sides of the T/X junction
        trim_d = 1.5 * r_j
        trimmed_a = trim_junction_pull(pts_a, trim_from_end=True, trim_m=trim_d)
        trimmed_b = trim_junction_pull(pts_b, trim_from_end=False, trim_m=trim_d)
        merged_pts = trimmed_a + trimmed_b

        is_loop = other_a == other_b
        new_id = next_eid
        next_eid += 1
        del edges[ea]
        del edges[eb]
        edges[new_id] = {
            "n0": None if is_loop else other_a,
            "n1": None if is_loop else other_b,
            "pts": merged_pts,
            "loop": is_loop,
        }
        merged_into[ea] = new_id
        merged_into[eb] = new_id

        for k_i, (ec, _, _, _) in enumerate(uniq_inc):
            if k_i == a_i or k_i == b_i:
                continue
            raw_snap_links.append((ec, new_id, j_xy))

    for eid in list(edges.keys()):
        e = edges[eid]
        if len(e["pts"]) < 2:
            del edges[eid]
        elif not e["loop"] and chain_length_m(e["pts"]) < 6.0:
            del edges[eid]

    snap_links = []
    for child_raw, parent_raw, j_xy in raw_snap_links:
        c_id = resolve_eid(child_raw)
        p_id = resolve_eid(parent_raw)
        if c_id in edges and p_id in edges and c_id != p_id:
            snap_links.append((c_id, p_id, j_xy))

    return edges, snap_links, junction_pts


def rdp_open(pts: np.ndarray, epsilon: float) -> np.ndarray:
    """Iterative Ramer-Douglas-Peucker simplification for an open 2D polyline."""
    n = len(pts)
    if n <= 2:
        return pts.copy()

    keep = np.zeros(n, dtype=bool)
    keep[0] = True
    keep[-1] = True
    stack = [(0, n - 1)]

    while stack:
        i0, i1 = stack.pop()
        if i1 <= i0 + 1:
            continue
        p0 = pts[i0]
        p1 = pts[i1]
        v = p1 - p0
        vlen = float(np.hypot(v[0], v[1]))
        sub = pts[i0 + 1 : i1]
        if vlen < 1e-8:
            dists = np.hypot(sub[:, 0] - p0[0], sub[:, 1] - p0[1])
        else:
            cross = np.abs(v[0] * (sub[:, 1] - p0[1]) - v[1] * (sub[:, 0] - p0[0]))
            dists = cross / vlen
        rel_idx = int(np.argmax(dists))
        if float(dists[rel_idx]) > epsilon:
            split = i0 + 1 + rel_idx
            keep[split] = True
            stack.append((i0, split))
            stack.append((split, i1))

    return pts[keep]


def rdp_simplify_chain(xy: np.ndarray, is_loop: bool, epsilon: float) -> np.ndarray:
    """Apply RDP simplification (handling closed loops without seam artifacts)."""
    if not is_loop:
        simp = rdp_open(xy, epsilon)
    else:
        if len(xy) <= 4:
            return xy.copy()
        centroid = np.mean(xy, axis=0)
        i0 = int(np.argmax(np.hypot(xy[:, 0] - centroid[0], xy[:, 1] - centroid[1])))
        rotated = np.roll(xy, -i0, axis=0)
        i1 = int(np.argmax(np.hypot(rotated[:, 0] - rotated[0, 0], rotated[:, 1] - rotated[0, 1])))
        if i1 <= 1 or i1 >= len(rotated) - 1:
            simp = rdp_open(np.vstack([rotated, rotated[0:1]]), epsilon)[:-1]
        else:
            arc1 = rdp_open(rotated[: i1 + 1], epsilon)
            arc2 = rdp_open(np.vstack([rotated[i1:], rotated[0:1]]), epsilon)
            simp = np.vstack([arc1[:-1], arc2[:-1]])

    min_pts = 3 if is_loop else 2
    pts = list(simp)
    changed = True
    while changed and len(pts) > min_pts:
        changed = False
        m = len(pts)
        start_i = 0 if is_loop else 1
        end_i = m if is_loop else m - 1
        for i in range(start_i, end_i):
            p_prev = pts[(i - 1) % m]
            p_curr = pts[i]
            p_next = pts[(i + 1) % m]
            u = p_curr - p_prev
            v = p_next - p_curr
            lu = float(np.hypot(u[0], u[1]))
            lv = float(np.hypot(v[0], v[1]))
            if lu < 1e-6 or lv < 1e-6:
                pts.pop(i)
                changed = True
                break
            cos_t = float(np.clip(np.dot(u, v) / (lu * lv), -1.0, 1.0))
            if cos_t > math.cos(math.radians(6.0)):
                w = p_next - p_prev
                lw = float(np.hypot(w[0], w[1]))
                perp = abs(w[0] * (p_curr[1] - p_prev[1]) - w[1] * (p_curr[0] - p_prev[0])) / max(lw, 1e-8)
                if perp < epsilon * 1.15:
                    pts.pop(i)
                    changed = True
                    break

    return np.asarray(pts, dtype=np.float64)


def apply_bezier_fillets(verts: np.ndarray, is_loop: bool) -> np.ndarray:
    """
    Insert G1 quadratic Bezier corner fillets at interior vertices while keeping
    straight spans between fillets as exact 2-point line segments.
    """
    m = len(verts)
    if m < 3:
        return verts.copy()

    out_pts: List[np.ndarray] = []
    if not is_loop:
        out_pts.append(verts[0])
        indices = range(1, m - 1)
    else:
        indices = range(m)

    for i in indices:
        p_prev = verts[(i - 1) % m]
        p_curr = verts[i]
        p_next = verts[(i + 1) % m]

        v_in = p_curr - p_prev
        v_out = p_next - p_curr
        l_prev = float(np.hypot(v_in[0], v_in[1]))
        l_next = float(np.hypot(v_out[0], v_out[1]))
        if l_prev < 1e-4 or l_next < 1e-4:
            out_pts.append(p_curr)
            continue

        u_prev = v_in / l_prev
        u_next = v_out / l_next
        cos_t = float(np.clip(np.dot(u_prev, u_next), -1.0, 1.0))
        theta = math.acos(cos_t)

        if theta < math.radians(2.0):
            out_pts.append(p_curr)
            continue

        t_blend = float(np.clip((theta - math.radians(30.0)) / math.radians(60.0), 0.0, 1.0))
        max_fillet = 26.0 * (1.0 - t_blend) + 14.0 * t_blend
        d = min(0.48 * l_prev, 0.48 * l_next, max_fillet)

        a_pt = p_curr - d * u_prev
        b_pt = p_curr + d * u_next

        arc_est = float(np.hypot(b_pt[0] - a_pt[0], b_pt[1] - a_pt[1])) * 1.15
        n_seg = max(4, int(math.ceil(arc_est / 1.0)))
        for k in range(n_seg + 1):
            t = k / float(n_seg)
            pt = ((1.0 - t) ** 2) * a_pt + (2.0 * (1.0 - t) * t) * p_curr + (t ** 2) * b_pt
            if not out_pts or np.hypot(pt[0] - out_pts[-1][0], pt[1] - out_pts[-1][1]) > 1e-3:
                out_pts.append(pt)

    if not is_loop:
        if np.hypot(verts[-1][0] - out_pts[-1][0], verts[-1][1] - out_pts[-1][1]) > 1e-3:
            out_pts.append(verts[-1])

    return np.asarray(out_pts, dtype=np.float64)


def closest_point_on_polyline(poly: np.ndarray, is_loop: bool, target: np.ndarray) -> np.ndarray:
    n = len(poly)
    if n == 1:
        return poly[0].copy()
    seg_count = n if is_loop else n - 1
    best_d2 = 1e18
    best_pt = poly[0].copy()
    for i in range(seg_count):
        a = poly[i]
        b = poly[(i + 1) % n]
        ab = b - a
        l2 = float(ab[0] * ab[0] + ab[1] * ab[1])
        t = 0.0 if l2 < 1e-10 else float(np.clip(np.dot(target - a, ab) / l2, 0.0, 1.0))
        q = a + t * ab
        d2 = float((q[0] - target[0]) ** 2 + (q[1] - target[1]) ** 2)
        if d2 < best_d2:
            best_d2 = d2
            best_pt = q
    return best_pt


def build_flared_radii(
    xy: np.ndarray,
    r_const: float,
    r_start_target: float,
    r_end_target: float,
    flare_len_m: float = 18.0,
) -> np.ndarray:
    """
    Keep strictly constant `r_const` everywhere, except smoothly flaring over the
    first/last `flare_len_m` when meeting a wider road at a junction.
    """
    n = len(xy)
    r_arr = np.full(n, r_const, dtype=np.float64)
    if n < 2 or (r_start_target <= r_const + 1e-3 and r_end_target <= r_const + 1e-3):
        return r_arr

    diffs = np.diff(xy, axis=0)
    cum = np.concatenate([[0.0], np.cumsum(np.hypot(diffs[:, 0], diffs[:, 1]))])
    total = float(cum[-1])
    if total < 1e-4:
        return r_arr

    if r_start_target > r_const + 1e-3:
        u = np.clip(cum / flare_len_m, 0.0, 1.0)
        w = 1.0 - (u * u * (3.0 - 2.0 * u))
        r_arr = np.maximum(r_arr, r_const + (r_start_target - r_const) * w)

    if r_end_target > r_const + 1e-3:
        dist_end = total - cum
        u = np.clip(dist_end / flare_len_m, 0.0, 1.0)
        w = 1.0 - (u * u * (3.0 - 2.0 * u))
        r_arr = np.maximum(r_arr, r_const + (r_end_target - r_const) * w)

    return r_arr


def build_junction_smooth_field(
    junction_pts: List[Tuple[float, float]],
    h: int,
    w: int,
    sx: float,
    sy: float,
    smooth_k: float,
    inner_r: float = 16.0,
    outer_r: float = 28.0,
) -> np.ndarray:
    """
    Build a spatial smooth-min radius field: full `smooth_k` inside `inner_r` of any
    intersection, smoothly fading to 0.0 at `outer_r`, and 0.0 along straightaways.
    """
    k_field = np.zeros((h, w), dtype=np.float32)
    if smooth_k <= 1e-5 or not junction_pts:
        return k_field

    for jx, jz in junction_pts:
        px_min = max(0, int(math.floor((jx - outer_r) / sx)))
        px_max = min(w - 1, int(math.ceil((jx + outer_r) / sx)))
        py_min = max(0, int(math.floor((jz - outer_r) / sy)))
        py_max = min(h - 1, int(math.ceil((jz + outer_r) / sy)))
        if px_max < px_min or py_max < py_min:
            continue

        gx = np.arange(px_min, px_max + 1, dtype=np.float32) * sx
        gy = np.arange(py_min, py_max + 1, dtype=np.float32) * sy
        d = np.hypot(gx[None, :] - jx, gy[:, None] - jz)
        u = np.clip((d - inner_r) / (outer_r - inner_r), 0.0, 1.0)
        k_loc = smooth_k * (1.0 - u * u * (3.0 - 2.0 * u))
        sub = k_field[py_min : py_max + 1, px_min : px_max + 1]
        k_field[py_min : py_max + 1, px_min : px_max + 1] = np.maximum(sub, k_loc)

    return k_field


def rasterize_road_network_sdf(
    chains: List[Tuple[np.ndarray, np.ndarray, bool]],
    k_field: np.ndarray,
    h: int,
    w: int,
    sx: float,
    sy: float,
    max_smooth_k: float,
) -> np.ndarray:
    """
    Compute exact capsule SDF per chain, then combine chains into a global SDF using
    the junction-local smooth-min field `k_field`.
    """
    global_sdf = np.full((h, w), 1e6, dtype=np.float32)

    for xy, r_arr, is_loop in chains:
        n = len(xy)
        if n < 2:
            continue

        rmax_chain = float(np.max(r_arr))
        pad_m = rmax_chain + max_smooth_k + 4.0
        px_min = max(0, int(math.floor((float(np.min(xy[:, 0])) - pad_m) / sx)))
        px_max = min(w - 1, int(math.ceil((float(np.max(xy[:, 0])) + pad_m) / sx)))
        py_min = max(0, int(math.floor((float(np.min(xy[:, 1])) - pad_m) / sy)))
        py_max = min(h - 1, int(math.ceil((float(np.max(xy[:, 1])) + pad_m) / sy)))
        if px_max < px_min or py_max < py_min:
            continue

        cw = px_max - px_min + 1
        ch = py_max - py_min + 1
        chain_sdf = np.full((ch, cw), 1e6, dtype=np.float32)

        seg_count = n if is_loop else n - 1
        for i in range(seg_count):
            j = (i + 1) % n
            x0, z0 = float(xy[i, 0]), float(xy[i, 1])
            x1, z1 = float(xy[j, 0]), float(xy[j, 1])
            r0, r1 = float(r_arr[i]), float(r_arr[j])
            seg_pad = max(r0, r1) + max_smooth_k + 4.0

            sx_min = max(px_min, int(math.floor((min(x0, x1) - seg_pad) / sx)))
            sx_max = min(px_max, int(math.ceil((max(x0, x1) + seg_pad) / sx)))
            sy_min = max(py_min, int(math.floor((min(z0, z1) - seg_pad) / sy)))
            sy_max = min(py_max, int(math.ceil((max(z0, z1) + seg_pad) / sy)))
            if sx_max < sx_min or sy_max < sy_min:
                continue

            gx = np.arange(sx_min, sx_max + 1, dtype=np.float32) * sx
            gy = np.arange(sy_min, sy_max + 1, dtype=np.float32) * sy
            vx = x1 - x0
            vz = z1 - z0
            len_sq = vx * vx + vz * vz

            dx = gx[None, :] - x0
            dz = gy[:, None] - z0
            t = np.clip((dx * vx + dz * vz) / len_sq, 0.0, 1.0) if len_sq > 1e-8 else np.zeros_like(dx)

            px = x0 + t * vx
            pz = z0 + t * vz
            r_t = r0 + t * (r1 - r0)
            local_sdf = np.hypot(gx[None, :] - px, gy[:, None] - pz) - r_t

            ly0, ly1 = sy_min - py_min, sy_max - py_min + 1
            lx0, lx1 = sx_min - px_min, sx_max - px_min + 1
            chain_sdf[ly0:ly1, lx0:lx1] = np.minimum(chain_sdf[ly0:ly1, lx0:lx1], local_sdf)

        g_sub = global_sdf[py_min : py_max + 1, px_min : px_max + 1]
        k_sub = k_field[py_min : py_max + 1, px_min : px_max + 1]
        has_k = k_sub > 1e-4
        if np.any(has_k):
            out_sub = np.minimum(g_sub, chain_sdf)
            ks = k_sub[has_k]
            gs = g_sub[has_k]
            cs = chain_sdf[has_k]
            h_smin = np.clip(0.5 + 0.5 * (gs - cs) / ks, 0.0, 1.0)
            out_sub[has_k] = gs * (1.0 - h_smin) + cs * h_smin - ks * h_smin * (1.0 - h_smin)
            global_sdf[py_min : py_max + 1, px_min : px_max + 1] = out_sub
        else:
            global_sdf[py_min : py_max + 1, px_min : px_max + 1] = np.minimum(g_sub, chain_sdf)

    return global_sdf


def build_background_materials(s0: np.ndarray, s1: np.ndarray, valid: np.ndarray, passes: int = 32) -> np.ndarray:
    """Build normalized 7-channel non-asphalt background distribution by dilating non-asphalt pixels."""
    h, w, _ = s0.shape
    other7 = np.concatenate([s0[..., 1:4], s1], axis=-1).astype(np.float32)
    other_sum = other7.sum(axis=-1)

    has_bg = (s0[..., 0] < 38) & (other_sum >= 40.0) & valid
    bg7 = np.zeros((h, w, 7), dtype=np.float32)
    bg7[has_bg] = other7[has_bg] / other_sum[has_bg, None]
    known = has_bg.copy()

    for _ in range(passes):
        need = valid & (~known)
        if not np.any(need):
            break
        acc = np.zeros_like(bg7)
        cnt = np.zeros((h, w), dtype=np.float32)

        acc[1:, :, :] += bg7[:-1, :, :] * known[:-1, :, None]
        cnt[1:, :] += known[:-1, :]
        acc[:-1, :, :] += bg7[1:, :, :] * known[1:, :, None]
        cnt[:-1, :] += known[1:, :]
        acc[:, 1:, :] += bg7[:, :-1, :] * known[:, :-1, None]
        cnt[:, 1:] += known[:, :-1]
        acc[:, :-1, :] += bg7[:, 1:, :] * known[:, 1:, None]
        cnt[:, :-1] += known[:, 1:]

        fill = need & (cnt > 0)
        if not np.any(fill):
            break
        bg7[fill] = acc[fill] / cnt[fill, None]
        known[fill] = True

    still_missing = valid & (~known)
    if np.any(still_missing):
        bg7[still_missing, 2] = 1.0

    return bg7


def rebalance_splatmaps(
    s0: np.ndarray,
    s1: np.ndarray,
    new_r: np.ndarray,
    valid: np.ndarray,
) -> Tuple[np.ndarray, np.ndarray]:
    """Set s0[..., 0] = new_r * 255 and rebalance the remaining 7 channels so total = 255."""
    bg7 = build_background_materials(s0, s1, valid)

    other7 = np.concatenate([s0[..., 1:4], s1], axis=-1).astype(np.float32)
    other_sum = other7.sum(axis=-1)

    r_out = np.where(valid, np.clip(new_r, 0.0, 1.0) * 255.0, 0.0)
    rem = np.where(valid, 255.0 - r_out, 0.0)

    has_other = (other_sum >= 40.0) & valid
    out7 = np.zeros_like(other7)
    out7[has_other] = other7[has_other] * (rem[has_other, None] / other_sum[has_other, None])
    use_bg = valid & (~has_other)
    out7[use_bg] = bg7[use_bg] * rem[use_bg, None]

    out_s0 = np.zeros_like(s0)
    out_s1 = np.zeros_like(s1)
    out_s0[..., 0] = np.clip(np.round(r_out), 0, 255).astype(np.uint8)
    out_s0[..., 1:4] = np.clip(np.round(out7[..., :3]), 0, 255).astype(np.uint8)
    out_s1[...] = np.clip(np.round(out7[..., 3:]), 0, 255).astype(np.uint8)
    return out_s0, out_s1


def filter_trees_off_roads(
    trees_backup: Path,
    trees_out: Path,
    global_sdf: np.ndarray,
    s0_orig: np.ndarray,
    dry_run: bool,
) -> Tuple[int, int]:
    """
    Remove tree instances whose trunks fall on asphalt or curbs.
    Returns (kept_count, removed_count).
    """
    h, w = global_sdf.shape
    half_w = WORLD_W_M * 0.5
    half_h = WORLD_H_M * 0.5

    kept_lines: List[str] = []
    total_count = 0
    removed_count = 0

    with trees_backup.open("r", encoding="utf-8") as f:
        for raw_line in f:
            line = raw_line.strip()
            if not line or line.startswith("#"):
                continue
            parts = line.split()
            if len(parts) < 5:
                continue
            total_count += 1
            wx, wy, wz, sc, yaw = float(parts[0]), float(parts[1]), float(parts[2]), float(parts[3]), float(parts[4])

            fx = ((wx + half_w) / WORLD_W_M) * float(w - 1)
            fz = ((wz + half_h) / WORLD_H_M) * float(h - 1)

            x0 = max(0, min(w - 2, int(math.floor(fx))))
            z0 = max(0, min(h - 2, int(math.floor(fz))))
            tx = max(0.0, min(1.0, fx - x0))
            tz = max(0.0, min(1.0, fz - z0))

            sdf_m = (
                (global_sdf[z0, x0] * (1.0 - tx) + global_sdf[z0, x0 + 1] * tx) * (1.0 - tz)
                + (global_sdf[z0 + 1, x0] * (1.0 - tx) + global_sdf[z0 + 1, x0 + 1] * tx) * tz
            )

            nx = max(0, min(w - 1, int(round(fx))))
            nz = max(0, min(h - 1, int(round(fz))))
            on_sec_asph = s0_orig[nz, nx, 1] >= ASPHALT_ISO_U8

            min_clearance = max(0.85, 0.45 * sc + 0.40)
            if sdf_m < min_clearance or on_sec_asph:
                removed_count += 1
                continue

            kept_lines.append(line)

    if not dry_run:
        with trees_out.open("w", encoding="utf-8", newline="\n") as f:
            f.write(f"# {len(kept_lines)} tree instances: world_x world_y world_z scale yaw\n")
            for ln in kept_lines:
                f.write(ln + "\n")

    return len(kept_lines), removed_count


def save_preview(
    old_mask: np.ndarray,
    new_mask: np.ndarray,
    sat_path: Path,
    out_path: Path,
) -> None:
    h, w = old_mask.shape
    if sat_path.exists():
        sat = Image.open(sat_path).convert("RGB").resize((w, h), Image.Resampling.BILINEAR)
        base = (np.asarray(sat, dtype=np.float32) * 0.45).astype(np.float32)
    else:
        base = np.full((h, w, 3), 30.0, dtype=np.float32)

    kept = old_mask & new_mask
    removed = old_mask & (~new_mask)
    added = (~old_mask) & new_mask

    def blend(color: Tuple[float, float, float], m: np.ndarray, alpha: float = 0.78) -> None:
        base[m] = base[m] * (1.0 - alpha) + np.array(color, dtype=np.float32) * alpha

    blend((45.0, 140.0, 255.0), removed, 0.80)
    blend((50.0, 220.0, 95.0), kept, 0.72)
    blend((255.0, 70.0, 70.0), added, 0.85)

    out_img = Image.fromarray(np.clip(np.round(base), 0, 255).astype(np.uint8), mode="RGB")
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_img.save(out_path)


def main() -> None:
    parser = argparse.ArgumentParser(description="Civil-engineered road normalization in splatmap_0.png")
    parser.add_argument("--width-scale", type=float, default=0.86, help="Multiplicative width reduction factor (default: 0.86)")
    parser.add_argument("--width-trim", type=float, default=0.15, help="Additional half-width trim in meters (default: 0.15)")
    parser.add_argument("--min-half-width", type=float, default=3.8, help="Minimum road half-width in meters (default: 3.8)")
    parser.add_argument("--max-half-width", type=float, default=13.0, help="Maximum road half-width in meters (default: 13.0)")
    parser.add_argument("--rdp-epsilon", type=float, default=2.6, help="RDP simplification tolerance in meters (default: 2.6)")
    parser.add_argument("--prune-factor", type=float, default=1.8, help="Spur pruning multiplier relative to junction radius (default: 1.8)")
    parser.add_argument("--sdf-ramp", type=float, default=3.4, help="Linear SDF ramp width in meters centered at 0.45 (default: 3.4)")
    parser.add_argument("--junction-smooth-k", type=float, default=5.5, help="Intersection corner rounding radius in meters (default: 5.5)")
    parser.add_argument("--no-trees", action="store_true", help="Do not filter trees in data/terrain/trees.txt")
    parser.add_argument("--preview", type=Path, default=DEFAULT_PREVIEW, help="Output preview PNG path")
    parser.add_argument("--restore", action="store_true", help="Restore splatmaps and trees from backups and exit")
    parser.add_argument("--dry-run", action="store_true", help="Generate preview and stats without overwriting files")
    args = parser.parse_args()

    t0 = time.perf_counter()

    if args.restore:
        restore_backups(DEFAULT_SPLAT0, DEFAULT_SPLAT1, DEFAULT_TREES)
        return

    if not DEFAULT_SPLAT0.exists() or not DEFAULT_SPLAT1.exists():
        raise FileNotFoundError(f"Missing {DEFAULT_SPLAT0} or {DEFAULT_SPLAT1}")

    trees_arg = None if args.no_trees else DEFAULT_TREES
    b0, b1, bt = ensure_backups(DEFAULT_SPLAT0, DEFAULT_SPLAT1, trees_arg)
    s0 = np.asarray(Image.open(b0).convert("RGBA"), dtype=np.uint8)
    s1 = np.asarray(Image.open(b1).convert("RGBA"), dtype=np.uint8)

    h, w, _ = s0.shape
    sx = WORLD_W_M / float(w)
    sy = WORLD_H_M / float(h)
    px_area_m2 = sx * sy

    valid = (s0.astype(np.int32).sum(axis=-1) + s1.astype(np.int32).sum(axis=-1)) > 5
    orig_mask = (s0[..., 0] >= ASPHALT_ISO_U8) & valid

    # Preserve narrow road medians (< 25 px holes only) and clean isolated specks (< 50 px)
    holes_removed = ~filter_small_components(~orig_mask, min_area=25, connectivity=4)
    clean_mask = filter_small_components(holes_removed, min_area=50, connectivity=8)

    edt_m = compute_metric_edt(clean_mask, sx, sy)
    skel = zhang_suen_thinning(clean_mask)

    edges_by_id, snap_links, junction_pts = extract_and_pair_road_graph(skel, edt_m, sx, sy, args.prune_factor)

    smoothed_xy: Dict[int, np.ndarray] = {}
    const_radii: Dict[int, float] = {}
    is_loops: Dict[int, bool] = {}
    before_half_widths: List[float] = []
    after_half_widths: List[float] = []

    for eid, e in edges_by_id.items():
        pts = e["pts"]
        loop = e["loop"]
        r_med = interior_median_radius(pts, loop)
        r_const = float(np.clip(r_med * args.width_scale - args.width_trim, args.min_half_width, args.max_half_width))

        xy_raw = np.asarray(pts, dtype=np.float64)[:, :2]
        rdp_verts = rdp_simplify_chain(xy_raw, loop, args.rdp_epsilon)
        xy_smooth = apply_bezier_fillets(rdp_verts, loop)

        smoothed_xy[eid] = xy_smooth
        const_radii[eid] = r_const
        is_loops[eid] = loop
        before_half_widths.append(r_med)
        after_half_widths.append(r_const)

    # Track endpoint width targets for smooth 18m flare where a narrower road joins a wider one
    start_target_r: Dict[int, float] = {eid: const_radii[eid] for eid in edges_by_id}
    end_target_r: Dict[int, float] = {eid: const_radii[eid] for eid in edges_by_id}

    node_eids: Dict[tuple, List[int]] = defaultdict(list)
    for eid, e in edges_by_id.items():
        if not e["loop"]:
            node_eids[e["n0"]].append(eid)
            node_eids[e["n1"]].append(eid)

    for node, eids in node_eids.items():
        if node[0] != "junc" or len(eids) < 2:
            continue
        max_r = max(const_radii[eid] for eid in eids)
        for eid in eids:
            rc = const_radii[eid]
            if max_r > rc:
                target = min(max_r, rc * 1.45)
                if edges_by_id[eid]["n0"] == node:
                    start_target_r[eid] = max(start_target_r[eid], target)
                if edges_by_id[eid]["n1"] == node:
                    end_target_r[eid] = max(end_target_r[eid], target)

    # Snap side-branch endpoints cleanly onto smoothed parent through-roads & flare if parent is wider
    for child_eid, parent_eid, j_xy in snap_links:
        if child_eid not in smoothed_xy or parent_eid not in smoothed_xy:
            continue
        c_xy = smoothed_xy[child_eid]
        if len(c_xy) < 2 or is_loops[child_eid]:
            continue
        j_arr = np.array(j_xy, dtype=np.float64)
        d_start = float(np.hypot(c_xy[0, 0] - j_arr[0], c_xy[0, 1] - j_arr[1]))
        d_end = float(np.hypot(c_xy[-1, 0] - j_arr[0], c_xy[-1, 1] - j_arr[1]))
        if min(d_start, d_end) > 25.0:
            continue

        p_xy = smoothed_xy[parent_eid]
        p_loop = is_loops[parent_eid]
        snap_pt = closest_point_on_polyline(p_xy, p_loop, j_arr)

        rc = const_radii[child_eid]
        rp = const_radii[parent_eid]
        flare_target = min(rp, rc * 1.45) if rp > rc else rc

        c_xy = c_xy.copy()
        if d_start <= d_end:
            c_xy[0] = snap_pt
            if len(c_xy) > 2 and np.hypot(c_xy[1, 0] - snap_pt[0], c_xy[1, 1] - snap_pt[1]) < 2.0:
                c_xy = np.vstack([c_xy[0:1], c_xy[2:]])
            start_target_r[child_eid] = max(start_target_r[child_eid], flare_target)
        else:
            c_xy[-1] = snap_pt
            if len(c_xy) > 2 and np.hypot(c_xy[-2, 0] - snap_pt[0], c_xy[-2, 1] - snap_pt[1]) < 2.0:
                c_xy = np.vstack([c_xy[:-2], c_xy[-1:]])
            end_target_r[child_eid] = max(end_target_r[child_eid], flare_target)
        smoothed_xy[child_eid] = c_xy

    final_chains: List[Tuple[np.ndarray, np.ndarray, bool]] = []
    for eid in sorted(smoothed_xy.keys()):
        xy = smoothed_xy[eid]
        rc = const_radii[eid]
        if is_loops[eid]:
            r_arr = np.full(len(xy), rc, dtype=np.float64)
        else:
            r_arr = build_flared_radii(xy, rc, start_target_r[eid], end_target_r[eid], flare_len_m=18.0)
        final_chains.append((xy, r_arr, is_loops[eid]))

    k_field = build_junction_smooth_field(junction_pts, h, w, sx, sy, args.junction_smooth_k)
    global_sdf = rasterize_road_network_sdf(final_chains, k_field, h, w, sx, sy, args.junction_smooth_k)

    new_r = np.where(valid, np.clip(ASPHALT_ISO - global_sdf / args.sdf_ramp, 0.0, 1.0), 0.0).astype(np.float32)
    new_mask = (new_r >= ASPHALT_ISO) & valid

    save_preview(orig_mask, new_mask, DEFAULT_SAT, args.preview)

    if not args.dry_run:
        out_s0, out_s1 = rebalance_splatmaps(s0, s1, new_r, valid)
        Image.fromarray(out_s0, mode="RGBA").save(DEFAULT_SPLAT0)
        Image.fromarray(out_s1, mode="RGBA").save(DEFAULT_SPLAT1)

    tree_msg = "skipped (--no-trees)"
    if bt is not None:
        kept_t, rem_t = filter_trees_off_roads(bt, DEFAULT_TREES, global_sdf, s0, args.dry_run)
        tree_msg = f"kept={kept_t}, removed={rem_t} (from {kept_t + rem_t})"

    elapsed = time.perf_counter() - t0
    old_px = int(orig_mask.sum())
    new_px = int(new_mask.sum())
    old_area = old_px * px_area_m2
    new_area = new_px * px_area_m2
    pct_change = 100.0 * (new_px - old_px) / max(1, old_px)

    b_arr = np.asarray(before_half_widths, dtype=np.float64) if before_half_widths else np.array([0.0])
    a_arr = np.asarray(after_half_widths, dtype=np.float64) if after_half_widths else np.array([0.0])

    print(f"Done in {elapsed:.2f}s ({'DRY RUN' if args.dry_run else 'APPLIED'})")
    print(f"  Chains after pairing   : {len(final_chains)} (junctions: {len(junction_pts)}, snapped: {len(snap_links)})")
    print(f"  Original asphalt       : {old_px:7d} px ({old_area:,.0f} m^2)")
    print(f"  Normalized asphalt     : {new_px:7d} px ({new_area:,.0f} m^2) [{pct_change:+.1f}%]")
    print(f"  Chain width before (m) : median={2*np.median(b_arr):.2f}m, p90={2*np.percentile(b_arr, 90):.2f}m")
    print(f"  Chain width after  (m) : median={2*np.median(a_arr):.2f}m, p90={2*np.percentile(a_arr, 90):.2f}m")
    print(f"  Trees (trees.txt)      : {tree_msg}")
    print(f"  Preview saved to       : {args.preview}")


if __name__ == "__main__":
    main()
