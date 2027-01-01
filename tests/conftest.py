import pytest
from playwright.sync_api import sync_playwright

from helpers import Mixer, cover_jpeg, saved_settings


@pytest.fixture(scope="session")
def playwright():
    with sync_playwright() as p:
        yield p


@pytest.fixture(scope="session")
def browser(playwright):
    # WebKit est le moteur qu'utilise l'app sur macOS
    browser = playwright.webkit.launch()
    yield browser
    browser.close()


@pytest.fixture(scope="session")
def cover():
    return cover_jpeg()


@pytest.fixture
def open_mixer(browser):
    mixers = []

    def _open(settings=None):
        page = browser.new_page(viewport={"width": 1240, "height": 860})
        mixers.append(Mixer(page, settings))
        return mixers[-1]

    yield _open
    for mixer in mixers:
        assert mixer.errors == []
        mixer.page.close()


@pytest.fixture
def mixer(open_mixer):
    return open_mixer(saved_settings())
