# Simulación en NumPy de los 3 pases de optical-bokeh (misma matemática que los .effect).
# Sirve para revisar el look sin GPU:  python3 scripts/simulate_bokeh.py
# Réplica 1:1 en NumPy de prefilter+bokeh+composite para revisar el look.
import json, math, numpy as np
from PIL import Image, ImageDraw, ImageFont
from scipy.ndimage import map_coordinates
pack = json.load(open("/home/claude/schnusky-fx/data/packs/optical-bokeh/pack.json"))
defaults = {p["id"]: p.get("default", 0) for p in pack["params"]}
W, H = 480, 270  # resolución del pase (media)

rng = np.random.default_rng(3)
# escena sRGB: fondo oscuro con degradado + luces puntuales de colores
img = np.zeros((H, W, 3)); yy, xx = np.mgrid[0:H, 0:W]
img += 0.08 + 0.10 * (xx / W)[..., None] * np.array([0.4, 0.6, 1.0])
for _ in range(70):
    x, y = rng.uniform(0, W), rng.uniform(0, H)
    col = rng.choice([[1, .85, .6], [1, .5, .3], [.6, .8, 1], [1, 1, 1]])
    r = rng.uniform(0.7, 1.6)
    m = np.exp(-((xx - x) ** 2 + (yy - y) ** 2) / (r * r))
    img = np.maximum(img, m[..., None] * np.array(col))
img = np.clip(img, 0, 1)

def s2l(c): c = np.maximum(c, 0); return np.where(c <= 0.04045, c / 12.92, ((c + 0.055) / 1.055) ** 2.4)
def l2s(c): c = np.clip(c, 0, 1); return np.where(c <= 0.0031308, c * 12.92, 1.055 * c ** (1 / 2.4) - 0.055)
def smooth(e0, e1, x): t = np.clip((x - e0) / (e1 - e0), 0, 1); return t * t * (3 - 2 * t)

shape_tex = {}
def tex(path):
    if path not in shape_tex:
        a = np.asarray(Image.open("/home/claude/schnusky-fx/data/packs/optical-bokeh/" + path).convert("RGBA")).astype(float) / 255
        shape_tex[path] = a[..., :3].mean(-1) * a[..., 3]
    return shape_tex[path]

