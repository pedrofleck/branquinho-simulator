"""
Extract one side of `o Railing` from data/ponte/barragem.obj into
data/ponte/guarda_peito.obj and place guardrail segments along both curbs
of the straight dam road (from Ponte #11 to the end of the dam) in
data/terrain/props.txt.
"""

import argparse
import math
import os
import numpy as np
from PIL import Image, ImageDraw

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BARRAGEM_OBJ = os.path.join(ROOT, "data", "ponte", "barragem.obj")
GUARDA_OBJ = os.path.join(ROOT, "data", "ponte", "guarda_peito.obj")
PONTE_SEM_GUARDA_OBJ = os.path.join(ROOT, "data", "ponte", "ponte_sem_guarda.obj")
SP0_PATH = os.path.join(ROOT, "data", "terrain", "splatmap_0.png")
SP1_PATH = os.path.join(ROOT, "data", "terrain", "splatmap_1.png")
PROPS_PATH = os.path.join(ROOT, "data", "terrain", "props.txt")

WORLD_W = 1930.0
WORLD_H = 1703.0
WORLD_X_MIN = -965.0
WORLD_Z_MIN = -851.5

BRIDGE_X = -135.61
BRIDGE_Z = 194.85
BRIDGE_ROT_DEG = 53.35
BRIDGE_SCALE = 1.50

RAIL_SCALE = 1.50
RAIL_BASE_LEN = 10.0  # local Z in [-5, +5]
RAIL_WORLD_LEN = RAIL_BASE_LEN * RAIL_SCALE  # 15.0 m
CURB_INWARD_OFFSET = 0.08  # half of kCurbWidth (0.16 m): centers railing on curb top
CURB_Y_OFFSET = 0.10       # compensates kCurbHeight (0.10 m) recess on asphalt edge


def extract_guarda_peito_obj():
    verts = []
    uvs = []
    norms = []
    selected_faces = []
    in_railing = False

    with open(BARRAGEM_OBJ, "r", encoding="utf-8") as f:
        for line in f:
            s = line.strip()
            if s.startswith("v "):
                verts.append([float(x) for x in s.split()[1:4]])
            elif s.startswith("vt "):
                uvs.append([float(x) for x in s.split()[1:3]])
            elif s.startswith("vn "):
                norms.append([float(x) for x in s.split()[1:4]])
            elif s.startswith("o "):
                in_railing = (s == "o Railing")
            elif in_railing and s.startswith("f "):
                tokens = s.split()[1:]
                tri = []
                all_pos_x = True
                for tok in tokens:
                    parts = tok.split("/")
                    vi = int(parts[0]) - 1
                    ti = int(parts[1]) - 1 if len(parts) > 1 and parts[1] else -1
                    ni = int(parts[2]) - 1 if len(parts) > 2 and parts[2] else -1
                    if verts[vi][0] <= 0.0:
                        all_pos_x = False
                    tri.append((vi, ti, ni))
                if all_pos_x:
                    selected_faces.append(tri)

    v_map, vt_map, vn_map = {}, {}, {}
    out_v, out_vt, out_vn, out_f = [], [], [], []

    for tri in selected_faces:
        f_tokens = []
        for vi, ti, ni in tri:
            if vi not in v_map:
                v_map[vi] = len(out_v) + 1
                vx, vy, vz = verts[vi]
                # Center X around 0 (mean of [2.750, 2.875] = 2.8125), shift base Y to 0 (1.062)
                out_v.append((vx - 2.8125, vy - 1.062, vz))
            if ti >= 0 and ti not in vt_map:
                vt_map[ti] = len(out_vt) + 1
                out_vt.append(uvs[ti])
            if ni >= 0 and ni not in vn_map:
                vn_map[ni] = len(out_vn) + 1
                out_vn.append(norms[ni])

            n_vi = v_map[vi]
            n_ti = vt_map[ti] if ti >= 0 else ""
            n_ni = vn_map[ni] if ni >= 0 else ""
            if ti >= 0 and ni >= 0:
                f_tokens.append(f"{n_vi}/{n_ti}/{n_ni}")
            elif ti >= 0:
                f_tokens.append(f"{n_vi}/{n_ti}")
            elif ni >= 0:
                f_tokens.append(f"{n_vi}//{n_ni}")
            else:
                f_tokens.append(f"{n_vi}")
        out_f.append(f_tokens)

    arr_v = np.array(out_v)
    print(
        f"Extracted {GUARDA_OBJ}: {len(out_v)} verts, {len(out_f)} faces, "
        f"bbox=[{arr_v.min(axis=0).round(3)} .. {arr_v.max(axis=0).round(3)}]"
    )

    with open(GUARDA_OBJ, "w", encoding="utf-8") as f:
        f.write("# Extracted single side railing from barragem.obj\n")
        f.write("mtllib barragem.mtl\n")
        f.write("o GuardaPeito\n")
        for x, y, z in out_v:
            f.write(f"v {x:.6f} {y:.6f} {z:.6f}\n")
        for u, v in out_vt:
            f.write(f"vt {u:.6f} {v:.6f}\n")
        for nx, ny, nz in out_vn:
            f.write(f"vn {nx:.6f} {ny:.6f} {nz:.6f}\n")
        f.write("usemtl concreto\n")
        for f_tokens in out_f:
            f.write("f " + " ".join(f_tokens) + "\n")


