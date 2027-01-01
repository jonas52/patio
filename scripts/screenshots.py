"""Génère les captures du README à partir de la vraie interface (après « make ui test-ui »)."""

import sys
from pathlib import Path

from PIL import Image
from playwright.sync_api import sync_playwright

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tests"))

from helpers import Mixer, cover_jpeg, saved_settings  # noqa: E402
from test_remote import TOKEN, Link, Server  # noqa: E402

IMAGES = ROOT / "docs/images"
MUSIC = """
for (let i = 0; i < 150; i++) {
  const level = 0.18 + 0.7 * Math.abs(Math.sin(i * 0.33) * Math.cos(i * 0.071));
  on('tick', { p: [0, 0], pl: [false, false], dk: [level, 0], m: 0.5, sp: { emberton: 0.45, jbl: 0.34 } });
}
"""


def prepare(mixer, cover):
    mixer.play_demo(cover)
    accessories = " -EMBERTON III (id=1)\t80%; discharging\n -JBL Flip 7 (id=2)\t65%; discharging"
    mixer.receive("bat", {"bt": "", "acc": accessories})
    mixer.receive("keys", {"on": True})
    mixer.js("say('Enceintes synchronisées', '')")
    mixer.js(MUSIC)
    mixer.page.mouse.move(5, 5)
    mixer.page.wait_for_timeout(1300)


def phone_screens(browser, mixer, cover):
    path = ROOT / "build/cover.jpg"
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

    shots = []
    for name in ("Lecture", "Enceintes", "Ambiances"):
        page.get_by_role("tab", name=name).tap()
        if name == "Enceintes":
            page.locator(".card").first.get_by_role("button", name="Régler").tap()
        page.wait_for_timeout(400)
        shot = ROOT / f"build/{name}.png"
        page.screenshot(path=shot)
        shots.append(Image.open(shot).convert("RGBA"))
    context.close()
    server.stop()

    gap = 48
    width = sum(s.width for s in shots) + gap * (len(shots) - 1)
    sheet = Image.new("RGBA", (width, shots[0].height), (0, 0, 0, 0))
    for i, shot in enumerate(shots):
        sheet.paste(shot, (i * (shot.width + gap), 0))
    sheet.resize((width * 2 // 3, shots[0].height * 2 // 3), Image.LANCZOS).save(IMAGES / "iphone.png", optimize=True)


def main():
    IMAGES.mkdir(parents=True, exist_ok=True)
    cover = cover_jpeg()
    with sync_playwright() as p:
        browser = p.webkit.launch()
        page = browser.new_page(viewport={"width": 1240, "height": 830}, device_scale_factor=2)
        mixer = Mixer(page, saved_settings())
        prepare(mixer, cover)
        page.screenshot(path=IMAGES / "mixer.png")
        phone_screens(browser, mixer, cover)
        browser.close()


if __name__ == "__main__":
    main()
