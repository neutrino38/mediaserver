#!/usr/bin/env python3
"""Run the gtest suite in parallel processes, one test suite never split.

Usage: run_parallel.py BINARY WORKDIR [--jobs N] [-- extra gtest arguments]

The suites of one batch run in one process, so the tests of a suite keep their
order and never overlap: a suite may own a fixed port or a fixed file. Batches
are balanced on the durations of the previous run, kept in WORKDIR/timings.json.
"""

import argparse
import json
import math
import os
import subprocess
import sys
import time


def list_suites(binary, extra):
    out = subprocess.run([binary, "--gtest_list_tests"] + extra, check=True,
                         stdout=subprocess.PIPE, universal_newlines=True).stdout
    suites = {}
    current = None
    for line in out.splitlines():
        if not line.strip() or line.startswith("logs du mcu"):
            continue
        if not line.startswith(" "):
            current = line.split()[0].rstrip(".")
            suites[current] = []
        elif current is not None:
            suites[current].append(line.split()[0])
    run_disabled = "--gtest_also_run_disabled_tests" in extra
    return {
        suite: tests for suite, tests in suites.items()
        if run_disabled or (not suite.startswith("DISABLED_")
                            and any(not t.startswith("DISABLED_") for t in tests))
    }


def make_batches(suites, timings, jobs):
    # A process start costs about 0.4 s: small suites share a batch, and no
    # batch is made longer than the longest suite or a third of a worker's
    # share. Longest suite first, each into the lightest batch.
    known = [t for t in timings.values() if t > 0]
    default = sum(known) / len(known) if known else 0.5
    cost = {s: max(timings.get(s, default), 0.01) for s in suites}
    total = sum(cost.values())
    target = max(max(cost.values()), total / (jobs * 3))
    batches = [[0.0, []] for _ in range(max(1, math.ceil(total / target)))]
    for suite in sorted(suites, key=lambda s: -cost[s]):
        lightest = min(batches, key=lambda b: b[0])
        lightest[0] += cost[suite]
        lightest[1].append(suite)
    return sorted((b for b in batches if b[1]), key=lambda b: -b[0])


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("binary")
    parser.add_argument("workdir")
    parser.add_argument("--jobs", type=int, default=max(4, 2 * (os.cpu_count() or 1)))
    parser.add_argument("extra", nargs="*")
    args = parser.parse_args()

    binary = os.path.abspath(args.binary)
    os.makedirs(args.workdir, exist_ok=True)
    timings_path = os.path.join(args.workdir, "timings.json")
    try:
        with open(timings_path) as f:
            timings = json.load(f)
    except (OSError, ValueError):
        timings = {}

    suites = list_suites(binary, args.extra)
    batches = make_batches(suites, timings, args.jobs)

    start = time.time()
    pending = list(enumerate(batches))
    running = []
    failed_batches = []
    failures = []
    tests = 0

    while pending or running:
        while pending and len(running) < args.jobs:
            index, (_, members) = pending.pop(0)
            base = os.path.join(args.workdir, "batch-%03d" % index)
            for suffix in (".json", ".out"):
                if os.path.exists(base + suffix):
                    os.remove(base + suffix)
            env = dict(os.environ, GTEST_MCU_LOG=base + ".log")
            out = open(base + ".out", "w")
            process = subprocess.Popen(
                [binary, "--gtest_filter=" + ":".join(s + ".*" for s in members),
                 "--gtest_output=json:" + base + ".json"] + args.extra,
                stdout=out, stderr=subprocess.STDOUT, env=env)
            running.append((process, out, base, members))

        time.sleep(0.05)
        for entry in list(running):
            process, out, base, members = entry
            if process.poll() is None:
                continue
            running.remove(entry)
            out.close()
            report = None
            try:
                with open(base + ".json") as f:
                    report = json.load(f)
            except (OSError, ValueError):
                pass
            if report:
                tests += report.get("tests", 0)
                for suite in report.get("testsuites", []):
                    timings[suite["name"]] = float(suite["time"].rstrip("s"))
                    for test in suite.get("testsuite", []):
                        if test.get("failures"):
                            failures.append(suite["name"] + "." + test["name"])
            if process.returncode != 0:
                failed_batches.append((base, members, process.returncode, report is None))

    with open(timings_path, "w") as f:
        json.dump(timings, f, indent=1, sort_keys=True)

    for base, members, code, crashed in failed_batches:
        print("\n===== batch %s (exit %d%s): %s" % (
            os.path.basename(base), code, ", no report: crash or watchdog" if crashed else "",
            " ".join(members)))
        with open(base + ".out") as f:
            sys.stdout.write(f.read())
        print("===== mcu log: %s.log" % base)

    elapsed = time.time() - start
    print("\n%d tests, %d suites, %d processes (%d at a time), %.1f s" % (
        tests, len(suites), len(batches), args.jobs, elapsed))
    if failed_batches:
        for name in failures:
            print("FAILED  " + name)
        print("FAILED: %d batch(es)" % len(failed_batches))
        return 1
    print("PASSED")
    return 0


if __name__ == "__main__":
    sys.exit(main())
