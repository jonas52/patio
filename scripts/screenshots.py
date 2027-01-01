"""Génère les illustrations du README à partir de la vraie interface (après « make ui test-ui »)."""

import math
import shutil
import sys
from pathlib import Path

from PIL import Image
from playwright.sync_api import sync_playwright

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tests"))

from helpers import TRACK, Mixer, cover_jpeg, data_url, saved_settings, tiles_cover, waves_cover  # noqa: E402
from test_remote import TOKEN, Link, Server  # noqa: E402

IMAGES = ROOT / "docs/images"
BUILD = ROOT / "build/images"
MUSIC = """
for (let i = 0; i < 150; i++) {
  const level = 0.18 + 0.7 * Math.abs(Math.sin(i * 0.33) * Math.cos(i * 0.071));
  on('tick', { p: [0, 0], pl: [false, false], dk: [level, 0], m: 0.5, sp: { salon: 0.45, cuisine: 0.34 } });
}
"""

# L'image animée enchaîne trois morceaux inventés, et sa dernière image rejoint la première
FPS, SECONDS, FADE = 12, 2.5, 4
TRACKS = (
    ("Minuit sur la terrasse", "Les Exemples", "Soleil couchant", cover_jpeg),
    ("Premier café", "Trio Brouillon", "Marée basse", waves_cover),
    ("Carreaux de ciment", "Nora Modèle", "Patio intérieur", tiles_cover),
)
RINGS = (
    ("#1d1147", "#6a1b7a", "#e0366f", "#ff9447", "#ffd23f"),
    ("#082d38", "#0b4f5c", "#0c7f8a", "#39c6b4", "#ff6b4a"),
    ("#14257a", "#2340c9", "#d8432b", "#f7b8d8", "#fff3dc"),
)


def prepare(mixer, cover):
    mixer.play_demo(cover)
    accessories = " -Salon (id=1)\t80%; discharging\n -Cuisine (id=2)\t65%; discharging"
    mixer.receive("bat", {"bt": "", "acc": accessories})
    mixer.receive("keys", {"on": True})
    mixer.js("say('Enceintes synchronisées', '')")
    mixer.js(MUSIC)
    mixer.page.mouse.move(5, 5)
    mixer.page.wait_for_timeout(1300)


def change_track(mixer, i):
    title, artist, album, cover = TRACKS[i]
    track = TRACK | {"key": f"demo{i}", "title": title, "artist": artist, "album": album, "pos": 72 + i * 31}
    mixer.receive("track", track)
    mixer.receive("art", {"key": track["key"], "url": data_url(cover())})
    mixer.js(MUSIC)
    mixer.page.wait_for_timeout(1800)
    return cover()


def level(t, phase=0):
    """Un battement par demi-seconde."""
    beat = (t * 2) % 1
    return math.exp(-3.2 * beat) * (0.85 + 0.15 * math.sin(t * 9 + phase))


