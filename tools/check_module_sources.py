#!/usr/bin/env python3
"""#979：生成/校验模块源码清单。

extra-*.cmake 仍可承载并行挂点，但每个 paleo_<module> 的源码归属必须能从
cmake/module-sources.json 这一个入口枚举。清单由本脚本从 target_sources()
调用生成；--check 模式要求仓库内清单与当前挂点完全一致。
"""
import argparse
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
MANIFEST = ROOT / "cmake/module-sources.json"
CALL = re.compile(
    r"target_sources\s*\(\s*(paleo_[a-z0-9_]+)\s+(?:PRIVATE|PUBLIC|INTERFACE)?\s*(.*?)\)",
    re.S | re.I)
SOURCE = re.compile(r"src/[A-Za-z0-9_./-]+\.(?:cpp|h)")


def collect(root=ROOT):
    modules = {}
    for path in sorted((root / "cmake").glob("extra-*.cmake")):
        text = path.read_text(encoding="utf-8", errors="replace")
        for match in CALL.finditer(text):
            module = match.group(1)
            sources = SOURCE.findall(match.group(2))
            if not sources:
                continue
            modules.setdefault(module, set()).update(sources)
    return {module: sorted(sources) for module, sources in sorted(modules.items())}


def load(path=MANIFEST):
    if not path.is_file():
        return {}
    return json.loads(path.read_text(encoding="utf-8"))


def run(root=ROOT, check=False):
    actual = collect(root)
    if not check:
        MANIFEST.write_text(json.dumps(actual, indent=2, ensure_ascii=False) + "\n",
                            encoding="utf-8")
        print(f"module-sources：已写入 {len(actual)} 个模块")
        return 0
    expected = load()
    if actual != expected:
        print("FAIL cmake/module-sources.json 与 extra-*.cmake 不一致")
        print("  运行 python tools/check_module_sources.py 更新清单后复核")
        return 1
    duplicates = {}
    owners = {}
    for module, sources in actual.items():
        for source in sources:
            owners.setdefault(source, []).append(module)
    for source, modules in owners.items():
        if len(modules) > 1:
            duplicates[source] = modules
    if duplicates:
        print(f"FAIL 同一源文件登记到多个模块：{len(duplicates)} 个")
        for source, modules in sorted(duplicates.items())[:40]:
            print("  -", source, "->", ", ".join(modules))
        return 1
    print(f"module-sources：{len(actual)} 个模块，清单一致，无跨模块重复源码")
    return 0


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    sys.exit(run(check=args.check))
