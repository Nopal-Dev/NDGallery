#!/usr/bin/env python3
"""Generate a fake album for the PC test build (fictional games, synthetic pictures)."""
import os, random, pathlib, math, subprocess
from PIL import Image, ImageDraw, ImageFont

random.seed(7)
out = pathlib.Path(__file__).resolve().parent / "sample"
out.mkdir(exist_ok=True)
font = ImageFont.truetype("/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf", 64)
games = [("Island Life", (64, 170, 120), (250, 220, 120)), ("Turbo Kart Club", (230, 60, 60), (30, 30, 60)),
         ("Sky Knights", (60, 110, 220), (240, 240, 255)), ("Puzzle Garden", (150, 90, 200), (255, 200, 230)),
         ("Deep Sea Diver", (10, 60, 110), (60, 200, 210))]

def picture(seed, c1, c2, label):
    r = random.Random(seed)
    img = Image.new("RGB", (1280, 720))
    px = img.load()
    d = ImageDraw.Draw(img)
    for y in range(720):
        t = y / 719
        col = tuple(int(c1[i] * (1 - t) + c2[i] * t) for i in range(3))
        d.line([(0, y), (1280, y)], fill=col)
    for _ in range(14):
        x, y, s = r.randint(0, 1280), r.randint(0, 720), r.randint(30, 220)
        col = tuple(min(255, max(0, c + r.randint(-80, 80))) for c in c1)
        if r.random() < 0.5: d.ellipse([x - s, y - s, x + s, y + s], fill=col)
        else: d.rounded_rectangle([x - s, y - s // 2, x + s, y + s // 2], radius=20, fill=col)
    d.text((60, 600), label, font=font, fill=(255, 255, 255), stroke_width=3, stroke_fill=(0, 0, 0))
    return img

lines = []
day, month = 18, 12
n = 0
for day_off in range(9):
    for k in range(random.randint(3, 9)):
        g, c1, c2 = random.choice(games)
        hh, mm, ss = random.randint(9, 23), random.randint(0, 59), random.randint(0, 59)
        dd = day - day_off * 2
        stamp = f"2026{month:02d}{dd:02d}{hh:02d}{mm:02d}{ss:02d}"
        video = random.random() < 0.18
        name = f"{n:03d}"
        img = picture(n, c1, c2, g)
        img.resize((320, 180), Image.BILINEAR).save(out / f"{name}_t.jpg", quality=85)
        if video:
            img.save(out / f"{name}_src.png")
            freq = 220 + 110 * (n % 5)
            subprocess.run(["ffmpeg", "-y", "-loglevel", "error", "-loop", "1", "-framerate", "30", "-i", str(out / f"{name}_src.png"),
                            "-f", "lavfi", "-i", f"sine=frequency={freq}:sample_rate=48000",
                            "-vf", "zoompan=z='1+0.002*on':x='iw/2-(iw/zoom/2)':y='ih/2-(ih/zoom/2)':d=1:s=1280x720:fps=30,drawtext=fontfile=/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf:text='%{pts\\:hms}':x=1040:y=40:fontsize=40:fontcolor=white:box=1:boxcolor=black@0.5",
                            "-t", "8", "-c:v", "libx264", "-preset", "veryfast", "-pix_fmt", "yuv420p", "-profile:v", "high",
                            "-c:a", "aac", "-ac", "2", "-b:a", "128k", "-movflags", "+faststart", str(out / f"{name}.mp4")], check=True)
            (out / f"{name}_src.png").unlink()
            lines.append(f"{g}|{stamp}|1|{name}_t.jpg|{name}.mp4")
        else:
            img.save(out / f"{name}.jpg", quality=90)
            lines.append(f"{g}|{stamp}|0|{name}_t.jpg|{name}.jpg")
        n += 1
# icons for two games
for g, c1, c2 in games[:3]:
    ic = Image.new("RGB", (256, 256), c1)
    d = ImageDraw.Draw(ic)
    d.ellipse([40, 40, 216, 216], fill=c2)
    ic.save(out / ("icon_" + g.replace(" ", "_") + ".jpg"))
(out / "album.txt").write_text("\n".join(lines) + "\n")
print(n, "items")
