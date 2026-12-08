import io
import json
import math
import os
import shutil
import struct
import subprocess
import tempfile
import zipfile
import zlib
import numpy as np
from PIL import Image

REPO_ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
TREES_DIR = os.path.join(REPO_ROOT, "data", "trees")
MODELS_DIR = os.path.join(TREES_DIR, "models")
TEX_DIR = os.path.join(MODELS_DIR, "textures")
TERRAIN_DIR = os.path.join(REPO_ROOT, "data", "terrain")


def ensure_dirs():
    os.makedirs(MODELS_DIR, exist_ok=True)
    os.makedirs(TEX_DIR, exist_ok=True)


# ---------------------------------------------------------------------------
# Math helpers
# ---------------------------------------------------------------------------
def quat_to_mat4(q):
    x, y, z, w = q
    xx, yy, zz = x * x, y * y, z * z
    xy, xz, yz = x * y, x * z, y * z
    wx, wy, wz = w * x, w * y, w * z
    return np.array([
        [1 - 2 * (yy + zz), 2 * (xy - wz), 2 * (xz + wy), 0.0],
        [2 * (xy + wz), 1 - 2 * (xx + zz), 2 * (yz - wx), 0.0],
        [2 * (xz - wy), 2 * (yz + wx), 1 - 2 * (xx + yy), 0.0],
        [0.0, 0.0, 0.0, 1.0],
    ], dtype=np.float64)


def node_local_matrix(node):
    if "matrix" in node:
        return np.array(node["matrix"], dtype=np.float64).reshape(4, 4).T
    t = node.get("translation", [0.0, 0.0, 0.0])
    r = node.get("rotation", [0.0, 0.0, 0.0, 1.0])
    s = node.get("scale", [1.0, 1.0, 1.0])
    T = np.eye(4, dtype=np.float64)
    T[:3, 3] = t
    R = quat_to_mat4(r)
    S = np.diag([s[0], s[1], s[2], 1.0])
    return T @ R @ S


def normalize_and_write_obj(obj_path, mtl_path, parts, target_height=None):
    """
    parts: list of dicts {name, mtl_name, positions (Nx3), normals (Nx3 or None), uvs (Nx2 or None), faces (Mx3 0-based)}
    Normalizes pivot to center XZ, min Y = 0, and optionally scales to target_height.
    """
    all_pos = np.vstack([p["positions"] for p in parts if len(p["positions"]) > 0])
    min_xyz = all_pos.min(axis=0)
    max_xyz = all_pos.max(axis=0)
    cx = 0.5 * (min_xyz[0] + max_xyz[0])
    cz = 0.5 * (min_xyz[2] + max_xyz[2])
    min_y = min_xyz[1]
    h = max(1e-4, float(max_xyz[1] - min_xyz[1]))
    scale = (target_height / h) if (target_height is not None and target_height > 0) else 1.0

    with open(obj_path, "w", encoding="utf-8") as f:
        f.write(f"mtllib {os.path.basename(mtl_path)}\n")
        v_off = 1
        vt_off = 1
        vn_off = 1
        for p in parts:
            pos = p["positions"]
            if len(pos) == 0 or len(p["faces"]) == 0:
                continue
            f.write(f"o {p['name']}\n")
            f.write(f"usemtl {p['mtl_name']}\n")

            px = (pos[:, 0] - cx) * scale
            py = (pos[:, 1] - min_y) * scale
            pz = (pos[:, 2] - cz) * scale
            for i in range(len(pos)):
                f.write(f"v {px[i]:.5f} {py[i]:.5f} {pz[i]:.5f}\n")

            has_uv = p["uvs"] is not None and len(p["uvs"]) == len(pos)
            if has_uv:
                uvs = p["uvs"]
                for i in range(len(uvs)):
                    f.write(f"vt {uvs[i, 0]:.5f} {uvs[i, 1]:.5f}\n")

            has_vn = p["normals"] is not None and len(p["normals"]) == len(pos)
            if has_vn:
                nrm = p["normals"]
                for i in range(len(nrm)):
                    f.write(f"vn {nrm[i, 0]:.5f} {nrm[i, 1]:.5f} {nrm[i, 2]:.5f}\n")

            faces = p["faces"]
            for tri in faces:
                i0, i1, i2 = int(tri[0]), int(tri[1]), int(tri[2])
                if has_uv and has_vn:
                    f.write(
                        f"f {v_off+i0}/{vt_off+i0}/{vn_off+i0} "
                        f"{v_off+i1}/{vt_off+i1}/{vn_off+i1} "
                        f"{v_off+i2}/{vt_off+i2}/{vn_off+i2}\n"
                    )
                elif has_uv:
                    f.write(
                        f"f {v_off+i0}/{vt_off+i0} "
                        f"{v_off+i1}/{vt_off+i1} "
                        f"{v_off+i2}/{vt_off+i2}\n"
                    )
                elif has_vn:
                    f.write(
                        f"f {v_off+i0}//{vn_off+i0} "
                        f"{v_off+i1}//{vn_off+i1} "
                        f"{v_off+i2}//{vn_off+i2}\n"
                    )
                else:
                    f.write(f"f {v_off+i0} {v_off+i1} {v_off+i2}\n")

            v_off += len(pos)
            if has_uv:
                vt_off += len(pos)
            if has_vn:
                vn_off += len(pos)