def extract_ponte_sem_guarda_obj():
    verts, uvs, norms = [], [], []
    faces_by_mtl = []  # (mtl_name, [(vi, ti, ni), ...])
    cur_mtl = "concreto"
    in_ponte = False

    with open(BARRAGEM_OBJ, "r", encoding="utf-8") as f:
        for line in f:
            s = line.strip()
            if s.startswith("v "):
                verts.append([float(x) for x in s.split()[1:4]])
            elif s.startswith("vt "):
                uvs.append([float(x) for x in s.split()[1:3]])
            elif s.startswith("vn "):
                norms.append([float(x) for x in s.split()[1:4]])
            elif s.startswith("o "):
                in_ponte = (s == "o Ponte")
            elif in_ponte and s.startswith("usemtl "):
                cur_mtl = s.split(None, 1)[1]
            elif in_ponte and s.startswith("f "):
                tri = []
                for tok in s.split()[1:]:
                    parts = tok.split("/")
                    vi = int(parts[0]) - 1
                    ti = int(parts[1]) - 1 if len(parts) > 1 and parts[1] else -1
                    ni = int(parts[2]) - 1 if len(parts) > 2 and parts[2] else -1
                    tri.append((vi, ti, ni))
                faces_by_mtl.append((cur_mtl, tri))

    v_map, vt_map, vn_map = {}, {}, {}
    out_v, out_vt, out_vn = [], [], []
    out_faces = []

    for mtl, tri in faces_by_mtl:
        f_tokens = []
        for vi, ti, ni in tri:
            if vi not in v_map:
                v_map[vi] = len(out_v) + 1
                out_v.append(verts[vi])
            if ti >= 0 and ti not in vt_map:
                vt_map[ti] = len(out_vt) + 1
                out_vt.append(uvs[ti])
            if ni >= 0 and ni not in vn_map:
                vn_map[ni] = len(out_vn) + 1
                out_vn.append(norms[ni])

            n_vi = v_map[vi]
            n_ti = vt_map[ti] if ti >= 0 else ""
            n_ni = vn_map[ni] if ni >= 0 else ""
            if ti >= 0 and ni >= 0:
                f_tokens.append(f"{n_vi}/{n_ti}/{n_ni}")
            elif ti >= 0:
                f_tokens.append(f"{n_vi}/{n_ti}")
            elif ni >= 0:
                f_tokens.append(f"{n_vi}//{n_ni}")
            else:
                f_tokens.append(f"{n_vi}")
        out_faces.append((mtl, f_tokens))

    arr_v = np.array(out_v)
    print(
        f"Extracted {PONTE_SEM_GUARDA_OBJ}: {len(out_v)} verts, {len(out_faces)} faces, "
        f"bbox=[{arr_v.min(axis=0).round(3)} .. {arr_v.max(axis=0).round(3)}]"
    )

    with open(PONTE_SEM_GUARDA_OBJ, "w", encoding="utf-8") as f:
        f.write("# Extracted bridge deck/structure without railings from barragem.obj\n")
        f.write("mtllib barragem.mtl\n")
        f.write("o Ponte\n")
        for x, y, z in out_v:
            f.write(f"v {x:.6f} {y:.6f} {z:.6f}\n")
        for u, v in out_vt:
            f.write(f"vt {u:.6f} {v:.6f}\n")
        for nx, ny, nz in out_vn:
            f.write(f"vn {nx:.6f} {ny:.6f} {nz:.6f}\n")
        last_mtl = None
        for mtl, f_tokens in out_faces:
            if mtl != last_mtl:
                f.write(f"usemtl {mtl}\n")
                last_mtl = mtl
            f.write("f " + " ".join(f_tokens) + "\n")


