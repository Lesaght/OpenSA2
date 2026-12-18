"""Use synthetic files to exercise the personal iOS archive boundary."""
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch
from zipfile import ZipFile

from ios.pack import pack
from ios.package_runtime import package


class PersonalIPA(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.runtime = self.root / "runtime.ipa"
        self.output = self.root / "personal.ipa"
        self.prefix = "Payload/OpenSA2.app/"
        with ZipFile(self.runtime, "w") as archive:
            for name in ("OpenSA2", "Game/UserConfig.cfg", "Game/Keyboard.cfg"):
                archive.writestr(self.prefix + name, b"runtime")
        self.game = self.root / "input"
        for name in ("sonic2app.exe", "resource/gd_PC/content", "resource/gd_PC/SAVEDATA/save",
                     "resource/.hidden", "resource/Shader/win32/obj.pak"):
            path = self.game / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(b"synthetic")

    @patch("ios.pack.version", return_value="1.22.0")
    def test_only_game_files_are_added(self, _):
        def fake_translate(command, check):
            self.assertTrue(check)
            (Path(command[-1]) / "game.ops").write_bytes(b"synthetic ops")

        with patch("ios.pack.subprocess.run", side_effect=fake_translate):
            pack(self.runtime, self.game, self.output)
        with ZipFile(self.runtime) as original, ZipFile(self.output) as result:
            self.assertEqual(set(result.namelist()) - set(original.namelist()), {
                self.prefix + "Game/" + name for name in (
                    "sonic2app.exe", "game.ops", "resource/gd_PC/content", "resource/Shader/win32/obj.pak")
            })
        with self.assertRaises(SystemExit):
            pack(self.runtime, self.game, self.output)
        with self.assertRaises(SystemExit):
            pack(self.output, self.game, self.root / "duplicate.ipa")

    def test_private_artifacts_block_public_package(self):
        app = self.root / "OpenSA2.app"
        app.mkdir()
        for name in ("game.ops", "sonic2app.exe", "embedded.mobileprovision"):
            with self.subTest(name=name):
                private = app / name
                private.write_bytes(b"private")
                with self.assertRaisesRegex(ValueError, name):
                    package(app, self.output)
                private.unlink()
        self.assertFalse(self.output.exists())
