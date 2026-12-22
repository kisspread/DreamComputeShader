"""Extract measured per-frame times from UE boot CSVs. Run after ProfileCistern.ps1."""
import csv
import subprocess
import os
import itertools
import math
import re
import statistics
import sys
from pathlib import Path

root = os.environ.get("DCS_DEMO_ROOT") or subprocess.check_output(
    ["git", "-C", str(Path(__file__).resolve().parents[2]), "config", "--local", "--get", "dcs.demoRoot"],
    text=True,
).strip()
work = Path(root) / "Saved" / "Validation" / "Cistern"
engine = Path(sys.argv[1] if len(sys.argv) > 1 else os.environ.get("DCS_ENGINE_ROOT", Path(__file__).resolve().parents[6]))
csv.field_size_limit(8 * 1024 * 1024)
keys = ["FrameTime", "GameThreadTime", "RenderThreadTime", "GPUTime", "RHIThreadTime"]
result = []
for case in ("Idle20", "Open1", "Open20"):
    out = work / (case + "-Frames.csv")
    log = (work / (case + ".log")).read_text(encoding="utf-8", errors="replace")
    match = re.search(r"Capture Ended\. Writing CSV to file : (.+\.csv)", log)
    if not match:
        raise RuntimeError("Missing profiler path in " + case)
    source = (engine / "Engine" / "Binaries" / "Win64" / match.group(1)).resolve()
    if source.is_file():
        with source.open(encoding="utf-8-sig") as fp:
            rows = list(itertools.islice(csv.DictReader(fp), 90, 390))
        if len(rows) != 300:
            raise RuntimeError("Incomplete frames in " + case)
        with out.open("w", newline="", encoding="utf-8") as fp:
            writer = csv.DictWriter(fp, fieldnames=["Frame"] + keys)
            writer.writeheader()
            for idx, row in enumerate(rows, 90):
                writer.writerow(dict(Frame=idx, **{k: row[k] for k in keys}))
    elif not out.exists() or out.stat().st_mtime < (work / (case + ".log")).stat().st_mtime:
        raise RuntimeError("Cannot find this run's UE CSV " + str(source))
    with out.open(encoding="utf-8") as fp:
        rows = list(csv.DictReader(fp))
    for key in keys:
        data = sorted(float(v[key]) for v in rows)
        assert len(data) == 300 and all(math.isfinite(x) for x in data)
        result.append([case, key, len(data), round(statistics.median(data), 5), data[284], data[-1]])
with (work / "FrameSummary.csv").open("w", encoding="utf-8", newline="") as fp:
    csv.writer(fp).writerows([["case", "metric", "samples", "median_ms", "p95_ms", "max_ms"], *result])
