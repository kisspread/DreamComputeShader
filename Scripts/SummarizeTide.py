"""Compare complete tours after warmup. UE logs only the last three digits of the frame number."""
import csv
from datetime import datetime
from pathlib import Path
import re
import statistics
import sys

csv.field_size_limit(16000000)
base, source = map(Path, sys.argv[1:])
log = base.read_text(encoding="utf8", errors="replace")
cases = re.findall(r"\[([\d.-]+:[\d:]+)\]\[\s*(\d+)\]LogTemp: Display: TIDE_CASE (\d)", log)
columns = ("FrameTime", "GPUTime", "GameThreadTime", "RenderThreadTime", "RHIThreadTime", "Exclusive/GameThread/EventWait")
with source.open(encoding="utf-8-sig") as f:
    rows = csv.reader(f)
    header = next(rows)
    indices = [header.index(k) for k in columns]
    data = [[float(r[i]) for i in indices] for r in rows
            if len(r) >= len(header) and r[indices[0]].replace(".", "").isdecimal()]
    with source.open("rb") as tail:
        tail.seek(max(0, source.stat().st_size - 65536))
        meta = tail.read()
    if b"[systemresolution.resx],2560,[systemresolution.resy],1440" not in meta:
        raise ValueError("Expected 2560 x 1440")
assert len(data) == int(re.search(r"LogCsvProfiler: Display:\s+Frames : (\d+)", log)[1])


def stamp(t):
    return datetime.strptime(t, "%Y.%m.%d-%H.%M.%S:%f")


# Match logged transition times with real elapsed frame times to unwrap the counter.
bound = [int(cases[0][1]) + 1]
for a,b in zip(cases,cases[1:]):
    ms = (stamp(b[0])-stamp(a[0])).total_seconds()*1000
    start = bound[-1]
    candidates = [i for i in range(int(b[1])+1, len(data)+1, 1000) if i>start]
    if not candidates:
        break
    end = min(candidates, key=lambda i: abs(sum(v[0] for v in data[start:i])-ms))
    if start>3 and abs(sum(v[0] for v in data[start:end])-ms)>500:
        raise ValueError("Could not align case boundary")
    bound.append(end)
last = 4*((len(bound)-1)//4)
assert last >= 8, "Increase -Frames to include two complete tours"
assert all(int(case[2]) == 1+i%4 for i,case in enumerate(cases))
groups = [[] for _ in range(4)]
with base.with_name(base.stem+"Frames.csv").open("w", newline="") as f:
    writer = csv.writer(f)
    writer.writerow(("Frame","Case","Frame_ms","GPU_ms","GameThread_ms","RenderThread_ms","RHI_ms","GameThreadEventWait_ms"))
    for i in range(4,last):
        for j in range(bound[i],bound[i+1]):
            groups[i%4].append(data[j])
            writer.writerow([j, cases[i][2]]+data[j])

with base.with_name(base.stem+"Summary.csv").open("w", newline="") as f:
    writer = csv.writer(f)
    writer.writerow("Case,Frames,Seconds,FPS,Median_ms,P95_ms,P99_ms,Max_ms,Over10ms,Over16.67ms,Over33.33ms,GPUmedian_ms,PctAtMost10ms".split(","))
    for label,items in zip(("Dam","Tilt","Clash","Boat","Tank","All"), groups+[sum(groups[:3],[]),sum(groups,[])]):
        tm = sorted(v[0] for v in items)
        n = len(tm)
        vals = [label,n,sum(tm)/1000,1000/statistics.mean(tm),statistics.median(tm),
                tm[int(n*.95)],tm[int(n*.99)],max(tm),sum(v>10 for v in tm),
                sum(v>1000/60 for v in tm),sum(v>1000/30 for v in tm),
                statistics.median(v[1] for v in items),100*sum(v<=10 for v in tm)/n]
        summary = [round(x,3) if isinstance(x,float) else x for x in vals]
        writer.writerow(summary)
        print(summary)
