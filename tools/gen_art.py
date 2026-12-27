#!/usr/bin/env python3
"""
Procedural 90s Space-Age Retrofuture Airbrushed Sprite Generator for ELZ_1 play.
Zero AI generation — 100% deterministic mathematical SDFs, 3D surface shading,
airbrush rim lighting, and vintage film grain, quantized into compact RLE
palettized sprites (ui/art_sprites.h) that render with exact RGB/BGR colors on
both Desktop Simulator and ELZ_1 play C6748 hardware!
"""

import math
import os
from pathlib import Path
import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
OUT_HEADER = ROOT / "ui" / "art_sprites.h"
SCRATCH_GALLERY = ROOT / "build" / "sprite_gallery.png"

# ---------- Signed Distance Field (SDF) Math Helpers ----------

def smin(a, b, k):
    """Smooth polynomial minimum for organic blending of anatomical shapes."""
    h = np.clip(0.5 + 0.5 * (b - a) / k, 0.0, 1.0)
    return b * (1.0 - h) + a * h - k * h * (1.0 - h)

def smax(a, b, k):
    return -smin(-a, -b, k)

def sd_circle(x, y, cx, cy, r):
    return np.hypot(x - cx, y - cy) - r

def sd_ellipse(x, y, cx, cy, rx, ry):
    dx = (x - cx) / rx
    dy = (y - cy) / ry
    k0 = np.hypot(dx, dy)
    k1 = np.hypot(dx / rx, dy / ry)
    return np.where(k1 > 1e-6, k0 * (k0 - 1.0) / k1, -min(rx, ry))

def sd_capsule(x, y, ax, ay, bx, by, r):
    pax, pay = x - ax, y - ay
    bax, bay = bx - ax, by - ay
    h = np.clip((pax * bax + pay * bay) / (bax * bax + bay * bay + 1e-9), 0.0, 1.0)
    return np.hypot(pax - bax * h, pay - bay * h) - r

def sd_tapered_capsule(x, y, ax, ay, bx, by, ra, rb):
    pax, pay = x - ax, y - ay
    bax, bay = bx - ax, by - ay
    h = np.clip((pax * bax + pay * bay) / (bax * bax + bay * bay + 1e-9), 0.0, 1.0)
    r = ra * (1.0 - h) + rb * h
    return np.hypot(pax - bax * h, pay - bay * h) - r

def sd_quad_bezier(x, y, p0, p1, p2, ra, rb, samples=22):
    """Smooth tapered capsule chain along a quadratic Bezier."""
    d = np.full_like(x, 1e6, dtype=np.float32)
    pts = []
    for i in range(samples + 1):
        t = i / samples
        mt = 1.0 - t
        px = mt * mt * p0[0] + 2 * mt * t * p1[0] + t * t * p2[0]
        py = mt * mt * p0[1] + 2 * mt * t * p1[1] + t * t * p2[1]
        pts.append((px, py, ra * (1.0 - t) + rb * t))
    for i in range(samples):
        a, b = pts[i], pts[i + 1]
        d = np.minimum(d, sd_tapered_capsule(x, y, a[0], a[1], b[0], b[1], a[2], b[2]))
    return d

def make_grid(w, h, ss=2):
    W, H = w * ss, h * ss
    xs = (np.arange(W, dtype=np.float32) + 0.5) / ss
    ys = (np.arange(H, dtype=np.float32) + 0.5) / ss
    X, Y = np.meshgrid(xs, ys)
    return X, Y, W, H

def downsample_rgba(rgba_hi, w, h):
    img = Image.fromarray(np.clip(rgba_hi * 255.0, 0, 255).astype(np.uint8), "RGBA")
    img = img.resize((w, h), Image.Resampling.LANCZOS)
    return np.asarray(img, dtype=np.float32) / 255.0

def add_grain(rgb, alpha, strength=0.04, seed=42):
    rng = np.random.default_rng(seed)
    noise = (rng.random(rgb.shape[:2], dtype=np.float32) - 0.5) * 2.0 * strength
    out = rgb + noise[:, :, None] * np.clip(alpha[:, :, None] * 1.5, 0.0, 1.0)
    return np.clip(out, 0.0, 1.0)

def compute_sdf_normals(d, eps=1.0):
    gy, gx = np.gradient(d)
    nlen = np.hypot(gx, gy) + 1e-6
    return gx / nlen, gy / nlen

def shade_sdf_3d(d, thickness, base_col, hi_col, rim_col, shadow_col,
                 lx=-0.55, ly=-0.65, rim_pow=2.0, spec_pow=14.0, spec_amt=0.45):
    """Turn a 2D SDF into a lush 3D rounded airbrushed surface with rim light & specular."""
    inside = np.clip(-d / thickness, 0.0, 1.0)
    # Spherical dome height z = sqrt(1 - (1 - inside)^2)
    u = 1.0 - inside
    nz = np.sqrt(np.clip(1.0 - u * u, 0.02, 1.0))
    nx2, ny2 = compute_sdf_normals(d)
    # Scale XY normal by u so center faces camera (0,0,1) and edge curves smoothly outward
    nx = nx2 * u
    ny = ny2 * u
    nlen = np.sqrt(nx * nx + ny * ny + nz * nz) + 1e-6
    nx, ny, nz = nx / nlen, ny / nlen, nz / nlen

    lz = 0.52
    ll = math.sqrt(lx * lx + ly * ly + lz * lz)
    lx, ly, lz = lx / ll, ly / ll, lz / ll

    ndotl = np.clip(nx * lx + ny * ly + nz * lz, 0.0, 1.0)
    # Half-vector specular
    hx, hy, hz = lx, ly, lz + 1.0
    hl = math.sqrt(hx * hx + hy * hy + hz * hz)
    spec = np.power(np.clip((nx * hx + ny * hy + nz * hz) / hl, 0.0, 1.0), spec_pow) * spec_amt

    # Rim glow along outer curved edge
    rim = np.power(1.0 - nz, rim_pow)

    base = np.array(base_col, dtype=np.float32)
    hi = np.array(hi_col, dtype=np.float32)
    rimc = np.array(rim_col, dtype=np.float32)
    sh = np.array(shadow_col, dtype=np.float32)

    col = sh[None, None, :] * (1.0 - ndotl[:, :, None]) + base[None, None, :] * ndotl[:, :, None]
    col += hi[None, None, :] * spec[:, :, None]
    col += rimc[None, None, :] * rim[:, :, None] * 0.72
    return np.clip(col, 0.0, 1.0)