def write_mtl(mtl_path, materials_dict):
    """materials_dict: {mtl_name: tex_rel_path or (tex_rel_path, (kr, kg, kb))}"""
    with open(mtl_path, "w", encoding="utf-8") as f:
        for mname, val in materials_dict.items():
            if isinstance(val, tuple):
                tex_rel, kd = val
            else:
                tex_rel, kd = val, (1.0, 1.0, 1.0)
            f.write(f"newmtl {mname}\n")
            f.write(f"Kd {kd[0]:.3f} {kd[1]:.3f} {kd[2]:.3f}\n")
            f.write("Ka 0.200 0.200 0.200\n")
            f.write("Ks 0.050 0.050 0.050\n")
            f.write("Ns 16.0\n")
            f.write("d 1.0\n")
            if tex_rel:
                f.write(f"map_Kd {tex_rel}\n")
            f.write("\n")


# ---------------------------------------------------------------------------
# 1. glTF 2.0 extractor (gravel_rally_tree_pack_27_trees_3_seasons.zip)
# ---------------------------------------------------------------------------
GLTF_COMP_DTYPES = {
    5120: np.int8,
    5121: np.uint8,
    5122: np.int16,
    5123: np.uint16,
    5125: np.uint32,
    5126: np.float32,
}
GLTF_TYPE_COUNTS = {
    "SCALAR": 1,
    "VEC2": 2,
    "VEC3": 3,
    "VEC4": 4,
    "MAT4": 16,
}


def read_gltf_accessor(gltf, bin_data, acc_idx):
    acc = gltf["accessors"][acc_idx]
    bv = gltf["bufferViews"][acc["bufferView"]]
    comp_dtype = GLTF_COMP_DTYPES[acc["componentType"]]
    num_comp = GLTF_TYPE_COUNTS[acc["type"]]
    count = acc["count"]
    byte_offset = bv.get("byteOffset", 0) + acc.get("byteOffset", 0)
    byte_stride = bv.get("byteStride", 0)
    item_size = np.dtype(comp_dtype).itemsize * num_comp

    if byte_stride == 0 or byte_stride == item_size:
        arr = np.frombuffer(bin_data, dtype=comp_dtype, count=count * num_comp, offset=byte_offset)
        arr = arr.reshape((count, num_comp)) if num_comp > 1 else arr
    else:
        arr = np.empty((count, num_comp) if num_comp > 1 else (count,), dtype=comp_dtype)
        for i in range(count):
            off = byte_offset + i * byte_stride
            arr[i] = np.frombuffer(bin_data, dtype=comp_dtype, count=num_comp, offset=off)
    return arr.astype(np.float64 if comp_dtype == np.float32 else np.int64)


