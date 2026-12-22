"""Check changed-header routing without invoking clang-tidy."""

import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

import clang_tidy_changed as tidy


class ChangedHeaders(unittest.TestCase):
    def test_generated_unit_outside_checkout(self):
        with tempfile.TemporaryDirectory() as tmp:
            build = Path(tmp).resolve()
            unit = build / "tests/header_check/guilib/src/align.cpp"
            unit.parent.mkdir(parents=True)
            unit.write_text("#include <guilib/src/align.h>\n", encoding="utf-8")
            database = [{"directory": str(build), "file": str(unit)}]
            (build / "compile_commands.json").write_text(json.dumps(database), encoding="utf-8")
            header = "src/guilib/src/align.h"
            args = ["clang_tidy_changed.py", "--base", "HEAD", "-p", str(build), "--clang-tidy", sys.executable]
            root = str(Path(__file__).resolve().parents[2])
            self.addCleanup(os.chdir, os.getcwd())
            success = subprocess.CompletedProcess([], 0, "", "")
            with patch.object(sys, "argv", args), patch.object(sys, "platform", "linux"), \
                    patch.object(tidy, "git", return_value=root), \
                    patch.object(tidy, "changed_lines", return_value={header: [[3, 4]]}), \
                    patch.object(subprocess, "run", return_value=success) as run:
                self.assertEqual(tidy.main(), 0)
            run.assert_called_once()
            command = run.call_args.args[0]
            self.assertEqual(Path(command[-1]), unit)
            self.assertIn("--config-file=" + str(Path(root) / ".clang-tidy"), command)
            line_filter = next(arg.split("=", 1)[1] for arg in command if arg.startswith("--line-filter="))
            self.assertEqual(json.loads(line_filter), [{"name": header, "lines": [[3, 4]]}])


if __name__ == "__main__":
    unittest.main()