# ---------- 1. Lush Botanical Leaf (156 x 116) ----------
def gen_leaf():
    w, h = 156, 116
    X, Y, W, H = make_grid(w, h)
    # Slanted tropical leaf arching gracefully from top-left pointed tip (20, 26)
    # down toward petiole base (116, 76), with curved stem dipping to (144, 108)
    # Rotate coords into leaf local frame centered at (70, 50), angle = +24 deg
    ang = math.radians(24.0)
    ca, sa = math.cos(ang), math.sin(ang)
    dx, dy = X - 68.0, Y - 50.0
    u = dx * ca + dy * sa   # -55 (tip) .. +52 (base)
    v = -dx * sa + dy * ca  # perpendicular across leaf blade

    # Graceful natural upward arch along leaf length
    arch = 7.0 * np.sin((u + 52.0) / 106.0 * math.pi)
    v_bent = v + arch

    # True botanical leaf half-width envelope: pointed tip at u=-54, wide plump middle, tapered base at u=+52
    t = np.clip((u + 54.0) / 106.0, 0.0, 1.0)
    half_w = 32.0 * np.power(np.clip(np.sin(t * math.pi), 0.0, 1.0), 0.78) * (1.0 - 0.16 * (t - 0.5))
    # SDF of leaf blade
    d_blade = np.abs(v_bent) - half_w
    d_ends = np.maximum(-54.0 - u, u - 52.0)
    d_leaf = np.where((u >= -54.0) & (u <= 52.0), d_blade, np.hypot(np.maximum(0.0, d_ends), np.maximum(0.0, d_blade)))

    # Graceful curved stem clearly visible from petiole (112, 70) dipping down to (146, 108)
    d_stem = sd_quad_bezier(X, Y, (108.0, 68.0), (132.0, 76.0), (146.0, 107.0), 3.6, 2.2, 20)
    d = smin(d_leaf, d_stem, 3.0)

    # 3D shading: upper half of leaf catches cool cyan-emerald light, lower half rich deep emerald-teal
    col = shade_sdf_3d(
        d, thickness=22.0,
        base_col=(0.14, 0.72, 0.48),
        hi_col=(0.68, 1.00, 0.92),
        rim_col=(0.24, 0.88, 1.00),
        shadow_col=(0.04, 0.22, 0.20),
        lx=-0.4, ly=-0.75, rim_pow=1.8, spec_pow=10.0, spec_amt=0.38
    )
    # Two-sided leaf crease along central midrib (upper lamina brighter than lower lamina)
    crease = np.tanh(v_bent / 5.0) * 0.14
    col = np.clip(col - crease[:, :, None] * np.array([0.06, 0.16, 0.12])[None, None, :], 0.0, 1.0)

    # Luminous central midrib vein + delicate curved lateral veins!
    vein_mid = np.exp(-np.square(v_bent / 1.55)) * ((u > -50.0) & (u < 52.0))
    # Lateral veins curving forward toward leaf tip
    vein_lat = np.zeros_like(u)
    for u0 in (-32.0, -16.0, 0.0, 16.0, 32.0):
        # vein curves from (u0, 0) outward and toward tip
        side = np.abs(v_bent)
        u_curve = u0 - 0.45 * side - 0.008 * side * side
        dist_v = np.abs(u - u_curve)
        mask_v = (side > 2.0) & (side < half_w - 3.5)
        vein_lat = np.maximum(vein_lat, np.exp(-np.square(dist_v / 1.15)) * mask_v * 0.55)

    vein_col = np.array([0.48, 0.98, 0.88], dtype=np.float32)
    col = col * (1.0 - vein_mid[:, :, None] * 0.65) + vein_col[None, None, :] * (vein_mid[:, :, None] * 0.78)
    col = np.clip(col + vein_col[None, None, :] * vein_lat[:, :, None] * 0.38, 0.0, 1.0)

    # Stem warm violet-emerald tint so it connects clearly to REL violet
    stem_mask = np.clip(1.0 - (d_stem - d_leaf) * 0.25, 0.0, 1.0) * (d_stem < 2.0)
    col = col * (1.0 - stem_mask[:, :, None] * 0.55) + np.array([0.55, 0.48, 0.96])[None, None, :] * (stem_mask[:, :, None] * 0.65)

    # Soft outer cyan-emerald airbrush aura + crisp alpha edge
    alpha = np.clip(0.5 - d / 1.4, 0.0, 1.0)
    glow = np.exp(-np.maximum(d, 0.0) / 5.5) * 0.28
    glow_col = np.array([0.18, 0.85, 0.78], dtype=np.float32)
    out_a = np.clip(alpha + glow * (1.0 - alpha), 0.0, 1.0)
    out_rgb = np.where(alpha[:, :, None] > 0.05, col, glow_col[None, None, :])
    out_rgb = add_grain(out_rgb, out_a, 0.035, 11)
    rgba = np.dstack([out_rgb, out_a])
    return downsample_rgba(rgba, w, h)


# ---------- 2. Glossy 3D Teardrop Raindrop (24 x 30) ----------
def gen_drop():
    w, h = 24, 30
    X, Y, W, H = make_grid(w, h)
    cx, cy = 12.0, 18.5
    # True teardrop SDF: plump circle at bottom, smooth concave taper to sharp tip at y=3
    t = np.clip((cy - Y) / 15.5, 0.0, 1.0)
    rad = np.where(Y > cy, np.sqrt(np.clip(8.2 * 8.2 - (Y - cy) ** 2, 0.0, 999.0)),
                   8.2 * np.power(1.0 - t, 0.72) * (1.0 - 0.18 * t))
    d = np.where((Y <= cy + 8.2) & (Y >= 3.0), np.abs(X - cx) - rad,
                 np.minimum(sd_circle(X, Y, cx, cy, 8.2), np.hypot(X - cx, Y - 3.0)))

    col = shade_sdf_3d(
        d, thickness=8.0,
        base_col=(0.20, 0.82, 1.00),
        hi_col=(1.00, 1.00, 1.00),
        rim_col=(0.65, 0.96, 1.00),
        shadow_col=(0.06, 0.26, 0.58),
        lx=-0.5, ly=-0.65, rim_pow=1.5, spec_pow=18.0, spec_amt=0.95
    )
    # Bright glossy crescent highlight on upper-left belly of raindrop + lower caustic glow
    glint = np.exp(-((X - 9.2) ** 2 / 3.2 + (Y - 15.5) ** 2 / 7.0))
    caustic = np.exp(-((X - 13.5) ** 2 / 10.0 + (Y - 22.8) ** 2 / 4.5)) * 0.55
    col = np.clip(col + glint[:, :, None] * 0.85 + caustic[:, :, None] * np.array([0.45, 0.96, 1.0])[None, None, :], 0.0, 1.0)

    alpha = np.clip(0.5 - d / 1.1, 0.0, 1.0)
    glow = np.exp(-np.maximum(d, 0.0) / 3.5) * 0.35
    out_a = np.clip(alpha + glow * (1.0 - alpha), 0.0, 1.0)
    out_rgb = np.where(alpha[:, :, None] > 0.05, col, np.array([0.22, 0.85, 1.0])[None, None, :])
    return downsample_rgba(np.dstack([out_rgb, out_a]), w, h)


