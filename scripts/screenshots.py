"""Génère les illustrations du README à partir de la vraie interface (après « make ui test-ui »)."""

import shutil
import sys
from pathlib import Path

from PIL import Image
from playwright.sync_api import sync_playwright

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tests"))

from helpers import Mixer, cover_jpeg, saved_settings  # noqa: E402
from test_remote import TOKEN, Link, Server  # noqa: E402

IMAGES = ROOT / "docs/images"
BUILD = ROOT / "build/images"
MUSIC = """
for (let i = 0; i < 150; i++) {
  const level = 0.18 + 0.7 * Math.abs(Math.sin(i * 0.33) * Math.cos(i * 0.071));
  on('tick', { p: [0, 0], pl: [false, false], dk: [level, 0], m: 0.5, sp: { salon: 0.45, cuisine: 0.34 } });
}
"""


def prepare(mixer, cover):
    mixer.play_demo(cover)
    accessories = " -Salon (id=1)\t80%; discharging\n -Cuisine (id=2)\t65%; discharging"
    mixer.receive("bat", {"bt": "", "acc": accessories})
    mixer.receive("keys", {"on": True})
    mixer.js("say('Enceintes synchronisées', '')")
    mixer.js(MUSIC)
    mixer.page.mouse.move(5, 5)
    mixer.page.wait_for_timeout(1300)


def phone_screens(browser, mixer, cover):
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

    for i, name in enumerate(("Lecture", "Enceintes", "Ambiances")):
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
        browser.close()


if __name__ == "__main__":
    main()
