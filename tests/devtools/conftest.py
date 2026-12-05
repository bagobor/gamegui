"""A pytest fixture for those who run the example tests with pytest. CI runs
them with unittest, which never loads this file.

    def test_button(ui):
        ui.click("path:TestWindow.TestButton")
        ui.expect("path:TestWindow.ButtonStatus").to_have_text("clicked 1 time(s)")

ui is a GameGUI connected to a guitest of its own, launched as
test_controls.py launches one (GAMEGUI_GUITEST, headless, software
renderer, lockstep) and closed after the test.
"""

import pytest

from test_controls import start_guitest


@pytest.fixture
def ui():
    app = start_guitest()
    try:
        yield app.ui
    finally:
        app.close()
