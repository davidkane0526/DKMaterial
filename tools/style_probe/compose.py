"""Sheet of the glass style probe captures (glass over black / grey / white and red / green / blue)."""
import sys
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

src, out = Path(sys.argv[1]), Path(sys.argv[2])
fp = Path(r"C:\Windows\Fonts\msyh.ttc")
font = ImageFont.truetype(str(fp), 22) if fp.exists() else ImageFont.load_default()
rows = [
    [("l_12", "浅色 · 1.2 默认（模式 8）"), ("l_12_floor", "浅色 · 1.2 + 地板 0.6"), ("l_12_m3", "浅色 · 1.2 模式 3 明度 80")],
    [("l_s0", "浅色 · 新方案 超薄"), ("l_s2", "浅色 · 新方案 标准"), ("l_s3", "浅色 · 新方案 厚")],
    [("l_s1", "浅色 · 新方案 薄"), ("l_s2_lin", "浅色 · 新方案 标准（线性退路）"), None],
    [("d_12", "深色 · 1.2 默认（模式 8）"), ("d_12_ceiling", "深色 · 1.2 + 天花板 0.45"), ("d_s0", "深色 · 新方案 超薄")],
    [("d_s2", "深色 · 新方案 标准"), ("d_s3", "深色 · 新方案 厚"), ("d_s2_lin", "深色 · 新方案 标准（线性退路）")],
    [("l_card_only", "浅色 · 普通模糊 + 卡片叠色"), ("l_style_card", "浅色 · 新方案 标准 + 卡片叠色"), None],
    [("d_card_only", "深色 · 普通模糊 + 卡片叠色"), ("d_style_card", "深色 · 新方案 标准 + 卡片叠色"), None],
]
cw, ch, lh, gap = 420, 280, 34, 16
img = Image.new("RGB", (3 * cw + 4 * gap, len(rows) * (ch + lh + gap) + gap), (250, 250, 250))
d = ImageDraw.Draw(img)
y = gap
for row in rows:
    for k, cell in enumerate(row):
        if not cell:
            continue
        name, label = cell
        x = gap + k * (cw + gap)
        d.text((x, y), label, fill=(20, 20, 20), font=font)
        p = src / f"{name}.bmp"
        if p.exists():
            img.paste(Image.open(p).convert("RGB").resize((cw, ch), Image.LANCZOS), (x, y + lh))
    y += ch + lh + gap
img.save(out)
print("style sheet", out)

# Bevel edge sheet: whole capture plus the top-left corner at 3x.
edges = [("e_l4", "浅色 · 4 dip"), ("e_l8", "浅色 · 8 dip"), ("e_l14", "浅色 · 14 dip"), ("e_l8_135", "浅色 · 8 dip · 光从右下"),
         ("e_d8", "深色 · 8 dip"), ("e_d14", "深色 · 14 dip"), ("e_l8_m3", "浅色 · 8 dip · 模式 3 旧外观")]
cw2, ch2 = 450, 300
sheet = Image.new("RGB", (2 * cw2 + 3 * gap, len(edges) * (ch2 + lh + gap) + gap), (250, 250, 250))
d2 = ImageDraw.Draw(sheet)
y = gap
for name, label in edges:
    p = src / f"{name}.png"
    if not p.exists():
        p = src / f"{name}.bmp"
    if p.exists():
        im = Image.open(p).convert("RGB")
        d2.text((gap, y), label, fill=(20, 20, 20), font=font)
        sheet.paste(im.resize((cw2, ch2), Image.LANCZOS), (gap, y + lh))
        crop = im.crop((10, 20, 160, 120)).resize((cw2, ch2), Image.NEAREST)
        sheet.paste(crop, (2 * gap + cw2, y + lh))
    y += ch2 + lh + gap
sheet.save(out.with_name("glass_bevel.png"))

# Refraction sheet: whole capture, then the top-left corner and the left edge at 3x.
refr = [("r_l0", "浅色 · 无倒角"), ("r_l14", "浅色 · 14 dip 倒角"), ("r_l24", "浅色 · 24 dip 倒角"), ("r_d14", "深色 · 14 dip 倒角")]
sheet3 = Image.new("RGB", (3 * cw2 + 4 * gap, len(refr) * (ch2 + lh + gap) + gap), (250, 250, 250))
d3 = ImageDraw.Draw(sheet3)
y = gap
for name, label in refr:
    p = src / f"{name}.bmp"
    if p.exists():
        im = Image.open(p).convert("RGB")
        d3.text((gap, y), label, fill=(20, 20, 20), font=font)
        sheet3.paste(im.resize((cw2, ch2), Image.LANCZOS), (gap, y + lh))
        sheet3.paste(im.crop((10, 20, 160, 120)).resize((cw2, ch2), Image.NEAREST), (2 * gap + cw2, y + lh))
        sheet3.paste(im.crop((10, 250, 160, 350)).resize((cw2, ch2), Image.NEAREST), (3 * gap + 2 * cw2, y + lh))
    y += ch2 + lh + gap
sheet3.save(out.with_name("glass_refract.png"))
print("bevel sheet")

for b in src.glob("*.bmp"):
    Image.open(b).convert("RGB").save(b.with_suffix(".png"))
    b.unlink()
