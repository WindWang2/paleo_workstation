#!/usr/bin/env python3
# 永久跳过原因闸（#1128）：tests 里的 QSKIP / QEXPECT_FAIL 若没有原因类别，
# 不得再无声增加。类别写在跳过文本里：
#   [env] [data] [platform] [gl] [optional] [known]
# 存量未分类调用冻结在 tools/qskip-reason-baseline.txt（path:sha16:count），
# 只缩不涨。本闸不把跳过记成通过，也不删除断言。
#
#   check_qskip_reasons.py [--root PATH] [--baseline PATH] [--strict]
#   check_qskip_reasons.py --selftest
"""永久跳过必须带原因类别；存量未分类调用只缩不涨。"""
import argparse
import hashlib
import re
import sys
import tempfile
from pathlib import Path

if hasattr(sys.stdout, "reconfigure"):
    sys.stdout.reconfigure(errors="replace")
    sys.stderr.reconfigure(errors="replace")

REPO = Path(__file__).resolve().parents[1]
BASELINE = REPO / "tools" / "qskip-reason-baseline.txt"
CATEGORIES = ("env", "data", "platform", "gl", "optional", "known")
CAT_RE = re.compile(r"\[(?:env|data|platform|gl|optional|known)\]")
CALL_RE = re.compile(r"\b(?:QSKIP|QEXPECT_FAIL)\s*\(")


def iter_skip_calls(text):
    """Yield each QSKIP/QEXPECT_FAIL call, parentheses balanced."""
    for match in CALL_RE.finditer(text):
        i = match.end()
        depth = 1
        while i < len(text) and depth:
            ch = text[i]
            if ch == "(":
                depth += 1
            elif ch == ")":
                depth -= 1
            i += 1
        yield text[match.start():i]


def uncategorized_skips(text):
    out = []
    for body in iter_skip_calls(text):
        if not CAT_RE.search(body):
            out.append(re.sub(r"\s+", " ", body).strip())
    return out


def collect(root):
    """→ {rel_posix: (sha16, count)} for files that still have uncategorized skips."""
    out = {}
    tests = Path(root) / "tests"
    if not tests.is_dir():
        return out
    for path in sorted(tests.rglob("*.cpp")):
        if not path.is_file():
            continue
        text = path.read_text(encoding="utf-8", errors="replace")
        skips = uncategorized_skips(text)
        if not skips:
            continue
        blob = "\n".join(skips)
        sha = hashlib.sha256(blob.encode("utf-8")).hexdigest()[:16]
        rel = str(path.relative_to(root)).replace("\\", "/")
        out[rel] = (sha, len(skips))
    return out


def load_baseline(path):
    """→ {path: (sha16, count)}。行格式 `path:sha16:count`。"""
    entries = {}
    p = Path(path)
    if not p.is_file():
        return entries
    for line in p.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        parts = line.split(":")
        if len(parts) != 3 or not re.fullmatch(r"[0-9a-f]{16}", parts[1]) or not parts[2].isdigit():
            continue
        entries[parts[0]] = (parts[1], int(parts[2]))
    return entries


