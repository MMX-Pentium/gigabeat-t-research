"""Device-free integration tests. Every send invocation forces --dry-run."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest


EXE = Path(os.environ.get("MTP_SEND_EXE", Path(__file__).parent / "dist" / "mtp-send.exe")).resolve()
FORMAT_SUFFIX = "-AE6C-4804-98BA-C57B46965FE7}"


class CliTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if not EXE.is_file():
            raise RuntimeError(f"Build mtp-send.exe first: {EXE}")

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix="mtp-cli-tests-")
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.payload = bytes(range(256)) * 300 + b"\x00\xff\r\n"
        self.file = self.root / "日本語 binary sample.bin"
        self.file.write_bytes(self.payload)
        self.options = ["--device", "nonexistent-test-device", "--parent", "nonexistent-test-parent", "--file", str(self.file)]

    def invoke(self, args, json_output=None):
        # Do not introduce device enumeration or actual sends in this test suite.
        if args and args[0] in ("send", "send-cescript"):
            self.assertIn("--dry-run", args)
        elif args and args[0] == "download":
            # Only invoke cases rejected by local validation, before COM/device access.
            values = dict(zip(args[1::2], args[2::2]))
            required_missing = any(not values.get(key) for key in ("--device", "--object", "--output"))
            output = values.get("--output")
            output_exists = output is not None and (self.root / output).exists()
            log_collision = output is not None and values.get("--log") is not None and os.path.normcase(values["--log"]) == os.path.normcase(output)
            self.assertTrue(required_missing or output_exists or log_collision, "Download must fail before device access")
        elif args and args[0] in ("scan", "tree"):
            # Only the dry-run planning path, which must not open a device session.
            self.assertIn("--dry-run", args)
        else:
            self.assertIn(args, ([], ["help"], ["--help"], ["-h"], ["unknown"], ["help", "--dry-run"]))
        if json_output is None:
            json_output = args not in ([], ["help"], ["--help"], ["-h"])
        if json_output:
            args = [*args, "--json"]
        return subprocess.run([str(EXE), *args], cwd=self.root, capture_output=True, encoding="utf-8", errors="strict", timeout=20)

    def send(self, extra=(), options=None):
        return self.invoke(["send", "--dry-run", *(self.options if options is None else options), *extra])

    def events(self, result):
        self.assertEqual(result.stderr, "")
        return [json.loads(line) for line in result.stdout.splitlines()]

    def plan(self, result):
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        events = self.events(result)
        self.assertEqual(len(events), 1)
        self.assertEqual(events[0]["event"], "plan")
        self.assertIs(events[0]["dry_run"], True)
        return events[0]

    def error(self, result, message=None, code=2):
        self.assertEqual(result.returncode, code, result.stdout + result.stderr)
        events = self.events(result)
        self.assertEqual(len(events), 1)
        self.assertEqual(events[0]["event"], "error")
        if message:
            self.assertIn(message, events[0]["message"])
        if code == 2:
            self.assertEqual(events[0]["hresult"], "0x80070057")
        return events[0]

    def test_help_aliases(self):
        for args in ([], ["help"], ["--help"], ["-h"]):
            with self.subTest(args=args):
                result = self.invoke(args)
                self.assertEqual(result.returncode, 0)
                self.assertIn("dry-run", result.stdout)

    def test_binary_hash_and_utf8_filename(self):
        plan = self.plan(self.send())
        self.assertEqual(plan["size"], len(self.payload))
        self.assertEqual(plan["sha256"], hashlib.sha256(self.payload).hexdigest())
        self.assertEqual(plan["name"], self.file.name)
        self.assertEqual(Path(plan["file"]), self.file)
        self.assertEqual(plan["device_selector"], "nonexistent-test-device")
        self.assertEqual(plan["parent"], "nonexistent-test-parent")
        self.assertIs(plan["verify"], False)
        self.assertEqual(plan["format"].upper(), "{30000000" + FORMAT_SUFFIX)

    def test_empty_file(self):
        empty = self.root / "empty.bin"
        empty.write_bytes(b"")
        options = self.options[:-1] + [str(empty)]
        plan = self.plan(self.send(options=options))
        self.assertEqual(plan["size"], 0)
        self.assertEqual(plan["sha256"], hashlib.sha256(b"").hexdigest())

    def test_relative_file(self):
        plan = self.plan(self.send(options=self.options[:-1] + [self.file.name]))
        self.assertEqual(Path(plan["file"]), self.file)

    def test_format_aliases_and_numeric_boundaries(self):
        cases = {"generic": 0x3000, "unspecified": 0x3000, "firmware": 0xB802,
                 "47106": 0xB802, "0xB802": 0xB802, "0XB802": 0xB802,
                 "0": 0, "65535": 0xFFFF, "0xffff": 0xFFFF}
        for value, code in cases.items():
            with self.subTest(format=value):
                plan = self.plan(self.send(["--format", value]))
                self.assertEqual(plan["format"].upper(), "{" + f"{code << 16:08X}" + FORMAT_SUFFIX)

    def test_custom_guid_and_verify_dry_run(self):
        guid = "{12345678-1234-5678-9abc-def012345678}"
        plan = self.plan(self.send(["--format", guid, "--verify"]))
        self.assertEqual(plan["format"].lower(), guid)
        self.assertIs(plan["verify"], True)

    def test_invalid_formats(self):
        for value in ("-1", "+1", "65536", "0x10000", "999999999999999999999999", "0x", "12junk", "firmwares", "{invalid-guid}"):
            with self.subTest(format=value):
                result = self.send(["--format", value])
                events = self.events(result)
                self.assertNotEqual(result.returncode, 0)
                self.assertEqual([e["event"] for e in events], ["error"])

    def test_destination_name_boundaries(self):
        for name in ("probe.txt", "日本語 空白.txt", "a" * 254, "😀" * 127):
            with self.subTest(name=name[:30]):
                self.assertEqual(self.plan(self.send(["--name", name]))["name"], name)
        for name in (".", "..", "a" * 255, "😀" * 128, "sub/file", "sub\\file", "C:probe", "a*b", "a?b", 'a"b', "a<b", "a>b", "a|b", "a\nb", "a\tb"):
            with self.subTest(name=name[:30]):
                self.error(self.send(["--name", name]), "Filename")

    def test_json_escaping_arbitrary_identifiers(self):
        selector = 'device\\name"日本語\t\n'
        parent = 'parent\\"\r\n\t\x01'
        plan = self.plan(self.send(options=["--device", selector, "--parent", parent, "--file", str(self.file)]))
        self.assertEqual(plan["device_selector"], selector)
        self.assertEqual(plan["parent"], parent)

    def test_trailing_dot_space_and_dos_names(self):
        for name in ("probe.", "probe ", "CON", "con.txt", "PRN.bin", "aux", "NUL", "COM1.bin", "com9", "LPT1", "lpt9.txt"):
            with self.subTest(name=name):
                self.error(self.send(["--name", name]))
        for name in ("CONSOLE.txt", "COM0.txt", "COM10.txt", "LPT0", "LPT10", "my.con", ".hidden"):
            with self.subTest(name=name):
                self.assertEqual(self.plan(self.send(["--name", name]))["name"], name)

    def test_log_must_not_modify_input_file(self):
        for log in (str(self.file), self.file.name):
            with self.subTest(log=log):
                self.error(self.send(["--log", log]), "Log file must not be the input file")
                self.assertEqual(self.file.read_bytes(), self.payload)

    def test_log_must_not_modify_input_through_hard_link(self):
        log = self.root / "input-hardlink.log"
        try:
            os.link(self.file, log)
        except OSError as exc:
            self.skipTest(f"Hard links unavailable on temporary volume: {exc}")
        self.error(self.send(["--log", str(log)]), "Log file must not be the input file")
        self.assertEqual(self.file.read_bytes(), self.payload)
        self.assertEqual(log.read_bytes(), self.payload)

    def test_required_options(self):
        for key in ("--file", "--device", "--parent"):
            options = list(self.options)
            index = options.index(key)
            del options[index:index + 2]
            with self.subTest(key=key):
                self.error(self.send(options=options), "Required option: " + key)

    def test_missing_option_values(self):
        for key in ("--file", "--device", "--parent", "--name", "--format", "--log"):
            for suffix in ([key], [key, ""], [key, "--verify"]):
                with self.subTest(suffix=suffix):
                    self.error(self.send(options=suffix), "Missing option value: " + key)

    def test_duplicate_and_unknown_options(self):
        for extra in (["--dry-run"], ["--verify", "--verify"], ["--json"], ["--file", str(self.file)], ["--device", "0"], ["--parent", "DEVICE"]):
            with self.subTest(extra=extra):
                self.error(self.send(extra), "Duplicate option")
        self.error(self.send(["--unknown"]), "Unknown option")
        self.error(self.invoke(["unknown"]), "Unknown command")
        self.error(self.invoke(["help", "--dry-run"]), "Unknown option")

    def test_missing_or_directory_input(self):
        for path in (self.root / "missing.bin", self.root):
            with self.subTest(path=path):
                self.error(self.send(options=self.options[:-1] + [str(path)]), "Open local file", code=1)

    def test_log_utf8_matches_stdout_and_appends(self):
        log = self.root / "日本語 log.jsonl"
        first = self.send(["--log", str(log)])
        second = self.send(["--log", str(log), "--name", "second.txt"])
        self.plan(first)
        self.plan(second)
        self.assertEqual(log.read_bytes(), (first.stdout + second.stdout).encode("utf-8"))

    def test_errors_written_to_log(self):
        log = self.root / "error.jsonl"
        result = self.send(["--log", str(log), "--name", "../bad"])
        self.error(result, "Filename")
        self.assertEqual(log.read_bytes(), result.stdout.encode("utf-8"))

    def test_unwritable_log_path(self):
        result = self.send(["--log", str(self.root / "missing-folder" / "log.jsonl")])
        self.error(result, "Cannot open log file", code=1)

    def test_default_human_dry_plan_and_json_log(self):
        log = self.root / "human-output.jsonl"
        result = self.invoke(["send", "--dry-run", *self.options, "--log", str(log)], json_output=False)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("送信予定（ドライラン・端末に接続しません）", result.stdout)
        self.assertIn(self.file.name, result.stdout)
        self.assertIn(hashlib.sha256(self.payload).hexdigest(), result.stdout)
        self.assertRegex(result.stdout, r"[ぁ-んァ-ヶ一-龠]")
        with self.assertRaises(json.JSONDecodeError):
            json.loads(result.stdout)
        records = [json.loads(line) for line in log.read_text(encoding="utf-8").splitlines()]
        self.assertEqual([record["event"] for record in records], ["plan"])
        self.assertIs(records[0]["dry_run"], True)

    def test_default_human_error(self):
        result = self.invoke(["send", "--dry-run", *self.options, "--name", "../bad"], json_output=False)
        self.assertEqual(result.returncode, 2)
        self.assertRegex(result.stdout + result.stderr, r"[ぁ-んァ-ヶ一-龠]")
        with self.assertRaises(json.JSONDecodeError):
            json.loads(result.stdout)

    def test_download_missing_required_options(self):
        options = ["--device", "nonexistent-test-device", "--object", "nonexistent-object", "--output", str(self.root / "download.bin")]
        for key in ("--device", "--object", "--output"):
            remaining = list(options)
            index = remaining.index(key)
            del remaining[index:index + 2]
            with self.subTest(key=key):
                self.error(self.invoke(["download", *remaining]), "Required option: " + key)
        self.assertFalse((self.root / "download.bin").exists())

    def test_download_preserves_existing_destination(self):
        result = self.invoke(["download", "--device", "nonexistent-test-device", "--object", "nonexistent-object", "--output", str(self.file)])
        self.error(result, "Download output already exists; choose a new filename", code=1)
        self.assertEqual(self.file.read_bytes(), self.payload)

    def test_download_rejects_log_output_collision(self):
        output = self.root / "download-collision.bin"
        for log in (output, output.with_name(output.name.upper())):
            with self.subTest(log=log):
                result = self.invoke(["download", "--device", "nonexistent-test-device", "--object", "nonexistent-object", "--output", str(output), "--log", str(log)])
                self.error(result, "Log file must not be the download output")
        self.assertFalse(output.exists())

    def cescript_options(self):
        script = self.root / "script sample.txt"
        script.write_bytes(b"inert dry-run test input\r\n")
        return ["--device", "nonexistent-test-device", "--parent", "nonexistent-test-parent", "--exe", str(self.file), "--script", str(script)]

    def test_cescript_dry_run_order_format_and_finalize(self):
        options = self.cescript_options()
        result = self.invoke(["send-cescript", "--dry-run", *options, "--verify"])
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        records = self.events(result)
        self.assertEqual([record["event"] for record in records], ["plan", "plan", "firmware_finalize_plan"])
        for record, name, file in zip(records[:2], ("CodexProbe.exe", "CEScript"), (self.file, Path(options[-1]))):
            self.assertEqual(record["name"], name)
            self.assertEqual(record["format"].upper(), "{B8020000" + FORMAT_SUFFIX)
            self.assertIs(record["dry_run"], True)
            self.assertIs(record["verify"], True)
            self.assertEqual(record["size"], file.stat().st_size)
            self.assertEqual(record["sha256"], hashlib.sha256(file.read_bytes()).hexdigest())
        self.assertEqual(records[-1]["opcode"], 0x9204)
        self.assertIs(records[-1]["dry_run"], True)
        self.assertIs(records[-1]["may_reboot_device"], True)

    def test_cescript_missing_local_file(self):
        for key in ("--exe", "--script"):
            options = self.cescript_options()
            options[options.index(key) + 1] = str(self.root / "missing-input.bin")
            with self.subTest(key=key):
                self.error(self.invoke(["send-cescript", "--dry-run", *options]), "Open local file", code=1)

    def test_cescript_log_input_collision_preserves_both_inputs(self):
        options = self.cescript_options()
        script = Path(options[-1])
        original_script = script.read_bytes()
        for log in (self.file, script):
            with self.subTest(log=log):
                self.error(self.invoke(["send-cescript", "--dry-run", *options, "--log", str(log)]), "Log file must not be the input file")
                self.assertEqual(self.file.read_bytes(), self.payload)
                self.assertEqual(script.read_bytes(), original_script)

    def test_cescript_required_options(self):
        for key in ("--device", "--parent", "--exe", "--script"):
            options = self.cescript_options()
            index = options.index(key)
            del options[index:index + 2]
            with self.subTest(key=key):
                self.error(self.invoke(["send-cescript", "--dry-run", *options]), "Required option: " + key)

    def test_scan_plan_ranges(self):
        cases = [
            (["--from", "0x80000D0", "--to", "0x80000E0"], 0x80000D0, 0x80000E0),
            (["--from", "0xB000000"], 0xB000000, 0xB000000),
            (["--prefix", "0xB000000", "--count", "16"], 0xB000000, 0xB00000F),
        ]
        for options, low, high in cases:
            with self.subTest(options=options):
                result = self.invoke(["scan", "--dry-run", "--device", "nonexistent-test-device", *options])
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                records = self.events(result)
                self.assertEqual(len(records), 1)
                self.assertEqual(records[0]["event"], "plan")
                self.assertIs(records[0]["dry_run"], True)
                self.assertEqual(records[0]["from"], low)
                self.assertEqual(records[0]["to"], high)

    def test_scan_rejects_bad_ranges(self):
        self.error(self.invoke(["scan", "--dry-run", "--device", "d", "--from", "0x10", "--to", "0x5"]), "Handle range")
        self.error(self.invoke(["scan", "--dry-run", "--device", "d", "--prefix", "0xFFFFFFF0", "--count", "0x100"]), "Handle range")
        self.error(self.invoke(["scan", "--dry-run", "--device", "d"]), "Option --from or --prefix is required")
        self.error(self.invoke(["scan", "--dry-run", "--from", "0x1"]), "Required option: --device")
        self.error(self.invoke(["scan", "--dry-run", "--device", "d", "--from", "0x1", "--count", "4"]), "Option --count requires --prefix")
        self.error(self.invoke(["scan", "--dry-run", "--device", "d", "--from", "0x1", "--other", "4"]), "Unknown option: --other")

    def test_tree_plan(self):
        result = self.invoke(["tree", "--dry-run", "--device", "nonexistent-test-device", "--parent", "s10001", "--depth", "3"])
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        records = self.events(result)
        self.assertEqual(len(records), 1)
        self.assertEqual(records[0]["event"], "plan")
        self.assertIs(records[0]["dry_run"], True)
        self.assertEqual(records[0]["parent"], "s10001")
        self.assertEqual(records[0]["depth"], 3)
        self.assertEqual(records[0]["limit"], 2000)

    def test_tree_rejects_bad_depth(self):
        self.error(self.invoke(["tree", "--dry-run", "--device", "d", "--depth", "0"]), "--depth must be 1..32")
        self.error(self.invoke(["tree", "--dry-run", "--device", "d", "--limit", "0"]), "--limit must be at least 1")
        self.error(self.invoke(["tree", "--dry-run", "--depth", "2"]), "Required option: --device")


if __name__ == "__main__":
    unittest.main(verbosity=2)
