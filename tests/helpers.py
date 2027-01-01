"""Outils communs aux tests et à la génération des captures d'écran."""

import base64
import io
import json
import math
from pathlib import Path

from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parent.parent
MIXER = (ROOT / "build/ui/mixer.html").as_uri()
FAKE_APP = (ROOT / "tests/fake_app.js").read_text()
TRACK = {
    "app": "com.apple.Music",
    "key": "demo",
    "title": "Minuit sur la terrasse",
    "artist": "Les Exemples",
    "album": "Soleil couchant",
    "dur": 214,
    "pos": 72,
    "playing": True,
}


def waves_cover():
    """Une autre pochette inventée : des vagues au petit matin."""
    image = Image.new("RGB", (600, 600), "#ffe3b0")
    draw = ImageDraw.Draw(image)
    draw.ellipse((190, 90, 410, 310), fill="#ff6b4a")
    for i, color in enumerate(("#39c6b4", "#119da4", "#0c7489", "#13505b", "#082d38")):
        line = [(x, 250 + i * 72 + 30 * math.sin(x / 62 + i * 1.3)) for x in range(0, 601, 4)]
        draw.polygon([(0, 600), *line, (600, 600)], fill=color)
    return to_jpeg(image)


def tiles_cover():
    """Et une troisième : des carreaux de ciment."""
    image = Image.new("RGB", (600, 600), "#2340c9")
    colors = ("#ff5436", "#f7b8d8", "#fff3dc", "#ff5436", "#8fb4ff")
    for i in range(16):
        x, y = i % 4 * 150, i // 4 * 150
        corner = ((x, y), (x + 150, y), (x + 150, y + 150), (x, y + 150))[(i * 7 + i // 4) % 4]
        box = (corner[0] - 150, corner[1] - 150, corner[0] + 150, corner[1] + 150)
        tile = Image.new("RGB", (600, 600), "#2340c9")
        pen = ImageDraw.Draw(tile)
        pen.ellipse(box, fill=colors[i % 5])
        pen.ellipse([v + 75 * s for v, s in zip(box, (1, 1, -1, -1))], fill=colors[(i + 2) % 5])
        image.paste(tile.crop((x, y, x + 150, y + 150)), (x, y))
    return to_jpeg(image)


def to_jpeg(image):
    data = io.BytesIO()
    image.save(data, "JPEG", quality=92)
    return data.getvalue()


def cover_jpeg():
    """Dessine une pochette inventée."""
    size = 600
    colors = ["#1d1147", "#e0366f", "#ff9447", "#ffd23f", "#6a1b7a"]
    image = Image.new("RGB", (size, size), colors[0])
    draw = ImageDraw.Draw(image)
    for i in range(9):
        r, x, y = 520 - i * 56, 300 + i * 16, 420
        draw.ellipse((x - r, y - r, x + r, y + r), fill=colors[i % len(colors)])
    return to_jpeg(image)


def data_url(jpeg):
    return "data:image/jpeg;base64," + base64.b64encode(jpeg).decode()


def speaker(**values):
    base = dict(vol=50, delay=0, low=0, mid=0, high=0, ch=0, hidden=False, on=True)
    return base | values


def saved_settings():
    """Réglages d'une personne qui utilise déjà l'app."""
    off = speaker(hidden=True, on=False)
    return {
        "master": 62,
        "sp": {
            "salon": speaker(vol=90, delay=150, auto=150, low=3),
            "cuisine": speaker(vol=85, auto=0, high=2),
            "mac": off,
            "virtuel": off,
        },
        "presets": {"Terrasse": {"master": 50, "sp": {"salon": {"vol": 70, "delay": 150}}}},
        "decks": [{"vol": 85, "src": "com.apple.Music"}],
    }


class Mixer:
    """La table de mixage ouverte dans un navigateur, reliée à une fausse app."""

    def __init__(self, page, settings=None):
        self.page = page
        self.errors = []
        page.on("pageerror", lambda e: self.errors.append(str(e)))
        script = FAKE_APP
        if settings:
            script += f"\nfake.state = {json.dumps(json.dumps(settings))};"
        page.add_init_script(script)
        page.goto(MIXER)
        page.wait_for_timeout(1300)

    def js(self, code, arg=None):
        return self.page.evaluate(code, arg)

    def receive(self, name, message):
        """Simule un message envoyé par l'app à l'interface."""
        self.js("([name, message]) => on(name, message)", [name, message])

    def last(self, command):
        return self.js("c => sent.filter(m => m.c === c).at(-1) ?? null", command)

    def count(self, command):
        return self.js("c => sent.filter(m => m.c === c).length", command)

    def settings(self, uid):
        return self.js("uid => settings.sp[uid]", uid)

    def message(self):
        return self.page.inner_text("#big")

    def play_demo(self, cover):
        self.receive("track", TRACK)
        self.receive("art", {"key": TRACK["key"], "url": data_url(cover)})
        self.page.wait_for_timeout(300)