def run(root, baseline_path, strict=False):
    baseline = load_baseline(baseline_path)
    cur = collect(root)
    new, grown, changed, shrink = [], [], [], []
    for rel in sorted(cur):
        sha, count = cur[rel]
        frozen = baseline.get(rel)
        if frozen is None:
            new.append((rel, count))
        else:
            fsha, fcount = frozen
            if count > fcount:
                grown.append((rel, count, fcount))
            elif count < fcount or sha != fsha and count == fcount:
                if count < fcount:
                    shrink.append((rel, count, fcount))
                else:
                    changed.append((rel, sha, fsha))
            elif sha != fsha:
                changed.append((rel, sha, fsha))
    gone = sorted(set(baseline) - set(cur))
    for rel, count in new:
        print(f"FAIL {rel} 新增 {count} 处未分类 QSKIP/QEXPECT_FAIL——"
              f"永久跳过须带原因类别 [{' | '.join(CATEGORIES)}]")
    for rel, count, frozen in grown:
        print(f"FAIL {rel} 未分类跳过 {count} > baseline {frozen}——只缩不涨")
    for rel, sha, fsha in changed:
        print(f"FAIL {rel} 未分类跳过文本已变（{fsha} → {sha}）——"
              f"新增或改写未分类跳过；带上类别后按可收缩更新 baseline")
    for rel, count, frozen in shrink:
        print(f"NOTE {rel} 未分类跳过 {count} < 冻结 {frozen}——可收紧 baseline")
    for rel in gone:
        print(f"NOTE baseline 可收缩：{rel}（已无未分类跳过，请删除该行）")
    print(f"qskip-reasons：未分类文件 {len(cur)}，baseline {len(baseline)}，"
          f"新增 {len(new)}，回升 {len(grown)}，文本变化 {len(changed)}，"
          f"可收紧 {len(shrink)}，可收缩 {len(gone)}。"
          f"类别：{' '.join('[' + c + ']' for c in CATEGORIES)}。")
    rc = 0
    if new or grown or changed:
        rc = 1
    if strict and (shrink or gone):
        print("--strict：baseline 有可收紧/可收缩条目——同步更新基线再合入。")
        rc = 1
    return rc


def selftest():
    cases = []

    def check(desc, files, baseline_text, strict, want):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            for rel, content in files.items():
                p = root / rel
                p.parent.mkdir(parents=True, exist_ok=True)
                p.write_text(content, encoding="utf-8")
            bl = root / "bl.txt"
            bl.write_text(baseline_text, encoding="utf-8")
            import contextlib
            import io as _io
            with contextlib.redirect_stdout(_io.StringIO()):
                rc = run(root, bl, strict=strict)
        cases.append((desc, rc, want))

    bare = 'void t() { QSKIP("no reason"); }\n'
    tagged = 'void t() { QSKIP("[env] PALEO_REAL_PROJECT_AREA unset"); }\n'
    two = 'void t() { QSKIP("a"); QSKIP("b"); }\n'
    cur = collect  # hash via a tiny tree
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        (root / "tests").mkdir()
        (root / "tests" / "a.cpp").write_text(bare, encoding="utf-8")
        sha, count = collect(root)["tests/a.cpp"]
    frozen = f"tests/a.cpp:{sha}:{count}\n"
    check("带类别全绿", {"tests/a.cpp": tagged}, "# empty\n", True, 0)
    check("新未分类红", {"tests/a.cpp": bare}, "# empty\n", False, 1)
    check("冻结等值严格绿", {"tests/a.cpp": bare}, frozen, True, 0)
    check("条数回升红", {"tests/a.cpp": two}, frozen, False, 1)
    check("分类后可收缩非严格绿", {"tests/a.cpp": tagged}, frozen, False, 0)
    check("分类后可收缩严格红", {"tests/a.cpp": tagged}, frozen, True, 1)
    # 同条数改写文本：必须红（不能用改措辞藏一条新跳过）。
    rewritten = 'void t() { QSKIP("different bare skip"); }\n'
    check("同条数改写红", {"tests/a.cpp": rewritten}, frozen, False, 1)
    failures = [f"{d}: rc={r} 期望 {w}" for d, r, w in cases if r != w]
    if failures:
        for item in failures:
            print("SELFTEST FAIL", item)
        return 1
    print(f"check_qskip_reasons selftest: PASS（{len(cases)} 夹具）")
    return 0


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--root", default=str(REPO))
    ap.add_argument("--baseline", default=str(BASELINE))
    ap.add_argument("--strict", action="store_true")
    ap.add_argument("--selftest", action="store_true")
    args = ap.parse_args(argv)
    if args.selftest:
        return selftest()
    return run(Path(args.root), Path(args.baseline), strict=args.strict)


if __name__ == "__main__":
    sys.exit(main())
