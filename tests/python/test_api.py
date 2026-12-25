"""Python API. The protocol tests use a stand-in program, so they need no GPU.

RealRuntime needs FRAMESHIFT_EXE and FRAMESHIFT_TEST_MODEL and is skipped without them.
"""
import os
import pathlib
import sys
import tempfile
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).parents[2] / "python"))
import frameshift

STAND_IN = '''
import json, sys
def emit(**event): print(json.dumps(event), flush=True)
print("loading", file=sys.stderr, flush=True)
if "broken.tinf" in sys.argv: sys.exit("cannot read broken.tinf")
emit(event="ready")
for line in sys.stdin:
    text = line.rstrip("\\n")
    if text == "too long": emit(event="error", message="prompt too long")
    elif text == "crash": sys.exit("lost the GPU")
    else:
        for piece in (text, "\\u00e9"): emit(event="text", text=piece)
    emit(event="done", tokens=2, session={"tokens": 2, "first_token_ms": None})
'''


class Protocol(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        script = pathlib.Path(folder.name) / "stand_in.py"
        script.write_text(STAND_IN, encoding="utf-8")
        self.script = str(script)

    def runtime(self, model="model.tinf"):
        runtime = frameshift.Runtime(model, executable=sys.executable, min_share=.05, chat=False)
        self.assertIn("--min-share", runtime._command)
        self.assertEqual(runtime._command[-1], "false")
        runtime._command.insert(1, self.script)
        self.addCleanup(runtime.stop)
        return runtime

    def test_replies_and_escaping(self):
        with self.runtime() as runtime:
            self.assertEqual(list(runtime.generate("a\nb\\n")), ["a\\nb\\\\n", "é"])
            self.assertEqual("".join(runtime.generate("again")), "againé")
            self.assertEqual(runtime.metrics(), {"tokens": 2, "first_token_ms": None})

    def test_refused_prompt_leaves_the_session_usable(self):
        with self.runtime() as runtime:
            with self.assertRaisesRegex(frameshift.FrameShiftError, "too long"):
                list(runtime.generate("too long"))
            self.assertEqual("".join(runtime.generate("ok")), "oké")

    def test_failures_carry_the_reason(self):
        with self.assertRaisesRegex(frameshift.FrameShiftError, "cannot read"):
            self.runtime("broken.tinf").start()
        with self.runtime() as runtime, self.assertRaisesRegex(frameshift.FrameShiftError, "lost the GPU"):
            list(runtime.generate("crash"))

    def test_misuse(self):
        with self.assertRaises(frameshift.FrameShiftError):
            frameshift.Runtime("m", executable="no-such-file.exe")
        runtime = self.runtime()
        with self.assertRaises(frameshift.FrameShiftError):
            runtime.generate("not started")
        with runtime:
            runtime.generate("first")
            with self.assertRaises(frameshift.FrameShiftError):
                runtime.generate("second")

    def test_restart(self):
        runtime = self.runtime()
        for _ in range(3):
            with runtime:
                self.assertEqual("".join(runtime.generate("x")), "xé")


@unittest.skipUnless(os.environ.get("FRAMESHIFT_EXE") and os.environ.get("FRAMESHIFT_TEST_MODEL"), "needs a GPU build and a model")
class RealRuntime(unittest.TestCase):
    def test_generates_the_same_text_twice(self):
        with frameshift.Runtime(os.environ["FRAMESHIFT_TEST_MODEL"], max_tokens=24, process="no-such-process.exe") as runtime:
            first = "".join(runtime.generate("Name three colours."))
            second = "".join(runtime.generate("Name three colours."))
            self.assertTrue(first.strip())
            self.assertEqual(first, second)
            metrics = runtime.metrics()
            self.assertGreater(metrics["tokens"], 10)
            self.assertGreater(metrics["first_token_ms"], 0)


if __name__ == "__main__":
    unittest.main()
