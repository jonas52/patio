"""Dessine les boutons et le schéma animé du README (textes convertis en tracés)."""

import io
from pathlib import Path

from fontTools.pens.svgPathPen import SVGPathPen
from fontTools.pens.transformPen import TransformPen
from fontTools.ttLib import TTFont
from PIL import Image
from playwright.sync_api import sync_playwright

IMAGES = Path(__file__).resolve().parent.parent / "docs/images"
FONTS = Path("/usr/share/fonts")
BLACK = TTFont(FONTS / "truetype/google-fonts/ofl/archivoblack/ArchivoBlack-Regular.ttf")
TEXT = TTFont(FONTS / "opentype/inter/InterDisplay-SemiBold.otf")


def text(font, words, x, y, size, color, anchor="start"):
    glyphs, names, widths = font.getGlyphSet(), font.getBestCmap(), font["hmtx"]
    scale = size / font["head"].unitsPerEm
    letters = [names[ord(c)] for c in words]
    width = sum(widths[n][0] for n in letters) * scale
    x -= {"start": 0, "middle": width / 2, "end": width}[anchor]
    pen = SVGPathPen(glyphs, ntos=lambda v: f"{v:.1f}".rstrip("0").rstrip("."))
    for n in letters:
        glyphs[n].draw(TransformPen(pen, (scale, 0, 0, -scale, x, y)))
        x += widths[n][0] * scale
    return f'<path fill="{color}" d="{pen.getCommands()}"/>'


def button(name, title, detail, color, ink):
    """Un bouton, avec deux anneaux dans le coin comme sur l'image d'accueil."""
    svg = f"""<svg xmlns="http://www.w3.org/2000/svg" width="430" height="104" viewBox="0 0 430 104" role="img" aria-label="{title}, {detail}">
<clipPath id="c"><rect width="430" height="104" rx="24"/></clipPath>
<g clip-path="url(#c)"><rect width="430" height="104" fill="{color[0]}"/>
<circle cx="378" cy="52" r="92" fill="{color[1]}"/><circle cx="378" cy="52" r="50" fill="{color[2]}"/>
<path d="M378 34v30M365 53l13 13 13-13M363 76h30" fill="none" stroke="{color[0]}" stroke-width="5" stroke-linecap="round" stroke-linejoin="round"/>
{text(BLACK, title, 28, 50, 31, ink)}
{text(TEXT, detail, 29, 78, 17, ink)}</g></svg>"""
    (IMAGES / name).write_text(svg)


