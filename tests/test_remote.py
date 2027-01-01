import http.client
import subprocess
import threading
import time

import pytest

from helpers import ROOT, TRACK

TOKEN = "0123456789abcdef0123456789abcdef"


class Server:
    """Le vrai serveur de la télécommande, lancé hors de l'app."""

    def __init__(self, cover_path):
        args = [ROOT / "build/remote_server", ROOT / "build/ui/remote.html", cover_path, ROOT / "assets/phone.png"]
        self.process = subprocess.Popen(args, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
        self.port = int(self.process.stdout.readline().split()[1])
        self.commands = []
        threading.Thread(target=self._read, daemon=True).start()

    def _read(self):
        for line in self.process.stdout:
            if line.startswith("CMD"):
                _, what, value, index = line.split()
                self.commands.append({"do": what, "v": float(value), "i": int(index)})

    def order(self, text):
        self.process.stdin.write(text + "\n")
        self.process.stdin.flush()

    def request(self, method, path):
        connection = http.client.HTTPConnection("127.0.0.1", self.port, timeout=8)
        connection.request(method, path)
        response = connection.getresponse()
        return response.status, response.read()

    def status(self, method, path):
        return self.request(method, path)[0]

    def stop(self):
        self.process.stdin.close()
        assert self.process.wait(8) == 0


@pytest.fixture
def server(tmp_path, cover):
    path = tmp_path / "cover.jpg"
    path.write_bytes(cover)
    server = Server(path)
    yield server
    server.stop()


class Link:
    """Relie la table de mixage au serveur, comme le fait l'app."""

    def __init__(self, mixer, server):
        self.mixer, self.server, self.done, self.state = mixer, server, 0, None

    def run(self, rounds=6):
        for _ in range(rounds):
            for command in self.server.commands[self.done :]:
                self.mixer.receive("cmd", command)
                self.done += 1
            self.mixer.page.wait_for_timeout(60)
            state = self.mixer.last("state")["json"]
            if state != self.state:
                self.state = state
                self.server.order("state " + state)
            self.mixer.page.wait_for_timeout(120)


@pytest.fixture(params=["webkit", "chromium"], ids=["iphone", "android"])
def phone(request, playwright, mixer, server, cover):
    mixer.play_demo(cover)
    link = Link(mixer, server)
    link.run()
    browser = getattr(playwright, request.param).launch()
    context = browser.new_context(
        viewport={"width": 393, "height": 780}, device_scale_factor=2, has_touch=True, is_mobile=True
    )
    page = context.new_page()
    page.goto(f"http://127.0.0.1:{server.port}/{TOKEN}/")
    page.wait_for_timeout(1200)
    page.sync = link.run
    yield page
    browser.close()


@pytest.mark.parametrize(
    "method, path",
    [
        ("GET", "/"),
        ("GET", "/state"),
        ("GET", f"/{TOKEN[:-1]}0/state"),
        ("GET", f"/{TOKEN}"),
        ("GET", f"/{TOKEN}/../../etc/passwd"),
        ("POST", "/" + "0" * 32 + "/cmd?do=next&v=0&i=-1"),
        ("GET", f"/{TOKEN}/cmd?do=next&v=0&i=-1"),
    ],
)
def test_refuses_access(server, method, path):
    assert server.status(method, path) == 404
    assert server.commands == []


@pytest.mark.parametrize(
    "query",
    [
        "",
        "do=quit&v=0&i=-1",
        "do=vol&v=101&i=-1",
        "do=vol&v=5&i=3",
        "do=sp&v=5&i=-1",
        "do=delay&v=1001&i=0",
        "do=low&v=-25&i=0",
        "do=" + "a" * 300,
    ],
)
def test_refuses_invalid_commands(server, query):
    assert server.status("POST", f"/{TOKEN}/cmd?{query}") == 400
    assert server.commands == []


def test_new_token_revokes_old_link(server):
    assert server.status("GET", f"/{TOKEN}/state") == 200
    server.order("token " + "f" * 32)
    time.sleep(0.2)
    assert server.status("GET", f"/{TOKEN}/state") == 404


def test_restart(server):
    server.order("restart")
    time.sleep(0.8)
    assert server.status("GET", f"/{TOKEN}/") == 200


def test_phone_controls_the_mixer(phone, mixer):
    assert phone.inner_text("#t") == TRACK["title"]

    phone.get_by_role("button", name="Suivant").tap()
    phone.sync()
    assert mixer.last("media")["do"] == "next"

    phone.get_by_label("Volume général").last.fill("30")
    phone.sync()
    assert mixer.js("settings.master") == 30

    phone.get_by_role("tab", name="Enceintes").tap()
    card = phone.locator(".card").first
    card.get_by_role("button", name="Régler").tap()
    card.get_by_label("Graves de").fill("-9")
    card.get_by_label("Décalage de").fill("140")
    phone.sync()
    card.get_by_role("button", name="Un ms de plus").tap()
    card.get_by_role("button", name="Gauche").tap()
    phone.sync()
    salon = mixer.settings("salon")
    assert (salon["low"], salon["delay"], salon["ch"]) == (-4.5, 141, 1)

    phone.get_by_role("tab", name="Ambiances").tap()
    phone.get_by_role("button", name="Terrasse").tap()
    phone.sync()
    assert mixer.settings("salon")["vol"] == 70


def test_speaker_name_is_never_html(phone, mixer):
    mixer.js("speakers.get('cuisine').d.name = '<img src=x onerror=alert(1)>'; push()")
    phone.sync()
    phone.wait_for_timeout(1300)
    phone.get_by_role("tab", name="Enceintes").tap()
    assert "<img" in phone.inner_text("#sp")
    assert phone.locator("#sp img").count() == 0