def fix_dam_end_curb_splatmap():
    """Remove stray asph_sec (G) smear touching the dam exit curb in X in [-16, 24], Z in [270, 290]."""
    sp0 = np.array(Image.open(SP0_PATH))
    h_sp, w_sp = sp0.shape[:2]
    x0 = max(0, int(math.floor((-16.0 - WORLD_X_MIN) / WORLD_W * (w_sp - 1))))
    x1 = min(w_sp, int(math.ceil((24.0 - WORLD_X_MIN) / WORLD_W * (w_sp - 1))) + 1)
    z0 = max(0, int(math.floor((270.0 - WORLD_Z_MIN) / WORLD_H * (h_sp - 1))))
    z1 = min(h_sp, int(math.ceil((290.0 - WORLD_Z_MIN) / WORLD_H * (h_sp - 1))) + 1)

    roi = sp0[z0:z1, x0:x1]
    mask = roi[:, :, 1] > 0
    count = int(np.sum(mask))
    if count > 0:
        g_vals = roi[:, :, 1][mask].astype(np.int32)
        a_vals = roi[:, :, 3][mask].astype(np.int32)
        roi[:, :, 3][mask] = np.clip(a_vals + g_vals, 0, 255).astype(np.uint8)
        roi[:, :, 1][mask] = 0
        Image.fromarray(sp0).save(SP0_PATH)
    print(f"Cleaned stray asph_sec pixels in dam exit ROI: {count}")


def bilinear_asph_r(sp0_f: np.ndarray, wx: np.ndarray, wz: np.ndarray) -> np.ndarray:
    h_sp, w_sp = sp0_f.shape[:2]
    fx = (wx - WORLD_X_MIN) / WORLD_W * (w_sp - 1)
    fz = (wz - WORLD_Z_MIN) / WORLD_H * (h_sp - 1)
    x0 = np.clip(np.floor(fx).astype(int), 0, w_sp - 2)
    z0 = np.clip(np.floor(fz).astype(int), 0, h_sp - 2)
    tx = fx - x0
    tz = fz - z0
    v00 = sp0_f[z0, x0, 0] / 255.0
    v10 = sp0_f[z0, x0 + 1, 0] / 255.0
    v01 = sp0_f[z0 + 1, x0, 0] / 255.0
    v11 = sp0_f[z0 + 1, x0 + 1, 0] / 255.0
    return (1.0 - tz) * ((1.0 - tx) * v00 + tx * v10) + tz * ((1.0 - tx) * v01 + tx * v11)


def fit_straight_line(pts: np.ndarray, ref_dir: np.ndarray):
    mean = pts.mean(axis=0)
    _, _, vt = np.linalg.svd(pts - mean)
    d = vt[0]
    if float(np.dot(d, ref_dir)) < 0.0:
        d = -d
    d = d / float(np.linalg.norm(d))
    n = np.array([d[1], -d[0]])
    res = np.dot(pts - mean, n)
    rms = float(np.sqrt(np.mean(res ** 2)))
    return mean, d, float(np.abs(res).max()), rms