def diagram():
    """Des notes partent à des moments différents et arrivent ensemble : c'est tout le principe."""
    period = 3.2
    arrive = 0.62
    rows = (  # couleur, retard de l'enceinte, forme
        ("#ffd23f", 0.10, '<rect x="-38" y="-52" width="76" height="104" rx="14"/>', 26),
        ("#ff9447", 0.34, '<rect x="-70" y="-36" width="140" height="72" rx="36"/>', 24),
        ("#e0366f", 0.22, '<rect x="-46" y="-46" width="92" height="92" rx="46"/>', 30),
    )
    out = [
        '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 1600 620" role="img" aria-label="Patio envoie la musique '
        "plus tôt aux enceintes les plus lentes, pour que le son sorte partout en même temps\">",
        '<clipPath id="c"><rect width="1600" height="620" rx="30"/></clipPath><g clip-path="url(#c)">',
        '<rect width="1600" height="620" fill="#1d1147"/><circle cx="250" cy="330" r="330" fill="#2b1a63"/>',
        '<circle cx="250" cy="330" r="220" fill="#3a2480"/>',
        # l'ordinateur
        '<rect x="130" y="242" width="240" height="156" rx="16" fill="#fff8ea"/>',
        '<rect x="144" y="256" width="212" height="128" rx="6" fill="#1d1147"/>',
        '<path d="M96 410h308l-18 24a14 14 0 0 1-11 5H125a14 14 0 0 1-11-5z" fill="#fff8ea"/>',
        text(BLACK, "Patio", 250, 336, 46, "#fff8ea", "middle"),
        text(TEXT, "Chaque enceinte a son retard.", 560, 66, 30, "#fff8ea"),
        text(TEXT, "Patio le compense, et le son sort partout au même moment.", 560, 104, 30, "#b9a8ee"),
    ]
    for i, (color, lag, shape, cone) in enumerate(rows):
        y = 216 + i * 148
        line = f"M404 330C520 330 500 {y} 620 {y}H1290"
        # la musique part d'autant plus tôt que l'enceinte est lente
        start = arrive - 0.16 - lag
        times = f"0;{start:.3f};{arrive};1"
        out += [
            f'<path id="l{i}" d="{line}" fill="none" stroke="{color}" stroke-opacity=".28" stroke-width="6"/>',
        ]
        for k in range(3):
            shift = k * 0.018
            a, b = start + shift, arrive + shift
            out.append(
                f'<circle r="{15 - k * 4}" fill="{color}" opacity="0">'
                f'<animateMotion dur="{period}s" repeatCount="indefinite" calcMode="linear" '
                f'keyTimes="0;{a:.3f};{b:.3f};1" keyPoints="0;0;1;1"><mpath href="#l{i}"/></animateMotion>'
                f'<animate attributeName="opacity" dur="{period}s" repeatCount="indefinite" calcMode="discrete" '
                f'keyTimes="0;{a:.3f};{b:.3f}" values="0;1;0"/></circle>'
            )
        for k in range(2):
            a = arrive + k * 0.06
            out.append(
                f'<circle cx="1390" cy="{y}" r="50" fill="none" stroke="{color}" stroke-width="6" opacity="0">'
                f'<animate attributeName="r" dur="{period}s" repeatCount="indefinite" keyTimes="0;{a:.3f};{a + 0.24:.3f};1" '
                f'values="50;50;104;104"/><animate attributeName="opacity" dur="{period}s" repeatCount="indefinite" '
                f'keyTimes="0;{a:.3f};{a + 0.01:.3f};{a + 0.24:.3f};1" values="0;0;.9;0;0"/></circle>'
            )
        out += [
            f'<g transform="translate(1390 {y})"><g fill="{color}">{shape}</g>'
            f'<circle r="{cone}" fill="#1d1147"/><circle r="{cone * 0.42:.1f}" fill="{color}"/></g>',
        ]
    out.append("</g></svg>")
    record("\n".join(out), period)


def record(svg, period, fps=20):
    """Certains navigateurs n'animent pas un SVG placé dans une image : on le filme en WebP."""
    frames = []
    with sync_playwright() as p:
        browser = p.chromium.launch()
        page = browser.new_page(viewport={"width": 1600, "height": 620})
        page.set_content(f'<body style="margin: 0">{svg}')
        page.evaluate("document.querySelector('svg').pauseAnimations()")
        for n in range(round(period * fps)):
            page.evaluate("t => document.querySelector('svg').setCurrentTime(t)", n / fps)
            frames.append(Image.open(io.BytesIO(page.screenshot(omit_background=True))).convert("RGBA"))
        browser.close()
    options = dict(quality=80, method=6)
    frames[round(0.7 * len(frames))].save(IMAGES / "sync-fixe.webp", **options)
    frames[0].save(
        IMAGES / "sync.webp", save_all=True, append_images=frames[1:], duration=1000 // fps, loop=0, **options
    )


if __name__ == "__main__":
    IMAGES.mkdir(parents=True, exist_ok=True)
    button("mac.svg", "Pour macOS", "Version 14.4 ou plus récente", ("#1d1147", "#e0366f", "#ffd23f"), "#fff8ea")
    button("windows.svg", "Pour Windows", "App portable, Windows 10 et 11", ("#0b4f5c", "#39c6b4", "#ffe3b0"), "#fff8ea")
    diagram()