def extract_gravel_rally():
    zip_path = os.path.join(TREES_DIR, "gravel_rally_tree_pack_27_trees_3_seasons.zip")
    if not os.path.isfile(zip_path):
        print("WARN: gravel_rally zip not found, skipping.")
        return []

    targets = [
        ("Plane (summer)_29", "plane_sum", 10.5, "canopy", 2.0),
        ("Beech (summer)_30", "beech_sum", 11.0, "canopy", 2.0),
        ("Oak (summer)_32", "oak_sum", 11.5, "canopy", 2.5),
        ("Locust (summer)_33", "locust_sum", 9.5, "canopy", 2.0),
        ("Walnut (summer)_34", "walnut_sum", 10.5, "canopy", 2.0),
        ("Hazel (summer)_47", "hazel_sum", 4.5, "understory", 2.5),
        ("Thicket (summer)_48", "thicket_sum", 3.2, "understory", 3.0),
    ]

    extracted = []
    with zipfile.ZipFile(zip_path, "r") as zf:
        gltf = json.loads(zf.read("scene.gltf").decode("utf-8"))
        bin_data = zf.read("scene.bin")

        # Copy all textures used
        images = gltf.get("images", [])
        textures = gltf.get("textures", [])
        materials = gltf.get("materials", [])

        # Build parent map & world matrices
        nodes = gltf["nodes"]
        name_to_idx = {n.get("name", ""): i for i, n in enumerate(nodes)}

        def collect_meshes(node_idx, parent_mat, out_list):
            node = nodes[node_idx]
            cur_mat = parent_mat @ node_local_matrix(node)
            if "mesh" in node:
                out_list.append((node["mesh"], cur_mat))
            for ch in node.get("children", []):
                collect_meshes(ch, cur_mat, out_list)

        for node_name, out_id, target_h, category, weight in targets:
            if node_name not in name_to_idx:
                print(f"WARN: node '{node_name}' not found in gravel_rally gltf")
                continue

            mesh_entries = []
            collect_meshes(name_to_idx[node_name], np.eye(4, dtype=np.float64), mesh_entries)

            parts = []
            mtl_dict = {}
            for m_i, (mesh_idx, world_mat) in enumerate(mesh_entries):
                mesh = gltf["meshes"][mesh_idx]
                rot_mat = np.linalg.inv(world_mat[:3, :3]).T
                for p_i, prim in enumerate(mesh["primitives"]):
                    attrs = prim["attributes"]
                    pos = read_gltf_accessor(gltf, bin_data, attrs["POSITION"])
                    pos_h = np.hstack([pos, np.ones((len(pos), 1))]) @ world_mat.T
                    pos_w = pos_h[:, :3]

                    nrm_w = None
                    if "NORMAL" in attrs:
                        nrm = read_gltf_accessor(gltf, bin_data, attrs["NORMAL"])
                        nrm_w = nrm @ rot_mat.T
                        norms = np.linalg.norm(nrm_w, axis=1, keepdims=True)
                        nrm_w = np.divide(nrm_w, np.maximum(norms, 1e-8))

                    uvs = None
                    if "TEXCOORD_0" in attrs:
                        uvs = read_gltf_accessor(gltf, bin_data, attrs["TEXCOORD_0"])
                        uvs = np.column_stack([uvs[:, 0], 1.0 - uvs[:, 1]])

                    if "indices" in prim:
                        idx_arr = read_gltf_accessor(gltf, bin_data, prim["indices"]).ravel()
                    else:
                        idx_arr = np.arange(len(pos_w), dtype=np.int64)
                    faces = idx_arr.reshape(-1, 3)

                    mtl_idx = prim.get("material", 0)
                    mtl = materials[mtl_idx] if mtl_idx < len(materials) else {}
                    mtl_name = f"{out_id}_m{m_i}_{p_i}"
                    tex_rel = None
                    pbr = mtl.get("pbrMetallicRoughness", {})
                    if "baseColorTexture" in pbr:
                        tex_idx = pbr["baseColorTexture"]["index"]
                        img_idx = textures[tex_idx]["source"]
                        uri = images[img_idx]["uri"]
                        tex_bn = os.path.basename(uri)
                        dst_tex = os.path.join(TEX_DIR, tex_bn)
                        if not os.path.isfile(dst_tex) and uri in zf.namelist():
                            with open(dst_tex, "wb") as tf:
                                tf.write(zf.read(uri))
                        tex_rel = f"textures/{tex_bn}"

                    kd = (1.0, 1.0, 1.0)
                    if "COLOR_0" in attrs:
                        col_acc_idx = attrs["COLOR_0"]
                        col_ctype = gltf["accessors"][col_acc_idx]["componentType"]
                        col_raw = read_gltf_accessor(gltf, bin_data, col_acc_idx).astype(np.float64)
                        if col_ctype == 5121:
                            col_raw /= 255.0
                        elif col_ctype == 5123:
                            col_raw /= 65535.0
                        mean_rgb = col_raw[:, :3].mean(axis=0)
                        kr, kg, kb = float(mean_rgb[0]), float(mean_rgb[1]), float(mean_rgb[2])
                        if tex_rel and "leaves_" in tex_rel:
                            kr = min(1.0, kr * 0.88)
                            kg = min(1.0, kg * 1.12)
                            kb = min(1.0, kb * 0.82)
                        kd = (max(0.05, kr), max(0.05, kg), max(0.05, kb))

                    # Thin out dense leaf-card quads by ~50% (keep every 2nd quad)
                    if tex_rel and "leaves_" in tex_rel and len(faces) >= 40 and (len(faces) % 2 == 0):
                        quads = faces.reshape(-1, 2, 3)
                        faces = quads[::2].reshape(-1, 3)

                    mtl_dict[mtl_name] = (tex_rel, kd)

                    parts.append({
                        "name": f"{out_id}_{m_i}_{p_i}",
                        "mtl_name": mtl_name,
                        "positions": pos_w,
                        "normals": nrm_w,
                        "uvs": uvs,
                        "faces": faces,
                    })

            if not parts:
                continue
            obj_path = os.path.join(MODELS_DIR, f"{out_id}.obj")
            mtl_path = os.path.join(MODELS_DIR, f"{out_id}.mtl")
            write_mtl(mtl_path, mtl_dict)
            normalize_and_write_obj(obj_path, mtl_path, parts, target_height=target_h)
            extracted.append((out_id, f"data/trees/models/{out_id}.obj", 0.85, 1.20, weight, category))
            print(f"OK (glTF): {out_id}.obj ({sum(len(p['faces']) for p in parts)} tris)")

    return extracted


