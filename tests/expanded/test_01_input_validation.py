
from pathlib import Path
import tempfile
import sys

from common import invoke


def main(exe):
    with tempfile.TemporaryDirectory() as d:
        wd = Path(d)
        inp = wd / "in.txt"

        # Valid numeric syntax and whitespace.
        inp.write_text(
            "\n 1\t-2.5 .75 4e-2 \n\n",
            encoding="ascii"
        )

        p = invoke(exe, wd, inp, 10, 2)

        assert p.returncode == 0, (
            f"STDOUT: {p.stdout}\nSTDERR: {p.stderr}"
        )

        print("[PASS] Valid syntax, whitespace and blank lines")

        # Invalid numeric tokens.
        for token in (
            "12abc", "1,2", "NaN", "nan",
            "inf", "Infinity", "0x10", "0x1p2",
            "--1", ".", "1e", "1e-9999"
        ):
            inp.write_text(
                f"1 2 {token} 4\n",
                encoding="ascii"
            )

            p = invoke(exe, wd, inp, 10, 2)

            assert p.returncode != 0, (
                f"Invalid token accepted: {token}"
            )

            print(f"[PASS] Rejected token: {token}")

        # Exactly 100000 samples.
        inp.write_text(
            " ".join(["1"] * 100000) + "\n",
            encoding="ascii"
        )

        p = invoke(exe, wd, inp, 44100, 4, 90)
        assert p.returncode == 0, p.stderr

        print("[PASS] Exactly 100000 samples")

        # More than 100000 samples.
        inp.write_text(
            " ".join(["1"] * 100001) + "\n",
            encoding="ascii"
        )

        p = invoke(exe, wd, inp, 44100, 4, 90)
        assert p.returncode != 0

        print("[PASS] Rejected 100001 samples")

        # Numeric magnitude boundaries.
        for token, should_pass in (
            ("1e100", True),
            ("-1e100", True),
            ("1.0001e100", False),
            ("-1.0001e100", False),
            ("1e9999", False)
        ):
            inp.write_text(
                token + "\n",
                encoding="ascii"
            )

            p = invoke(exe, wd, inp, 10, 1)

            assert (p.returncode == 0) == should_pass, (
                f"Unexpected result for {token}: {p.stderr}"
            )

            print(f"[PASS] Numeric boundary: {token}")

        # Empty input file.
        inp.write_text("", encoding="ascii")

        p = invoke(exe, wd, inp, 10, 1)

        assert p.returncode == 0, p.stderr
        assert (wd / "output.txt").read_bytes() == b""

        print("[PASS] Empty input file")

        # Missing input file.
        p = invoke(exe, wd, wd / "missing.txt", 10, 1)

        assert p.returncode != 0

        print("[PASS] Missing input file")

    print("\nGROUP 1: PASS")


if __name__ == "__main__":
    main(sys.argv[1])
