"""Run Geoputer host suites and keep their full output in per-suite logs."""

import argparse
from collections import deque
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path
import subprocess
import sys
import tempfile
import time


DEFAULT_SUITES = ("native", "status_icons", "logger_app")
FAILURE_LINES = 16
FAILURE_LINE_WIDTH = 240


def run_suite(script: Path, log: Path):
    started = time.monotonic()
    with log.open("w", encoding="utf-8") as output:
        result = subprocess.run(
            [sys.executable, "-u", str(script)],
            cwd=script.parent.parent,
            stdout=output,
            stderr=subprocess.STDOUT,
            check=False,
        )
    return result.returncode, time.monotonic() - started


def main() -> int:
    tests = Path(__file__).resolve().parent
    scripts = {
        path.stem.removeprefix("run_"): path
        for path in sorted(tests.glob("run_*.py"))
        if path.name != Path(__file__).name
    }
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "suites", nargs="*", metavar="SUITE",
        help="runner name without run_ or .py (default: native status_icons logger_app)",
    )
    parser.add_argument("--jobs", type=int, default=2, help="maximum simultaneous suites (default: 2)")
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be at least 1")
    suites = list(dict.fromkeys(args.suites or DEFAULT_SUITES))
    unknown = sorted(set(suites) - scripts.keys())
    if unknown:
        parser.error(f"unknown suite: {', '.join(unknown)}; available: {', '.join(scripts)}")

    logs = Path(tempfile.mkdtemp(prefix="geoputer-host-"))
    print(f"Logs: {logs}", flush=True)
    failures = 0
    with ThreadPoolExecutor(max_workers=min(args.jobs, len(suites))) as executor:
        pending = {
            executor.submit(run_suite, scripts[suite], logs / f"{suite}.log"): suite
            for suite in suites
        }
        for future in as_completed(pending):
            suite = pending[future]
            log = logs / f"{suite}.log"
            try:
                status, elapsed = future.result()
            except OSError as error:
                print(f"FAIL {suite}: {error}", flush=True)
                failures += 1
                continue
            if status == 0:
                print(f"PASS {suite} ({elapsed:.1f}s)", flush=True)
                continue
            failures += 1
            print(f"FAIL {suite} ({elapsed:.1f}s, exit {status}) — {log}", flush=True)
            with log.open(encoding="utf-8", errors="replace") as output:
                for line in deque(output, maxlen=FAILURE_LINES):
                    line = line.rstrip()
                    if len(line) > FAILURE_LINE_WIDTH:
                        line = line[:FAILURE_LINE_WIDTH - 1] + "…"
                    print(f"  {line}", flush=True)

    print(f"{len(suites) - failures}/{len(suites)} suites passed", flush=True)
    return int(failures != 0)


if __name__ == "__main__":
    sys.exit(main())