# ---------------------------------------------------------------------------
# 2. Pure-Python Binary FBX 7.4 Parser
# ---------------------------------------------------------------------------
def _read_fbx_prop(data, pos):
    tc = chr(data[pos])
    pos += 1
    if tc == "Y":
        return struct.unpack_from("<h", data, pos)[0], pos + 2
    if tc == "C":
        return bool(data[pos]), pos + 1
    if tc == "I":
        return struct.unpack_from("<i", data, pos)[0], pos + 4
    if tc == "F":
        return struct.unpack_from("<f", data, pos)[0], pos + 4
    if tc == "D":
        return struct.unpack_from("<d", data, pos)[0], pos + 8
    if tc == "L":
        return struct.unpack_from("<q", data, pos)[0], pos + 8
    if tc in ("S", "R"):
        length = struct.unpack_from("<I", data, pos)[0]
        pos += 4
        val = data[pos:pos + length]
        if tc == "S":
            val = val.split(b"\x00\x01")[0].decode("utf-8", errors="replace")
        return val, pos + length
    if tc in ("f", "d", "l", "i", "b", "c"):
        arr_len, enc, comp_len = struct.unpack_from("<III", data, pos)
        pos += 12
        raw = data[pos:pos + comp_len]
        pos += comp_len
        if enc == 1:
            raw = zlib.decompress(raw)
        dt_map = {"f": np.float32, "d": np.float64, "l": np.int64, "i": np.int32, "b": np.uint8, "c": np.uint8}
        arr = np.frombuffer(raw, dtype=dt_map[tc], count=arr_len)
        return arr, pos
    raise ValueError(f"Unknown FBX prop type: {tc!r} at {pos-1}")


def _read_fbx_node(data, pos, is_64bit):
    hdr_fmt = "<QQQ" if is_64bit else "<III"
    hdr_sz = 25 if is_64bit else 13
    end_off, num_props, prop_list_len = struct.unpack_from(hdr_fmt, data, pos)
    name_len = data[pos + hdr_sz - 1]
    pos += hdr_sz
    if end_off == 0:
        return None, pos
    name = data[pos:pos + name_len].decode("utf-8", errors="replace")
    pos += name_len
    props = []
    for _ in range(num_props):
        val, pos = _read_fbx_prop(data, pos)
        props.append(val)
    children = []
    while pos < end_off:
        child, pos = _read_fbx_node(data, pos, is_64bit)
        if child is None:
            break
        children.append(child)
    return {"name": name, "props": props, "children": children}, end_off


def parse_fbx_binary(raw_bytes):
    if not raw_bytes.startswith(b"Kaydara FBX Binary  \x00"):
        raise ValueError("Not a Kaydara FBX Binary file")
    version = struct.unpack_from("<I", raw_bytes, 23)[0]
    is_64bit = version >= 7500
    pos = 27
    root_children = []
    while pos < len(raw_bytes) - 16:
        node, pos = _read_fbx_node(raw_bytes, pos, is_64bit)
        if node is None:
            break
        root_children.append(node)
    return root_children


