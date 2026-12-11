#!/usr/bin/env python3
"""
Gera as rotas pré-definidas dos patos na represa (lago do Campus do Vale) como
laços fechados de curvas de Bézier cúbicas e grava em `data/duck/duck_routes.txt`
(+ preview `data/duck/duck_routes_preview.png`).

Pipeline:
  1. Lê o canal B de `data/terrain/splatmap_1.png` e o reamostra na mesma grade
     1 m x 1930 x 1703 usada por `Water::BuildWaterMesh` (water.cpp), com o mesmo
     mapeamento mundo <-> grade (world_x = gx - 965, world_z = gz - 851.5).
  2. Calcula a distância euclidiana (m) até a margem (EDT de normalize_asphalt.py).
  3. Para cada rota (semente + raio + nº de pontos), encaixa a semente no ponto
     mais fundo da vizinhança, orienta uma elipse perturbada pelo eixo principal
     do lago (PCA local) e converte os waypoints em uma spline fechada de
     Catmull-Rom -> segmentos de Bézier cúbicos (continuidade C1):
         B_i(t) = (1-t)^3 P0 + 3(1-t)^2 t P1 + 3(1-t) t^2 P2 + t^3 P3
         P0 = W_i,  P1 = W_i + (W_{i+1} - W_{i-1}) / 6,
         P2 = W_{i+1} - (W_{i+2} - W_i) / 6,  P3 = W_{i+1}
  4. Valida 64 amostras por segmento: todas devem ficar a >= --margin metros da
     margem; se não, encolhe a rota (x0.92) e tenta de novo.

O arquivo gerado é editável à mão: cada rota é uma lista de 3N pontos de controle
(x z) e o segmento k usa (P[3k], P[3k+1], P[3k+2], P[3k+3 mod 3N]).

Uso: python tools/generate_duck_routes.py [--margin 5.0] [--seed 1047]
Somente stdlib + numpy + Pillow.
"""

from __future__ import annotations

import argparse
import math
import sys
from pathlib import Path
from typing import List, Tuple

import numpy as np
from PIL import Image, ImageDraw

sys.path.insert(0, str(Path(__file__).resolve().parent))
import normalize_asphalt as na  # noqa: E402

SPLAT1 = Path("data/terrain/splatmap_1.png")
DEFAULT_OUTPUT = Path("data/duck/duck_routes.txt")
DEFAULT_PREVIEW = Path("data/duck/duck_routes_preview.png")

# Mesma grade de water.cpp (m_GridW/m_GridH/m_WorldW/m_WorldH)
GRID_W, GRID_H = 1930, 1703
HALF_W, HALF_H = 0.5 * GRID_W, 0.5 * GRID_H

# (nome, semente x, semente z, raio base (m), achatamento (eixo menor / maior), nº waypoints,
#  nº patos, velocidade (m/s), espaçamento entre patos (m; <= 0 distribui igualmente), 1 = mãe + filhotes)
ROUTE_SPECS = [
    ("familia_sudoeste",  -30.0, 205.0, 22.0, 0.55,  9, 5, 0.50, 1.05, 1),
    ("casal_barragem",     12.0, 236.0, 12.0, 0.70,  7, 2, 0.42, 1.60, 0),
    ("bacia_central",      45.0, 150.0, 34.0, 0.80, 10, 3, 0.48, 0.0,  0),
    ("braco_norte",        95.0,  60.0, 34.0, 0.38, 10, 2, 0.45, 2.20, 0),
    ("cabeceira",         158.0,  28.5, 22.0, 0.60,  8, 1, 0.38, 0.0,  0),
    ("margem_oeste",      -77.0, 189.5, 12.0, 0.65,  7, 1, 0.35, 0.0,  0),
]
# Distância mínima (m) entre curvas de rotas diferentes (evita patos se atravessando)
MIN_ROUTE_SEPARATION = 3.0


def load_water_grid() -> np.ndarray:
    """Máscara de água [0..1] na grade 1 m (bilinear, idêntica a BuildWaterMesh)."""
    b = np.asarray(Image.open(SPLAT1).convert("RGBA"))[:, :, 2].astype(np.float32) / 255.0
    sh, sw = b.shape
    u = np.arange(GRID_W) / (GRID_W - 1)
    v = np.arange(GRID_H) / (GRID_H - 1)
    sx = np.clip(u * sw - 0.5, 0, sw - 1)
    sy = np.clip(v * sh - 0.5, 0, sh - 1)
    x0 = sx.astype(np.int32); x1 = np.minimum(sw - 1, x0 + 1); tx = (sx - x0).astype(np.float32)
    y0 = sy.astype(np.int32); y1 = np.minimum(sh - 1, y0 + 1); ty = (sy - y0).astype(np.float32)
    r0 = b[y0][:, x0] * (1 - tx) + b[y0][:, x1] * tx
    r1 = b[y1][:, x0] * (1 - tx) + b[y1][:, x1] * tx
    return r0 * (1 - ty)[:, None] + r1 * ty[:, None]


