"""Example tests: guitest's control gallery (guitest/test.xml) driven through
DevTools, a port of the first sections of guitest/controls.script.

Run them from the repository root, where guitest finds bin/data:

    GAMEGUI_GUITEST=build/dbg/guitest python3 -m unittest discover -s tests/devtools -v

GAMEGUI_GUITEST names the guitest binary (build/dbg/guitest by default). Each
GalleryTest class launches one headless guitest with the software renderer,
and ExitTest launches its own. The tests run in lockstep: they need no sleeps,
and a screenshot comes out the same each run. Screenshot references live in
references/<platform>/ next to this file.
"""

import os
import re
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, os.pardir, os.pardir, "tools", "devtools"))

from gamegui_devtools import GameGUIError, launch  # noqa: E402

GUITEST = os.environ.get("GAMEGUI_GUITEST", os.path.join("build", "dbg", "guitest"))
REFERENCES = os.path.join(HERE, "references")

BUTTON = "path:TestWindow.TestButton"
BUTTON_STATUS = "path:TestWindow.ButtonStatus"
CHECK = "path:TestWindow.TestCheck"
CHECK2 = "path:TestWindow.TestCheck2"
CHECK_STATUS = "path:TestWindow.CheckStatus"
EDIT = "path:TestWindow.TestEdit"
SLIDER = "path:TestWindow2.TestSlider"
SLIDER_VALUE = "path:TestWindow2.SliderValue"
LIST = "path:TestWindow3.TestList"
LIST_STATUS = "path:TestWindow3.ListStatus"


def start_guitest():
    """A headless guitest serving DevTools, its clock in lockstep."""
    app = launch([GUITEST, "--headless", "--renderer", "software", "--devtools", "0"], references=REFERENCES)
    try:
        app.ui.time.lockstep()
    except BaseException:
        app.close()
        raise
    return app


class GalleryTest(unittest.TestCase):
    """One guitest for the class; a test fails if the GUI logs an error."""

    @classmethod
    def setUpClass(cls):
        cls.app = start_guitest()
        cls.addClassCleanup(cls.app.close)
        cls.ui = cls.app.ui

    def setUp(self):
        # the messages are capped, so an index into them shifts: start empty
        self.ui.messages.clear()

    def tearDown(self):
        self.assertEqual(self.ui.errors(), [])


class ControlsTest(GalleryTest):
    def test_button_counts(self):
        # "not clicked yet", or the count another test left
        status = self.ui.get_property(BUTTON_STATUS, "Text")
        counted = re.fullmatch(r"clicked (\d+) time\(s\)", status)
        self.assertTrue(counted or status == "not clicked yet", status)
        clicks = int(counted.group(1)) if counted else 0
        self.ui.click(BUTTON)
        self.ui.click(BUTTON)
        self.ui.expect(BUTTON_STATUS).to_have_text("clicked %d time(s)" % (clicks + 2))

    def test_checkbox_toggles(self):
        # TestCheck starts unchecked and TestCheck2 checked
        self.ui.click(CHECK, offset=(6, 6))
        self.ui.expect(CHECK_STATUS).to_have_text("checked: both")
        self.ui.click(CHECK, offset=(6, 6))
        self.ui.expect(CHECK_STATUS).to_have_text("checked: second")

    def test_disabled_checkbox_ignores_click(self):
        status = self.ui.get_property(CHECK_STATUS, "Text")
        self.ui.set_property(CHECK2, "Enabled", "false")
        self.addCleanup(self.ui.set_property, CHECK2, "Enabled", "true")
        self.ui.expect(CHECK2).to_be_disabled()
        with self.assertRaises(GameGUIError) as caught:
            self.ui.click(CHECK2, offset=(6, 6))
        self.assertIn("is disabled", caught.exception.message)
        # forced past the check, the click reaches the checkbox, which ignores it
        self.ui.click(CHECK2, offset=(6, 6), force=True)
        self.assertEqual(self.ui.get_property(CHECK_STATUS, "Text"), status)

    def test_edit_box_typing(self):
        text = self.ui.get_property(EDIT, "Text")
        # 200 units in: past the text's end, so the caret goes there
        self.ui.click(EDIT, offset=(200, 12))
        self.ui.type("123")
        self.ui.key("BACK")
        self.ui.expect(EDIT).to_have_text(text + "12")

    def test_slider_drag_updates_label(self):
        # the client has no mouse down and up: a finger drags the thumb,
        # from the slider's middle (it starts at 50%) 44 units right
        self.ui.touch(0, "down", SLIDER)
        self.ui.touch(0, "move", SLIDER, offset=(134, 8))
        self.ui.touch(0, "move", SLIDER, offset=(154, 8))
        self.ui.touch(0, "up", SLIDER, offset=(154, 8))
        # about 70%: the exact figure is not the point
        value = self.ui.get_property(SLIDER_VALUE, "Text")
        self.assertRegex(value, r"^\d+%$")
        self.assertTrue(68 <= int(value[:-1]) <= 74, value)

    def test_list_box_select(self):
        # the third row; the click gives the list the focus, and Home and
        # Return pick the first
        self.ui.click(LIST, offset=(44, 37))
        self.ui.expect(LIST_STATUS).to_have_text("picked Cherry 😍")
        self.ui.key("HOME")
        self.ui.key("RETURN")
        self.ui.expect(LIST_STATUS).to_have_text("picked Apple 😋")

    def test_console_evaluate(self):
        self.assertEqual(self.ui.evaluate("1 + 1"), 2)


class HistoryTest(unittest.TestCase):
    def test_the_layouts_lines_reach_a_client_that_connects(self):
        # guitest makes its DevTools before it loads the layout
        with start_guitest() as app:
            loaded = [m.text for m in app.ui.messages if m.text.endswith(" successfully loaded.")]
            self.assertTrue(any(".xml " in text for text in loaded), loaded)


class ScreenshotTest(GalleryTest):
    """A guitest of its own: no click or hover in another test changes the look."""

    def test_button_screenshot(self):
        self.ui.wait_for_idle()
        self.ui.expect_screenshot("button.png", BUTTON)


class ExitTest(unittest.TestCase):
    def setUp(self):
        self.app = start_guitest()
        self.addCleanup(self.app.close)

    def test_exit_code(self):
        self.assertEqual(self.app.ui.send("GameGUI.exit", code=3), {})
        self.app.close()
        self.assertEqual(self.app.returncode, 3)


if __name__ == "__main__":
    unittest.main()