def fbx_extract_geometries(raw_bytes):
    nodes = parse_fbx_binary(raw_bytes)
    objs = next((n for n in nodes if n["name"] == "Objects"), None)
    if not objs:
        return []

    geos = []
    for ch in objs["children"]:
        if ch["name"] != "Geometry":
            continue
        gname = str(ch["props"][1]) if len(ch["props"]) > 1 else "mesh"
        verts = None
        poly_idx = None
        uvs = None
        uv_idx = None
        uv_ref = "Direct"
        uv_map = "ByPolygonVertex"

        for sub in ch["children"]:
            if sub["name"] == "Vertices" and sub["props"]:
                verts = np.array(sub["props"][0], dtype=np.float64).reshape(-1, 3)
            elif sub["name"] == "PolygonVertexIndex" and sub["props"]:
                poly_idx = np.array(sub["props"][0], dtype=np.int64)
            elif sub["name"] == "LayerElementUV":
                for uvs_sub in sub["children"]:
                    if uvs_sub["name"] == "UV" and uvs_sub["props"]:
                        uvs = np.array(uvs_sub["props"][0], dtype=np.float64).reshape(-1, 2)
                    elif uvs_sub["name"] == "UVIndex" and uvs_sub["props"]:
                        uv_idx = np.array(uvs_sub["props"][0], dtype=np.int64)
                    elif uvs_sub["name"] == "ReferenceInformationType" and uvs_sub["props"]:
                        uv_ref = str(uvs_sub["props"][0])
                    elif uvs_sub["name"] == "MappingInformationType" and uvs_sub["props"]:
                        uv_map = str(uvs_sub["props"][0])

        if verts is None or poly_idx is None:
            continue

        # Triangulate polygon stream (negative index marks end of polygon via ~idx)
        out_pos = []
        out_uv = [] if uvs is not None else None
        out_faces = []
        cur_poly = []
        cur_poly_uv = []
        pv_i = 0
        for raw_i in poly_idx:
            is_end = raw_i < 0
            vi = (~raw_i) if is_end else int(raw_i)
            cur_poly.append(vi)
            if uvs is not None:
                if uv_ref == "IndexToDirect" and uv_idx is not None and pv_i < len(uv_idx):
                    ui = int(uv_idx[pv_i])
                elif uv_map == "ByVertice":
                    ui = vi
                else:
                    ui = pv_i
                cur_poly_uv.append(ui if 0 <= ui < len(uvs) else 0)
            pv_i += 1
            if is_end:
                if len(cur_poly) >= 3:
                    for k in range(1, len(cur_poly) - 1):
                        base = len(out_pos)
                        for p_idx, u_idx in (
                            (cur_poly[0], cur_poly_uv[0] if out_uv is not None else 0),
                            (cur_poly[k], cur_poly_uv[k] if out_uv is not None else 0),
                            (cur_poly[k + 1], cur_poly_uv[k + 1] if out_uv is not None else 0),
                        ):
                            out_pos.append(verts[p_idx])
                            if out_uv is not None:
                                out_uv.append(uvs[u_idx])
                        out_faces.append([base, base + 1, base + 2])
                cur_poly = []
                cur_poly_uv = []

        if out_faces:
            geos.append({
                "name": gname or f"geo_{len(geos)}",
                "positions": np.array(out_pos, dtype=np.float64),
                "uvs": np.array(out_uv, dtype=np.float64) if out_uv is not None else None,
                "faces": np.array(out_faces, dtype=np.int64),
            })
    return geos