# ---------- 3. Stylish Shaded Stretching Person Silhouette (168 x 112) ----------
def gen_stretch_person():
    """Playful downward-dog / face-down floor-stretch human silhouette with true anatomy!"""
    w, h = 168, 112
    X, Y, W, H = make_grid(w, h)
    flr = 102.0

    # Real anatomically proportioned human silhouette:
    # Head resting low on folded forearms on the left (x~34, y~91)
    d_head = sd_ellipse(X, Y, 34.0, 88.0, 10.5, 9.5)
    # Outstretched forearms resting flat on floor ahead of head
    d_arm = sd_tapered_capsule(X, Y, 10.0, 97.5, 48.0, 95.5, 4.2, 5.2)
    # Shoulders & curved arching upper back rising up to raised hips/butt at (86, 28)
    d_back = sd_quad_bezier(X, Y, (46.0, 88.0), (66.0, 56.0), (86.0, 26.0), 8.5, 11.0, 22)
    # Rounded torso/chest fullness under the spine
    d_torso = sd_quad_bezier(X, Y, (48.0, 91.0), (70.0, 68.0), (89.0, 36.0), 7.5, 12.0, 16)
    # Distinct rounded butt / pelvis peak at (88, 25)
    d_butt = sd_ellipse(X, Y, 89.0, 26.5, 12.5, 11.5)
    # Tapered upper legs / thighs angling cleanly down from hips (94, 30) to knees (122, 78)
    d_thigh = sd_tapered_capsule(X, Y, 92.0, 30.0, 121.0, 79.0, 10.2, 6.8)
    # Lower legs / shins extending smoothly from knees (121, 79) to ankles (150, 95)
    d_shin = sd_tapered_capsule(X, Y, 121.0, 80.0, 151.0, 94.0, 6.4, 4.2)
    # Cute upturned foot resting toes on floor
    d_foot = sd_tapered_capsule(X, Y, 151.0, 94.0, 158.0, 82.0, 4.4, 3.0)

    d = smin(d_head, d_arm, 4.0)
    d = smin(d, d_back, 5.0)
    d = smin(d, d_torso, 6.0)
    d = smin(d, d_butt, 5.5)
    d = smin(d, d_thigh, 5.0)
    d = smin(d, d_shin, 4.0)
    d = smin(d, d_foot, 2.5)
    # Clip cleanly at floor line
    d = smax(d, Y - flr, 1.5)

    # Rich retrofuture velvet-indigo body with luminous zone-coded rim lights matching ATK/AMT/DEC/SUS!
    # Zone blend across X: Cyan back (x<82) -> Violet hips (78..102) -> Orange thigh (98..126) -> Pink legs (>124)
    w_cyan = np.clip(1.0 - (X - 55.0) / 36.0, 0.0, 1.0)
    w_viol = np.exp(-np.square((X - 88.0) / 18.0))
    w_orng = np.exp(-np.square((X - 110.0) / 18.0))
    w_pink = np.clip((X - 122.0) / 22.0, 0.0, 1.0)
    wsum = w_cyan + w_viol + w_orng + w_pink + 1e-5
    rim_map = (
        w_cyan[:, :, None] * np.array([0.22, 0.88, 1.00]) +
        w_viol[:, :, None] * np.array([0.74, 0.50, 1.00]) +
        w_orng[:, :, None] * np.array([1.00, 0.56, 0.24]) +
        w_pink[:, :, None] * np.array([1.00, 0.34, 0.68])
    ) / wsum[:, :, None]

    # Shade with deep twilight silhouette core & vibrant colored retrofuture rim light!
    inside = np.clip(-d / 14.0, 0.0, 1.0)
    u = 1.0 - inside
    nz = np.sqrt(np.clip(1.0 - u * u, 0.02, 1.0))
    nx2, ny2 = compute_sdf_normals(d)
    top_light = np.clip(-ny2 * 0.75 - nx2 * 0.25 + 0.35, 0.0, 1.0)
    rim = np.power(1.0 - nz, 1.45) * (0.55 + 0.65 * top_light)

    core = np.array([0.11, 0.14, 0.28], dtype=np.float32) * (0.55 + 0.55 * top_light[:, :, None])
    col = np.clip(core + rim_map * rim[:, :, None] * 1.15, 0.0, 1.0)

    alpha = np.clip(0.5 - d / 1.3, 0.0, 1.0)
    glow = np.exp(-np.maximum(d, 0.0) / 5.0) * 0.30
    out_a = np.clip(alpha + glow * (1.0 - alpha), 0.0, 1.0)
    out_rgb = np.where(alpha[:, :, None] > 0.05, col, rim_map * 0.9)
    out_rgb = add_grain(out_rgb, out_a, 0.03, 19)
    return downsample_rgba(np.dstack([out_rgb, out_a]), w, h)


# ---------- 4. Crisp Side-View 2-Finger Walking Hand (32 x 34, two stride frames) ----------
def gen_walk_hand(stride_dir=1):
    """Unmistakable side-profile 2-finger walking hand (graceful wrist + curled pinky/ring + 2 striding fingers!)."""
    w, h = 32, 34
    X, Y, W, H = make_grid(w, h)
    # Wrist entering gracefully from top-left, back of hand curving horizontally,
    # tucked thumb/ring fingers under palm, and TWO distinct slender index & middle fingers striding like legs!
    d_wrist = sd_quad_bezier(X, Y, (3.0, 6.0), (10.0, 9.0), (16.0, 12.0), 3.6, 4.6, 12)
    d_palm  = sd_ellipse(X, Y, 17.5, 13.0, 6.8, 4.6)
    # Curled ring/pinky knuckle tucked behind palm
    d_curl  = sd_ellipse(X, Y, 22.5, 15.5, 3.0, 2.5)
    # Two clear, slender, bent-knee striding fingers!
    if stride_dir > 0:
        # Front finger stepping forward-right, back finger trailing left
        d_f1 = sd_quad_bezier(X, Y, (18.5, 15.5), (22.5, 22.5), (24.5, 30.5), 2.1, 1.5, 12)
        d_f2 = sd_quad_bezier(X, Y, (14.5, 15.5), (12.0, 22.5), (9.5,  30.0), 2.1, 1.5, 12)
    else:
        # Crossed mid-stride: front finger vertical, back finger lifting
        d_f1 = sd_quad_bezier(X, Y, (18.0, 15.5), (18.0, 22.5), (16.5, 30.5), 2.1, 1.5, 12)
        d_f2 = sd_quad_bezier(X, Y, (15.0, 15.5), (19.5, 22.0), (22.0, 27.5), 2.1, 1.5, 12)

    d = smin(d_wrist, d_palm, 2.6)
    d = smin(d, d_curl, 1.8)
    d = smin(d, d_f1, 1.4)
    d = smin(d, d_f2, 1.4)

    col = shade_sdf_3d(
        d, thickness=5.2,
        base_col=(0.94, 0.96, 1.00),
        hi_col=(1.00, 1.00, 1.00),
        rim_col=(0.40, 0.90, 1.00),
        shadow_col=(0.28, 0.34, 0.52),
        lx=-0.45, ly=-0.75, rim_pow=1.7, spec_pow=12.0, spec_amt=0.50
    )
    alpha = np.clip(0.5 - d / 1.0, 0.0, 1.0)
    glow = np.exp(-np.maximum(d, 0.0) / 2.6) * 0.25
    out_a = np.clip(alpha + glow * (1.0 - alpha), 0.0, 1.0)
    out_rgb = np.where(alpha[:, :, None] > 0.05, col, np.array([0.40, 0.90, 1.0])[None, None, :])
    return downsample_rgba(np.dstack([out_rgb, out_a]), w, h)


