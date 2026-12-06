#!/usr/bin/env python3
"""
tools/prop_editor_2d.py
===============================================================================
Editor 2D interativo para posicionar paradas de ônibus, pontes e quaisquer
outros objetos 3D cadastrados em `data/terrain/props_catalog.txt`, além de
selecionar, mover, girar, escalar e remover postes (`lightpoles.txt`) e
árvores (`trees.txt`) sobre o mapa georreferenciado (`1930 x 1703 m`).

Uso:
  python tools/prop_editor_2d.py
  python tools/prop_editor_2d.py --self-test
===============================================================================
"""

from __future__ import annotations

import argparse
import copy
import io
import math
import sys
from dataclasses import dataclass
from pathlib import Path
from typing import Dict, List, Optional, Tuple

import numpy as np
from PIL import Image, ImageDraw, ImageTk

REPO_ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(REPO_ROOT / "tools"))
import normalize_asphalt as na  # noqa: E402

WORLD_W = na.WORLD_W_M  # 1930.0 m
WORLD_H = na.WORLD_H_M  # 1703.0 m
HALF_W = WORLD_W * 0.5  # 965.0 m
HALF_H = WORLD_H * 0.5  # 851.5 m

DEFAULT_CATALOG = REPO_ROOT / "data/terrain/props_catalog.txt"
DEFAULT_PROPS = REPO_ROOT / "data/terrain/props.txt"
DEFAULT_POLES = REPO_ROOT / "data/terrain/lightpoles.txt"
DEFAULT_TREES = REPO_ROOT / "data/terrain/trees.txt"
DEFAULT_PREVIEW = REPO_ROOT / "data/terrain/props_preview.png"


@dataclass
class CatalogEntry:
    type_name: str
    obj_path: str
    default_scale: float
    default_y_off: float
    curb_offset: float
    front_axis: str
    footprint_w: float
    footprint_d: float
    color_hex: str
    snap_mode: str = "curb"


@dataclass
class PropInstance:
    id: int
    type_name: str
    world_x: float
    world_z: float
    y_offset: float
    rotation_y_deg: float
    scale: float


@dataclass
class PoleInstance:
    id: int
    world_x: float
    world_z: float
    rotation_y_deg: float
    scale: float


@dataclass
class TreeInstance:
    world_x: float
    world_y: float
    world_z: float
    scale: float
    yaw_rad: float


def wrap_deg_360(deg: float) -> float:
    deg = math.fmod(deg, 360.0)
    if deg < 0.0:
        deg += 360.0
    return deg


def compute_yaw_deg_from_road_normal(nx: float, nz: float, front_axis: str) -> float:
    ax = front_axis.strip().upper()
    if ax == "+Z":
        rad = math.atan2(nx, nz)
    elif ax == "-Z":
        rad = math.atan2(-nx, -nz)
    elif ax == "+X":
        rad = math.atan2(-nz, nx)
    elif ax == "-X":
        rad = math.atan2(nz, -nx)
    else:
        rad = math.atan2(-nx, -nz)
    return wrap_deg_360(math.degrees(rad))


def local_front_dir_world(rotation_y_deg: float, front_axis: str) -> Tuple[float, float]:
    a = math.radians(rotation_y_deg)
    c, s = math.cos(a), math.sin(a)
    ax = front_axis.strip().upper()
    if ax == "+Z":
        return (s, c)
    if ax == "-Z":
        return (-s, -c)
    if ax == "+X":
        return (c, -s)
    if ax == "-X":
        return (-c, s)
    return (-s, -c)


def load_catalog(path: Path) -> List[CatalogEntry]:
    entries: List[CatalogEntry] = []
    if not path.exists():
        return entries
    for raw in path.read_text(encoding="utf-8").splitlines():
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        parts = line.split()
        if len(parts) < 8:
            continue
        color_hex = parts[8] if len(parts) >= 9 else "#FF9800"
        snap_raw = parts[9].strip().lower() if len(parts) >= 10 else "curb"
        snap_mode = "road" if snap_raw in ("road", "center", "asphalt", "interior") else "curb"
        entries.append(
            CatalogEntry(
                type_name=parts[0],
                obj_path=parts[1],
                default_scale=float(parts[2]),
                default_y_off=float(parts[3]),
                curb_offset=float(parts[4]),
                front_axis=parts[5],
                footprint_w=float(parts[6]),
                footprint_d=float(parts[7]),
                color_hex=color_hex,
                snap_mode=snap_mode,
            )
        )
    return entries


def parse_props_text(text: str) -> List[PropInstance]:
    items: List[PropInstance] = []
    for raw in text.splitlines():
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        parts = line.split()
        if len(parts) < 7:
            continue
        items.append(
            PropInstance(
                id=int(parts[0]),
                type_name=parts[1],
                world_x=float(parts[2]),
                world_z=float(parts[3]),
                y_offset=float(parts[4]),
                rotation_y_deg=wrap_deg_360(float(parts[5])),
                scale=float(parts[6]),
            )
        )
    return items


def format_props_text(items: List[PropInstance]) -> str:
    out = io.StringIO()
    out.write("# Instancias de Objetos 3D (Props) no mapa\n")
    out.write("# Formato: id type world_x world_z y_offset rotation_y_deg scale\n")
    for it in items:
        out.write(
            f"{it.id} {it.type_name} {it.world_x:.2f} {it.world_z:.2f} "
            f"{it.y_offset:.2f} {wrap_deg_360(it.rotation_y_deg):.2f} {it.scale:.2f}\n"
        )
    return out.getvalue()


def load_lightpoles(path: Path) -> List[PoleInstance]:
    poles: List[PoleInstance] = []
    if not path.exists():
        return poles
    for raw in path.read_text(encoding="utf-8").splitlines():
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        parts = line.split()
        if len(parts) >= 5:
            poles.append(
                PoleInstance(
                    id=int(parts[0]),
                    world_x=float(parts[1]),
                    world_z=float(parts[2]),
                    rotation_y_deg=wrap_deg_360(float(parts[3])),
                    scale=float(parts[4]),
                )
            )
    return poles


def format_lightpoles_text(poles: List[PoleInstance]) -> str:
    out = io.StringIO()
    out.write(f"# {len(poles)} light poles: id world_x world_z rotation_y_deg scale\n")
    for p in poles:
        out.write(
            f"{p.id} {p.world_x:.2f} {p.world_z:.2f} "
            f"{wrap_deg_360(p.rotation_y_deg):.2f} {p.scale:.2f}\n"
        )
    return out.getvalue()


def load_trees(path: Path) -> List[TreeInstance]:
    trees: List[TreeInstance] = []
    if not path.exists():
        return trees
    for raw in path.read_text(encoding="utf-8").splitlines():
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        parts = line.split()
        if len(parts) >= 5:
            trees.append(
                TreeInstance(
                    world_x=float(parts[0]),
                    world_y=float(parts[1]),
                    world_z=float(parts[2]),
                    scale=float(parts[3]),
                    yaw_rad=float(parts[4]),
                )
            )
    return trees


def format_trees_text(trees: List[TreeInstance]) -> str:
    out = io.StringIO()
    out.write(f"# {len(trees)} tree instances: world_x world_y world_z scale yaw\n")
    for t in trees:
        out.write(
            f"{t.world_x:.2f} {t.world_y:.2f} {t.world_z:.2f} "
            f"{t.scale:.3f} {t.yaw_rad:.3f}\n"
        )
    return out.getvalue()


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