def extract_fbx_assets():
    extracted = []

    # A) Anthurium
    anth_zip = os.path.join(TREES_DIR, "anthurium_botany_01_1k.fbx.zip")
    if os.path.isfile(anth_zip):
        try:
            with zipfile.ZipFile(anth_zip, "r") as zf:
                fbx_bytes = zf.read("anthurium_botany_01_1k.fbx")
                geos = fbx_extract_geometries(fbx_bytes)
                if geos:
                    diff_img = Image.open(io.BytesIO(zf.read("textures/anthurium_botany_01_diff_1k.jpg"))).convert("RGB")
                    alpha_img = Image.open(io.BytesIO(zf.read("textures/anthurium_botany_01_alpha_1k.png"))).convert("L")
                    if alpha_img.size != diff_img.size:
                        alpha_img = alpha_img.resize(diff_img.size, Image.Resampling.LANCZOS)
                    rgba = Image.merge("RGBA", (*diff_img.split(), alpha_img))
                    rgba.save(os.path.join(TEX_DIR, "anthurium_rgba.png"), format="PNG", optimize=True)

                    parts = [{
                        "name": f"anth_{i}",
                        "mtl_name": "anth_mat",
                        "positions": g["positions"],
                        "normals": None,
                        "uvs": g["uvs"],
                        "faces": g["faces"],
                    } for i, g in enumerate(geos)]
                    obj_p = os.path.join(MODELS_DIR, "anthurium.obj")
                    mtl_p = os.path.join(MODELS_DIR, "anthurium.mtl")
                    write_mtl(mtl_p, {"anth_mat": "textures/anthurium_rgba.png"})
                    normalize_and_write_obj(obj_p, mtl_p, parts, target_height=1.2)
                    extracted.append(("anthurium_prop_only", "data/trees/models/anthurium.obj", 0.75, 1.30, 0.0, "understory"))
                    print(f"OK (FBX): anthurium.obj ({sum(len(p['faces']) for p in parts)} tris, prop-only)")
        except Exception as e:
            print(f"WARN: anthurium FBX failed: {e}")

    # B) Tree Low Poly
    tlp_zip = os.path.join(TREES_DIR, "tree-low-poly-lowpoly.zip")
    if os.path.isfile(tlp_zip):
        try:
            with zipfile.ZipFile(tlp_zip, "r") as zf:
                fbx_bytes = zf.read("source/Tree 1 and 2.fbx")
                geos = fbx_extract_geometries(fbx_bytes)
                if geos:
                    tex_img = Image.open(io.BytesIO(zf.read("textures/Tree.png"))).convert("RGBA")
                    tex_img.save(os.path.join(TEX_DIR, "tree_lowpoly.png"), format="PNG", optimize=True)
                    # Take the largest single geometry if multiple trees are in one FBX
                    best = max(geos, key=lambda g: len(g["faces"]))
                    parts = [{
                        "name": "tree_lowpoly",
                        "mtl_name": "tlp_mat",
                        "positions": best["positions"],
                        "normals": None,
                        "uvs": best["uvs"],
                        "faces": best["faces"],
                    }]
                    obj_p = os.path.join(MODELS_DIR, "tree_lowpoly.obj")
                    mtl_p = os.path.join(MODELS_DIR, "tree_lowpoly.mtl")
                    write_mtl(mtl_p, {"tlp_mat": "textures/tree_lowpoly.png"})
                    normalize_and_write_obj(obj_p, mtl_p, parts, target_height=9.0)
                    extracted.append(("tree_lowpoly", "data/trees/models/tree_lowpoly.obj", 0.85, 1.25, 2.0, "canopy"))
                    print(f"OK (FBX): tree_lowpoly.obj ({len(best['faces'])} tris)")
        except Exception as e:
            print(f"WARN: tree_lowpoly FBX failed: {e}")

    # C) Palm Tree (manual prop)
    palm_zip = os.path.join(TREES_DIR, "realistic-palm-tree-4-free.zip")
    if os.path.isfile(palm_zip):
        try:
            with zipfile.ZipFile(palm_zip, "r") as zf, tempfile.TemporaryDirectory() as tmpd:
                rar_path = os.path.join(tmpd, "Palm4.rar")
                with open(rar_path, "wb") as rf:
                    rf.write(zf.read("source/Palm 4.rar"))
                subprocess.check_call(["tar", "-xf", rar_path, "-C", tmpd])
                fbx_path = os.path.join(tmpd, "Palm_4_1.fbx")
                with open(fbx_path, "rb") as ff:
                    geos = fbx_extract_geometries(ff.read())
                if geos:
                    leaf_img = Image.open(os.path.join(tmpd, "LeafMap.png")).convert("RGBA")
                    leaf_img.save(os.path.join(TEX_DIR, "palm_leaf.png"), format="PNG", optimize=True)
                    trunk_img = Image.open(os.path.join(tmpd, "Trunk'_Atlas.png")).convert("RGBA")
                    trunk_img.save(os.path.join(TEX_DIR, "palm_trunk.png"), format="PNG", optimize=True)

                    parts = []
                    for i, g in enumerate(geos):
                        is_leaf = ("leaf" in g["name"].lower() or "frond" in g["name"].lower() or i > 0)
                        parts.append({
                            "name": f"palm_{i}",
                            "mtl_name": "palm_leaf" if is_leaf else "palm_trunk",
                            "positions": g["positions"],
                            "normals": None,
                            "uvs": g["uvs"],
                            "faces": g["faces"],
                        })
                    obj_p = os.path.join(MODELS_DIR, "palm_tree.obj")
                    mtl_p = os.path.join(MODELS_DIR, "palm_tree.mtl")
                    write_mtl(mtl_p, {
                        "palm_trunk": "textures/palm_trunk.png",
                        "palm_leaf": "textures/palm_leaf.png",
                    })
                    normalize_and_write_obj(obj_p, mtl_p, parts, target_height=10.0)
                    print(f"OK (FBX): palm_tree.obj ({sum(len(p['faces']) for p in parts)} tris)")
        except Exception as e:
            print(f"WARN: palm_tree FBX failed: {e}")

    return extracted