# ---------- 5. Sleek Minimalist-Shaded Tree Frog (96 x 64) ----------
def gen_frog():
    """Refined, sleek emerald airbrush-shaded tree frog on pure black (NO messy lilypad clutter!)."""
    w, h = 96, 64
    X, Y, W, H = make_grid(w, h)
    cx = 48.0

    # Clean, graceful front-view sitting frog silhouette: broad smooth head, plump body,
    # symmetrical crouched hind knees & webbed feet, big expressive top eyes!
    d_body = sd_ellipse(X, Y, cx, 42.0, 18.0, 13.5)
    d_head = sd_ellipse(X, Y, cx, 26.5, 19.0, 11.5)
    d_eye_l = sd_circle(X, Y, cx - 11.5, 14.5, 7.4)
    d_eye_r = sd_circle(X, Y, cx + 11.5, 14.5, 7.4)
    # Tucked frog hind thighs curving gracefully outward & down
    d_leg_l = sd_quad_bezier(X, Y, (cx - 16.0, 42.0), (cx - 28.0, 38.0), (cx - 24.0, 52.0), 6.2, 5.2, 12)
    d_leg_r = sd_quad_bezier(X, Y, (cx + 16.0, 42.0), (cx + 28.0, 38.0), (cx + 24.0, 52.0), 6.2, 5.2, 12)
    d_foot_l = sd_tapered_capsule(X, Y, cx - 28.0, 54.0, cx - 15.0, 55.5, 3.0, 3.2)
    d_foot_r = sd_tapered_capsule(X, Y, cx + 28.0, 54.0, cx + 15.0, 55.5, 3.0, 3.2)
    d_arm_l = sd_tapered_capsule(X, Y, cx - 11.0, 40.0, cx - 7.5, 54.5, 3.2, 2.8)
    d_arm_r = sd_tapered_capsule(X, Y, cx + 11.0, 40.0, cx + 7.5, 54.5, 3.2, 2.8)

    d = smin(d_body, d_head, 5.5)
    d = smin(d, d_eye_l, 2.8)
    d = smin(d, d_eye_r, 2.8)
    d = smin(d, d_leg_l, 3.5)
    d = smin(d, d_leg_r, 3.5)
    d = smin(d, d_foot_l, 2.2)
    d = smin(d, d_foot_r, 2.2)
    d = smin(d, d_arm_l, 2.0)
    d = smin(d, d_arm_r, 2.0)

    col = shade_sdf_3d(
        d, thickness=14.0,
        base_col=(0.16, 0.84, 0.48),
        hi_col=(0.74, 1.00, 0.82),
        rim_col=(0.24, 0.94, 0.84),
        shadow_col=(0.03, 0.18, 0.16),
        lx=-0.35, ly=-0.82, rim_pow=1.7, spec_pow=14.0, spec_amt=0.42
    )
    # Soft pale mint throat/belly glow
    belly = np.exp(-((X - cx) ** 2 / 110.0 + (Y - 46.0) ** 2 / 65.0))
    col = col * (1.0 - belly[:, :, None] * 0.42) + np.array([0.62, 0.98, 0.80])[None, None, :] * (belly[:, :, None] * 0.46)

    # Clean gentle smile crease
    d_smile = sd_quad_bezier(X, Y, (cx - 13.5, 30.5), (cx, 33.8), (cx + 13.5, 30.5), 0.85, 0.85, 14)
    smile_m = np.clip(0.5 - d_smile / 1.0, 0.0, 1.0)
    col = col * (1.0 - smile_m[:, :, None] * 0.70) + np.array([0.02, 0.10, 0.08])[None, None, :] * (smile_m[:, :, None] * 0.70)

    # Glossy white sclera inside both top frog eyes (live tracking pupils drawn in C++!)
    d_scl_l = sd_circle(X, Y, cx - 11.5, 14.2, 4.7)
    d_scl_r = sd_circle(X, Y, cx + 11.5, 14.2, 4.7)
    scl = np.clip(0.5 - np.minimum(d_scl_l, d_scl_r) / 0.85, 0.0, 1.0)
    col = col * (1.0 - scl[:, :, None]) + np.array([0.96, 0.99, 1.00])[None, None, :] * scl[:, :, None]

    alpha = np.clip(0.5 - d / 1.15, 0.0, 1.0)
    glow = np.exp(-np.maximum(d, 0.0) / 4.2) * 0.28
    final_a = np.clip(alpha + glow * (1.0 - alpha), 0.0, 1.0)
    final_rgb = np.where(alpha[:, :, None] > 0.05, col, np.array([0.20, 0.90, 0.68])[None, None, :])
    final_rgb = add_grain(final_rgb, final_a, 0.025, 27)
    return downsample_rgba(np.dstack([final_rgb, final_a]), w, h)


# ---------- 6. Bioluminescent Classic Translucent Jellyfish Bell (118 x 76) ----------
def gen_jellyfish():
    """Ultra-jellyfishy translucent smooth mushroom-umbrella bell with ruffled oral skirt — ZERO weird dots!"""
    w, h = 118, 76
    X, Y, W, H = make_grid(w, h)
    cx, cy = 59.0, 50.0

    # Classic smooth semi-elliptical dome (slightly fuller near top, tapering softly to ruffled rim)
    dx = (X - cx)
    dy = (Y - cy)
    # Umbrella profile radius varies gently with height
    ht = np.clip(-dy / 40.0, 0.0, 1.0)
    rx = 46.0 * np.sqrt(np.clip(1.0 - np.power(ht, 1.85), 0.0, 1.0)) * (1.0 + 0.05 * np.sin(ht * math.pi))
    # Gentle scalloped bottom rim wave
    rim_y = cy + 3.8 * np.cos(dx * 0.22) * np.clip(1.0 - (dx / 50.0) ** 2, 0.0, 1.0)
    d_top = np.abs(dx) - rx
    d_dome = np.where((Y <= rim_y) & (Y >= cy - 40.5),
                      np.maximum(d_top, (Y - rim_y) * 0.85),
                      np.hypot(np.maximum(0.0, np.abs(dx) - 46.0), np.maximum(0.0, Y - rim_y)))
    # Smoothly round off the top crown
    d_crown = sd_ellipse(X, Y, cx, cy - 3.0, 45.5, 37.0)
    d_bell = smax(d_crown, Y - rim_y, 3.0)

    # Frilly translucent inner oral skirt peeking just under the rim
    frill_y = cy + 12.0 + 4.5 * np.sin(dx * 0.45)
    d_frill = smax(sd_ellipse(X, Y, cx, cy + 4.0, 29.0, 13.0), Y - frill_y, 2.0)

    # True Fresnel translucent bioluminescent glass shading!
    inside = np.clip(-d_bell / 36.0, 0.0, 1.0)
    u = 1.0 - inside
    nz = np.sqrt(np.clip(1.0 - u * u, 0.02, 1.0))
    fresnel = np.power(1.0 - nz, 1.75)

    # Soft translucent radial ribs inside the jellyfish dome (subtle & organic!)
    rib_ang = np.arctan2(-dy + 6.0, dx)
    ribs = np.power(0.5 + 0.5 * np.cos(rib_ang * 10.0), 4.0) * (1.0 - fresnel * 0.5) * 0.35

    # Warm bioluminescent pink-violet core heart inside the cyan translucent dome
    heart = np.exp(-((dx / 24.0) ** 2 + ((Y - (cy - 10.0)) / 15.0) ** 2))
    rim_band = np.exp(-np.square((Y - rim_y + 2.5) / 3.8)) * (np.abs(dx) < 46.0)

    # Glossy top-left underwater light sheen
    spec = np.exp(-((dx + 16.0) ** 2 / 140.0 + (Y - (cy - 24.0)) ** 2 / 45.0)) * 0.72

    dome_rgb = (
        np.array([0.08, 0.24, 0.58])[None, None, :] * (0.65 + 0.35 * nz[:, :, None]) +
        np.array([0.24, 0.88, 1.00])[None, None, :] * (fresnel[:, :, None] * 0.95 + ribs[:, :, None] + rim_band[:, :, None] * 0.55) +
        np.array([0.92, 0.36, 0.78])[None, None, :] * (heart[:, :, None] * 0.62) +
        np.array([0.90, 0.98, 1.00])[None, None, :] * spec[:, :, None]
    )
    dome_rgb = np.clip(dome_rgb, 0.0, 1.0)
    # Translucent center, crisp glowing rim!
    a_bell = np.clip(0.5 - d_bell / 1.4, 0.0, 1.0) * (0.48 + 0.52 * fresnel + 0.28 * heart + 0.30 * rim_band)
    a_bell = np.clip(a_bell, 0.0, 1.0)

    # Soft pink-violet frilly oral skirt under rim
    a_frill = np.clip(0.5 - d_frill / 1.5, 0.0, 1.0) * 0.62 * (1.0 - np.clip(0.5 - d_bell / 1.5, 0.0, 1.0) * 0.55)
    frill_rgb = np.array([0.96, 0.44, 0.82], dtype=np.float32) * (0.65 + 0.35 * np.cos(dx * 0.45))[:, :, None]

    out_a = a_bell + a_frill * (1.0 - a_bell)
    out_rgb = (dome_rgb * a_bell[:, :, None] + frill_rgb * (a_frill * (1.0 - a_bell))[:, :, None]) / (out_a[:, :, None] + 1e-6)

    glow = np.exp(-np.maximum(d_bell, 0.0) / 6.0) * 0.34
    final_a = np.clip(out_a + glow * (1.0 - out_a), 0.0, 1.0)
    final_rgb = np.where(out_a[:, :, None] > 0.04, out_rgb, np.array([0.24, 0.86, 1.0])[None, None, :])
    final_rgb = add_grain(final_rgb, final_a, 0.03, 33)
    return downsample_rgba(np.dstack([final_rgb, final_a]), w, h)