class RoadSnapField:
    """Campo SDF métrico do asfalto principal para snap e orientação."""

    def __init__(self, splat0_path: Path, splat1_path: Path) -> None:
        s0 = np.asarray(Image.open(splat0_path).convert("RGBA"), dtype=np.uint8)
        s1 = np.asarray(Image.open(splat1_path).convert("RGBA"), dtype=np.uint8)
        self.s0 = s0
        self.s1 = s1
        self.h, self.w, _ = s0.shape
        self.sx = WORLD_W / float(self.w)
        self.sy = WORLD_H / float(self.h)

        valid = (s0.astype(np.int32).sum(axis=-1) + s1.astype(np.int32).sum(axis=-1)) > 5
        self.asphalt_mask = (s0[..., 0] >= na.ASPHALT_ISO_U8) & valid

        edt_in = na.compute_metric_edt(self.asphalt_mask, self.sx, self.sy)
        edt_out = na.compute_metric_edt(~self.asphalt_mask, self.sx, self.sy)
        self.sdf_m = (edt_out - edt_in).astype(np.float32)

        sdf_sm = smooth_3x3(self.sdf_m)
        self.gx = np.zeros_like(sdf_sm)
        self.gz = np.zeros_like(sdf_sm)
        self.gx[:, 1:-1] = (sdf_sm[:, 2:] - sdf_sm[:, :-2]) / (2.0 * self.sx)
        self.gx[:, 0] = (sdf_sm[:, 1] - sdf_sm[:, 0]) / self.sx
        self.gx[:, -1] = (sdf_sm[:, -1] - sdf_sm[:, -2]) / self.sx
        self.gz[1:-1, :] = (sdf_sm[2:, :] - sdf_sm[:-2, :]) / (2.0 * self.sy)
        self.gz[0, :] = (sdf_sm[1, :] - sdf_sm[0, :]) / self.sy
        self.gz[-1, :] = (sdf_sm[-1, :] - sdf_sm[-2, :]) / self.sy

    def sample_sdf_and_grad(self, world_x: float, world_z: float) -> Tuple[float, float, float]:
        xm = max(0.0, min(WORLD_W, world_x + HALF_W))
        zm = max(0.0, min(WORLD_H, world_z + HALF_H))
        d = bilinear_sample(self.sdf_m, xm, zm, self.sx, self.sy)
        nx = bilinear_sample(self.gx, xm, zm, self.sx, self.sy)
        nz = bilinear_sample(self.gz, xm, zm, self.sx, self.sy)
        nlen = math.hypot(nx, nz)
        if nlen > 1e-6:
            nx /= nlen
            nz /= nlen
        return d, nx, nz

    def snap_to_curb(
        self,
        world_x: float,
        world_z: float,
        curb_offset: float,
        front_axis: str,
        max_search_m: float = 28.0,
    ) -> Tuple[bool, float, float, float, float]:
        d0, _, _ = self.sample_sdf_and_grad(world_x, world_z)
        if abs(d0) > max_search_m:
            return (False, world_x, world_z, 0.0, abs(d0))

        cx, cz = world_x, world_z
        for _ in range(6):
            d, gx, gz = self.sample_sdf_and_grad(cx, cz)
            if math.hypot(gx, gz) < 1e-4:
                break
            cx -= d * gx
            cz -= d * gz

        _, gx, gz = self.sample_sdf_and_grad(cx, cz)
        if math.hypot(gx, gz) < 1e-4:
            return (False, world_x, world_z, 0.0, abs(d0))

        px = cx + gx * curb_offset
        pz = cz + gz * curb_offset
        rot_deg = compute_yaw_deg_from_road_normal(-gx, -gz, front_axis)
        return (True, px, pz, rot_deg, abs(d0))

    def snap_to_road_center(
        self,
        world_x: float,
        world_z: float,
        lateral_offset: float,
        front_axis: str,
        max_search_m: float = 28.0,
    ) -> Tuple[bool, float, float, float, float]:
        d0, _, _ = self.sample_sdf_and_grad(world_x, world_z)
        if abs(d0) > max_search_m:
            return (False, world_x, world_z, 0.0, abs(d0))

        c1x, c1z = world_x, world_z
        for _ in range(6):
            d, gx, gz = self.sample_sdf_and_grad(c1x, c1z)
            if math.hypot(gx, gz) < 1e-4:
                break
            c1x -= d * gx
            c1z -= d * gz

        _, gx1, gz1 = self.sample_sdf_and_grad(c1x, c1z)
        if math.hypot(gx1, gz1) < 1e-4:
            return (False, world_x, world_z, 0.0, abs(d0))

        n_in_x, n_in_z = -gx1, -gz1

        found_opp = False
        t_prev = 1.0
        t_hit = 1.0
        t = 1.0
        while t <= 30.0:
            tx = c1x + n_in_x * t
            tz = c1z + n_in_z * t
            td, _, _ = self.sample_sdf_and_grad(tx, tz)
            if td >= 0.0:
                lo, hi = t_prev, t
                for _ in range(6):
                    mid = 0.5 * (lo + hi)
                    md, _, _ = self.sample_sdf_and_grad(c1x + n_in_x * mid, c1z + n_in_z * mid)
                    if md >= 0.0:
                        hi = mid
                    else:
                        lo = mid
                t_hit = hi
                found_opp = True
                break
            t_prev = t
            t += 0.75

        if found_opp:
            c2x = c1x + n_in_x * t_hit
            c2z = c1z + n_in_z * t_hit
            _, gx2, gz2 = self.sample_sdf_and_grad(c2x, c2z)
            cx = 0.5 * (c1x + c2x)
            cz = 0.5 * (c1z + c2z)
            nx = n_in_x + gx2
            nz = n_in_z + gz2
            nlen = math.hypot(nx, nz)
            if nlen > 1e-5:
                nx /= nlen
                nz /= nlen
            else:
                nx, nz = n_in_x, n_in_z
        else:
            cx = c1x + n_in_x * 4.0
            cz = c1z + n_in_z * 4.0
            nx, nz = n_in_x, n_in_z

        cx += nx * lateral_offset
        cz += nz * lateral_offset
        rot_deg = compute_yaw_deg_from_road_normal(nx, nz, front_axis)
        return (True, cx, cz, rot_deg, abs(d0))


def build_base_layers(snap_field: RoadSnapField) -> Dict[str, Image.Image]:
    iw, ih = int(WORLD_W), int(WORLD_H)
    if na.DEFAULT_SAT.exists():
        sat_img = Image.open(na.DEFAULT_SAT).convert("RGB").resize((iw, ih), Image.Resampling.BILINEAR)
    else:
        sat_img = Image.new("RGB", (iw, ih), (36, 42, 36))

    asph_resized = Image.fromarray((snap_field.asphalt_mask.astype(np.uint8) * 255), mode="L").resize(
        (iw, ih), Image.Resampling.NEAREST
    )
    asph_bool = np.asarray(asph_resized, dtype=np.uint8) > 127

    sat_arr = np.asarray(sat_img, dtype=np.float32)
    combo = sat_arr * 0.72
    combo[asph_bool] = combo[asph_bool] * 0.55 + np.array([45.0, 185.0, 95.0], dtype=np.float32) * 0.45
    edge = np.zeros_like(asph_bool)
    edge[1:-1, 1:-1] = asph_bool[1:-1, 1:-1] & (
        (~asph_bool[:-2, 1:-1]) | (~asph_bool[2:, 1:-1]) | (~asph_bool[1:-1, :-2]) | (~asph_bool[1:-1, 2:])
    )
    combo[edge] = np.array([120.0, 255.0, 210.0], dtype=np.float32)
    sat_asphalt_img = Image.fromarray(np.clip(np.round(combo), 0, 255).astype(np.uint8), mode="RGB")

    s0 = snap_field.s0.astype(np.float32) / 255.0
    s1 = snap_field.s1.astype(np.float32) / 255.0
    palette0 = np.array([[55, 58, 66], [115, 118, 125], [195, 190, 175], [95, 165, 70]], dtype=np.float32)
    palette1 = np.array([[30, 90, 40], [140, 105, 70], [45, 125, 200], [150, 75, 170]], dtype=np.float32)
    splat_rgb = np.tensordot(s0, palette0, axes=([2], [0])) + np.tensordot(s1, palette1, axes=([2], [0]))
    splat_img = Image.fromarray(np.clip(np.round(splat_rgb), 0, 255).astype(np.uint8), mode="RGB").resize(
        (iw, ih), Image.Resampling.BILINEAR
    )

    return {
        "Satélite + Asfalto": sat_asphalt_img,
        "Apenas Satélite": sat_img,
        "Splatmap (Materiais)": splat_img,
    }


