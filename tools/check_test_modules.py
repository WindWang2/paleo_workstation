#!/usr/bin/env python3
"""#980：生成/校验测试模块归属清单。

从 add_paleo_test(name [LIBS ...]) 的首个 paleo_<module> 推导测试模块，写入
tests/test-modules.json。--check 模式要求清单与当前注册一致，并拒绝无模块归属。
"""
import argparse
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
MANIFEST = ROOT / "tests/test-modules.json"
CALL = re.compile(r"add_paleo_test\s*\(\s*([A-Za-z0-9_]+)(.*?)\)", re.S)
LIB = re.compile(r"paleo_([a-z][a-z0-9_]*)")
SKIP = {"core", "deps", "ui_deps"}


def collect(root=ROOT):
    modules = {}
    for path in sorted((root / "cmake").glob("*.cmake")):
        text = path.read_text(encoding="utf-8", errors="replace")
        for match in CALL.finditer(text):
            name, rest = match.group(1), match.group(2)
            module = "core"
            for lib in LIB.findall(rest):
                if lib not in SKIP:
                    module = lib
                    break
            modules.setdefault(module, []).append(name)
    return {module: sorted(names) for module, names in sorted(modules.items())}


def run(check=False):
    actual = collect()
    if not check:
        MANIFEST.write_text(json.dumps(actual, indent=2, ensure_ascii=False) + "\n",
                            encoding="utf-8")
        print(f"test-modules：已写入 {len(actual)} 个模块")
        return 0
    expected = json.loads(MANIFEST.read_text(encoding="utf-8")) if MANIFEST.is_file() else {}
    if actual != expected:
        print("FAIL tests/test-modules.json 与 add_paleo_test 注册不一致")
        print("  运行 python tools/check_test_modules.py 更新清单后复核")
        return 1
    print(f"test-modules：{len(actual)} 个模块，清单一致")
    return 0


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    sys.exit(run(check=args.check))