def run(P):
    lin = s2l(img); luma = lin @ np.array([.2126, .7152, .0722])
    b = smooth(P["highlight_threshold"], P["highlight_threshold"] + max(P["highlight_knee"], .001), luma)
    pre = lin * (1 + P["highlight_gain"] * b * b)[..., None]
    from scipy.ndimage import uniform_filter
    pre = np.stack([uniform_filter(pre[...,k], 2, mode="nearest") for k in range(3)], -1)
    c0 = 1.0
    rmax = P["bokeh_size"] * 0.01 * H; rloc = rmax * c0
    aspect = W / H
    u, v = (xx + .5) / W, (yy + .5) / H
    dx, dy = (u - .5) * aspect, (v - .5)
    dl = np.sqrt(dx * dx + dy * dy); dnx = np.where(dl > 1e-4, dx / np.maximum(dl, 1e-9), 0); dny = np.where(dl > 1e-4, dy / np.maximum(dl, 1e-9), 1)
    tnx, tny = -dny, dnx
    edge = np.clip(dl / (.5 * math.sqrt(aspect * aspect + 1)), 0, 1)
    sq = math.sqrt(max(P["anamorphic_ratio"], .05)); rot = math.radians(P["aperture_rotation"])
    nb = max(math.floor(P["blade_count"] + .5), 3); seg = 2 * math.pi / nb; hs = seg / 2
    eye = P["cat_eye"] * edge * 1.1; squash = 1 - min(max(P["swirl"], 0), 1) * edge * .85
    ca = P["chromatic_aberration"] * .12
    use_tex = P["shape_mode"] > .5
    n = int(min(max(P["quality"], 8), 256))
    acc = np.zeros_like(pre); ws = np.zeros((H, W))
    def samp(ox, oy, ch=None):
        cy, cx = yy + oy * H, xx + ox * W
        if ch is None:
            return np.stack([map_coordinates(pre[..., k], [cy, cx], order=1, mode="nearest") for k in range(3)], -1)
        return map_coordinates(pre[..., ch], [cy, cx], order=1, mode="nearest")
    for i in range(n):
        r = math.sqrt((i + .5) / n); th = i * 2.3999632
        ddx, ddy = math.cos(th), math.sin(th); w = 1.0; rs = 1.0
        if use_tex:
            qx, qy = ddx * r, ddy * r
            qx, qy = qx * math.cos(rot) + qy * math.sin(rot), -qx * math.sin(rot) + qy * math.cos(rot)
            t = tex(P["aperture_shape"]); tu, tv = -qx * .5 + .5, -qy * .5 + .5
            w = t[min(int(tv * 255), 255), min(int(tu * 255), 255)]
        else:
            a = th - rot; am = a - math.floor(a / seg) * seg - hs
            rs = (math.cos(hs) / math.cos(am)) * (1 - min(max(P["blade_curvature"], 0), 1)) + min(max(P["blade_curvature"], 0), 1)
        px, py = ddx * r * rs, ddy * r * rs
        w = w * (1.0 if r >= P["mirror_obstruction"] else 0.0)
        w *= max(0, 1 + P["spherical_aberration"] * (2 * r * r - 1))
        w *= 1 + P["onion_rings"] * .35 * math.sin(r * 38)
        wmap = w * (np.hypot(px + dnx * eye, py + dny * eye) <= 1.0)
        px, py = px / sq, py * sq
        pr = (px * dnx + py * dny) * squash; pt = px * tnx + py * tny
        qx, qy = dnx * pr + tnx * pt, dny * pr + tny * pt
        ox, oy = qx * rloc / W, qy * rloc / H
        dist = r * rs * rloc
        cw = np.clip(min(1, c0) * rmax - dist + 1, 0, 1)
        col = samp(ox, oy)
        if ca > 1e-4:
            col[..., 0] = samp(ox * (1 + ca), oy * (1 + ca), 0); col[..., 2] = samp(ox * (1 - ca), oy * (1 - ca), 2)
        k = wmap * cw; acc += col * k[..., None]; ws += k
    res = acc / np.maximum(ws, 1e-4)[..., None]
    d2 = (dx * dx + dy * dy)
    res *= (1 - P["vignette"] * np.clip(d2 * 1.6, 0, 1))[..., None]
    return l2s(res)

presets = {p["name"]["es-MX"]: p["values"] for p in pack["presets"]}
order = ["Clásico f/1.4", "Poligonal f/5.6", "Swirl soviético 58mm", "Petzval", "Anamórfico 2x", "Espejo 500mm (catadióptrico)", "Corazones", "Estrellas"]
tiles = [("Original", img)]
for name in order:
    P = dict(defaults); P.update(presets[name]); P["quality"] = 128
    tiles.append((name, run(P))); print("ok", name, flush=True)
cols = 3; rows = math.ceil(len(tiles) / cols)
try:
    FONT = ImageFont.truetype("DejaVuSans.ttf", 14)
except OSError:
    FONT = ImageFont.load_default()
sheet = Image.new("RGB", (cols * W, rows * (H + 22)), (20, 20, 20)); dr = ImageDraw.Draw(sheet)
for k, (name, t) in enumerate(tiles):
    x, y = (k % cols) * W, (k // cols) * (H + 22)
    sheet.paste(Image.fromarray((np.clip(t, 0, 1) * 255).astype(np.uint8)), (x, y + 22))
    dr.text((x + 6, y + 3), name, fill=(230, 230, 230), font=FONT)
sheet.save("/home/claude/schnusky-fx/docs/preview.png"); print("saved")
