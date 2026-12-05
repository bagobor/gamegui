"""A client for gamegui's DevTools server, on the standard library only.

launch() starts a host (guitest --devtools 0) and connects to it; connect()
attaches to one that runs. Both give a GameGUI, whose methods send the
GameGUI domain's requests (docs/devtools-protocol.md); client.py's
docstring covers targets, errors, messages and screenshot references.

    from gamegui_devtools import launch

    with launch(["build/dbg/guitest", "--headless", "--renderer", "software",
                 "--devtools", "0"]) as app:
        ui = app.ui
        ui.time.lockstep()
        ui.click("path:TestWindow.TestButton")
        ui.expect("path:TestWindow.ButtonStatus").to_have_text("clicked 1 time(s)")
        ui.expect_screenshot("button.png")
"""

from .client import GameGUI, GameGUIError, connect
from .launch import launch

__all__ = ["launch", "connect", "GameGUI", "GameGUIError"]
