#!/usr/bin/env python3
# 随包许可覆盖闸（#967）：根 LICENSE/NOTICE 必须存在且项目许可口径一致；
# 打包脚本拷进 share/paleo/licenses/<组件> 的组件，NOTICE.md 必须点名。
#
#   check_notice_coverage.py [--root PATH]
#   check_notice_coverage.py --selftest
"""项目许可与随包组件 NOTICE 覆盖检查。"""
import argparse
import re
import sys
import tempfile
from pathlib import Path

if hasattr(sys.stdout, "reconfigure"):
    sys.stdout.reconfigure(errors="replace")
    sys.stderr.reconfigure(errors="replace")

REPO = Path(__file__).resolve().parents[1]
DEST_RE = re.compile(r"share/paleo/licenses/([A-Za-z0-9_-]+)")
PACKAGE_SCRIPTS = (
    "tools/package_portable.py",
    "tools/package_runtime_linux.py",
)


def components_in(text):
    return sorted(set(DEST_RE.findall(text)))


def missing_components(package_texts, notice_text):
    notice = notice_text.casefold()
    missing = []
    for name in components_in("\n".join(package_texts)):
        if name.casefold() not in notice:
            missing.append(name)
    return missing


def run(root):
    root = Path(root)
    texts = []
    for rel in PACKAGE_SCRIPTS:
        path = root / rel
        if not path.is_file():
            print(f"FAIL 缺少打包脚本 {rel}")
            return 1
        texts.append(path.read_text(encoding="utf-8", errors="replace"))
    license_path = root / "LICENSE"
    if not license_path.is_file():
        print("FAIL 缺少根 LICENSE")
        return 1
    license_text = license_path.read_text(encoding="utf-8", errors="replace")
    if "GNU AFFERO GENERAL PUBLIC LICENSE" not in license_text or "Version 3, 19 November 2007" not in license_text:
        print("FAIL 根 LICENSE 不是 AGPL-3.0 全文")
        return 1
    notice_path = root / "NOTICE.md"
    if not notice_path.is_file():
        print("FAIL 缺少 NOTICE.md")
        return 1
    notice = notice_path.read_text(encoding="utf-8", errors="replace")
    if "AGPL-3.0-only" not in notice or "LICENSE" not in notice:
        print("FAIL NOTICE.md 未声明 AGPL-3.0-only 或未指向根 LICENSE")
        return 1
    found = components_in("\n".join(texts))
    missing = missing_components(texts, notice)
    for name in missing:
        print(f"FAIL 随包组件 `{name}`（share/paleo/licenses/{name}）在 NOTICE.md 无条目")
    print(f"notice-coverage：项目 AGPL-3.0-only；随包组件 {len(found)}，缺条目 {len(missing)}。")
    return 1 if missing else 0


def selftest():
    cases = []

    def check(desc, scripts, notice, want):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "tools").mkdir()
            for name, text in scripts.items():
                (root / "tools" / name).write_text(text, encoding="utf-8")
            (root / "LICENSE").write_text(
                "GNU AFFERO GENERAL PUBLIC LICENSE\nVersion 3, 19 November 2007\n",
                encoding="utf-8")
            (root / "NOTICE.md").write_text(notice, encoding="utf-8")
            # run() reads the fixed script names; map the two required files.
            import contextlib
            import io as _io
            with contextlib.redirect_stdout(_io.StringIO()):
                rc = run(root)
        cases.append((desc, rc, want))

    both = {
        "package_portable.py": 'files.copy(src, "share/paleo/licenses/freexl/NOTICE.txt", "source")\n',
        "package_runtime_linux.py": 'destination = "share/paleo/licenses/deb/pkg/copyright"\n',
    }
    agpl = "项目采用 AGPL-3.0-only，见 LICENSE。\n"
    check("两条都在绿", both, agpl + "FreeXL 与 deb 闭包。\n", 0)
    check("缺 freexl 红", both, agpl + "只有 deb。\n", 1)
    check("大小写可匹配", both, agpl + "FREEXL 与 DEB。\n", 0)
    empty = {
        "package_portable.py": "no license dest\n",
        "package_runtime_linux.py": "no license dest\n",
    }
    check("无随包目标绿", empty, agpl, 0)
    check("缺项目许可声明红", empty, "只有第三方条目。\n", 1)
    failures = [f"{d}: rc={r} 期望 {w}" for d, r, w in cases if r != w]
    if failures:
        for item in failures:
            print("SELFTEST FAIL", item)
        return 1
    print(f"check_notice_coverage selftest: PASS（{len(cases)} 夹具）")
    return 0


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--root", default=str(REPO))
    ap.add_argument("--selftest", action="store_true")
    args = ap.parse_args(argv)
    if args.selftest:
        return selftest()
    return run(Path(args.root))


if __name__ == "__main__":
    sys.exit(main())
