
import math
import re
import subprocess
import tempfile

from pathlib import Path


TOL = 1e-6


def mask_out(v):
    n = len(v)

    if n < 50:
        return [0] * n

    s = sorted(v)

    lo = (n - 1) // 50
    hi = (49 * (n - 1) + 49) // 50

    lower = s[lo]
    upper = s[hi]

    return [
        int(x < lower or x > upper)
        for x in v
    ]


def norm(v):
    a = min(v)
    b = max(v)

    if a == b:
        return [0.0] * len(v)

    return [
        (x - a) / (b - a)
        for x in v
    ]


def repair(v, m):
    r = list(v)

    for i, flag in enumerate(m):

        if not flag:
            continue

        left = next(
            (
                j for j in range(i - 1, -1, -1)
                if not m[j]
            ),
            None
        )

        right = next(
            (
                j for j in range(i + 1, len(v))
                if not m[j]
            ),
            None
        )

        if left is not None and right is not None:
            r[i] = (v[left] + v[right]) / 2.0

        elif left is not None:
            r[i] = v[left]

        elif right is not None:
            r[i] = v[right]

        else:
            r[i] = 0.0

    return r


def expected(row, w):
    m = mask_out(row)
    n = norm(row)

    chunks = []

    for start in range(0, (len(row) // w) * w, w):

        end = start + w

        chunks.append(
            repair(
                n[start:end],
                m[start:end]
            )
        )

    return chunks


def write_rows(p, rows):
    content = "".join(
        " ".join(
            format(float(x), ".17g")
            for x in row
        ) + "\n"
        for row in rows
    )

    p.write_text(
        content,
        encoding="ascii"
    )


def parse(p):
    rows = []
    cur = None

    with open(
        p,
        "r",
        encoding="ascii",
        newline=""
    ) as f:

        for ln, line in enumerate(f, 1):

            if re.fullmatch(
                r"ROW [0-9]+ [0-9]+\n",
                line
            ):
                a = line.split()

                if cur is not None:
                    rows.append(cur)

                cur = {
                    "seq": int(a[1]),
                    "decl": int(a[2]),
                    "chunks": []
                }

            elif re.fullmatch(
                r"CHUNK [0-9]+(?: -?[0-9]+\.[0-9]{6})+\n",
                line
            ):
                if cur is None:
                    raise AssertionError(
                        f"CHUNK without ROW at line {ln}"
                    )

                a = line.split()

                chunk_id = int(a[1])

                values = [
                    float(x)
                    for x in a[2:]
                ]

                cur["chunks"].append(
                    (chunk_id, values)
                )

            else:
                raise AssertionError(
                    f"Invalid output format at line {ln}: "
                    f"{line[:200]!r}"
                )

    if cur is not None:
        rows.append(cur)

    return rows


def compare(actual, rows, w):

    if len(actual) != len(rows):
        raise AssertionError(
            f"Row count mismatch: "
            f"{len(actual)} != {len(rows)}"
        )

    count = 0

    for ri, (a, row) in enumerate(
        zip(actual, rows)
    ):
        e = expected(row, w)

        if a["seq"] != ri:
            raise AssertionError(
                f"Row {ri}: sequence mismatch"
            )

        if a["decl"] != len(e):
            raise AssertionError(
                f"Row {ri}: declared chunk count mismatch"
            )

        if len(a["chunks"]) != len(e):
            raise AssertionError(
                f"Row {ri}: actual chunk count mismatch"
            )

        for ci, ((cid, vals), ev) in enumerate(
            zip(a["chunks"], e)
        ):
            if cid != ci:
                raise AssertionError(
                    f"Row {ri}, chunk {ci}: order mismatch"
                )

            if len(vals) != len(ev):
                raise AssertionError(
                    f"Row {ri}, chunk {ci}: sample count mismatch"
                )

            for j, (x, y) in enumerate(
                zip(vals, ev)
            ):
                if not math.isfinite(x):
                    raise AssertionError(
                        f"Non-finite output: "
                        f"row={ri}, chunk={ci}, index={j}"
                    )

                if abs(x - y) > TOL:
                    raise AssertionError(
                        f"Numeric mismatch: "
                        f"row={ri}, chunk={ci}, index={j}, "
                        f"actual={x}, expected={y}"
                    )

                count += 1

    return count


def invoke(exe, wd, inp, w, c, timeout=40):

    return subprocess.run(
        [
            str(Path(exe).resolve()),
            str(inp),
            str(w),
            str(c)
        ],
        cwd=wd,
        capture_output=True,
        text=True,
        timeout=timeout
    )


def valid(exe, rows, w, c, timeout=40):

    with tempfile.TemporaryDirectory(
        prefix="os2_expanded_"
    ) as d:

        wd = Path(d)

        inp = wd / "input.txt"
        out = wd / "output.txt"

        write_rows(inp, rows)

        p = invoke(
            exe,
            wd,
            inp,
            w,
            c,
            timeout
        )

        if p.returncode != 0:
            raise AssertionError(
                f"Program exit code: {p.returncode}\n"
                f"STDERR: {p.stderr}\n"
                f"STDOUT: {p.stdout}"
            )

        if not out.is_file():
            raise AssertionError(
                "output.txt missing"
            )

        actual = parse(out)

        count = compare(
            actual,
            rows,
            w
        )

        return count, actual
