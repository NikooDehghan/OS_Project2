import re
import shutil
import subprocess
import tempfile
from pathlib import Path

from common import valid, write_rows, parse, compare


def verify_trace(trace_path, expected_workers, limit):
    children = {}
    events = {}

    for line in trace_path.read_text().splitlines():

        match = re.match(r"^(\d+)\s+(.*)$", line)

        if not match:
            continue

        pid = int(match.group(1))
        body = match.group(2)

        # Only successful system calls.
        result = re.search(r"=\s*(\d+)\s*$", body)

        if not result:
            continue

        child = int(result.group(1))

        if child <= 0:
            continue

        if re.match(
            r"(?:<\.\.\. )?(?:clone3?|fork|vfork)\b",
            body
        ):
            children.setdefault(pid, []).append(child)
            events.setdefault(pid, []).append(
                ("fork", child)
            )

        elif re.match(
            r"(?:<\.\.\. )?(?:wait4|waitpid)\b",
            body
        ):
            events.setdefault(pid, []).append(
                ("wait", child)
            )

    assert children, "No process creation detected"

    main_pid = next(iter(children))
    stages = children[main_pid]

    assert len(stages) == 3, (
        f"Expected 3 stages, got {len(stages)}"
    )

    stage3 = stages[2]

    workers = children.get(stage3, [])

    assert len(workers) == expected_workers, (
        f"Expected {expected_workers} workers, "
        f"got {len(workers)}"
    )

    active = set()
    reaped = set()
    peak = 0

    for operation, pid in events.get(stage3, []):

        if operation == "fork":
            assert pid not in active
            active.add(pid)

            peak = max(peak, len(active))

            assert len(active) <= limit, (
                f"Worker limit exceeded: "
                f"{len(active)} > {limit}"
            )

        elif operation == "wait":
            assert pid in active, (
                f"Unexpected waitpid: {pid}"
            )

            active.remove(pid)
            reaped.add(pid)

    assert not active, "Unreaped workers detected"
    assert reaped == set(workers)

    if expected_workers >= 2 and limit > 1:
        assert peak >= 2, (
            "Workers were processed sequentially"
        )

    main_reaped = {
        pid for op, pid in events.get(main_pid, [])
        if op == "wait"
    }

    assert main_reaped == set(stages)

    print(
        f"[PASS] C={limit}, "
        f"Workers={len(workers)}, "
        f"Peak={peak}, "
        f"Reaped={len(reaped)}"
    )


def trace_case(exe, rows, window, limit):

    with tempfile.TemporaryDirectory() as d:

        wd = Path(d)

        inp = wd / "input.txt"
        out = wd / "output.txt"
        trace = wd / "trace.log"

        write_rows(inp, rows)

        result = subprocess.run(
            [
                "strace",
                "-f",
                "-e", "trace=process",
                "-o", str(trace),
                str(Path(exe).resolve()),
                str(inp),
                str(window),
                str(limit)
            ],
            cwd=wd,
            capture_output=True,
            text=True,
            timeout=60
        )

        assert result.returncode == 0, result.stderr

        actual = parse(out)
        compare(actual, rows, window)

        expected_workers = sum(
            len(row) // window for row in rows
        )

        verify_trace(
            trace,
            expected_workers,
            limit
        )


def main(exe):

    assert shutil.which("strace"), (
        "strace is required for process tests"
    )

    row = [
        ((i * 37) % 211) / 17.0 - 4
        for i in range(1300)
    ]

    outputs = {}

    for c in (1, 2, 4):
        _, actual = valid(
            exe, [row], 100, c, 90
        )

        outputs[c] = actual

        trace_case(exe, [row], 100, c)

    assert outputs[1] == outputs[2] == outputs[4]

    print("[PASS] Identical ordered output for C=1,2,4")

    # K=0: no worker should be created.
    trace_case(exe, [[1, 2, 3]], 10, 4)

    print("[PASS] No worker created for K=0")

    print("\nGROUP 6: PASS")


if __name__ == "__main__":
    import sys
    main(sys.argv[1])