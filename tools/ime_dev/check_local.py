"""Compile the independent IME regression tests and report only outcomes.

This does not test the integrated Mozc engine or Windows binaries.
Run from anywhere; requires Python 3 and a C++17 compiler.
"""
from pathlib import Path
import argparse
import json
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
TESTS = ("compound_history", "name_index", "romaji_typo_score", "prediction_diversity")


def execute(args, timeout=60):
    try:
        p = subprocess.run(args, cwd=ROOT, capture_output=True, text=True,
                           errors="replace", timeout=timeout)
        return p.returncode, (p.stdout + p.stderr)[-3000:]
    except subprocess.TimeoutExpired:
        return 124, "Timed out"
    except OSError as e:
        return 127, str(e)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compiler", default="g++")
    ns = parser.parse_args()
    compiler = shutil.which(ns.compiler)
    if not compiler:
        print(json.dumps({"error": "C++ compiler unavailable"}))
        return 2
    results = []
    with tempfile.TemporaryDirectory(prefix="ime-tests-") as temp:
        for test in TESTS:
            output = Path(temp) / (test + ".exe")
            code, log = execute([compiler, "-std=c++17", "-O2", "-Wall", "-Wextra",
                                 "-Werror", "-Isrc", f"src/rewriter/{test}_test.cc",
                                 "-o", str(output)])
            stage = "compile"
            if code == 0:
                stage = "test"
                code, log = execute([str(output)])
            results.append({"test": test, "stage": stage,
                            "exit": code, "summary": log.strip()})
    print(json.dumps({"scope": "standalone", "results": results}, ensure_ascii=False))
    return int(any(r["exit"] for r in results))


if __name__ == "__main__":
    raise SystemExit(main())