def film(browser, mixer):
    """Filme la table image par image, puis l'assemble en WebP animé."""
    shutil.copy(ROOT / "scripts/readme.html", BUILD)
    stage = browser.new_page(viewport={"width": 1600, "height": 1100}, device_scale_factor=0.75)
    frames = []
    for i, colors in enumerate(RINGS):
        cover = change_track(mixer, i)
        phone_screens(browser, mixer, cover, screens=1)
        mixer.js("document.getAnimations().forEach(a => a.pause())")
        stage.goto((BUILD / "readme.html").as_uri())
        for name, color in zip(("--sky", "--r1", "--r2", "--r3", "--r4"), colors):
            stage.evaluate("([n, c]) => hero.style.setProperty(n, c)", [name, color])
        stage.evaluate("i => { heroPhone.src = `phone-0.png?${i}`; return heroPhone.decode(); }", i)
        clip = []
        for n in range(round(FPS * SECONDS)):
            t = n / FPS
            loud = level(t)
            speakers = {"salon": 0.12 + 0.75 * loud, "cuisine": 0.1 + 0.6 * level(t, 2)}
            mixer.receive("tick", {"p": [0, 0], "pl": [False, False], "dk": [0.2 + 0.7 * loud, 0], "m": 0.5, "sp": speakers})
            mixer.js("t => document.getAnimations().forEach(a => (a.currentTime = t * 1000))", t)
            mixer.page.wait_for_timeout(70)
            mixer.page.screenshot(path=BUILD / "live.png")
            stage.evaluate(
                """async ([src, beat]) => {
                    heroMixer.src = src;
                    await heroMixer.decode();
                    hero.style.setProperty('--beat', beat);
                }""",
                [f"live.png?{i}-{n}", 1 + 0.03 * loud],
            )
            path = BUILD / "frame.png"
            stage.locator("#hero").screenshot(path=path)
            clip.append(Image.open(path).convert("RGB"))
        frames.append(clip)
    stage.close()

    movie = []
    for i, clip in enumerate(frames):
        following = frames[(i + 1) % len(frames)][0]
        movie += clip
        movie += [Image.blend(clip[-1], following, (k + 1) / (FADE + 1)) for k in range(FADE)]
    movie[0].save(
        IMAGES / "hero.webp", save_all=True, append_images=movie[1:], duration=1000 // FPS, loop=0, quality=72, method=6
    )


def phone_screens(browser, mixer, cover, screens=3):
    path = BUILD / "cover.jpg"
    path.write_bytes(cover)
    server = Server(path)
    link = Link(mixer, server)
    link.run()
    context = browser.new_context(
        viewport={"width": 393, "height": 790}, device_scale_factor=2, has_touch=True, is_mobile=True
    )
    page = context.new_page()
    page.goto(f"http://127.0.0.1:{server.port}/{TOKEN}/")
    page.wait_for_timeout(1200)

    for i, name in enumerate(("Lecture", "Enceintes", "Ambiances")[:screens]):
        page.get_by_role("tab", name=name).tap()
        if name == "Enceintes":
            page.locator(".card").first.get_by_role("button", name="Régler").tap()
        page.wait_for_timeout(400)
        page.screenshot(path=BUILD / f"phone-{i}.png")
    context.close()
    server.stop()


def crop(page, selector, name, margin):
    box = page.locator(selector).bounding_box()
    clip = {
        "x": box["x"] - margin,
        "y": box["y"] - margin,
        "width": box["width"] + 2 * margin,
        "height": box["height"] + 2 * margin,
    }
    page.screenshot(path=BUILD / name, clip=clip)


def compose(browser):
    """Place les captures brutes dans les illustrations de scripts/readme.html."""
    shutil.copy(ROOT / "scripts/readme.html", BUILD)
    page = browser.new_page(viewport={"width": 1600, "height": 1200})
    page.goto((BUILD / "readme.html").as_uri())
    page.wait_for_timeout(500)
    IMAGES.mkdir(parents=True, exist_ok=True)
    for name in ("hero", "speakers", "music", "remote"):
        raw = BUILD / f"{name}-raw.png"
        page.locator(f"#{name}").screenshot(path=raw)
        Image.open(raw).convert("RGB").save(IMAGES / f"{name}.jpg", quality=90, optimize=True)


def main():
    BUILD.mkdir(parents=True, exist_ok=True)
    cover = cover_jpeg()
    with sync_playwright() as p:
        browser = p.webkit.launch()
        page = browser.new_page(viewport={"width": 1240, "height": 830}, device_scale_factor=2)
        mixer = Mixer(page, saved_settings())
        prepare(mixer, cover)
        page.screenshot(path=BUILD / "mixer.png")
        crop(page, "#list", "speakers.png", 12)
        crop(page, ".deck", "music.png", 14)
        phone_screens(browser, mixer, cover)
        compose(browser)
        film(browser, mixer)
        browser.close()


if __name__ == "__main__":
    main()
