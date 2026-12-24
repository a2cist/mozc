"""Check generated spellings against unfiltered Mozc OSS dictionary rows.

Run from repository root after compiling tools/ime_typos/list_edits.cc with
-std=c++17 -Isrc and piping its output to this script. This approximates the
standard romanization table for lower-case test words, not a full IME session.
"""
from pathlib import Path
import csv
import sys


def table(path):
    rules = {}
    for row in csv.reader(path.open(encoding="utf-8"), delimiter="\t", quoting=csv.QUOTE_NONE):
        if len(row) >= 2:
            rules[row[0]] = (row[1], row[2] if len(row) > 2 else "")
    return rules


def convert(text, rules):
    result = ""
    for _ in range(2 * len(text) + 1):
        if not text:
            return result
        for n in range(min(6, len(text)), 0, -1):
            if text[:n] in rules:
                value, rest = rules[text[:n]]
                result += value
                text = rest + text[n:]
                break
        else:
            return ""
    return ""


def readings(lines, rules):
    queries = {}
    for line in lines:
        raw, spelling, score = line.strip().split("\t")
        bucket = queries.setdefault(raw, {})
        key = convert(spelling, rules)
        if key and all("ぁ" <= c <= "ゖ" for c in key) and int(score) < 1000:
            bucket[key] = min(bucket.get(key, 1000), int(score))
    return queries


def check(queries, files):
    assert len(queries) == 6
    targets = set().union(*(set(d) for d in queries.values()))
    hits = {}
    for path in files:
        with path.open(encoding="utf-8") as data:
            for line in data:
                if line.partition("\t")[0] not in targets:
                    continue
                key, _, _, cost, value, *_ = line.rstrip("\n").split("\t")
                hits.setdefault(key, []).append((int(cost), value))
    ok = True
    for raw, keys in queries.items():
        choices = sorted((score, cost, value, key) for key, score in keys.items()
                         for cost, value in hits.get(key, []))
        print(raw, len(keys), choices[:3])
        if not choices or choices[0][2:] != ("打ち間違い", "うちまちがい"):
            ok = False
    return ok


if __name__ == "__main__":
    base = Path("src/data")
    rules = table(base / "preedit/romanji-hiragana.tsv")
    files = sorted((base / "dictionary_oss").glob("dictionary0?.txt"))
    assert len(files) == 10
    sys.exit(0 if check(readings(sys.stdin, rules), files) else 1)