# ---------- 7. Anatomically Lush Airbrushed Pink Lips (Seamless Locked Corners!) + Sculpted Nose ----------
def gen_lip_upper():
    w, h = 116, 38
    X, Y, W, H = make_grid(w, h)
    cx, by = 58.0, 32.0
    t = (X - cx) / 50.0  # -1 .. +1
    at = np.abs(t)
    # True Cupid's bow upper lip curving cleanly down to exact corner points (-50, by) & (+50, by)!
    top_y = by - 22.0 * np.exp(-np.square((at - 0.25) / 0.34)) * np.power(np.clip(1.0 - at * at, 0.0, 1.0), 0.72) \
               - 12.0 * np.exp(-np.square(at / 0.14))
    bot_y = by + 1.8 * np.exp(-np.square(at / 0.20)) * (1.0 - at)
    mid_y = 0.5 * (top_y + bot_y)
    half_h = np.maximum(0.0, 0.5 * (bot_y - top_y)) * np.power(np.clip(1.0 - at, 0.0, 1.0), 0.32)
    d = np.where(at < 0.99, np.abs(Y - mid_y) - half_h, np.hypot((at - 0.99) * 50.0, Y - by))

    col = shade_sdf_3d(
        d, thickness=10.0,
        base_col=(0.98, 0.26, 0.58),
        hi_col=(1.00, 0.84, 0.93),
        rim_col=(1.00, 0.54, 0.82),
        shadow_col=(0.44, 0.07, 0.26),
        lx=-0.22, ly=-0.85, rim_pow=1.7, spec_pow=14.0, spec_amt=0.65
    )
    bow_hi = np.exp(-((np.abs(X - cx) - 12.0) ** 2 / 36.0 + (Y - 18.0) ** 2 / 12.0)) * 0.45
    col = np.clip(col + bow_hi[:, :, None], 0.0, 1.0)
    alpha = np.clip(0.5 - d / 1.2, 0.0, 1.0)
    glow = np.exp(-np.maximum(d, 0.0) / 3.8) * 0.24
    out_a = np.clip(alpha + glow * (1.0 - alpha), 0.0, 1.0)
    out_rgb = np.where(alpha[:, :, None] > 0.05, col, np.array([1.0, 0.34, 0.68])[None, None, :])
    out_rgb = add_grain(out_rgb, out_a, 0.025, 41)
    return downsample_rgba(np.dstack([out_rgb, out_a]), w, h)

def gen_lip_lower():
    w, h = 116, 36
    X, Y, W, H = make_grid(w, h)
    cx, ty = 58.0, 5.0
    t = (X - cx) / 50.0
    at = np.abs(t)
    # Plush rounded lower lip meeting the EXACT same corner coordinates (-50, ty) & (+50, ty)!
    bot_y = ty + 24.5 * np.power(np.clip(1.0 - at * at, 0.0, 1.0), 0.72)
    top_y = ty + 0.5 * at * at
    mid_y = 0.5 * (top_y + bot_y)
    half_h = np.maximum(0.0, 0.5 * (bot_y - top_y))
    d = np.where(at < 0.99, np.abs(Y - mid_y) - half_h, np.hypot((at - 0.99) * 50.0, Y - ty))

    col = shade_sdf_3d(
        d, thickness=12.0,
        base_col=(0.98, 0.28, 0.60),
        hi_col=(1.00, 0.90, 0.96),
        rim_col=(1.00, 0.56, 0.84),
        shadow_col=(0.45, 0.07, 0.26),
        lx=-0.18, ly=-0.78, rim_pow=1.8, spec_pow=12.0, spec_amt=0.65
    )
    shine = np.exp(-((X - cx) ** 2 / 240.0 + (Y - 16.5) ** 2 / 9.5)) * 0.72
    col = np.clip(col + shine[:, :, None], 0.0, 1.0)
    alpha = np.clip(0.5 - d / 1.2, 0.0, 1.0)
    glow = np.exp(-np.maximum(d, 0.0) / 3.8) * 0.24
    out_a = np.clip(alpha + glow * (1.0 - alpha), 0.0, 1.0)
    out_rgb = np.where(alpha[:, :, None] > 0.05, col, np.array([1.0, 0.34, 0.68])[None, None, :])
    out_rgb = add_grain(out_rgb, out_a, 0.025, 42)
    return downsample_rgba(np.dstack([out_rgb, out_a]), w, h)

def gen_nose():
    """Softly airbrush-shaded realistic sculpted human nose (bridge + tip + nostril wings)."""
    w, h = 76, 62
    X, Y, W, H = make_grid(w, h)
    cx = 38.0
    # Smooth soft-lit nasal bridge descending to a gently sculpted rounded tip + nostril wings
    d_bridge = sd_tapered_capsule(X, Y, cx, 8.0, cx, 42.0, 5.5, 9.0)
    d_tip = sd_ellipse(X, Y, cx, 44.0, 11.5, 9.2)
    d_wing_l = sd_ellipse(X, Y, cx - 14.0, 46.0, 7.8, 6.2)
    d_wing_r = sd_ellipse(X, Y, cx + 14.0, 46.0, 7.8, 6.2)
    d = smin(d_bridge, d_tip, 5.5)
    d = smin(d, d_wing_l, 4.0)
    d = smin(d, d_wing_r, 4.0)

    # Fade top of nasal bridge smoothly into the space backdrop so it doesn't have a hard stump!
    top_fade = np.clip((Y - 4.0) / 22.0, 0.0, 1.0)
    col = shade_sdf_3d(
        d, thickness=12.0,
        base_col=(0.76, 0.66, 0.86),
        hi_col=(1.00, 0.94, 0.98),
        rim_col=(0.98, 0.62, 0.42),
        shadow_col=(0.18, 0.14, 0.34),
        lx=-0.25, ly=-0.75, rim_pow=1.7, spec_pow=12.0, spec_amt=0.58
    )
    # Soft glossy highlight running cleanly down bridge & tip
    bridge_hi = np.exp(-((X - cx) ** 2 / 14.0 + (Y - 30.0) ** 2 / 260.0)) * 0.45
    tip_hi = np.exp(-((X - cx) ** 2 / 24.0 + (Y - 41.0) ** 2 / 14.0)) * 0.55
    col = np.clip(col + (bridge_hi + tip_hi)[:, :, None], 0.0, 1.0)

    # Dark recessed nostrils tucked naturally under the wings (warm orange rim echo!)
    d_nl = sd_ellipse(X, Y, cx - 11.5, 49.0, 4.4, 2.3)
    d_nr = sd_ellipse(X, Y, cx + 11.5, 49.0, 4.4, 2.3)
    nostril = np.clip(0.5 - np.minimum(d_nl, d_nr) / 1.0, 0.0, 1.0)
    col = col * (1.0 - nostril[:, :, None] * 0.82) + np.array([0.08, 0.04, 0.14])[None, None, :] * (nostril[:, :, None] * 0.82)

    alpha = np.clip(0.5 - d / 1.6, 0.0, 1.0) * top_fade
    col = add_grain(col, alpha, 0.025, 43)
    return downsample_rgba(np.dstack([col, alpha]), w, h)