def run_self_test() -> int:
    print("[self-test] Loading catalog:", DEFAULT_CATALOG)
    catalog = load_catalog(DEFAULT_CATALOG)
    assert len(catalog) >= 1, "Catalog must have at least 1 entry (parada)"
    parada = next((c for c in catalog if c.type_name == "parada"), None)
    assert parada is not None, "Missing 'parada' entry in props_catalog.txt"

    print("[self-test] Building RoadSnapField from splatmap_0/1...")
    field = RoadSnapField(na.DEFAULT_SPLAT0, na.DEFAULT_SPLAT1)

    for axis in ("+Z", "-Z", "+X", "-X"):
        for nx, nz in ((1.0, 0.0), (0.0, 1.0), (-0.6, 0.8), (0.7071, -0.7071)):
            deg = compute_yaw_deg_from_road_normal(nx, nz, axis)
            fx, fz = local_front_dir_world(deg, axis)
            dot = fx * nx + fz * nz
            assert dot > 0.999, f"Axis {axis} orientation mismatch: dot={dot}"

    snapped, sx, sz, rot_deg, _ = field.snap_to_curb(-42.0, -45.0, parada.curb_offset, parada.front_axis)
    assert snapped, "Expected curb snap near (-42, -45) to succeed"
    sdf_after, gx, gz = field.sample_sdf_and_grad(sx, sz)
    assert sdf_after > 0.3, f"Snapped prop must sit outside asphalt (sdf={sdf_after:.2f})"
    fx, fz = local_front_dir_world(rot_deg, parada.front_axis)
    road_dot = fx * (-gx) + fz * (-gz)
    assert road_dot > 0.98, f"Prop front must face road (-grad), dot={road_dot:.3f}"

    ponte = next((c for c in catalog if c.type_name == "ponte"), None)
    assert ponte is not None, "Missing 'ponte' entry in props_catalog.txt"
    assert ponte.snap_mode == "road", f"Expected ponte snap_mode='road', got {ponte.snap_mode}"
    psnapped, px, pz, prot, _ = field.snap_to_road_center(-42.0, -45.0, ponte.curb_offset, ponte.front_axis)
    assert psnapped, "Expected road-center snap near (-42, -45) to succeed"
    psdf, _, _ = field.sample_sdf_and_grad(px, pz)
    assert psdf < -0.5, f"Road-center prop must sit inside asphalt (sdf={psdf:.2f})"

    sample = [PropInstance(1, "parada", sx, sz, 0.0, rot_deg, 1.0)]
    txt = format_props_text(sample)
    parsed = parse_props_text(txt)
    assert len(parsed) == 1 and parsed[0].id == 1 and parsed[0].type_name == "parada"
    assert abs(parsed[0].world_x - sx) < 0.02 and abs(parsed[0].world_z - sz) < 0.02

    print(
        f"[self-test] PASS: catalog={len(catalog)} entries, "
        f"snap(-42,-45)->({sx:.2f}, {sz:.2f}) rot={rot_deg:.1f}deg "
        f"sdf_out={sdf_after:.2f}m road_dot={road_dot:.4f}"
    )
    return 0


