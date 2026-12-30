"""Writes src/snake/font.h: the letters in the game, from Pillow's built-in Aileron font (CC0, public domain).
Every size is drawn here, pixel for pixel as the car shows it: made smaller in the car, letters lose their sharp edges.
Needs: pip install pillow"""
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

ALL = "".join(map(chr, range(32, 127)))
# Name, size, how much heavier than the font (easier to read on a dark screen), and the letters it is used for.
FACES = [("SMALL", 24, 0.3, ALL), ("MEDIUM", 32, 0.4, ALL), ("LARGE", 52, 0.6, ALL), ("HUGE_SIZE", 104, 1.5, " 0123456789GLOWSNAKEPaused")]
rows, data = [], []
for name, size, bold, letters in FACES:
    font = ImageFont.load_default(size)
    assert font.getname()[0] == "Aileron", font.getname()

    def draw(char):
        image = Image.new("L", (2 * size, 2 * size))
        ImageDraw.Draw(image).text((size // 2, size // 2), char, 255, font, stroke_width=bold)
        return image, image.getbbox() or (size // 2,) * 4
    top = draw("H")[1][1]
    for char in ALL:
        if char not in letters:
            rows.append("{ 0, 0, 0, 0, 0, 0 }")
            continue
        image, (x0, y0, x1, y1) = draw(char)
        rows.append("{ %d, %d, %d, %d, %d, %d }" % (len(data), round(font.getlength(char) + bold), x0 - size // 2, y0 - top, x1 - x0, y1 - y0))
        data += image.crop((x0, y0, x1, y1)).tobytes() if x1 > x0 else b""
text = ["/* Written by tools/make_font.py from Aileron (CC0): the letters from space to ~ in each size. top: from the top of the",
        " * capitals. One byte for a pixel says how much of it the letter covers. */",
        "enum { %s, FACES };" % ", ".join(f[0] for f in FACES),
        "static const struct { uint32_t at; int16_t advance, left, top, width, height; } font[FACES][95] = {"]
for i in range(len(FACES)):
    part = rows[95 * i:95 * i + 95]
    text += ["  {"] + ["    " + " ".join(r + "," for r in part[k:k + 5]) for k in range(0, 95, 5)] + ["  },"]
text += ["};", "static const uint8_t font_pixels[%d] = {" % len(data)]
text += ["    " + ",".join(map(str, data[i:i + 40])) + "," for i in range(0, len(data), 40)] + ["};", ""]
(Path(__file__).parent.parent / "src/snake/font.h").write_text("\n".join(text), newline="\n")
print(len(data), "bytes")