# ---------- 8. Authentic E.T. Reference Alien Finger & 5-Finger Human Hand! ----------
ET_REF_PATH = Path(os.environ.get("ET_REF_PATH", str(ROOT / "build" / "et_ref.jpg")))

def _load_et_cropped(box_frac, w, h, touch_img_xy, keep_side):
    """Segment the actual E.T. alien finger or 5-finger human hand cleanly from the user's reference photo!
    Splits cleanly right at touch_img_xy=(0.496, 0.452) with a smooth rounded glowing fingertip cap
    so neither fingertip is ever flat-chopped and both align pixel-for-pixel when touching!"""
    im = Image.open(ET_REF_PATH).convert("RGB")
    iw, ih = im.size
    x0f, y0f, x1f, y1f = box_frac
    crop = im.crop((int(x0f * iw), int(y0f * ih), int(x1f * iw), int(y1f * ih)))
    crop = crop.resize((w, h), Image.Resampling.LANCZOS)
    rgb = np.asarray(crop, dtype=np.float32) / 255.0
    r, g, b = rgb[:, :, 0], rgb[:, :, 1], rgb[:, :, 2]

    xs = np.arange(w, dtype=np.float32) / max(1, w - 1)
    ys = np.arange(h, dtype=np.float32) / max(1, h - 1)
    X, Y = np.meshgrid(xs, ys)

    # Exact touchpoint coordinate inside this cropped sprite (0..1)
    tx = (touch_img_xy[0] - x0f) / (x1f - x0f)
    ty = (touch_img_xy[1] - y0f) / (y1f - y0f)

    # Finger-to-finger diagonal axis from alien (top-left) -> human (bottom-right)
    # In full-image coords: alien runs roughly along (+0.74, +0.67)
    dx_t = (X - tx) * (x1f - x0f)
    dy_t = (Y - ty) * (y1f - y0f)
    ax_s = dx_t * 0.74 + dy_t * 0.67    # <0 on alien side, 0 at touchpoint, >0 on human side
    ax_p = -dx_t * 0.67 + dy_t * 0.74   # perpendicular distance from finger centerline
    d_tip = np.hypot(dx_t, dy_t)

    warm = np.clip((r - b * 0.72) * 2.2, 0.0, 1.0)
    lum  = 0.35 * r + 0.45 * g + 0.20 * b

    if keep_side == "alien":
        # Smooth rounded alien fingertip kissing cleanly at ax_s = 0.0 (no flat edge or ring overlap!)
        sd_finger = np.hypot(np.maximum(ax_s + 0.042, 0.0), ax_p) - 0.036
        tip_cap = np.clip((0.016 - sd_finger) / 0.016, 0.0, 1.0) * (ax_s > -0.14)
        # Corridor keeps entire alien finger back to top-left edge, smoothly rounded right at tip
        corridor = np.clip((0.11 - np.abs(ax_p)) / 0.04, 0.0, 1.0) * np.clip((0.002 - ax_s) / 0.025, 0.0, 1.0)
        corridor = np.where(ax_s > -0.060, np.minimum(corridor, np.clip((0.014 - sd_finger) / 0.018, 0.0, 1.0)), corridor)
        edge_f = np.clip(X / 0.12, 0.0, 1.0) * np.clip(Y / 0.12, 0.0, 1.0)
    else:
        # Smooth rounded human index fingertip kissing cleanly at ax_s = 0.0!
        h_s = dx_t * 0.78 + dy_t * 0.62
        h_p = -dx_t * 0.62 + dy_t * 0.78
        sd_index_tip = np.hypot(np.maximum(0.034 - h_s, 0.0), h_p) - 0.033
        tip_cap = np.clip((0.016 - sd_index_tip) / 0.016, 0.0, 1.0) * (h_s < 0.14)

        # Keep full 5-finger human hand (h_s > 0.08) PLUS the cleanly rounded index fingertip!
        palm_region = np.clip((h_s - 0.075) / 0.045, 0.0, 1.0)
        tip_region  = np.clip((0.016 - sd_index_tip) / 0.018, 0.0, 1.0)
        corridor = np.maximum(palm_region, tip_region)
        # Suppress stray vertical/horizontal white starburst rays outside the palm & thumb
        ray_mask = np.where((Y < 0.42) & (h_s < 0.14) & (tip_region < 0.15) & (warm < 0.30), 0.0, 1.0)
        corridor *= ray_mask
        edge_f = np.clip((1.0 - X) / 0.08, 0.0, 1.0) * np.clip((1.0 - Y) / 0.10, 0.0, 1.0)

    # Tight skin mask + glowing fingertip core + 3px cyan airbrush rim dilation
    tip_glow = tip_cap * np.clip((lum - 0.35) * 2.2, 0.0, 1.0)
    skin = (((r - b * 0.90) > 0.25) & (r > 0.40)) | (tip_glow > 0.30)
    dil = skin.copy()
    for _ in range(3):
        p = np.pad(dil, 1, mode="constant", constant_values=False)
        dil = p[:-2, 1:-1] | p[2:, 1:-1] | p[1:-1, :-2] | p[1:-1, 2:] | p[1:-1, 1:-1]
    rim_band = dil.astype(np.float32)

    # Gently warm-tint the blown-out pure white starburst glare right over the fingertip so it reads as glowing fiery skin!
    glare = tip_cap * np.clip((b - 0.55) * 2.2, 0.0, 1.0)
    warm_tip = np.array([1.00, 0.72, 0.38], dtype=np.float32)
    rgb_clean = rgb * (1.0 - glare[:, :, None] * 0.55) + warm_tip[None, None, :] * (glare[:, :, None] * 0.55)

    cyan_rim = np.clip((lum - 0.20) * 2.2, 0.0, 1.0) * rim_band
    alpha = np.clip(np.maximum(warm * 1.45, np.maximum(tip_glow * 1.2, cyan_rim * 0.90)) * corridor * rim_band * edge_f, 0.0, 1.0)
    alpha = np.where(alpha < 0.12, 0.0, np.clip((alpha - 0.12) / 0.72, 0.0, 1.0))
    return np.dstack([rgb_clean, alpha])

def gen_et_alien():
    """Authentic gnarled E.T. alien finger (116x106), exact touchpoint at (102.7, 92.1) -> (+44.7, +39.1) from center!"""
    return _load_et_cropped((0.00, 0.00, 0.56, 0.52), 116, 106, (0.496, 0.452), "alien")

def gen_et_human():
    """Authentic 5-finger human hand (126x126), exact touchpoint at (16.5, 14.6) -> (-46.5, -48.4) from center!"""
    return _load_et_cropped((0.42, 0.38, 1.00, 1.00), 126, 126, (0.496, 0.452), "human")