def generate_dam_guardrail_instances(preview_path: str = None):
    sp0 = np.array(Image.open(SP0_PATH))
    sp1 = np.array(Image.open(SP1_PATH))
    sp0_f = sp0.astype(np.float64)

    # Dam straight direction from Ponte #11 front end toward (-12.0, 278.0)
    b_rot = math.radians(BRIDGE_ROT_DEG)
    b_az = np.array([math.sin(b_rot), math.cos(b_rot)])
    p_bridge_end = np.array([BRIDGE_X, BRIDGE_Z]) + b_az * (5.0 * BRIDGE_SCALE)

    p_fit_end = np.array([-12.0, 278.0])
    vec = p_fit_end - p_bridge_end
    fit_len = float(np.linalg.norm(vec))
    u_dir = vec / fit_len
    u_perp = np.array([u_dir[1], -u_dir[0]])  # +u_perp = water side (left), -u_perp = bank side (right)

    left_pts, right_pts = [], []
    ts = np.linspace(-8.0, 8.0, 1601)  # 1 cm resolution
    for s in np.linspace(5.0, fit_len - 5.0, 40):
        c = p_bridge_end + u_dir * s
        pts = c[None, :] + ts[:, None] * u_perp[None, :]
        a = bilinear_asph_r(sp0_f, pts[:, 0], pts[:, 1])
        idx = np.where(a >= 0.45)[0]
        if len(idx) > 0:
            right_pts.append(c + u_perp * ts[idx[0]])
            left_pts.append(c + u_perp * ts[idx[-1]])

    left_mean, left_dir, left_max_dev, left_rms = fit_straight_line(np.array(left_pts), u_dir)
    right_mean, right_dir, right_max_dev, right_rms = fit_straight_line(np.array(right_pts), u_dir)

    print(
        f"Left (water) curb fit:  angle={math.degrees(math.atan2(left_dir[0], left_dir[1])) % 360:.3f} deg, "
        f"max_dev={left_max_dev:.4f} m, rms={left_rms:.4f} m"
    )
    print(
        f"Right (bank) curb fit:  angle={math.degrees(math.atan2(right_dir[0], right_dir[1])) % 360:.3f} deg, "
        f"max_dev={right_max_dev:.4f} m, rms={right_rms:.4f} m"
    )

    # Find exact end of straight dam where both edges stay within 0.15 m of their fitted lines
    s_max = fit_len
    for s in np.arange(fit_len - 5.0, fit_len + 30.0, 1.0):
        c = p_bridge_end + u_dir * s
        pts = c[None, :] + ts[:, None] * u_perp[None, :]
        a = bilinear_asph_r(sp0_f, pts[:, 0], pts[:, 1])
        idx = np.where(a >= 0.45)[0]
        if len(idx) == 0:
            s_max = s
            break
        p_r = c + u_perp * ts[idx[0]]
        p_l = c + u_perp * ts[idx[-1]]
        n_l = np.array([left_dir[1], -left_dir[0]])
        n_r = np.array([right_dir[1], -right_dir[0]])
        dev_l = abs(float(np.dot(p_l - left_mean, n_l)))
        dev_r = abs(float(np.dot(p_r - right_mean, n_r)))
        if dev_l > 0.15 or dev_r > 0.15:
            s_max = s
            break

    n_segs = int(math.floor(s_max / RAIL_WORLD_LEN))
    print(f"Straight dam ends at s={s_max:.1f} m -> {n_segs} segments/side ({n_segs * RAIL_WORLD_LEN:.1f} m)")

    placements = []  # (world_x, world_z, rot_deg, side_label)
    # Inward normals: for left (+u_perp), inward is -u_perp; for right (-u_perp), inward is +u_perp
    side_configs = [
        ("water", left_mean, left_dir, -1.0),
        ("bank", right_mean, right_dir, +1.0),
    ]
    for label, line_mean, line_dir, inward_sign in side_configs:
        inward_n = np.array([line_dir[1], -line_dir[0]]) * inward_sign
        line_start = line_mean + line_dir * float(np.dot(p_bridge_end - line_mean, line_dir))
        line_start = line_start + inward_n * CURB_INWARD_OFFSET
        rot_deg = math.degrees(math.atan2(line_dir[0], line_dir[1])) % 360.0
        for i in range(n_segs):
            s_mid = (i + 0.5) * RAIL_WORLD_LEN
            mid = line_start + line_dir * s_mid
            placements.append((float(mid[0]), float(mid[1]), float(rot_deg), label))

    # Update props.txt idempotently (remove old guarda_peito lines, append new)
    kept_lines = []
    max_id = 0
    with open(PROPS_PATH, "r", encoding="utf-8") as f:
        for line in f:
            s = line.strip()
            if s and not s.startswith("#"):
                parts = s.split()
                if len(parts) >= 2 and parts[1] == "guarda_peito":
                    continue
                try:
                    max_id = max(max_id, int(parts[0]))
                except ValueError:
                    pass
            kept_lines.append(line.rstrip("\r\n"))

    next_id = max_id + 1
    for wx, wz, rot_deg, _ in placements:
        kept_lines.append(
            f"{next_id} guarda_peito {wx:.2f} {wz:.2f} {CURB_Y_OFFSET:.2f} {rot_deg:.2f} {RAIL_SCALE:.2f}"
        )
        next_id += 1

    with open(PROPS_PATH, "w", encoding="utf-8") as f:
        f.write("\n".join(kept_lines) + "\n")

    print(f"Updated {PROPS_PATH}: added {len(placements)} guarda_peito instances (IDs {max_id + 1}..{next_id - 1})")

    if preview_path:
        h_sp, w_sp = sp0.shape[:2]
        x0, x1 = int((-160.0 - WORLD_X_MIN) / WORLD_W * (w_sp - 1)), int((15.0 - WORLD_X_MIN) / WORLD_W * (w_sp - 1))
        z0, z1 = int((170.0 - WORLD_Z_MIN) / WORLD_H * (h_sp - 1)), int((310.0 - WORLD_Z_MIN) / WORLD_H * (h_sp - 1))
        rgb = np.zeros((z1 - z0, x1 - x0, 3), dtype=np.uint8)
        rgb[:] = [45, 55, 45]
        rgb[sp1[z0:z1, x0:x1, 2] >= 80] = [30, 110, 220]
        rgb[sp0[z0:z1, x0:x1, 0] >= 115] = [90, 90, 95]

        im = Image.fromarray(rgb)
        draw = ImageDraw.Draw(im)

        def to_px(wx, wz):
            px = (wx - WORLD_X_MIN) / WORLD_W * (w_sp - 1) - x0
            pz = (wz - WORLD_Z_MIN) / WORLD_H * (h_sp - 1) - z0
            return (px, pz)

        # Draw Ponte #11 outline
        b_ax = np.array([math.cos(b_rot), -math.sin(b_rot)])
        bc = np.array([BRIDGE_X, BRIDGE_Z])
        b_corners = [
            bc - b_ax * (2.875 * BRIDGE_SCALE) - b_az * (5.0 * BRIDGE_SCALE),
            bc + b_ax * (2.875 * BRIDGE_SCALE) - b_az * (5.0 * BRIDGE_SCALE),
            bc + b_ax * (2.875 * BRIDGE_SCALE) + b_az * (5.0 * BRIDGE_SCALE),
            bc - b_ax * (2.875 * BRIDGE_SCALE) + b_az * (5.0 * BRIDGE_SCALE),
        ]
        draw.polygon([to_px(c[0], c[1]) for c in b_corners], outline=(0, 255, 0))

        # Draw guarda_peito segments
        for wx, wz, rot_deg, label in placements:
            r = math.radians(rot_deg)
            ax = np.array([math.cos(r), -math.sin(r)])
            az = np.array([math.sin(r), math.cos(r)])
            c = np.array([wx, wz])
            pts = [
                c - ax * (0.165 * RAIL_SCALE) - az * (5.0 * RAIL_SCALE),
                c + ax * (0.165 * RAIL_SCALE) - az * (5.0 * RAIL_SCALE),
                c + ax * (0.165 * RAIL_SCALE) + az * (5.0 * RAIL_SCALE),
                c - ax * (0.165 * RAIL_SCALE) + az * (5.0 * RAIL_SCALE),
            ]
            color = (255, 220, 40) if label == "water" else (255, 140, 40)
            draw.polygon([to_px(p[0], p[1]) for p in pts], fill=color, outline=(255, 255, 255))

        os.makedirs(os.path.dirname(os.path.abspath(preview_path)), exist_ok=True)
        im.save(preview_path)
        print(f"Saved preview: {preview_path}")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--preview", type=str, default=None)
    args = parser.parse_args()
    fix_dam_end_curb_splatmap()
    extract_guarda_peito_obj()
    extract_ponte_sem_guarda_obj()
    generate_dam_guardrail_instances(args.preview)


if __name__ == "__main__":
    main()
