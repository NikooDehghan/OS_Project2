
import math
import os
import subprocess
import sys
import tempfile
from pathlib import Path

from reference import reference


TOLERANCE = 1e-6
WINDOW_SIZE = 10
WORKER_LIMIT = 2


def make_rows():
    # Fewer than one complete window.
    row1 = [i / 10.0 for i in range(7)]

    # Two complete windows plus an incomplete tail.
    row2 = [((i % 21) - 10) / 20.0 for i in range(27)]

    # Outliers and multiple complete windows.
    row3 = [((i % 41) - 20) / 40.0 for i in range(55)]
    row3[3] = -9.0
    row3[48] = 9.0

    # More than four windows: exercises multiple batches.
    row4 = [((i % 101) - 50) / 100.0 for i in range(103)]
    row4[4] = -20.0
    row4[95] = 20.0

    # Constant values.
    row5 = [5.0] * 25

    return [row1, row2, row3, row4, row5]


def write_input(path, rows):
    with open(path, "w", encoding="ascii") as file:
        for row in rows:
            file.write(" ".join(f"{x:.12g}" for x in row))
            file.write("\n")


def parse_output(path):
    rows = []
    current = None

    with open(path, "r", encoding="ascii") as file:
        for line_number, line in enumerate(file, 1):
            parts = line.split()

            if not parts:
                continue

            if parts[0] == "ROW":
                if len(parts) != 3:
                    raise AssertionError(
                        f"Invalid ROW header at line {line_number}"
                    )

                if current is not None:
                    rows.append(current)

                sequence = int(parts[1])
                chunk_count = int(parts[2])

                current = {
                    "sequence": sequence,
                    "chunk_count": chunk_count,
                    "chunks": []
                }

            elif parts[0] == "CHUNK":
                if current is None:
                    raise AssertionError(
                        f"CHUNK without ROW at line {line_number}"
                    )

                chunk_id = int(parts[1])
                values = [float(x) for x in parts[2:]]

                current["chunks"].append((chunk_id, values))

            else:
                raise AssertionError(
                    f"Unknown output record at line {line_number}"
                )

    if current is not None:
        rows.append(current)

    return rows


def compare_output(actual, expected):
    if len(actual) != len(expected):
        raise AssertionError(
            f"Row count mismatch: {len(actual)} != {len(expected)}"
        )

    compared_values = 0

    for row_id, (actual_row, expected_row) in enumerate(
        zip(actual, expected)
    ):
        if actual_row["sequence"] != row_id:
            raise AssertionError(
                f"Incorrect sequence in row {row_id}"
            )

        if actual_row["chunk_count"] != len(expected_row):
            raise AssertionError(
                f"Chunk count mismatch in row {row_id}"
            )

        if len(actual_row["chunks"]) != len(expected_row):
            raise AssertionError(
                f"Missing chunks in row {row_id}"
            )

        for chunk_id, (actual_chunk, expected_chunk) in enumerate(
            zip(actual_row["chunks"], expected_row)
        ):
            actual_id, actual_values = actual_chunk

            if actual_id != chunk_id:
                raise AssertionError(
                    f"Incorrect chunk order in row {row_id}"
                )

            if len(actual_values) != len(expected_chunk):
                raise AssertionError(
                    f"Value count mismatch in row {row_id}, "
                    f"chunk {chunk_id}"
                )

            for index, (actual_value, expected_value) in enumerate(
                zip(actual_values, expected_chunk)
            ):
                if not math.isfinite(actual_value):
                    raise AssertionError("Non-finite output")

                error = abs(actual_value - expected_value)

                if error > TOLERANCE:
                    raise AssertionError(
                        f"Mismatch at row={row_id}, "
                        f"chunk={chunk_id}, index={index}: "
                        f"actual={actual_value}, "
                        f"expected={expected_value}, "
                        f"error={error}"
                    )

                compared_values += 1

    return compared_values



def main():
    if len(sys.argv) != 2:
        print("Usage: test_pipeline.py PATH_TO_EXECUTABLE")
        return 2

    executable = Path(sys.argv[1]).resolve()

    if not executable.is_file():
        print(f"Executable not found: {executable}")
        return 2

    rows = make_rows()

    with tempfile.TemporaryDirectory(
        prefix="os_project2_e2e_"
    ) as temporary_directory:

        workdir = Path(temporary_directory)
        input_path = workdir / "input.txt"
        output_path = workdir / "output.txt"

        # Test 1: Normal multi-row pipeline.
        write_input(input_path, rows)
        expected = reference(input_path, WINDOW_SIZE)

        result = subprocess.run(
            [
                str(executable),
                str(input_path),
                str(WINDOW_SIZE),
                str(WORKER_LIMIT)
            ],
            cwd=workdir,
            capture_output=True,
            text=True,
            timeout=60
        )

        if result.returncode != 0:
            raise AssertionError(result.stderr)

        actual = parse_output(output_path)
        compared = compare_output(actual, expected)

        print(f"[PASS] Normal pipeline: {compared} values")

        # Test 2: Empty input.
        input_path.write_text("", encoding="ascii")

        result = subprocess.run(
            [str(executable), str(input_path),
             str(WINDOW_SIZE), str(WORKER_LIMIT)],
            cwd=workdir,
            capture_output=True,
            text=True,
            timeout=60
        )

        if result.returncode != 0:
            raise AssertionError(
                f"Empty input failed: {result.stderr}"
            )

        if not output_path.is_file():
            raise AssertionError("Empty input produced no output file")

        if output_path.read_text(encoding="ascii") != "":
            raise AssertionError("Empty input produced non-empty output")

        print("[PASS] Empty input")

        # Test 3: Invalid input must preserve previous output.
        sentinel = "PREVIOUS_VALID_OUTPUT\n"
        output_path.write_text(sentinel, encoding="ascii")

        input_path.write_text(
            "1 2 3 invalid 5\n",
            encoding="ascii"
        )

        result = subprocess.run(
            [str(executable), str(input_path),
             str(WINDOW_SIZE), str(WORKER_LIMIT)],
            cwd=workdir,
            capture_output=True,
            text=True,
            timeout=60
        )

        if result.returncode == 0:
            raise AssertionError("Invalid input was accepted")

        if output_path.read_text(encoding="ascii") != sentinel:
            raise AssertionError(
                "Previous output was modified after failure"
            )

        print("[PASS] Invalid input rejected")
        print("[PASS] Previous output preserved")

        print()
        print("END-TO-END: PASS")

    return 0


if __name__ == "__main__":
    sys.exit(main())