# ---------- 9. Sleek Minimalist-Shaded Earthrise Globe (128 x 128) for Delay ----------
def gen_globe():
    """Minimalist Apollo-Earthrise shaded planet on pure black: crisp atmospheric crescent rim,
    delicate hairline meridians, and recognizable Americas + Europe/Africa silhouettes!"""
    w, h = 128, 128
    X, Y, W, H = make_grid(w, h)
    cx, cy, R = 64.0, 64.0, 52.0
    dx = (X - cx) / R
    dy = (Y - cy) / R
    r2 = dx * dx + dy * dy
    dist = np.hypot(X - cx, Y - cy) - R

    nz = np.sqrt(np.clip(1.0 - r2, 0.0, 1.0))
    nx = np.where(r2 < 1.0, dx, 0.0)
    ny = np.where(r2 < 1.0, dy, 0.0)

    # Spherical lon/lat in degrees (-90..+90) for REAL recognizable stylized geography!
    lon = np.degrees(np.arctan2(nx, nz + 1e-5))  # -90 (left) .. +90 (right)
    lat = np.degrees(np.arcsin(np.clip(-ny, -1.0, 1.0)))  # +90 (north) .. -90 (south)

    # Build clean smooth SDF of recognizable Atlantic-centered Earth continents (Americas left, Europe/Africa right!)
    def blob(c_lon, c_lat, r_lon, r_lat):
        return np.hypot((lon - c_lon) / r_lon, (lat - c_lat) / r_lat) - 1.0

    # North America + Central America + Greenland
    d_na = smin(blob(-48, 36, 22, 16), blob(-56, 22, 14, 10), 0.35)
    d_na = smin(d_na, blob(-36, 48, 16, 10), 0.35)
    d_na = smin(d_na, blob(-42, 12, 8, 6), 0.30)
    d_gr = blob(-16, 62, 10, 7)
    # South America (classic tapered triangle!)
    d_sa = smin(blob(-26, -8, 13, 12), blob(-20, -20, 10, 11), 0.30)
    d_sa = smin(d_sa, blob(-24, -36, 6, 12), 0.30)
    # Europe + UK
    d_eu = smin(blob(24, 46, 18, 11), blob(10, 42, 10, 7), 0.30)
    d_eu = smin(d_eu, blob(38, 56, 20, 11), 0.35)
    # Africa (classic broad north + tapered south!)
    d_af = smin(blob(22, 16, 20, 13), blob(26, -6, 13, 15), 0.30)
    d_af = smin(d_af, blob(26, -24, 8, 10), 0.25)

    d_land = np.minimum(np.minimum(smin(d_na, d_sa, 0.15), d_gr), smin(d_eu, d_af, 0.18))
    # Crisp glowing coastline contour + soft translucent shaded landmass!
    land_fill = np.clip(0.5 - d_land / 0.16, 0.0, 1.0)
    coast_line = np.exp(-np.square(d_land / 0.055))

    # Ultra-delicate 1px minimalist wireframe lat/lon meridians (subtle, never beach-ball thick!)
    lon_rad = np.arctan2(nx, nz + 1e-5)
    lat_rad = np.arcsin(np.clip(ny, -1.0, 1.0))
    glon = np.exp(-np.square((np.abs((lon_rad * 6.0 / math.pi) - np.round(lon_rad * 6.0 / math.pi))) / 0.018))
    glat = np.exp(-np.square((np.abs((lat_rad * 6.0 / math.pi) - np.round(lat_rad * 6.0 / math.pi))) / 0.018))
    grid = np.maximum(glon, glat) * 0.18

    # Dramatic Apollo Earthrise crescent lighting from upper-left + deep obsidian night side!
    lx, ly, lz = -0.58, -0.52, 0.62
    ndotl = np.clip(nx * lx + ny * ly + nz * lz, 0.0, 1.0)
    day = np.power(ndotl, 0.72)
    fresnel = np.power(1.0 - nz, 2.6)
    crescent = fresnel * (0.28 + 0.92 * np.clip(ndotl * 1.4 + 0.25, 0.0, 1.0))

    ocean = np.array([0.02, 0.06, 0.16], dtype=np.float32) * (0.35 + 0.95 * day[:, :, None])
    land_c = np.array([0.10, 0.42, 0.48], dtype=np.float32) * (0.25 + 0.95 * day[:, :, None])
    surf = ocean * (1.0 - land_fill[:, :, None]) + land_c * land_fill[:, :, None]

    # Luminous emerald-cyan coastlines + razor-sharp electric-cyan atmospheric limb!
    col = surf + \
          np.array([0.28, 0.92, 0.84])[None, None, :] * (coast_line[:, :, None] * (0.28 + 0.65 * day[:, :, None])) + \
          np.array([0.24, 0.76, 1.00])[None, None, :] * (grid[:, :, None] * (0.35 + 0.65 * day[:, :, None])) + \
          np.array([0.30, 0.88, 1.00])[None, None, :] * (crescent[:, :, None] * 1.15)
    col = np.clip(col, 0.0, 1.0)

    alpha = np.clip(0.5 - dist / 1.2, 0.0, 1.0)
    # Soft directional Earthrise cyan atmosphere halo fading into pure pitch black!
    atmo_dir = np.clip((-dx * 0.55 - dy * 0.55 + 0.75), 0.2, 1.0)
    atmo = np.exp(-np.maximum(dist, 0.0) / 5.2) * 0.48 * atmo_dir
    out_a = np.clip(alpha + atmo * (1.0 - alpha), 0.0, 1.0)
    out_rgb = np.where(alpha[:, :, None] > 0.05, col, np.array([0.24, 0.84, 1.00])[None, None, :])
    out_rgb = add_grain(out_rgb, out_a, 0.022, 61)
    return downsample_rgba(np.dstack([out_rgb, out_a]), w, h)


# ---------- 10. Lush Translucent Lotus Petal (36 x 76) for LP Filter ----------
def gen_lotus_petal():
    w, h = 36, 76
    X, Y, W, H = make_grid(w, h)
    cx = 18.0
    # Pointed teardrop petal from bottom base (y=70) up to sharp glowing tip (y=6)
    t = np.clip((70.0 - Y) / 64.0, 0.0, 1.0)
    hw = 15.0 * np.power(np.clip(np.sin(t * math.pi), 0.0, 1.0), 0.72) * (1.0 - 0.15 * t)
    d = np.where((Y >= 6.0) & (Y <= 70.0), np.abs(X - cx) - hw,
                 np.minimum(np.hypot(X - cx, Y - 6.0), np.hypot(X - cx, Y - 70.0)))

    inside = np.clip(-d / 12.0, 0.0, 1.0)
    u = 1.0 - inside
    nz = np.sqrt(np.clip(1.0 - u * u, 0.02, 1.0))
    fresnel = np.power(1.0 - nz, 1.55)
    vein = np.exp(-np.square((X - cx) / 1.4)) * 0.45

    col = (
        np.array([0.08, 0.34, 0.68])[None, None, :] * (1.0 - t[:, :, None] * 0.4) +
        np.array([0.28, 0.90, 1.00])[None, None, :] * (fresnel[:, :, None] * 0.92 + t[:, :, None] * 0.48 + vein[:, :, None]) +
        np.array([1.00, 0.68, 0.88])[None, None, :] * (np.power(t, 3.0)[:, :, None] * 0.35)
    )
    col = np.clip(col, 0.0, 1.0)
    alpha = np.clip(0.5 - d / 1.2, 0.0, 1.0) * (0.62 + 0.38 * fresnel + 0.25 * t)
    alpha = np.clip(alpha, 0.0, 1.0)
    return downsample_rgba(np.dstack([col, alpha]), w, h)


# ---------- Quantizer + RLE C++ Header Exporter ----------

