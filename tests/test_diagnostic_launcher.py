#!/usr/bin/env python3
"""Exercise local launcher orchestration without capture or target hardware."""
import os
import pathlib
import shutil
import subprocess
import tempfile
import time
import unittest


class DiagnosticLauncherTest(unittest.TestCase):
    def setUp(self):
        self.workspace = tempfile.TemporaryDirectory(prefix="mucap-launcher-")
        self.root = pathlib.Path(self.workspace.name)
        (self.root / "scripts").mkdir()
        (self.root / "build/x86_64").mkdir(parents=True)
        self.script = self.root / "scripts/diagnostic-record.sh"
        shutil.copyfile(
            pathlib.Path(__file__).resolve().parents[1] / "scripts/diagnostic-record.sh",
            self.script,
        )
        self.env = os.environ.copy()
        self.tools = self.root / "tools"
        self.tools.mkdir()
        self.env["PATH"] = str(self.tools) + os.pathsep + self.env["PATH"]
        self.executable(self.tools / "md5", "#!/bin/sh\nprintf 'test-binary\\n'\n")
        for binary in ("tinyrec-media-probe", "cpu-monitor", "gpu-monitor"):
            self.executable(
                self.root / "build/x86_64" / binary,
                "#!/bin/sh\nprintf '%s\\n' \"$*\"\nsleep 1\n",
            )

    def tearDown(self):
        self.workspace.cleanup()

    def executable(self, path, text):
        path.write_text(text)
        path.chmod(0o700)

    def run_launcher(self, name, *args):
        return subprocess.run(
            ["sh", str(self.script), name, "--seconds", "1",
             "--no-windowserver", *args],
            env=self.env, capture_output=True, text=True, timeout=15,
        )

    def test_local_success_and_exclusive_directory(self):
        result = self.run_launcher("success", "--gpu", "--baseline", "1")
        self.assertEqual(result.returncode, 0, result.stderr)
        run = self.root / "artifacts/success"
        self.assertIn("target_pids=", (run / "options.txt").read_text())
        for label in ("baseline", "recording"):
            self.assertTrue((run / (label + "-cpu.csv")).exists())
            self.assertTrue((run / (label + "-gpu.csv")).exists())
        self.assertIn("--frames 60", (run / "recording.log").read_text())
        self.assertIn("seconds=1\n", (run / "options.txt").read_text())
        self.assertFalse((run / "start").exists())
        duplicate = self.run_launcher("success")
        self.assertNotEqual(duplicate.returncode, 0)
        self.assertIn("exclusive", duplicate.stderr)

    def test_collector_failure_is_not_success(self):
        self.executable(self.root / "build/x86_64/cpu-monitor",
                        "#!/bin/sh\nprintf 'injected failure\\n' >&2\nexit 7\n")
        result = self.run_launcher("collector-failure")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("collector failed", result.stderr)
        self.assertNotIn("collectors finished", result.stdout)

    def test_recorder_failure_is_not_success(self):
        self.executable(self.root / "build/x86_64/tinyrec-media-probe",
                        "#!/bin/sh\nexit 9\n")
        result = self.run_launcher("recorder-failure")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("Recorder failed", result.stderr)

    def test_invalid_arguments_do_not_start_children(self):
        for args in (("--seconds", "0"), ("--pid", "-1"), ("--arch", "bad")):
            result = self.run_launcher("invalid", *args)
            self.assertEqual(result.returncode, 2)
        self.assertFalse((self.root / "artifacts").exists())

    def test_signal_cleans_up_recording_process(self):
        self.executable(
            self.root / "build/x86_64/tinyrec-media-probe",
            "#!/bin/sh\nexec sleep 60\n",
        )
        process = subprocess.Popen(
            ["sh", str(self.script), "interrupted", "--seconds", "1",
             "--no-windowserver"],
            env=self.env, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
        )
        try:
            options = self.root / "artifacts/interrupted/options.txt"
            for _ in range(100):
                if options.exists() and "recorder_pid=" in options.read_text():
                    break
                time.sleep(0.05)
            else:
                self.fail("Launcher did not publish recorder PID")
            pid = int(next(line.split("=")[1] for line in options.read_text().splitlines()
                           if line.startswith("recorder_pid=")))
            process.terminate()
            _, errors = process.communicate(timeout=10)
            self.assertNotEqual(process.returncode, 0)
            self.assertIn("interrupted", errors)
            with self.assertRaises(ProcessLookupError):
                os.kill(pid, 0)
        finally:
            if process.poll() is None:
                process.kill()
                process.communicate()

    def test_watchdog_fails_a_stuck_recorder(self):
        self.executable(
            self.root / "build/x86_64/tinyrec-media-probe",
            "#!/bin/sh\nexec /bin/sleep 60\n",
        )
        self.executable(self.tools / "sleep",
                        "#!/bin/sh\nexec /bin/sleep 0.03\n")
        result = self.run_launcher("timeout")
        self.assertEqual(result.returncode, 124, result.stderr)
        self.assertIn("watchdog expired", result.stderr)
        self.assertTrue((self.root / "artifacts/timeout/timeout").exists())

    def test_local_motion_launch_and_scene_failure(self):
        script = self.root / "scripts/motion-record.sh"
        shutil.copyfile(
            pathlib.Path(__file__).resolve().parents[1] / "scripts/motion-record.sh",
            script,
        )
        scene = self.root / "build/x86_64/motion-scene"
        self.executable(scene, "#!/bin/sh\nprintf 'window_id=1 pid=%s\\n' $$\nsleep 2\n")
        result = subprocess.run(["sh", str(script), "motion"], env=self.env,
                                capture_output=True, text=True, timeout=15)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("--frames 600", (self.root / "artifacts/motion/recording.log").read_text())
        self.executable(scene, "#!/bin/sh\nprintf 'window_id=1 pid=%s\\n' $$\nexit 3\n")
        failed = subprocess.run(["sh", str(script), "scene-failure"], env=self.env,
                                capture_output=True, text=True, timeout=15)
        self.assertNotEqual(failed.returncode, 0)
        self.assertIn("Scene failed", failed.stderr)

    def test_comparison_is_finite_reversed_and_keeps_failures(self):
        script = self.root / "scripts/compare-local.sh"
        shutil.copyfile(
            pathlib.Path(__file__).resolve().parents[1] / "scripts/compare-local.sh",
            script,
        )
        trace = self.root / "comparison.txt"
        self.env["TRACE"] = str(trace)
        self.executable(
            self.root / "scripts/motion-record.sh",
            '#!/bin/sh\nprintf "%s\\n" "$*" >> "$TRACE"\n'
            'case "$1" in *blit*) exit 1 ;; esac\n',
        )
        result = subprocess.run(["sh", str(script), "matrix"], env=self.env,
                                capture_output=True, text=True, timeout=5)
        self.assertNotEqual(result.returncode, 0)
        calls = trace.read_text().splitlines()
        self.assertEqual(len(calls), 10)
        variants = [line.split(" native ")[1] for line in calls]
        self.assertEqual(variants[:5], list(reversed(variants[5:])))
        self.assertIn("FAILED", result.stderr)

    def test_interrupted_comparison_stops_its_active_launch(self):
        script = self.root / "scripts/compare-local.sh"
        shutil.copyfile(
            pathlib.Path(__file__).resolve().parents[1] / "scripts/compare-local.sh",
            script,
        )
        trace = self.root / "active-pid.txt"
        self.env["TRACE"] = str(trace)
        self.executable(
            self.root / "scripts/motion-record.sh",
            '#!/bin/sh\nprintf "%s\\n" "$$" >> "$TRACE"\nexec /bin/sleep 60\n',
        )
        process = subprocess.Popen(["sh", str(script), "interrupted-matrix"],
                                   env=self.env, stdout=subprocess.PIPE,
                                   stderr=subprocess.PIPE, text=True)
        try:
            for _ in range(100):
                if trace.exists() and trace.read_text().strip():
                    break
                time.sleep(0.05)
            else:
                self.fail("Comparison did not start its child")
            pid = int(trace.read_text().strip())
            process.terminate()
            _, errors = process.communicate(timeout=10)
            self.assertEqual(process.returncode, 143, errors)
            self.assertEqual(len(trace.read_text().splitlines()), 1)
            with self.assertRaises(ProcessLookupError):
                os.kill(pid, 0)
        finally:
            if process.poll() is None:
                process.kill()
                process.communicate()


if __name__ == "__main__":
    unittest.main()