def sample_bilinear(grid: np.ndarray, wx: np.ndarray, wz: np.ndarray) -> np.ndarray:
    fx = np.clip(wx + HALF_W, 0, GRID_W - 1.001)
    fz = np.clip(wz + HALF_H, 0, GRID_H - 1.001)
    x0 = np.floor(fx).astype(np.int32); z0 = np.floor(fz).astype(np.int32)
    tx = fx - x0; tz = fz - z0
    g00 = grid[z0, x0]; g10 = grid[z0, x0 + 1]
    g01 = grid[z0 + 1, x0]; g11 = grid[z0 + 1, x0 + 1]
    return (g00 * (1 - tx) + g10 * tx) * (1 - tz) + (g01 * (1 - tx) + g11 * tx) * tz


def catmull_rom_to_bezier(waypoints: np.ndarray) -> np.ndarray:
    """Spline fechada de Catmull-Rom -> 3N pontos de controle de Bézier cúbica (C1)."""
    n = len(waypoints)
    cps = []
    for i in range(n):
        w_prev = waypoints[(i - 1) % n]
        w0 = waypoints[i]
        w1 = waypoints[(i + 1) % n]
        w2 = waypoints[(i + 2) % n]
        cps.append(w0)
        cps.append(w0 + (w1 - w_prev) / 6.0)
        cps.append(w1 - (w2 - w0) / 6.0)
    return np.array(cps, dtype=np.float64)


def sample_bezier_loop(cps: np.ndarray, per_seg: int = 64) -> np.ndarray:
    n_seg = len(cps) // 3
    t = np.linspace(0.0, 1.0, per_seg, endpoint=False)[:, None]
    b0 = (1 - t) ** 3; b1 = 3 * (1 - t) ** 2 * t; b2 = 3 * (1 - t) * t ** 2; b3 = t ** 3
    out = []
    for k in range(n_seg):
        p0, p1, p2 = cps[3 * k], cps[3 * k + 1], cps[3 * k + 2]
        p3 = cps[(3 * k + 3) % len(cps)]
        out.append(b0 * p0 + b1 * p1 + b2 * p2 + b3 * p3)
    return np.concatenate(out, axis=0)


def local_axis(water: np.ndarray, cx: float, cz: float, radius: float) -> float:
    """Ângulo (rad) do eixo principal das células de água num raio em torno do centro."""
    r = int(radius)
    gx, gz = int(cx + HALF_W), int(cz + HALF_H)
    win = water[max(0, gz - r):gz + r + 1, max(0, gx - r):gx + r + 1]
    zs, xs = np.nonzero(win)
    if len(xs) < 10:
        return 0.0
    xs = xs - xs.mean(); zs = zs - zs.mean()
    cov = np.cov(np.vstack([xs, zs]))
    evals, evecs = np.linalg.eigh(cov)
    major = evecs[:, np.argmax(evals)]
    return math.atan2(major[1], major[0])


def build_route(spec, water_bin, dist, margin, rng) -> Tuple[np.ndarray, float]:
    name, sx, sz, radius, aspect, n_wp, *_ = spec

    # Encaixa a semente no ponto mais distante da margem num raio de 15 m
    gx, gz = int(sx + HALF_W), int(sz + HALF_H)
    win = dist[gz - 15:gz + 16, gx - 15:gx + 16]
    dz, dx = np.unravel_index(np.argmax(win), win.shape)
    cx, cz = float(gx - 15 + dx) - HALF_W, float(gz - 15 + dz) - HALF_H

    axis = local_axis(water_bin, cx, cz, radius * 1.6)
    ca, sa = math.cos(axis), math.sin(axis)
    jitter_r = rng.uniform(0.78, 1.18, n_wp)
    jitter_a = rng.uniform(-0.18, 0.18, n_wp)
    phase0 = rng.uniform(0.0, 2.0 * math.pi)

    scale = 1.0
    for _attempt in range(40):
        wps = []
        for i in range(n_wp):
            a = phase0 + 2.0 * math.pi * i / n_wp + jitter_a[i]
            lx = math.cos(a) * radius * scale * jitter_r[i]
            lz = math.sin(a) * radius * scale * jitter_r[i] * aspect
            wps.append([cx + lx * ca - lz * sa, cz + lx * sa + lz * ca])
        cps = catmull_rom_to_bezier(np.array(wps))
        pts = sample_bezier_loop(cps)
        d = sample_bilinear(dist, pts[:, 0], pts[:, 1])
        if float(d.min()) >= margin:
            length = float(np.sum(np.linalg.norm(np.diff(np.vstack([pts, pts[:1]]), axis=0), axis=1)))
            return cps, length
        scale *= 0.92
    raise RuntimeError(f"rota '{name}' nao coube no lago com margem {margin} m")