def quantize_and_pack_rle(name, rgba, max_colors=63):
    """Quantize RGBA sprite into (palette of RGB triplets + 4-bit alpha, RLE stream).
    Stream bytes:
      0x00..0x3F: transparent run of (b + 1) pixels (1..64)
      0x40..0x7F: opaque/alpha palette index (b - 0x40) -> palette[0..63] (single pixel? No, even faster!)
    Let's make it super fast & compact:
      Each byte:
        if (b & 0x80): skip ((b & 0x7F) + 1) transparent pixels (1..128)
        else:          draw pixel with palette index (b & 0x7F) (0..127 -> up to 128 rich colors!)
    Wait: 128 colors per sprite with 4-bit alpha! Let's check total size!
    """
    h, w, _ = rgba.shape
    rgb_u8 = np.clip(rgba[:, :, :3] * 255.0, 0, 255).astype(np.uint8)
    a_u8 = np.clip(rgba[:, :, 3] * 255.0, 0, 255).astype(np.uint8)

    # Quantize non-transparent pixels using Pillow MedianCut into 96 colors (keeps smooth airbrush gradients!)
    mask = a_u8 >= 14
    # Pack quantized alpha level (1..15) into palette by quantizing RGBA directly!
    rgba_u8 = np.dstack([rgb_u8, a_u8])
    img_q = Image.fromarray(rgba_u8, "RGBA").quantize(colors=96, method=Image.Quantize.FASTOCTREE, dither=Image.Dither.FLOYDSTEINBERG)
    pal_raw = img_q.getpalette("RGBA")  # flat [r,g,b,a, ...]
    idx_map = np.asarray(img_q, dtype=np.uint8)

    # Build compact remapped palette (only non-transparent entries, index 0..N-1 <= 127)
    remap = np.full(256, -1, dtype=np.int16)
    palette = []  # (r, g, b, a4)
    for y in range(h):
        for x in range(w):
            if a_u8[y, x] < 14:
                continue
            ci = int(idx_map[y, x])
            if remap[ci] < 0:
                r = pal_raw[ci * 4 + 0]
                g = pal_raw[ci * 4 + 1]
                b = pal_raw[ci * 4 + 2]
                a = pal_raw[ci * 4 + 3]
                a4 = max(1, min(15, (a + 8) >> 4))
                remap[ci] = len(palette)
                palette.append((r, g, b, a4))

    # Encode row-major stream with transparent skip runs (0x80 | (run-1))
    stream = bytearray()
    run = 0
    for y in range(h):
        for x in range(w):
            if a_u8[y, x] < 14:
                run += 1
                if run == 128:
                    stream.append(0x80 | 127)
                    run = 0
            else:
                if run > 0:
                    stream.append(0x80 | (run - 1))
                    run = 0
                pi = int(remap[int(idx_map[y, x])])
                stream.append(pi & 0x7F)
    if run > 0:
        stream.append(0x80 | (run - 1))

    return w, h, palette, bytes(stream)


def make_space_bg_preview(w, h):
    """Pure #000000 pitch-black canvas so every shaded retrofuture accent blooms out of the void."""
    return np.zeros((h, w, 3), dtype=np.uint8)


def main():
    # Keep lush retrofuture airbrush-shaded sprites exclusively for the 4 Filter screens!
    sprites = [
        ("SPR_JELLY",       gen_jellyfish()),
        ("SPR_LIP_UP",      gen_lip_upper()),
        ("SPR_LIP_LO",      gen_lip_lower()),
        ("SPR_NOSE",        gen_nose()),
        ("SPR_ET_ALIEN",    gen_et_alien()),
        ("SPR_ET_HUMAN",    gen_et_human()),
        ("SPR_LOTUS_PETAL", gen_lotus_petal()),
    ]

    # 1. Render visual gallery on pure #000000 black
    gw, gh = 640, 340
    bg = make_space_bg_preview(gw, gh)
    canvas = Image.fromarray(bg, "RGB").convert("RGBA")

    placements = [
        ("SPR_LOTUS_PETAL", 30,  40),
        ("SPR_JELLY",      110,  40),
        ("SPR_NOSE",       268,  26),
        ("SPR_LIP_UP",     248,  84),
        ("SPR_LIP_LO",     248, 124),
        ("SPR_ET_ALIEN",   396,  36),
        ("SPR_ET_HUMAN",   478, 102),
    ]
    sp_map = dict(sprites)
    for name, px, py in placements:
        rgba = sp_map[name]
        im = Image.fromarray(np.clip(rgba * 255.0, 0, 255).astype(np.uint8), "RGBA")
        canvas.alpha_composite(im, (px, py))

    SCRATCH_GALLERY.parent.mkdir(parents=True, exist_ok=True)
    canvas.convert("RGB").save(SCRATCH_GALLERY)
    print(f"Saved gallery: {SCRATCH_GALLERY} ({gw}x{gh})")

    # 2. Export compact C++ header ui/art_sprites.h with rgb565() palettes (auto RGB/BGR on C6748!)
    total_bytes = 0
    lines = [
        "#pragma once",
        "/* Auto-generated by tools/gen_art.py — Procedural 90s Space-Age Retrofuture Sprites */",
        "#include <stdint.h>",
        "#include \"../core/hal/hal_types.h\"",
        "",
        "namespace elz {",
        "namespace art {",
        "",
        "struct RleSprite {",
        "    uint16_t w;",
        "    uint16_t h;",
        "    const uint16_t* pal_col;  /* RGB565 on Desktop, BGR565 on ELZ_1 play via rgb565() */",
        "    const uint8_t*  pal_a4;   /* 1..15 alpha per palette entry */",
        "    const uint8_t*  data;     /* 0x80|(n-1)=skip n transparent; 0..127=palette idx */",
        "    uint32_t        data_len;",
        "};",
        "",
    ]

    for name, rgba in sprites:
        w, h, pal, stream = quantize_and_pack_rle(name, rgba)
        nbytes = len(stream) + len(pal) * 3
        total_bytes += nbytes
        print(f"  {name:16s}: {w:3d}x{h:3d}  pal={len(pal):3d}  rle={len(stream):6d} B  total={nbytes:6d} B")

        lines.append(f"static const uint16_t {name}_COL[{len(pal)}] = {{")
        row = []
        for r, g, b, _ in pal:
            row.append(f"rgb565({r},{g},{b})")
            if len(row) == 8:
                lines.append("    " + ", ".join(row) + ",")
                row = []
        if row:
            lines.append("    " + ", ".join(row) + ",")
        lines.append("};")

        lines.append(f"static const uint8_t {name}_A4[{len(pal)}] = {{")
        row = []
        for _, _, _, a4 in pal:
            row.append(str(a4))
            if len(row) == 24:
                lines.append("    " + ", ".join(row) + ",")
                row = []
        if row:
            lines.append("    " + ", ".join(row) + ",")
        lines.append("};")

        lines.append(f"static const uint8_t {name}_DATA[{len(stream)}] = {{")
        for i in range(0, len(stream), 20):
            chunk = ", ".join(f"0x{b:02X}" for b in stream[i:i+20])
            lines.append(f"    {chunk},")
        lines.append("};")

        lines.append(
            f"static const RleSprite {name} = {{{w}, {h}, {name}_COL, {name}_A4, {name}_DATA, {len(stream)}u}};"
        )
        lines.append("")

    lines.append("} // namespace art")
    lines.append("} // namespace elz")
    OUT_HEADER.write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(f"Wrote {OUT_HEADER} (total sprite data: {total_bytes / 1024.0:.1f} KB)")


if __name__ == "__main__":
    main()
