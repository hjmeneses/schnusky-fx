"""Genera las aperturas PNG de ejemplo (blanco = luz que pasa)."""
import math, sys
from PIL import Image, ImageDraw, ImageFilter

S, SS = 256, 4  # tamaño final y supersampling
out = sys.argv[1]

def canvas():
    return Image.new("L", (S * SS, S * SS), 0)

def save(img, name):
    img = img.resize((S, S), Image.LANCZOS).filter(ImageFilter.GaussianBlur(0.6))
    rgba = Image.merge("RGBA", (img, img, img, img))
    rgba.save(f"{out}/{name}.png")

c = S * SS / 2
R = S * SS * 0.46

# corazón (curva paramétrica clásica)
img = canvas(); d = ImageDraw.Draw(img)
pts = []
for i in range(720):
    t = i / 720 * 2 * math.pi
    x = 16 * math.sin(t) ** 3
    y = 13 * math.cos(t) - 5 * math.cos(2 * t) - 2 * math.cos(3 * t) - math.cos(4 * t)
    pts.append((c + x / 17 * R, c - (y + 2.5) / 17 * R))
d.polygon(pts, fill=255); save(img, "heart")

# estrella de 5 puntas
img = canvas(); d = ImageDraw.Draw(img)
pts = []
for i in range(10):
    a = -math.pi / 2 + i * math.pi / 5
    r = R if i % 2 == 0 else R * 0.42
    pts.append((c + r * math.cos(a), c + r * math.sin(a)))
d.polygon(pts, fill=255); save(img, "star")

# diafragma de 7 hojas curvas: intersección de 7 discos grandes
from PIL import ImageChops
img = canvas(); ImageDraw.Draw(img).rectangle([0, 0, S * SS, S * SS], fill=255)
big = R * 2.4
for i in range(7):
    a = i * 2 * math.pi / 7 + math.pi / 2
    # el borde de cada disco queda a R*0.93 del centro, en la dirección a
    ox, oy = c - math.cos(a) * (big - R * 0.93), c - math.sin(a) * (big - R * 0.93)
    m = canvas(); ImageDraw.Draw(m).ellipse([ox - big, oy - big, ox + big, oy + big], fill=255)
    img = ImageChops.multiply(img, m)
save(img, "blades7-curved")