class PropEditorApp:
    def __init__(self, root) -> None:
        import tkinter as tk
        from tkinter import messagebox, ttk

        self.tk = tk
        self.ttk = ttk
        self.messagebox = messagebox
        self.root = root
        self.root.title("Branquinho Simulator — Editor 2D (Props, Postes & Árvores)")
        self.root.geometry("1440x900")

        self.catalog = load_catalog(DEFAULT_CATALOG)
        self.catalog_map: Dict[str, CatalogEntry] = {c.type_name: c for c in self.catalog}
        self.snap_field = RoadSnapField(na.DEFAULT_SPLAT0, na.DEFAULT_SPLAT1)
        self.layers = build_base_layers(self.snap_field)

        self.instances: List[PropInstance] = []
        self.poles: List[PoleInstance] = []
        self.trees: List[TreeInstance] = []
        self.undo_stack: List[Tuple[str, object]] = []

        self.sel_kind: Optional[str] = None  # "prop" | "pole" | "tree" | None
        self.sel_idx: Optional[int] = None
        self.next_id = 1
        self.dirty_props = False
        self.dirty_poles = False
        self.dirty_trees = False

        self.view_cx = HALF_W - 42.0
        self.view_cy = HALF_H - 45.0
        self.zoom = 1.6
        self.tk_photo = None

        self.hover_world: Optional[Tuple[float, float]] = None
        self.panning = False
        self.pan_start_x = 0
        self.pan_start_y = 0
        self.pan_start_cx = 0.0
        self.pan_start_cy = 0.0
        self.dragging_item = False
        self.space_held = False

        self._build_ui()
        self.reload_all(silent=True)
        self._bind_events()
        self.canvas.focus_set()
        self.redraw()

    def _build_ui(self) -> None:
        tk, ttk = self.tk, self.ttk

        main_pane = ttk.PanedWindow(self.root, orient=tk.HORIZONTAL)
        main_pane.pack(fill=tk.BOTH, expand=True)

        left_frame = ttk.Frame(main_pane)
        main_pane.add(left_frame, weight=4)

        self.canvas = tk.Canvas(left_frame, bg="#181a1f", highlightthickness=0, cursor="crosshair", takefocus=1)
        self.canvas.pack(fill=tk.BOTH, expand=True)

        self.status_var = tk.StringVar(value="Pronto.")
        status_bar = ttk.Label(left_frame, textvariable=self.status_var, relief=tk.SUNKEN, anchor=tk.W, padding=(6, 3))
        status_bar.pack(fill=tk.X, side=tk.BOTTOM)

        side = ttk.Frame(main_pane, padding=8, width=350)
        main_pane.add(side, weight=0)

        ttk.Label(side, text="Ferramenta (1 / 2)", font=("Segoe UI", 9, "bold")).pack(anchor=tk.W)
        self.mode_var = tk.StringVar(value="place")
        mode_row = ttk.Frame(side)
        mode_row.pack(fill=tk.X, pady=(2, 6))
        ttk.Radiobutton(mode_row, text="Colocar (1)", variable=self.mode_var, value="place",
                        command=lambda: (self.canvas.focus_set(), self.redraw())).pack(side=tk.LEFT, padx=(0, 8))
        ttk.Radiobutton(mode_row, text="Mover/Sel (2)", variable=self.mode_var, value="select",
                        command=lambda: (self.canvas.focus_set(), self.redraw())).pack(side=tk.LEFT)

        ttk.Label(side, text="Objeto do Catálogo", font=("Segoe UI", 9, "bold")).pack(anchor=tk.W)
        type_row = ttk.Frame(side)
        type_row.pack(fill=tk.X, pady=(2, 6))
        self.type_var = tk.StringVar(value=self.catalog[0].type_name if self.catalog else "parada")
        self.type_combo = ttk.Combobox(type_row, textvariable=self.type_var, state="readonly",
                                       values=[c.type_name for c in self.catalog])
        self.type_combo.pack(side=tk.LEFT, fill=tk.X, expand=True)
        self.type_combo.bind("<<ComboboxSelected>>", lambda _e: self._on_type_changed())
        ttk.Button(type_row, text="↻", width=3, command=self.reload_catalog).pack(side=tk.LEFT, padx=(4, 0))

        ttk.Label(side, text="Camada do Mapa", font=("Segoe UI", 9, "bold")).pack(anchor=tk.W)
        self.layer_var = tk.StringVar(value="Satélite + Asfalto")
        layer_cb = ttk.Combobox(side, textvariable=self.layer_var, state="readonly", values=list(self.layers.keys()))
        layer_cb.pack(fill=tk.X, pady=(2, 6))
        layer_cb.bind("<<ComboboxSelected>>", lambda _e: (self.canvas.focus_set(), self.redraw()))

        self.snap_var = tk.BooleanVar(value=True)
        self.poles_var = tk.BooleanVar(value=True)
        self.trees_var = tk.BooleanVar(value=True)
        self.ids_var = tk.BooleanVar(value=True)
        ttk.Checkbutton(side, text="Snap Automático (G)", variable=self.snap_var,
                        command=lambda: (self.canvas.focus_set(), self.redraw())).pack(anchor=tk.W)
        ttk.Checkbutton(side, text="Mostrar Postes (selecionáveis)", variable=self.poles_var,
                        command=lambda: (self.canvas.focus_set(), self.redraw())).pack(anchor=tk.W)
        ttk.Checkbutton(side, text="Mostrar Árvores no zoom (selecionáveis)", variable=self.trees_var,
                        command=lambda: (self.canvas.focus_set(), self.redraw())).pack(anchor=tk.W)
        ttk.Checkbutton(side, text="Mostrar #IDs", variable=self.ids_var,
                        command=lambda: (self.canvas.focus_set(), self.redraw())).pack(anchor=tk.W)

        ttk.Separator(side, orient=tk.HORIZONTAL).pack(fill=tk.X, pady=6)

        self.sel_info_var = tk.StringVar(value="Parâmetros (Ativo / Selecionado)")
        ttk.Label(side, textvariable=self.sel_info_var, font=("Segoe UI", 9, "bold")).pack(anchor=tk.W)
        grid = ttk.Frame(side)
        grid.pack(fill=tk.X, pady=4)

        def add_spin(row: int, label: str, var, from_: float, to: float, inc: float, cmd):
            ttk.Label(grid, text=label).grid(row=row, column=0, sticky=tk.W, pady=2)
            sb = ttk.Spinbox(grid, textvariable=var, from_=from_, to=to, increment=inc, width=10, command=cmd)
            sb.grid(row=row, column=1, sticky=tk.E, pady=2)
            sb.bind("<Return>", lambda _e: (cmd(), self.canvas.focus_set()))
            sb.bind("<FocusOut>", lambda _e: cmd())

        first_cat = self.catalog[0] if self.catalog else None
        self.curb_off_var = tk.DoubleVar(value=first_cat.curb_offset if first_cat else 1.45)
        self.rot_var = tk.DoubleVar(value=0.0)
        self.scale_var = tk.DoubleVar(value=first_cat.default_scale if first_cat else 1.0)
        self.yoff_var = tk.DoubleVar(value=first_cat.default_y_off if first_cat else 0.0)

        add_spin(0, "Dist./Offset (m):", self.curb_off_var, -10.0, 10.0, 0.1, self._apply_params_from_ui)
        add_spin(1, "Rotação Y (°):", self.rot_var, -360.0, 360.0, 5.0, self._apply_params_from_ui)
        add_spin(2, "Escala:", self.scale_var, 0.1, 10.0, 0.05, self._apply_params_from_ui)
        add_spin(3, "Y Offset (m):", self.yoff_var, -5.0, 5.0, 0.05, self._apply_params_from_ui)
        grid.columnconfigure(0, weight=1)

        btn_row1 = ttk.Frame(side)
        btn_row1.pack(fill=tk.X, pady=2)
        ttk.Button(btn_row1, text="-15° (Q)", command=lambda: self.rotate_current(15.0)).pack(side=tk.LEFT, expand=True, fill=tk.X, padx=1)
        ttk.Button(btn_row1, text="+15° (E)", command=lambda: self.rotate_current(-15.0)).pack(side=tk.LEFT, expand=True, fill=tk.X, padx=1)
        ttk.Button(btn_row1, text="180° (F)", command=self.flip_180).pack(side=tk.LEFT, expand=True, fill=tk.X, padx=1)

        btn_row2 = ttk.Frame(side)
        btn_row2.pack(fill=tk.X, pady=2)
        ttk.Button(btn_row2, text="Re-Snap (S)", command=self.resnap_selected).pack(side=tk.LEFT, expand=True, fill=tk.X, padx=1)
        ttk.Button(btn_row2, text="Duplicar (D)", command=self.duplicate_selected).pack(side=tk.LEFT, expand=True, fill=tk.X, padx=1)
        ttk.Button(btn_row2, text="Apagar (Del)", command=self.delete_selected).pack(side=tk.LEFT, expand=True, fill=tk.X, padx=1)

        ttk.Separator(side, orient=tk.HORIZONTAL).pack(fill=tk.X, pady=6)

        file_row1 = ttk.Frame(side)
        file_row1.pack(fill=tk.X, pady=2)
        ttk.Button(file_row1, text="Salvar (Ctrl+S)", command=self.save_props).pack(side=tk.LEFT, expand=True, fill=tk.X, padx=1)
        ttk.Button(file_row1, text="Desfazer (Ctrl+Z)", command=self.undo).pack(side=tk.LEFT, expand=True, fill=tk.X, padx=1)

        file_row2 = ttk.Frame(side)
        file_row2.pack(fill=tk.X, pady=2)
        ttk.Button(file_row2, text="Recarregar (F5)", command=self.reload_all).pack(side=tk.LEFT, expand=True, fill=tk.X, padx=1)
        ttk.Button(file_row2, text="Preview PNG", command=self.export_preview).pack(side=tk.LEFT, expand=True, fill=tk.X, padx=1)

        nav_row = ttk.Frame(side)
        nav_row.pack(fill=tk.X, pady=2)
        ttk.Button(nav_row, text="Ir p/ Ônibus", command=self.goto_bus).pack(side=tk.LEFT, expand=True, fill=tk.X, padx=1)
        ttk.Button(nav_row, text="Reset Zoom", command=self.reset_zoom).pack(side=tk.LEFT, expand=True, fill=tk.X, padx=1)

        ttk.Separator(side, orient=tk.HORIZONTAL).pack(fill=tk.X, pady=6)

        self.list_label_var = tk.StringVar(value="Props no Mapa (0)")
        ttk.Label(side, textvariable=self.list_label_var, font=("Segoe UI", 9, "bold")).pack(anchor=tk.W)

        list_frame = ttk.Frame(side)
        list_frame.pack(fill=tk.BOTH, expand=True, pady=(2, 0))
        self.listbox = tk.Listbox(list_frame, font=("Consolas", 9), exportselection=False)
        scroll = ttk.Scrollbar(list_frame, orient=tk.VERTICAL, command=self.listbox.yview)
        self.listbox.configure(yscrollcommand=scroll.set)
        self.listbox.pack(side=tk.LEFT, fill=tk.BOTH, expand=True)
        scroll.pack(side=tk.RIGHT, fill=tk.Y)
        self.listbox.bind("<<ListboxSelect>>", self._on_list_select)

    def _bind_events(self) -> None:
        c = self.canvas
        c.bind("<Configure>", lambda _e: self.redraw())
        c.bind("<Motion>", self._on_motion)
        c.bind("<ButtonPress-1>", self._on_left_press)
        c.bind("<B1-Motion>", self._on_left_drag)
        c.bind("<ButtonRelease-1>", self._on_left_release)
        c.bind("<ButtonPress-2>", self._on_pan_start)
        c.bind("<B2-Motion>", self._on_pan_drag)
        c.bind("<ButtonRelease-2>", self._on_pan_end)
        c.bind("<ButtonPress-3>", self._on_pan_start)
        c.bind("<B3-Motion>", self._on_pan_drag)
        c.bind("<ButtonRelease-3>", self._on_pan_end)
        c.bind("<MouseWheel>", self._on_wheel)
        c.bind("<Button-4>", lambda e: self._zoom_at(e.x, e.y, 1.15))
        c.bind("<Button-5>", lambda e: self._zoom_at(e.x, e.y, 1.0 / 1.15))

        r = self.root
        r.bind("<KeyPress-space>", lambda _e: setattr(self, "space_held", True))
        r.bind("<KeyRelease-space>", lambda _e: setattr(self, "space_held", False))
        r.bind("<Control-s>", lambda _e: self.save_props())
        r.bind("<Control-z>", lambda _e: self.undo())
        r.bind("<F5>", lambda _e: self.reload_all())
        r.bind_all("<Delete>", lambda _e: self._hotkey(self.delete_selected))
        r.bind_all("<BackSpace>", lambda _e: self._hotkey(self.delete_selected))
        r.bind_all("<Key-1>", lambda _e: self._hotkey(lambda: (self.mode_var.set("place"), self.redraw())))
        r.bind_all("<Key-2>", lambda _e: self._hotkey(lambda: (self.mode_var.set("select"), self.redraw())))
        r.bind_all("<Key-g>", lambda _e: self._hotkey(lambda: (self.snap_var.set(not self.snap_var.get()), self.redraw())))
        r.bind_all("<Key-f>", lambda _e: self._hotkey(self.flip_180))
        r.bind_all("<Key-q>", lambda _e: self._hotkey(lambda: self.rotate_current(15.0)))
        r.bind_all("<Key-e>", lambda _e: self._hotkey(lambda: self.rotate_current(-15.0)))
        r.bind_all("<Key-s>", lambda _e: self._hotkey(self.resnap_selected))
        r.bind_all("<Key-d>", lambda _e: self._hotkey(self.duplicate_selected))
        r.bind_all("<Left>", lambda _e: self._hotkey(lambda: self.nudge_selected(-0.5, 0.0)))
        r.bind_all("<Right>", lambda _e: self._hotkey(lambda: self.nudge_selected(0.5, 0.0)))
        r.bind_all("<Up>", lambda _e: self._hotkey(lambda: self.nudge_selected(0.0, -0.5)))
        r.bind_all("<Down>", lambda _e: self._hotkey(lambda: self.nudge_selected(0.0, 0.5)))
        r.bind_all("<Shift-Left>", lambda _e: self._hotkey(lambda: self.nudge_selected(-0.1, 0.0)))
        r.bind_all("<Shift-Right>", lambda _e: self._hotkey(lambda: self.nudge_selected(0.1, 0.0)))
        r.bind_all("<Shift-Up>", lambda _e: self._hotkey(lambda: self.nudge_selected(0.0, -0.1)))
        r.bind_all("<Shift-Down>", lambda _e: self._hotkey(lambda: self.nudge_selected(0.0, 0.1)))
        r.protocol("WM_DELETE_WINDOW", self._on_close)

    def _hotkey(self, fn):
        focus = self.root.focus_get()
        if focus is not None and focus.winfo_class() in ("TSpinbox", "Spinbox", "Entry", "TEntry"):
            return None
        fn()
        return "break"

    def canvas_to_world(self, cx: float, cy: float) -> Tuple[float, float]:
        cw = max(1, self.canvas.winfo_width())
        ch = max(1, self.canvas.winfo_height())
        ix = self.view_cx + (cx - cw * 0.5) / self.zoom
        iy = self.view_cy + (cy - ch * 0.5) / self.zoom
        return (ix - HALF_W, iy - HALF_H)

    def world_to_canvas(self, wx: float, wz: float) -> Tuple[float, float]:
        cw = max(1, self.canvas.winfo_width())
        ch = max(1, self.canvas.winfo_height())
        ix = wx + HALF_W
        iy = wz + HALF_H
        cx = cw * 0.5 + (ix - self.view_cx) * self.zoom
        cy = ch * 0.5 + (iy - self.view_cy) * self.zoom
        return (cx, cy)

    def active_entry(self) -> CatalogEntry:
        t = self.type_var.get()
        if t in self.catalog_map:
            return self.catalog_map[t]
        return self.catalog[0]

    def _on_type_changed(self) -> None:
        cat = self.active_entry()
        if self.sel_kind is None:
            self.curb_off_var.set(cat.curb_offset)
            self.scale_var.set(cat.default_scale)
            self.yoff_var.set(cat.default_y_off)
        self.canvas.focus_set()
        self.redraw()

    def reload_catalog(self) -> None:
        self.catalog = load_catalog(DEFAULT_CATALOG)
        self.catalog_map = {c.type_name: c for c in self.catalog}
        self.type_combo["values"] = [c.type_name for c in self.catalog]
        if self.catalog and self.type_var.get() not in self.catalog_map:
            self.type_var.set(self.catalog[0].type_name)
        self.status_var.set(f"Catálogo recarregado: {len(self.catalog)} tipos.")
        self.canvas.focus_set()
        self.redraw()

    def reload_all(self, silent: bool = False) -> None:
        self.instances = parse_props_text(DEFAULT_PROPS.read_text(encoding="utf-8")) if DEFAULT_PROPS.exists() else []
        self.poles = load_lightpoles(DEFAULT_POLES)
        self.trees = load_trees(DEFAULT_TREES)
        self.next_id = max((it.id for it in self.instances), default=0) + 1
        self.sel_kind = None
        self.sel_idx = None
        self.dirty_props = False
        self.dirty_poles = False
        self.dirty_trees = False
        self._refresh_listbox()
        if not silent:
            self.status_var.set(
                f"Recarregado: {len(self.instances)} props, {len(self.poles)} postes, {len(self.trees)} árvores."
            )
        self.redraw()

    def save_props(self) -> None:
        saved: List[str] = []
        if self.dirty_props or not DEFAULT_PROPS.exists():
            DEFAULT_PROPS.parent.mkdir(parents=True, exist_ok=True)
            DEFAULT_PROPS.write_text(format_props_text(self.instances), encoding="utf-8")
            self.dirty_props = False
            saved.append("props.txt")
        if self.dirty_poles:
            DEFAULT_POLES.write_text(format_lightpoles_text(self.poles), encoding="utf-8")
            self.dirty_poles = False
            saved.append("lightpoles.txt")
        if self.dirty_trees:
            DEFAULT_TREES.write_text(format_trees_text(self.trees), encoding="utf-8")
            self.dirty_trees = False
            saved.append("trees.txt")
        if not saved:
            DEFAULT_PROPS.write_text(format_props_text(self.instances), encoding="utf-8")
            saved.append("props.txt")
        self.status_var.set(f"Salvo ({', '.join(saved)}) — aperte F3 no simulador para atualizar!")

    def _push_undo(self, kind: str) -> None:
        if len(self.undo_stack) >= 40:
            self.undo_stack.pop(0)
        if kind == "prop":
            self.undo_stack.append(("prop", copy.deepcopy(self.instances)))
        elif kind == "pole":
            self.undo_stack.append(("pole", copy.deepcopy(self.poles)))
        elif kind == "tree":
            self.undo_stack.append(("tree", copy.deepcopy(self.trees)))

    def undo(self) -> None:
        if not self.undo_stack:
            self.status_var.set("Nada para desfazer.")
            return
        kind, snap = self.undo_stack.pop()
        self.sel_kind = None
        self.sel_idx = None
        if kind == "prop":
            self.instances = snap  # type: ignore[assignment]
            self.dirty_props = True
        elif kind == "pole":
            self.poles = snap  # type: ignore[assignment]
            self.dirty_poles = True
        elif kind == "tree":
            self.trees = snap  # type: ignore[assignment]
            self.dirty_trees = True
        self._refresh_listbox()
        self.redraw()
        self.status_var.set("Desfeito.")

    def _refresh_listbox(self) -> None:
        self.listbox.delete(0, self.tk.END)
        for it in self.instances:
            self.listbox.insert(
                self.tk.END,
                f"#{it.id:<3d} {it.type_name:<7s} ({it.world_x:6.1f},{it.world_z:6.1f}) {it.rotation_y_deg:5.1f}°",
            )
        self.list_label_var.set(f"Props: {len(self.instances)} | Postes: {len(self.poles)} | Árvores: {len(self.trees)}")
        if self.sel_kind == "prop" and self.sel_idx is not None and 0 <= self.sel_idx < len(self.instances):
            self.listbox.selection_clear(0, self.tk.END)
            self.listbox.selection_set(self.sel_idx)
            self.listbox.see(self.sel_idx)

    def _sync_ui_from_selected(self) -> None:
        if self.sel_kind == "prop" and self.sel_idx is not None and 0 <= self.sel_idx < len(self.instances):
            it = self.instances[self.sel_idx]
            self.sel_info_var.set(f"Prop #{it.id} ({it.type_name})")
            self.rot_var.set(round(it.rotation_y_deg, 2))
            self.scale_var.set(round(it.scale, 2))
            self.yoff_var.set(round(it.y_offset, 2))
        elif self.sel_kind == "pole" and self.sel_idx is not None and 0 <= self.sel_idx < len(self.poles):
            p = self.poles[self.sel_idx]
            self.sel_info_var.set(f"Poste #{p.id}")
            self.rot_var.set(round(p.rotation_y_deg, 2))
            self.scale_var.set(round(p.scale, 2))
            self.yoff_var.set(0.0)
        elif self.sel_kind == "tree" and self.sel_idx is not None and 0 <= self.sel_idx < len(self.trees):
            t = self.trees[self.sel_idx]
            self.sel_info_var.set(f"Árvore #{self.sel_idx + 1}")
            self.rot_var.set(round(wrap_deg_360(math.degrees(t.yaw_rad)), 2))
            self.scale_var.set(round(t.scale, 2))
            self.yoff_var.set(0.0)
        else:
            self.sel_info_var.set("Parâmetros (Ativo / Selecionado)")

    def _apply_params_from_ui(self) -> None:
        if self.sel_kind is None or self.sel_idx is None:
            self.redraw()
            return
        self._push_undo(self.sel_kind)
        if self.sel_kind == "prop" and 0 <= self.sel_idx < len(self.instances):
            it = self.instances[self.sel_idx]
            it.rotation_y_deg = wrap_deg_360(float(self.rot_var.get()))
            it.scale = max(0.1, min(10.0, float(self.scale_var.get())))
            it.y_offset = float(self.yoff_var.get())
            self.dirty_props = True
        elif self.sel_kind == "pole" and 0 <= self.sel_idx < len(self.poles):
            p = self.poles[self.sel_idx]
            p.rotation_y_deg = wrap_deg_360(float(self.rot_var.get()))
            p.scale = max(0.1, min(5.0, float(self.scale_var.get())))
            self.dirty_poles = True
        elif self.sel_kind == "tree" and 0 <= self.sel_idx < len(self.trees):
            t = self.trees[self.sel_idx]
            t.yaw_rad = math.radians(wrap_deg_360(float(self.rot_var.get())))
            t.scale = max(0.2, min(5.0, float(self.scale_var.get())))
            self.dirty_trees = True
        self._refresh_listbox()
        self.redraw()

    def _on_list_select(self, _e) -> None:
        sel = self.listbox.curselection()
        if not sel:
            return
        idx = int(sel[0])
        if 0 <= idx < len(self.instances):
            self.sel_kind = "prop"
            self.sel_idx = idx
            it = self.instances[idx]
            self.view_cx = it.world_x + HALF_W
            self.view_cy = it.world_z + HALF_H
            self._sync_ui_from_selected()
            self.canvas.focus_set()
            self.redraw()

    def _compute_placement(self, wx: float, wz: float, type_name: str) -> Tuple[bool, float, float, float, float]:
        cat = self.catalog_map.get(type_name, self.active_entry())
        curb_off = float(self.curb_off_var.get())
        extra_rot = float(self.rot_var.get()) if self.sel_kind is None else 0.0
        if self.snap_var.get():
            if cat.snap_mode == "road":
                snapped, px, pz, rot_deg, dist = self.snap_field.snap_to_road_center(wx, wz, curb_off, cat.front_axis)
            else:
                snapped, px, pz, rot_deg, dist = self.snap_field.snap_to_curb(wx, wz, curb_off, cat.front_axis)
            if snapped:
                return (True, px, pz, wrap_deg_360(rot_deg + extra_rot), dist)
        d, _, _ = self.snap_field.sample_sdf_and_grad(wx, wz)
        return (False, wx, wz, wrap_deg_360(extra_rot), abs(d))

    def _pick_any_at(self, wx: float, wz: float) -> Tuple[Optional[str], Optional[int]]:
        thresh_m = max(3.5, 14.0 / self.zoom)
        best_d2 = thresh_m * thresh_m
        best_kind: Optional[str] = None
        best_idx: Optional[int] = None

        for idx, it in enumerate(self.instances):
            d2 = (it.world_x - wx) ** 2 + (it.world_z - wz) ** 2
            if d2 < best_d2:
                best_d2 = d2
                best_kind, best_idx = "prop", idx

        if self.poles_var.get():
            for idx, p in enumerate(self.poles):
                d2 = (p.world_x - wx) ** 2 + (p.world_z - wz) ** 2
                if d2 < best_d2:
                    best_d2 = d2
                    best_kind, best_idx = "pole", idx

        if self.trees_var.get() and self.zoom >= 1.2:
            for idx, t in enumerate(self.trees):
                if abs(t.world_x - wx) > thresh_m or abs(t.world_z - wz) > thresh_m:
                    continue
                d2 = (t.world_x - wx) ** 2 + (t.world_z - wz) ** 2
                if d2 < best_d2:
                    best_d2 = d2
                    best_kind, best_idx = "tree", idx

        return best_kind, best_idx

    def _on_motion(self, event) -> None:
        wx, wz = self.canvas_to_world(event.x, event.y)
        self.hover_world = (wx, wz)
        if self.mode_var.get() == "place":
            cat = self.active_entry()
            snapped, px, pz, rot_deg, dist = self._compute_placement(wx, wz, cat.type_name)
            snap_name = "Snap Centro Pista" if cat.snap_mode == "road" else "Snap Meio-Fio"
            snap_tag = f"{snap_name} ({dist:.1f}m)" if snapped else f"Livre (SDF={dist:.1f}m)"
            self.status_var.set(
                f"Cursor X={wx:.1f} Z={wz:.1f} -> {cat.type_name} em ({px:.2f}, {pz:.2f}) Rot={rot_deg:.1f}° [{snap_tag}]"
            )
            self.redraw()

    def _on_left_press(self, event) -> None:
        self.canvas.focus_set()
        if self.space_held:
            self._on_pan_start(event)
            return

        wx, wz = self.canvas_to_world(event.x, event.y)
        ctrl_held = (event.state & 0x0004) != 0

        if self.mode_var.get() == "select" or ctrl_held:
            kind, idx = self._pick_any_at(wx, wz)
            self.sel_kind = kind
            self.sel_idx = idx
            if kind is not None and idx is not None:
                self._sync_ui_from_selected()
                self._refresh_listbox()
                self.dragging_item = True
                self._push_undo(kind)
                self.status_var.set(f"Selecionado: {self.sel_info_var.get()} (arraste ou use as setas)")
            else:
                self.listbox.selection_clear(0, self.tk.END)
                self._sync_ui_from_selected()
            self.redraw()
            return

        cat = self.active_entry()
        _, px, pz, rot_deg, _ = self._compute_placement(wx, wz, cat.type_name)
        self._push_undo("prop")
        inst = PropInstance(
            id=self.next_id,
            type_name=cat.type_name,
            world_x=px,
            world_z=pz,
            y_offset=float(self.yoff_var.get()),
            rotation_y_deg=rot_deg,
            scale=float(self.scale_var.get()),
        )
        self.next_id += 1
        self.instances.append(inst)
        self.sel_kind = "prop"
        self.sel_idx = len(self.instances) - 1
        self.dirty_props = True
        self._sync_ui_from_selected()
        self._refresh_listbox()
        self.redraw()

    def _on_left_drag(self, event) -> None:
        if self.panning:
            self._on_pan_drag(event)
            return
        if not self.dragging_item or self.sel_kind is None or self.sel_idx is None:
            return
        wx, wz = self.canvas_to_world(event.x, event.y)

        if self.sel_kind == "prop":
            it = self.instances[self.sel_idx]
            cat = self.catalog_map.get(it.type_name, self.active_entry())
            if self.snap_var.get():
                if cat.snap_mode == "road":
                    snapped, px, pz, rot_deg, _ = self.snap_field.snap_to_road_center(wx, wz, float(self.curb_off_var.get()), cat.front_axis)
                else:
                    snapped, px, pz, rot_deg, _ = self.snap_field.snap_to_curb(wx, wz, float(self.curb_off_var.get()), cat.front_axis)
                if snapped:
                    it.world_x, it.world_z, it.rotation_y_deg = px, pz, rot_deg
                else:
                    it.world_x, it.world_z = wx, wz
            else:
                it.world_x, it.world_z = wx, wz
            self.dirty_props = True
        elif self.sel_kind == "pole":
            p = self.poles[self.sel_idx]
            if self.snap_var.get():
                snapped, px, pz, rot_deg, _ = self.snap_field.snap_to_curb(wx, wz, 0.65, "+Z")
                if snapped:
                    p.world_x, p.world_z, p.rotation_y_deg = px, pz, rot_deg
                else:
                    p.world_x, p.world_z = wx, wz
            else:
                p.world_x, p.world_z = wx, wz
            self.dirty_poles = True
        elif self.sel_kind == "tree":
            t = self.trees[self.sel_idx]
            t.world_x, t.world_z = wx, wz
            self.dirty_trees = True

        self._sync_ui_from_selected()
        self.redraw()

    def _on_left_release(self, event) -> None:
        if self.panning:
            self._on_pan_end(event)
            return
        if self.dragging_item:
            self.dragging_item = False
            self._refresh_listbox()

    def _on_pan_start(self, event) -> None:
        self.canvas.focus_set()
        self.panning = True
        self.pan_start_x = event.x
        self.pan_start_y = event.y
        self.pan_start_cx = self.view_cx
        self.pan_start_cy = self.view_cy

    def _on_pan_drag(self, event) -> None:
        if not self.panning:
            return
        dx = (event.x - self.pan_start_x) / self.zoom
        dy = (event.y - self.pan_start_y) / self.zoom
        self.view_cx = max(0.0, min(WORLD_W, self.pan_start_cx - dx))
        self.view_cy = max(0.0, min(WORLD_H, self.pan_start_cy - dy))
        self.redraw()

    def _on_pan_end(self, _event) -> None:
        self.panning = False

    def _on_wheel(self, event) -> None:
        factor = 1.15 if event.delta > 0 else (1.0 / 1.15)
        self._zoom_at(event.x, event.y, factor)

    def _zoom_at(self, cx: float, cy: float, factor: float) -> None:
        wx_before, wz_before = self.canvas_to_world(cx, cy)
        self.zoom = max(0.35, min(18.0, self.zoom * factor))
        wx_after, wz_after = self.canvas_to_world(cx, cy)
        self.view_cx += (wx_before - wx_after)
        self.view_cy += (wz_before - wz_after)
        self.redraw()

    def rotate_current(self, delta_deg: float) -> None:
        if self.sel_kind == "prop" and self.sel_idx is not None and 0 <= self.sel_idx < len(self.instances):
            self._push_undo("prop")
            it = self.instances[self.sel_idx]
            it.rotation_y_deg = wrap_deg_360(it.rotation_y_deg + delta_deg)
            self.dirty_props = True
            self._sync_ui_from_selected()
            self._refresh_listbox()
        elif self.sel_kind == "pole" and self.sel_idx is not None and 0 <= self.sel_idx < len(self.poles):
            self._push_undo("pole")
            p = self.poles[self.sel_idx]
            p.rotation_y_deg = wrap_deg_360(p.rotation_y_deg + delta_deg)
            self.dirty_poles = True
            self._sync_ui_from_selected()
        elif self.sel_kind == "tree" and self.sel_idx is not None and 0 <= self.sel_idx < len(self.trees):
            self._push_undo("tree")
            t = self.trees[self.sel_idx]
            t.yaw_rad += math.radians(delta_deg)
            self.dirty_trees = True
            self._sync_ui_from_selected()
        else:
            self.rot_var.set(round(wrap_deg_360(float(self.rot_var.get()) + delta_deg), 2))
        self.redraw()

    def nudge_selected(self, dx: float, dz: float) -> None:
        if self.sel_kind is None or self.sel_idx is None:
            return
        self._push_undo(self.sel_kind)
        if self.sel_kind == "prop" and 0 <= self.sel_idx < len(self.instances):
            it = self.instances[self.sel_idx]
            it.world_x += dx
            it.world_z += dz
            self.dirty_props = True
            self._refresh_listbox()
        elif self.sel_kind == "pole" and 0 <= self.sel_idx < len(self.poles):
            p = self.poles[self.sel_idx]
            p.world_x += dx
            p.world_z += dz
            self.dirty_poles = True
        elif self.sel_kind == "tree" and 0 <= self.sel_idx < len(self.trees):
            t = self.trees[self.sel_idx]
            t.world_x += dx
            t.world_z += dz
            self.dirty_trees = True
        self._sync_ui_from_selected()
        self.redraw()

    def flip_180(self) -> None:
        self.rotate_current(180.0)

    def resnap_selected(self) -> None:
        if self.sel_kind == "prop" and self.sel_idx is not None and 0 <= self.sel_idx < len(self.instances):
            it = self.instances[self.sel_idx]
            cat = self.catalog_map.get(it.type_name, self.active_entry())
            if cat.snap_mode == "road":
                snapped, px, pz, rot_deg, _ = self.snap_field.snap_to_road_center(
                    it.world_x, it.world_z, float(self.curb_off_var.get()), cat.front_axis
                )
            else:
                snapped, px, pz, rot_deg, _ = self.snap_field.snap_to_curb(
                    it.world_x, it.world_z, float(self.curb_off_var.get()), cat.front_axis
                )
            if snapped:
                self._push_undo("prop")
                it.world_x, it.world_z, it.rotation_y_deg = px, pz, rot_deg
                self.dirty_props = True
                self._sync_ui_from_selected()
                self._refresh_listbox()
                self.redraw()
                self.status_var.set(f"Re-encaixado Prop #{it.id}.")
        elif self.sel_kind == "pole" and self.sel_idx is not None and 0 <= self.sel_idx < len(self.poles):
            p = self.poles[self.sel_idx]
            snapped, px, pz, rot_deg, _ = self.snap_field.snap_to_curb(p.world_x, p.world_z, 0.65, "+Z")
            if snapped:
                self._push_undo("pole")
                p.world_x, p.world_z, p.rotation_y_deg = px, pz, rot_deg
                self.dirty_poles = True
                self._sync_ui_from_selected()
                self.redraw()
                self.status_var.set(f"Re-encaixado Poste #{p.id}.")

    def duplicate_selected(self) -> None:
        if self.sel_kind != "prop" or self.sel_idx is None or not (0 <= self.sel_idx < len(self.instances)):
            return
        src = self.instances[self.sel_idx]
        self._push_undo("prop")
        dup = PropInstance(
            id=self.next_id,
            type_name=src.type_name,
            world_x=src.world_x + 4.0,
            world_z=src.world_z + 4.0,
            y_offset=src.y_offset,
            rotation_y_deg=src.rotation_y_deg,
            scale=src.scale,
        )
        self.next_id += 1
        self.instances.append(dup)
        self.sel_kind = "prop"
        self.sel_idx = len(self.instances) - 1
        self.dirty_props = True
        self._sync_ui_from_selected()
        self._refresh_listbox()
        self.redraw()

    def delete_selected(self) -> None:
        if self.sel_kind is None or self.sel_idx is None:
            return
        if self.sel_kind == "prop" and 0 <= self.sel_idx < len(self.instances):
            self._push_undo("prop")
            removed = self.instances.pop(self.sel_idx)
            self.dirty_props = True
            self.status_var.set(f"Removido Prop #{removed.id}.")
        elif self.sel_kind == "pole" and 0 <= self.sel_idx < len(self.poles):
            self._push_undo("pole")
            removed_p = self.poles.pop(self.sel_idx)
            self.dirty_poles = True
            self.status_var.set(f"Removido Poste #{removed_p.id}.")
        elif self.sel_kind == "tree" and 0 <= self.sel_idx < len(self.trees):
            self._push_undo("tree")
            self.trees.pop(self.sel_idx)
            self.dirty_trees = True
            self.status_var.set(f"Removida Árvore #{self.sel_idx + 1}.")
        self.sel_kind = None
        self.sel_idx = None
        self._sync_ui_from_selected()
        self._refresh_listbox()
        self.redraw()

    def goto_bus(self) -> None:
        self.view_cx = HALF_W - 42.0
        self.view_cy = HALF_H - 45.0
        self.zoom = 2.5
        self.canvas.focus_set()
        self.redraw()

    def reset_zoom(self) -> None:
        self.view_cx = HALF_W
        self.view_cy = HALF_H
        cw = max(1, self.canvas.winfo_width())
        ch = max(1, self.canvas.winfo_height())
        self.zoom = min(cw / WORLD_W, ch / WORLD_H) * 0.95
        self.canvas.focus_set()
        self.redraw()

    def export_preview(self) -> None:
        img = self.layers[self.layer_var.get()].copy()
        draw = ImageDraw.Draw(img)
        for it in self.instances:
            cat = self.catalog_map.get(it.type_name, self.active_entry())
            ix = it.world_x + HALF_W
            iy = it.world_z + HALF_H
            fx, fz = local_front_dir_world(it.rotation_y_deg, cat.front_axis)
            draw.ellipse([ix - 5, iy - 5, ix + 5, iy + 5], fill=cat.color_hex, outline="#FFFFFF", width=2)
            draw.line([(ix, iy), (ix + fx * 12.0, iy + fz * 12.0)], fill="#FFFF00", width=2)
        DEFAULT_PREVIEW.parent.mkdir(parents=True, exist_ok=True)
        img.save(DEFAULT_PREVIEW)
        self.status_var.set(f"Preview salvo em {DEFAULT_PREVIEW}")

    def _on_close(self) -> None:
        if self.dirty_props or self.dirty_poles or self.dirty_trees:
            res = self.messagebox.askyesnocancel("Alterações não salvas", "Deseja salvar as alterações antes de sair?")
            if res is None:
                return
            if res:
                self.save_props()
        self.root.destroy()

    def _draw_prop_marker(
        self,
        wx: float,
        wz: float,
        rot_deg: float,
        scale: float,
        cat: CatalogEntry,
        is_selected: bool,
        is_ghost: bool,
        label: Optional[str],
    ) -> None:
        a = math.radians(rot_deg)
        c, s = math.cos(a), math.sin(a)
        hw = 0.5 * cat.footprint_w * scale
        hd = 0.5 * cat.footprint_d * scale

        corners_local = [(-hw, -hd), (hw, -hd), (hw, hd), (-hw, hd)]
        pts = []
        for lx, lz in corners_local:
            cxw = wx + lx * c + lz * s
            czw = wz - lx * s + lz * c
            px, py = self.world_to_canvas(cxw, czw)
            pts.extend([px, py])

        outline = "#FFD54F" if is_selected else ("#69F0AE" if is_ghost else "#FFFFFF")
        fill = "" if is_ghost else cat.color_hex
        stipple = "gray25" if is_ghost else ""
        self.canvas.create_polygon(
            pts,
            fill=fill,
            outline=outline,
            width=3 if is_selected else 2,
            stipple=stipple,
            dash=(4, 3) if is_ghost else (),
        )

        cx0, cy0 = self.world_to_canvas(wx, wz)
        if cat.snap_mode == "road":
            zx, zz = s, c
            line_len = max(16.0, (hd + 2.0) * self.zoom)
            self.canvas.create_line(
                cx0 - zx * line_len, cy0 - zz * line_len,
                cx0 + zx * line_len, cy0 + zz * line_len,
                fill="#FFFF00" if not is_ghost else "#69F0AE",
                width=2,
                arrow=self.tk.BOTH,
            )
        else:
            fx, fz = local_front_dir_world(rot_deg, cat.front_axis)
            arrow_len = max(14.0, (hd + 2.0) * self.zoom)
            self.canvas.create_line(
                cx0, cy0,
                cx0 + fx * arrow_len, cy0 + fz * arrow_len,
                fill="#FFFF00" if not is_ghost else "#69F0AE",
                width=3,
                arrow=self.tk.LAST,
            )

        if label and self.ids_var.get():
            self.canvas.create_text(
                cx0, cy0 - max(10.0, max(hw, hd) * self.zoom + 8.0),
                text=label,
                fill="#FFFFFF",
                font=("Segoe UI", 9, "bold"),
            )

    def redraw(self) -> None:
        cw = self.canvas.winfo_width()
        ch = self.canvas.winfo_height()
        if cw < 4 or ch < 4:
            return

        self.canvas.delete("all")
        base_img = self.layers[self.layer_var.get()]

        x0 = self.view_cx - (cw * 0.5) / self.zoom
        y0 = self.view_cy - (ch * 0.5) / self.zoom
        x1 = self.view_cx + (cw * 0.5) / self.zoom
        y1 = self.view_cy + (ch * 0.5) / self.zoom

        ix0 = max(0, int(math.floor(x0)))
        iy0 = max(0, int(math.floor(y0)))
        ix1 = min(int(WORLD_W), int(math.ceil(x1)))
        iy1 = min(int(WORLD_H), int(math.ceil(y1)))

        if ix1 > ix0 and iy1 > iy0:
            crop = base_img.crop((ix0, iy0, ix1, iy1))
            dst_w = max(1, int(round((ix1 - ix0) * self.zoom)))
            dst_h = max(1, int(round((iy1 - iy0) * self.zoom)))
            resample = Image.Resampling.NEAREST if self.zoom >= 5.0 else Image.Resampling.BILINEAR
            resized = crop.resize((dst_w, dst_h), resample)
            self.tk_photo = ImageTk.PhotoImage(resized)
            draw_x = (ix0 - x0) * self.zoom
            draw_y = (iy0 - y0) * self.zoom
            self.canvas.create_image(draw_x, draw_y, anchor=self.tk.NW, image=self.tk_photo)

        wx_min, wz_min = x0 - HALF_W - 10.0, y0 - HALF_H - 10.0
        wx_max, wz_max = x1 - HALF_W + 10.0, y1 - HALF_H + 10.0

        # Árvores (visíveis ao dar zoom para manter o mapa ágil)
        if self.trees_var.get() and self.zoom >= 1.2:
            for idx, t in enumerate(self.trees):
                if not (wx_min <= t.world_x <= wx_max and wz_min <= t.world_z <= wz_max):
                    continue
                cx, cy = self.world_to_canvas(t.world_x, t.world_z)
                is_sel = (self.sel_kind == "tree" and idx == self.sel_idx)
                r = max(3.0, min(9.0, 1.8 * t.scale * self.zoom))
                self.canvas.create_oval(
                    cx - r, cy - r, cx + r, cy + r,
                    fill="#43A047" if not is_sel else "#FFD54F",
                    outline="#FFF176" if is_sel else "#1B5E20",
                    width=2 if is_sel else 1,
                )

        # Postes de iluminação
        if self.poles_var.get():
            for idx, p in enumerate(self.poles):
                if not (wx_min <= p.world_x <= wx_max and wz_min <= p.world_z <= wz_max):
                    continue
                cx, cy = self.world_to_canvas(p.world_x, p.world_z)
                is_sel = (self.sel_kind == "pole" and idx == self.sel_idx)
                r = max(3.0, min(7.0, 1.5 * self.zoom))
                self.canvas.create_oval(
                    cx - r, cy - r, cx + r, cy + r,
                    fill="#FF8F00" if is_sel else "#FFE066",
                    outline="#FFFFFF" if is_sel else "#333333",
                    width=2 if is_sel else 1,
                )
                if is_sel or (self.ids_var.get() and self.zoom >= 2.2):
                    self.canvas.create_text(
                        cx, cy - r - 7,
                        text=f"P#{p.id}",
                        fill="#FFE066",
                        font=("Segoe UI", 8, "bold"),
                    )

        # Props colocados
        for idx, it in enumerate(self.instances):
            cat = self.catalog_map.get(it.type_name, self.active_entry())
            self._draw_prop_marker(
                it.world_x, it.world_z, it.rotation_y_deg, it.scale,
                cat,
                is_selected=(self.sel_kind == "prop" and idx == self.sel_idx),
                is_ghost=False,
                label=f"#{it.id} {it.type_name}",
            )

        # Ghost preview no modo Colocar
        if self.mode_var.get() == "place" and self.hover_world is not None:
            wx, wz = self.hover_world
            cat = self.active_entry()
            snapped, px, pz, rot_deg, _ = self._compute_placement(wx, wz, cat.type_name)
            if snapped:
                cx_cur, cy_cur = self.world_to_canvas(wx, wz)
                cx_snp, cy_snp = self.world_to_canvas(px, pz)
                self.canvas.create_line(cx_cur, cy_cur, cx_snp, cy_snp, fill="#69F0AE", dash=(3, 3), width=1)
            self._draw_prop_marker(
                px, pz, rot_deg, float(self.scale_var.get()),
                cat,
                is_selected=False,
                is_ghost=True,
                label=None,
            )


def main() -> int:
    parser = argparse.ArgumentParser(description="Editor 2D de Props, Postes & Árvores")
    parser.add_argument("--self-test", action="store_true", help="Executa validação headless e sai")
    args = parser.parse_args()

    if args.self_test:
        return run_self_test()

    import tkinter as tk

    root = tk.Tk()
    PropEditorApp(root)
    root.mainloop()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
