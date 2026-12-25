"""Single-writer benchmark checkpoints. A complete archive is the commit point."""
import csv
import hashlib
import io
import json
import os
import pathlib
import tempfile
import uuid
import zipfile
from contextlib import contextmanager

import numpy as np


@contextmanager
def writer_lock(directory):
    """The OS releases this lock on process exit, even after an interrupted run."""
    with (directory / ".frameshift-writer").open("a+b") as lock:
        try:
            if os.name == "nt":
                import msvcrt
                lock.seek(0)
                msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
            else:
                import fcntl
                fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError as error:
            raise ValueError("cannot lock output directory, check for another runner") from error
        yield


def publish(path, write, *, replace=False):
    """Finish writing beside the destination before publishing a complete file."""
    temp = None
    try:
        with tempfile.NamedTemporaryFile(dir=path.parent, prefix=".trial-", delete=False) as stream:
            temp = pathlib.Path(stream.name)
            write(stream)
            stream.flush()
            os.fsync(stream.fileno())
        if replace:
            temp.replace(path)
        else:
            # Atomic create, refusing to overwrite another experiment's trace.
            os.link(temp, path)
    finally:
        if temp is not None:
            temp.unlink(missing_ok=True)


def formatted(row):
    return {name: "" if value is None else f"{value:.4f}" if isinstance(value, float) else str(value)
            for name, value in row.items()}


class TrialStore:
    def __init__(self, directory, raw, metadata, plan):
        self.raw = raw
        self.path = directory / "trials.csv"
        self.plan = plan
        self.rows = {}
        record = directory / "metadata.json"
        # Identical parameters in two output directories still represent independent runs.
        owner = raw / ".frameshift-run"
        binding = directory / ".frameshift-bound"
        if record.exists():
            previous = json.loads(record.read_text(encoding="utf-8"))
            run_id = previous.get("run_id")
            if not run_id:
                raise ValueError("legacy experiment, resume with its original revision")
        elif self.path.exists() or binding.exists() or owner.exists() or any(raw.glob("*.npz")):
            raise ValueError("existing results without matching metadata, use a new output and raw directory")
        else:
            run_id = uuid.uuid4().hex
        # Mapping order determines the shuffled schedule.
        encoded = (json.dumps(metadata | {"run_id": run_id}, indent=2, allow_nan=False) + "\n").encode()
        self.identity = hashlib.sha256(encoded).hexdigest()
        if record.exists():
            if record.read_bytes().replace(b"\r\n", b"\n") != encoded:
                raise ValueError("different programs, settings or trial order, use a new --out")
        else:
            publish(record, lambda file: file.write(encoded))
        if owner.exists():
            if owner.read_text(encoding="ascii") != self.identity:
                raise ValueError("raw directory belongs to a different experiment")
        elif binding.exists() or self.path.exists() or any(raw.glob("*.npz")):
            raise ValueError("existing results without a raw directory identifier")
        else:
            publish(owner, lambda file: file.write(self.identity.encode()))
        if not binding.exists():
            publish(binding, lambda file: file.write(self.identity.encode()))
        elif binding.read_text(encoding="ascii") != self.identity:
            raise ValueError("output binding differs from metadata")
        if self.path.exists():
            self._read_summary()
        self._recover()

    def _read_summary(self):
        with self.path.open(newline="", encoding="utf-8") as file:
            reader = csv.DictReader(file, strict=True)
            if not reader.fieldnames or len(set(reader.fieldnames)) != len(reader.fieldnames):
                raise ValueError("missing or duplicate summary columns")
            for row in reader:
                if None in row or None in row.values():
                    raise ValueError(f"incomplete summary row at line {reader.line_num}")
                key = int(row["block"]), row["scenario"], row["condition"]
                if key in self.rows or key not in self.plan:
                    raise ValueError(f"duplicate or unplanned trial {key}")
                self.rows[key] = row
        if not self.rows:
            raise ValueError("empty trial summary")

    def _path(self, key):
        return self.raw / "{}_{}_{}.npz".format(*key)

    def _check(self, key, row):
        if (row["block"], row["scenario"], row["condition"]) != (str(key[0]), *key[1:]) or row["position"] != str(self.plan[key]):
            raise ValueError(f"trial does not match its scheduled position {key}")
        if self.rows and list(row) != list(next(iter(self.rows.values()))):
            raise ValueError("summary columns changed")

    def _recover(self):
        recovered = False
        for key in self.plan:
            path = self._path(key)
            if not path.exists():
                if key in self.rows:
                    raise ValueError(f"missing raw trace for {key}")
                continue
            with zipfile.ZipFile(path) as archive:
                if archive.testzip() or not {"frames.npy", "units.npy", "window.npy", "checkpoint.npy"} <= set(archive.namelist()):
                    raise ValueError(f"incomplete or legacy trace for {key}")
            with np.load(path, allow_pickle=False) as trace:
                saved = json.loads(str(trace["checkpoint"].item()))
            if saved["experiment"] != self.identity:
                raise ValueError(f"trace from a different experiment for {key}")
            row = saved["row"]
            self._check(key, row)
            if key in self.rows and self.rows[key] != row:
                raise ValueError(f"summary differs from archived result for {key}")
            if key not in self.rows:
                self.rows[key] = row
                recovered = True
        if recovered:
            self._save_summary()

    def _save_summary(self):
        data = io.StringIO(newline="")
        writer = csv.DictWriter(data, fieldnames=list(next(iter(self.rows.values()))))
        writer.writeheader()
        writer.writerows(self.rows.values())
        publish(self.path, lambda file: file.write(data.getvalue().encode()), replace=True)

    def commit(self, key, metrics, frames, units, window, sensors=b""):
        if key in self.rows:
            raise ValueError(f"trial already saved {key}")
        row = formatted({"block": key[0], "position": self.plan[key]} | metrics)
        self._check(key, row)
        checkpoint = json.dumps({"experiment": self.identity, "row": row})
        def save_trace(file):
            np.savez_compressed(file, frames=frames, units=units, window=window, checkpoint=checkpoint,
                                sensors_csv=np.frombuffer(sensors, dtype=np.uint8))

        publish(self._path(key), save_trace)
        self.rows[key] = row
        self._save_summary()