# ---------------------------------------------------------------------------
# 3. Treeline Strip (2048x512 RGBA) + initial treelines.txt
# ---------------------------------------------------------------------------
def build_treeline_strip():
    pack_zip = os.path.join(TREES_DIR, "low-poly-forest-tree-pack.zip")
    out_path = os.path.join(TERRAIN_DIR, "treeline_strip.png")
    if not os.path.isfile(pack_zip):
        print("WARN: low-poly-forest-tree-pack.zip not found, skipping treeline_strip.png")
        return False

    with zipfile.ZipFile(pack_zip, "r") as zf:
        diff = Image.open(io.BytesIO(zf.read("textures/Background_Tree_Atlas_Diffuse.png"))).convert("RGB")
        opac = Image.open(io.BytesIO(zf.read("textures/Background_Tree_Atlas_Opacity.png"))).convert("L")
        if opac.size != diff.size:
            opac = opac.resize(diff.size, Image.Resampling.LANCZOS)

    # Slight tropical green boost
    arr_rgb = np.array(diff, dtype=np.float32)
    arr_rgb[:, :, 0] = np.clip(arr_rgb[:, :, 0] * 0.88, 0, 255)
    arr_rgb[:, :, 1] = np.clip(arr_rgb[:, :, 1] * 1.06, 0, 255)
    arr_rgb[:, :, 2] = np.clip(arr_rgb[:, :, 2] * 0.82, 0, 255)
    arr_a = np.array(opac, dtype=np.uint8)

    # Compose 2048x512 dense seamless strip by overlapping 3 shifted layers
    rgba = np.dstack([arr_rgb.astype(np.uint8), arr_a])
    img_full = Image.fromarray(rgba, mode="RGBA")
    ys = np.where(arr_a.max(axis=1) > 16)[0]
    y0 = int(ys[0]) if len(ys) else 0
    y1 = int(ys[-1]) + 1 if len(ys) else rgba.shape[0]
    band = img_full.crop((0, y0, img_full.width, y1)).resize((2048, 512), Image.Resampling.LANCZOS)

    def shift_and_dim(img_in, shift_x, brightness):
        arr = np.array(img_in, dtype=np.float32)
        arr = np.roll(arr, shift_x, axis=1)
        arr[:, :, :3] = np.clip(arr[:, :, :3] * brightness, 0, 255)
        return Image.fromarray(arr.astype(np.uint8), mode="RGBA")

    canvas = Image.new("RGBA", (2048, 512), (0, 0, 0, 0))
    canvas = Image.alpha_composite(canvas, shift_and_dim(band, 1360, 0.72))
    canvas = Image.alpha_composite(canvas, shift_and_dim(band, 680, 0.85))
    canvas = Image.alpha_composite(canvas, band)
    canvas.save(out_path, format="PNG", optimize=True)
    cov = float((np.array(canvas)[:, :, 3] > 128).mean() * 100.0)
    print(f"OK: treeline_strip.png (2048x512 RGBA, opaque coverage {cov:.1f}%)")
    return True


