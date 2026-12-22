#!/usr/bin/env python3
"""#980：生成/校验测试模块归属清单。

`MODULE` 显式归属优先；旧式 `add_paleo_test(name [LIBS ...])` 暂按首个
paleo_<module> 推导。`add_paleo_test_batch` 的 TESTS 也计入同一清单。
--check 要求清单与当前注册一致、每个测试只有一个模块 owner；verify-*.cmake
里的合成 CMake 文本不算注册。
"""
import argparse
import json
import re
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import build_gate_common as cmake_scan

ROOT = Path(__file__).resolve().parents[1]
MANIFEST = ROOT / "tests/test-modules.json"
LIB = re.compile(r"paleo_([a-z][a-z0-9_]*)")
SKIP = {"core", "deps", "ui_deps"}
KEYWORDS = {"LIBS", "SOURCES", "MODULE", "TESTS"}

if hasattr(sys.stdout, "reconfigure"):
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    sys.stderr.reconfigure(encoding="utf-8", errors="replace")


def parse_fields(tokens):
    """CMake 多值关键字 → 值列表；未知关键字外的位置参数忽略。"""
    out = {key: [] for key in KEYWORDS}
    mode = None
    for token in tokens:
        if token in KEYWORDS:
            mode = token
            continue
        if mode:
            out[mode].append(token)
    return out


def derive_module(fields):
    if fields["MODULE"]:
        return fields["MODULE"][0]
    for lib in fields["LIBS"]:
        match = LIB.search(lib)
        if match and match.group(1) not in SKIP:
            return match.group(1)
    return "core"


def cmake_files(root):
    root = Path(root)
    if (root / "CMakeLists.txt").is_file():
        yield root / "CMakeLists.txt"
    for path in sorted((root / "cmake").glob("*.cmake")):
        # verify-*.cmake 内含自检用合成 add_paleo_test 文本；不是构建注册面。
        if not path.name.startswith("verify-"):
            yield path


def collect(root=ROOT):
    """→ (modules, conflicts)。条件分支重复注册同名同模块测试只计一次。"""
    owner = {}
    conflicts = []
    root = Path(root)
    for path in cmake_files(root):
        text = path.read_text(encoding="utf-8", errors="replace")
        code, _comments = cmake_scan.mask_comments(text)
        for call, body, _sl, _el, _end in cmake_scan.iter_calls(
                code, ["add_paleo_test", "add_paleo_test_batch"]):
            tokens = body.split()
            if not tokens:
                continue
            fields = parse_fields(tokens[1:])
            if call == "add_paleo_test":
                tests = [tokens[0]]
                module = derive_module(fields)
            else:
                tests = fields["TESTS"]
                module = fields["MODULE"][0] if fields["MODULE"] else "core"
            for test in tests:
                old = owner.get(test)
                if old is not None and old != module:
                    conflicts.append((test, old, module, str(path.relative_to(root))))
                    continue
                owner[test] = module
    modules = {}
    for test, module in owner.items():
        modules.setdefault(module, []).append(test)
    return {module: sorted(names) for module, names in sorted(modules.items())}, conflicts


def print_conflicts(conflicts):
    for test, old, new, where in conflicts[:80]:
        print(f"FAIL 测试多重模块归属：{test} -> {old} / {new}（{where}）")


def write_manifest(modules, path=MANIFEST):
    path.write_text(json.dumps(modules, indent=2, ensure_ascii=False) + "\n",
                    encoding="utf-8")


def run(check=False):
    actual, conflicts = collect()
    if conflicts:
        print_conflicts(conflicts)
        return 1
    if not check:
        write_manifest(actual)
        print(f"test-modules：已写入 {len(actual)} 个模块 / "
              f"{sum(len(v) for v in actual.values())} 个测试")
        return 0
    expected = json.loads(MANIFEST.read_text(encoding="utf-8")) if MANIFEST.is_file() else {}
    if actual != expected:
        print("FAIL tests/test-modules.json 与测试注册不一致")
        print("  运行 python tools/check_test_modules.py 更新清单后复核")
        return 1
    print(f"test-modules：{len(actual)} 个模块 / "
          f"{sum(len(v) for v in actual.values())} 个测试，清单一致且归属唯一")
    return 0


def selftest():
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        (root / "cmake").mkdir()
        (root / "cmake/extra-fixture.cmake").write_text(
            "# add_paleo_test(tst_commented LIBS paleo_ui)\n"
            "add_paleo_test(tst_plain LIBS paleo_core paleo_io)\n"
            "add_paleo_test(tst_explicit LIBS paleo_ui MODULE algorithms)\n"
            "if(COND)\n"
            "  add_paleo_test(tst_cond LIBS paleo_workflow)\n"
            "else()\n"
            "  add_paleo_test(tst_cond LIBS paleo_workflow)\n"
            "endif()\n"
            "add_paleo_test_batch(tst_io_batch\n"
            "  MODULE io\n"
            "  LIBS paleo_io\n"
            "  TESTS tst_batch_a tst_batch_b)\n",
            encoding="utf-8")
        # verify-* 是合成 CMake 文本，不算注册（#979 同款扫描口径）。
        (root / "cmake/verify-fixture.cmake").write_text(
            "add_paleo_test(tst_synthetic LIBS paleo_services)\n", encoding="utf-8")
        modules, conflicts = collect(root)
        assert not conflicts, conflicts
        assert modules.get("io") == ["tst_batch_a", "tst_batch_b", "tst_plain"], modules
        assert modules.get("algorithms") == ["tst_explicit"], modules
        assert modules.get("workflow") == ["tst_cond"], modules
        assert "tst_commented" not in sum(modules.values(), [])
        assert "tst_synthetic" not in sum(modules.values(), [])

        (root / "cmake/extra-conflict.cmake").write_text(
            "add_paleo_test(tst_plain LIBS paleo_services)\n", encoding="utf-8")
        _modules, conflicts = collect(root)
        assert conflicts and conflicts[0][0] == "tst_plain", conflicts
    print("check_test_modules selftest: OK")
    return 0


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--selftest", action="store_true")
    args = parser.parse_args()
    if args.selftest:
        sys.exit(selftest())
    sys.exit(run(check=args.check))
