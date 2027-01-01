import json

SAVE_DELAY = 500  # l'interface enregistre 400 ms après le dernier changement


def test_first_launch_waits_then_syncs(open_mixer):
    mixer = open_mixer()
    assert mixer.count("sync") == 0  # la synchro siffle : jamais sans un clic

    mixer.page.click("#start")
    mixer.page.wait_for_timeout(1500)
    assert mixer.message() == "Enceintes synchronisées"
    assert mixer.settings("emberton")["delay"] == 162
    assert mixer.settings("jbl")["delay"] == 0
    # L'enceinte la plus forte est baissée au niveau de l'autre
    assert mixer.settings("emberton")["vol"] < mixer.settings("jbl")["vol"]


def test_saved_settings_are_restored(mixer):
    assert mixer.js("active().length") == 2
    assert mixer.count("sync") == 0
    assert mixer.settings("emberton")["delay"] == 150
    assert mixer.js("settings.master") == 62
    assert not mixer.page.locator("#start").is_visible()


def test_exact_value_and_undo(mixer):
    page = mixer.page
    delay = page.get_by_label("Décalage en ms de EMBERTON III")
    delay.fill("137")
    delay.press("Enter")
    assert mixer.last("set")["delay"] == 137

    page.wait_for_timeout(SAVE_DELAY)
    page.click("#undo")
    assert mixer.settings("emberton")["delay"] == 150
    page.evaluate("document.activeElement.blur()")
    page.keyboard.press("Meta+Shift+z")
    assert mixer.settings("emberton")["delay"] == 137


def test_preset_keeps_delays(mixer):
    page = mixer.page
    page.get_by_role("button", name="Enregistrer").click()
    page.keyboard.type("Salon")
    page.keyboard.press("Enter")
    mixer.js("speakers.get('emberton').s.delay = 10; save()")
    page.wait_for_timeout(SAVE_DELAY)
    page.get_by_role("button", name="Salon").click()
    assert mixer.settings("emberton")["delay"] == 150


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
    mixer.js("fake.outputs.find(o => o.uid === 'jbl').on = 0")
    mixer.js("on('outs', { outs: fake.outputs.filter(o => o.uid !== 'jbl') })")
    assert "déconnectée" in mixer.message()
    mixer.js("on('outs', { outs: fake.outputs })")
    page.wait_for_timeout(300)
    assert "revenue" in mixer.message()

    mixer.js("fake.sync = { bad: -1, lag: [150, 330], level: [1, 1] }")
    page.get_by_role("button", name="Recaler").click()
    page.wait_for_timeout(300)
    assert mixer.settings("emberton")["delay"] == 180
    assert mixer.settings("jbl")["delay"] == 0
    assert mixer.settings("emberton")["vol"] == 90  # les volumes ne bougent pas


def test_battery_from_both_reports(mixer):
    bluetooth = {"EMBERTON III": {"device_address": "00:00:00:00:00:01", "device_batteryLevelMain": "80%"}}
    report = {
        "bt": json.dumps({"SPBluetoothDataType": [{"device_connected": [bluetooth]}]}),
        "acc": " -InternalBattery-0 (id=1)\t85%; discharging\n -JBL Flip 7 (id=2)\t12%; discharging",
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