def save_preview(path: Path, water_bin: np.ndarray, routes) -> None:
    zs, xs = np.nonzero(water_bin)
    x0, x1 = xs.min() - 30, xs.max() + 30
    z0, z1 = zs.min() - 30, zs.max() + 30
    crop = water_bin[z0:z1, x0:x1]
    img = Image.fromarray(np.where(crop, 70, 215).astype(np.uint8)).convert("RGB")
    img = img.resize((crop.shape[1] * 2, crop.shape[0] * 2), Image.NEAREST)
    draw = ImageDraw.Draw(img)
    colors = [(255, 200, 40), (255, 90, 90), (90, 255, 120), (120, 180, 255), (255, 120, 255), (255, 255, 255)]
    for idx, (spec, cps, _length) in enumerate(routes):
        col = colors[idx % len(colors)]
        pts = sample_bezier_loop(cps, 24)
        pix = [((p[0] + HALF_W - x0) * 2, (p[1] + HALF_H - z0) * 2) for p in pts]
        draw.line(pix + [pix[0]], fill=col, width=2)
        for k, c in enumerate(cps):
            px, pz = (c[0] + HALF_W - x0) * 2, (c[1] + HALF_H - z0) * 2
            r = 3 if k % 3 == 0 else 2
            draw.ellipse([px - r, pz - r, px + r, pz + r], outline=col)
        draw.text((pix[0][0] + 4, pix[0][1] + 4), spec[0], fill=col)
    img.save(path)


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--output", type=Path, default=DEFAULT_OUTPUT)
    ap.add_argument("--preview", type=Path, default=DEFAULT_PREVIEW)
    ap.add_argument("--margin", type=float, default=5.0, help="distância mínima (m) entre a rota e a margem")
    ap.add_argument("--seed", type=int, default=1047)
    args = ap.parse_args()

    rng = np.random.default_rng(args.seed)
    water = load_water_grid()
    water_bin = na.filter_small_components(water >= 0.5, 2000)
    dist = na.compute_metric_edt(water_bin, 1.0, 1.0).astype(np.float32)

    routes = []
    for spec in ROUTE_SPECS:
        cps, length = build_route(spec, water_bin, dist, args.margin, rng)
        routes.append((spec, cps, length))
        print(f"  {spec[0]:<18} {len(cps) // 3:2d} segmentos Bezier, {length:6.1f} m, {spec[6]} pato(s)")

    # Verifica se rotas diferentes não se cruzam nem se encostam
    dense = [sample_bezier_loop(cps, 32) for _spec, cps, _len in routes]
    for i in range(len(dense)):
        for j in range(i + 1, len(dense)):
            dmin = float(np.min(np.linalg.norm(dense[i][:, None, :] - dense[j][None, :, :], axis=2)))
            if dmin < MIN_ROUTE_SEPARATION:
                print(f"  AVISO: rotas '{routes[i][0][0]}' e '{routes[j][0][0]}' ficam a {dmin:.1f} m")

    args.output.parent.mkdir(parents=True, exist_ok=True)
    with open(args.output, "w", encoding="utf-8") as f:
        f.write("# Rotas dos patos na represa (gerado por tools/generate_duck_routes.py; editavel a mao)\n")
        f.write("# route <id> <nome> <num_patos> <velocidade_m_s> <espacamento_m> <mae_com_filhotes 0/1>\n")
        f.write("#   espacamento <= 0 distribui os patos igualmente ao longo da rota\n")
        f.write("# cp <x> <z>  : 3N pontos de controle (mundo, metros) de N segmentos de Bezier cubica\n")
        f.write("#   segmento k = (P[3k], P[3k+1], P[3k+2], P[3k+3 mod 3N]) -> laco fechado\n")
        f.write("#   para manter a curva suave (C1), P[3k] deve ficar alinhado entre P[3k-1] e P[3k+1]\n")
        f.write("# end\n\n")
        for rid, (spec, cps, length) in enumerate(routes, start=1):
            name, *_rest = spec
            n_ducks, speed, spacing, family = spec[6], spec[7], spec[8], spec[9]
            f.write(f"# comprimento aproximado: {length:.1f} m\n")
            f.write(f"route {rid} {name} {n_ducks} {speed:.2f} {spacing:.2f} {family}\n")
            for c in cps:
                f.write(f"cp {c[0]:.2f} {c[1]:.2f}\n")
            f.write("end\n\n")
    print(f"Rotas salvas em {args.output}")

    save_preview(args.preview, water_bin, routes)
    print(f"Preview salvo em {args.preview}")


if __name__ == "__main__":
    main()
