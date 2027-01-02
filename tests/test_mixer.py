import json

from helpers import FAKE_APP, MIXER, TRACK

SAVE_DELAY = 500  # l'interface enregistre 400 ms après le dernier changement


def test_first_launch_waits_then_syncs(open_mixer):
    mixer = open_mixer()
    assert mixer.count("sync") == 0  # la synchro siffle : jamais sans un clic

    mixer.page.click("#start")
    mixer.page.wait_for_timeout(1500)
    assert mixer.message() == "Enceintes synchronisées"
    assert mixer.settings("salon")["delay"] == 162
    assert mixer.settings("cuisine")["delay"] == 0
    # L'enceinte la plus forte est baissée au niveau de l'autre
    assert mixer.settings("salon")["vol"] < mixer.settings("cuisine")["vol"]


def test_saved_settings_are_restored(mixer):
    assert mixer.js("active().length") == 2
    assert mixer.count("sync") == 0
    assert mixer.settings("salon")["delay"] == 150
    assert mixer.js("settings.master") == 62
    assert not mixer.page.locator("#start").is_visible()


def test_exact_value_and_undo(mixer):
    page = mixer.page
    delay = page.get_by_label("Décalage en ms de Salon")
    delay.fill("137")
    delay.press("Enter")
    assert mixer.last("set")["delay"] == 137

    page.wait_for_timeout(SAVE_DELAY)
    page.click("#undo")
    assert mixer.settings("salon")["delay"] == 150
    page.evaluate("document.activeElement.blur()")
    page.keyboard.press("Meta+Shift+z")
    assert mixer.settings("salon")["delay"] == 137


def test_preset_keeps_delays(mixer):
    page = mixer.page
    page.get_by_role("button", name="Enregistrer").click()
    page.keyboard.type("Dimanche")
    page.keyboard.press("Enter")
    mixer.js("speakers.get('salon').s.delay = 10; save()")
    page.wait_for_timeout(SAVE_DELAY)
    page.get_by_role("button", name="Dimanche").click()
    assert mixer.settings("salon")["delay"] == 150


def test_track_and_transport(mixer, cover):
    page = mixer.page
    mixer.play_demo(cover)
    assert page.inner_text(".name") == "Minuit sur la terrasse"
    assert page.locator(".cover img").is_visible()

    page.get_by_role("button", name="Morceau suivant").click()
    assert mixer.last("media")["do"] == "next"
    page.get_by_role("button", name="Pause", exact=True).click()
    assert mixer.last("media")["do"] == "toggle"


def test_cover_search_is_opt_in(mixer):
    mixer.receive("track", {"app": "com.apple.Music", "key": "x", "title": "Titre", "playing": True})
    mixer.receive("art", {"key": "x"})
    assert mixer.last("net")["on"] is False
    mixer.page.get_by_role("button", name="Chercher les pochettes").click()
    assert mixer.last("net")["on"] is True


def test_reconnected_speaker_can_be_realigned(mixer):
    page = mixer.page
    mixer.js("fake.outputs.find(o => o.uid === 'cuisine').on = 0")
    mixer.js("on('outs', { outs: fake.outputs.filter(o => o.uid !== 'cuisine') })")
    assert "déconnectée" in mixer.message()
    mixer.js("on('outs', { outs: fake.outputs })")
    page.wait_for_timeout(300)
    assert "revenue" in mixer.message()

    mixer.js("fake.sync = { bad: -1, lag: [150, 330], level: [1, 1] }")
    page.get_by_role("button", name="Recaler").click()
    page.wait_for_timeout(300)
    assert mixer.settings("salon")["delay"] == 180
    assert mixer.settings("cuisine")["delay"] == 0
    assert mixer.settings("salon")["vol"] == 90  # les volumes ne bougent pas


def test_battery_from_both_reports(mixer):
    bluetooth = {"Salon": {"device_address": "00:00:00:00:00:01", "device_batteryLevelMain": "80%"}}
    report = {
        "bt": json.dumps({"SPBluetoothDataType": [{"device_connected": [bluetooth]}]}),
        "acc": " -InternalBattery-0 (id=1)\t85%; discharging\n -Cuisine (id=2)\t12%; discharging",
    }
    mixer.receive("bat", report)
    levels = mixer.page.locator(".bat:visible").all_inner_texts()
    assert sorted(levels) == ["12 %", "80 %"]
    assert "Batterie faible" in mixer.message()

    mixer.receive("bat", {"bt": "rapport illisible", "acc": ""})
    assert mixer.page.locator(".bat:visible").count() == 0


def test_volume_keys_and_mute(mixer):
    mixer.receive("cmd", {"do": "vol", "v": 25, "i": -1})
    assert mixer.js("settings.master") == 25
    mixer.receive("cmd", {"do": "mute", "v": 1, "i": -1})
    assert mixer.last("set")["gain"] == 0
    mixer.receive("cmd", {"do": "mute", "v": 0, "i": -1})
    assert mixer.last("set")["gain"] > 0


def test_windows_wording(browser):
    """La même interface, dans la fenêtre de l'app Windows."""
    page = browser.new_page(viewport={"width": 1240, "height": 860})
    page.add_init_script(
        FAKE_APP.replace("window.webkit = {", "window.chrome = {")
        .replace("messageHandlers: {\n    app: {", "...{\n    webview: {")
    )
    page.goto(MIXER)
    page.wait_for_timeout(800)
    assert page.evaluate("sent.some(m => m.c === 'ready')")
    texts = page.evaluate("[...document.body.childNodes].map(e => e.textContent) + [...document.querySelectorAll('[title]')].map(e => e.title)")
    assert "Tout le son de l'ordinateur" in texts
    assert "Ctrl + Z" in texts
    visible = page.inner_text("body").replace("MacBook Pro", "")
    assert "Mac" not in visible and "Cmd" not in visible

    # Windows donne le titre de n'importe quelle app, pas seulement d'Apple Music et Spotify
    page.evaluate("settings.decks[0].src = 'chrome.exe'")
    page.evaluate("track => on('track', track)", TRACK | {"app": "chrome.exe"})
    assert page.inner_text(".name") == TRACK["title"]
    page.get_by_role("button", name="Morceau suivant").click()
    assert page.evaluate("sent.at(-1).do ?? sent.at(-2).do") == "next"

    page.evaluate("on('bat', { levels: { salon: 42 } })")
    assert page.locator(".bat:visible").all_inner_texts() == ["42 %"]
    page.evaluate("on('remote', { on: true, url: 'http://192.0.2.1:48618/" + "0" * 32 + "/' })")
    assert page.locator("#qr").get_attribute("src").startswith("data:image/png")
    page.close()


def test_alert_can_be_closed(mixer):
    before = mixer.page.inner_text("#big")
    mixer.receive("error", {"big": "Je ne peux pas lire ce fichier", "small": "Essaie un autre fichier."})
    assert mixer.page.locator("#lcd.bad .sign").is_visible()
    mixer.page.get_by_role("button", name="Fermer le message").click()
    assert mixer.page.inner_text("#big") == before
    assert not mixer.page.locator("#close").is_visible()


def test_note_about_the_windows_mixer(mixer):
    note = mixer.page.locator("#through")
    assert not note.is_visible()
    mixer.receive("duck", {"on": True})
    assert "Le son passe par Patio" in note.inner_text()
    assert note.bounding_box()["y"] < mixer.page.locator("#top").bounding_box()["y"] < 250
    mixer.page.get_by_role("button", name="Compris").click()
    mixer.receive("duck", {"on": True})
    assert not note.is_visible()