def build_initial_treelines():
    out_txt = os.path.join(TERRAIN_DIR, "treelines.txt")
    if os.path.isfile(out_txt):
        print("INFO: treelines.txt already exists, keeping existing.")
        return

    mask_path = os.path.join(TERRAIN_DIR, "valid_mask.png")
    sp1_path = os.path.join(TERRAIN_DIR, "splatmap_1.png")
    if not (os.path.isfile(mask_path) and os.path.isfile(sp1_path)):
        with open(out_txt, "w", encoding="utf-8") as f:
            f.write("# Treelines (paredes de mata fechada)\n# Formato: TREELINE height_m\n# x z\n")
        return

    mask = np.array(Image.open(mask_path).convert("L")) > 16
    sp1 = np.array(Image.open(sp1_path).convert("RGBA"))
    mh, mw = mask.shape
    world_w, world_h = 1930.0, 1703.0

    # Sample perimeter of valid_mask every ~25m where forest splat (sp1.r) is present
    # Simple scanline-based border ribbons on N/S/W/E edges of valid area
    ribbons = []
    # Find valid bounding rows and cols and trace coarse edge segments
    # Using morphological inner boundary (valid & ~eroded)
    eroded = np.zeros_like(mask)
    eroded[4:-4, 4:-4] = mask[:-8, 4:-4] & mask[8:, 4:-4] & mask[4:-4, :-8] & mask[4:-4, 8:]
    border = mask & (~eroded)

    # Group border pixels into directional quadrants by sampling grid cells (40m x 40m)
    cell = 40
    pts_by_quad = {"N": [], "S": [], "W": [], "E": []}
    for gy in range(0, mh, cell):
        for gx in range(0, mw, cell):
            sub = border[gy:gy + cell, gx:gx + cell]
            if not sub.any():
                continue
            ys_l, xs_l = np.where(sub)
            py = gy + int(ys_l.mean())
            px = gx + int(xs_l.mean())
            sy = min(sp1.shape[0] - 1, int(py * sp1.shape[0] / mh))
            sx = min(sp1.shape[1] - 1, int(px * sp1.shape[1] / mw))
            if sp1[sy, sx, 0] < 90:
                continue
            wx = (px / float(mw - 1) - 0.5) * world_w
            wz = (py / float(mh - 1) - 0.5) * world_h
            # Inset 14m toward map center so it sits inside valid terrain
            d = math.hypot(wx, wz)
            if d > 20.0:
                wx -= (wx / d) * 14.0
                wz -= (wz / d) * 14.0
            if abs(wz) >= abs(wx):
                pts_by_quad["N" if wz < 0 else "S"].append((wx, wz))
            else:
                pts_by_quad["W" if wx < 0 else "E"].append((wx, wz))

    for q, pts in pts_by_quad.items():
        if len(pts) < 2:
            continue
        pts.sort(key=(lambda p: p[0]) if q in ("N", "S") else (lambda p: p[1]))
        # Split into segments whenever gap > 140m
        cur = [pts[0]]
        for p in pts[1:]:
            if math.hypot(p[0] - cur[-1][0], p[1] - cur[-1][1]) > 140.0:
                if len(cur) >= 2:
                    ribbons.append(cur)
                cur = [p]
            else:
                cur.append(p)
        if len(cur) >= 2:
            ribbons.append(cur)

    with open(out_txt, "w", encoding="utf-8") as f:
        f.write("# Treelines (paredes de mata fechada)\n")
        f.write("# Formato:\n")
        f.write("#   TREELINE <height_m>\n")
        f.write("#     <world_x> <world_z>\n")
        for r in ribbons:
            f.write("TREELINE 22.0\n")
            for wx, wz in r:
                f.write(f"  {wx:.2f} {wz:.2f}\n")
    print(f"OK: treelines.txt ({len(ribbons)} border ribbons)")


def main():
    ensure_dirs()
    catalog = []
    catalog.extend(extract_gravel_rally())
    catalog.extend(extract_fbx_assets())
    build_treeline_strip()
    build_initial_treelines()

    cat_path = os.path.join(TREES_DIR, "forest_catalog.txt")
    with open(cat_path, "w", encoding="utf-8") as f:
        f.write("# Catalogo de especies da floresta instanciada\n")
        f.write("# Formato: id  obj_path  min_scale  max_scale  weight  category\n")
        for row in catalog:
            f.write(f"{row[0]}  {row[1]}  {row[2]:.2f}  {row[3]:.2f}  {row[4]:.2f}  {row[5]}\n")
    print(f"OK: forest_catalog.txt ({len(catalog)} species)")


if __name__ == "__main__":
    main()
