#!/usr/bin/env python3
"""环境债红名单检查器（方向 81 防回归；#475 起并管文档化红项分诊）。

按 tools/env_redset.json 给一次 ctest 结果分类：
  EXEMPT     名单内 status=exempt、路线匹配、且 QtTest 输出里每条 FAIL! 都命中
             expect_fail —— 放行（门槛不动，只认指定的预算型断言）。
  REGRESSED  名单内 status=fixed 的项又红了 —— 已修环境债回归。
  UNEXPECTED 名单外的红，或 exempt 项红得不对（别的断言 / 崩溃 / 无输出 /
             路线不在 routes）。
  STALE      exempt 项本轮通过 —— 名单可删此条（--strict 下按失败算）。
  DOCUMENTED 名单外但登记在 tools/documented_redset.json（#475 文档化红项）
             的红 —— 已知债分诊呈现（owner/reason/review_due 在案），不计入
             不放行集合；这是「文档化红项」与偶发抖动的分流通道，不是豁免
             预算断言的旁门（豁免仍只走 env_redset.json 的 expect_fail 口径）。
退出码：0 = 无 REGRESSED/UNEXPECTED（--strict 另要求无 STALE），1 = 有。
--validate 同时钉 documented_redset.json 结构 + 测试名注册 + 复审日期未过期
（过期即红——文档化红项必须按季复审，不许登记后无人问津）。

用法：
  python3 tools/check_env_redset.py --build BUILD [--route localdeps]
         [--junit BUILD/Testing/ctest-junit.xml] [--emit-unexpected FILE] [--strict]
  python3 tools/check_env_redset.py --validate     # 名单结构 + 测试名在 CMake 中注册
  python3 tools/check_env_redset.py --selftest
  python3 tools/check_env_redset.py --build RUN2 --compare-build RUN1 --route localdeps
    # 每个 RUN 保存自己的 Testing/ctest-junit.xml 与 qtest-first-run/；
    # 双遍范围相同、16 项齐全、至少 10 个 fixed 项连续通过，无未豁免红。
失败集来源：--junit（全量通过/失败/跳过）优先，否则
BUILD/Testing/Temporary/LastTestsFailed.log；QtTest 输出取
BUILD/Testing/qtest-first-run/<test>.txt（add_paleo_test 的 -o 落点）。
"""
import argparse
import contextlib
import datetime
import io
import json
import re
import sys
import tempfile
import xml.etree.ElementTree as ET
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import build_gate_common as cmake_scan

REPO = Path(__file__).resolve().parents[1]
DEFAULT_LIST = REPO / "tools" / "env_redset.json"
DEFAULT_DOC = REPO / "tools" / "documented_redset.json"
STATUSES = ("fixed", "exempt")
DOC_STATUSES = ("documented",)
# #501：豁免项复审周期（天）——超期只提示不红，避免一次性全国红；到期提示进
# CI annotation，迫使逐项重估（出名单或更新 reviewed_utc）。
REVIEW_DUE_DAYS = 120
FAIL_LINE = re.compile(r"^FAIL!\s+:\s+(.*)$")
CRASH = re.compile(r"Received signal|Caught unhandled exception|QFATAL|\*\*\*Exception|ASSERT failure", re.I)
UNSAFE_CTEST = re.compile(r"timeout|segfault|exception|aborted|killed|bad command|not run", re.I)


class Fail(Exception):
    pass


def load_list(path):
    data = json.loads(Path(path).read_text(encoding="utf-8"))
    errors = []
    cats = data.get("categories", {})
    seen = set()
    for i, e in enumerate(data.get("entries", [])):
        where = f"entries[{i}] {e.get('test', '?')}"
        if not e.get("test"):
            errors.append(f"{where}: 缺 test")
        if e.get("test") in seen:
            errors.append(f"{where}: 重复")
        seen.add(e.get("test"))
        if e.get("category") not in cats:
            errors.append(f"{where}: category {e.get('category')!r} 不在 categories")
        if e.get("status") not in STATUSES:
            errors.append(f"{where}: status 必须是 {STATUSES}")
        if e.get("status") == "fixed" and not e.get("fix"):
            errors.append(f"{where}: fixed 项须写 fix")
        if e.get("status") == "exempt":
            if not e.get("routes") or not e.get("reason"):
                errors.append(f"{where}: exempt 项须写 routes 与 reason")
            # #501：豁免须带复审日期——否则名单只增不减，豁免面无限扩大而无人再审。
            reviewed = e.get("reviewed_utc")
            if not reviewed:
                errors.append(f"{where}: exempt 项须写 reviewed_utc（YYYY-MM-DD，用于到期复审）")
            else:
                try:
                    datetime.date.fromisoformat(str(reviewed))
                except ValueError:
                    errors.append(f"{where}: reviewed_utc {reviewed!r} 非 ISO 日期（YYYY-MM-DD）")
            pats = e.get("expect_fail") or []
            if not pats:
                errors.append(f"{where}: exempt 项须写 expect_fail（不许无条件豁免）")
            for p in pats:
                try:
                    rx = re.compile(p)
                except re.error as ex:
                    errors.append(f"{where}: expect_fail 正则非法 {p!r}: {ex}")
                    continue
                if rx.search("") is not None:
                    errors.append(f"{where}: expect_fail {p!r} 匹配空串——等于无条件豁免")
    if errors:
        raise Fail("名单结构错误：\n  " + "\n  ".join(errors))
    return {e["test"]: e for e in data["entries"]}


def load_documented(path=DEFAULT_DOC):
    """#475 / #965 文档化红项名单 → {test: entry}；结构非法/无形态约束一律 Fail。"""
    if not Path(path).is_file():
        # 分诊名单是可选机制：文件缺省 = 无文档化红项（不是错误）。
        return {}
    data = json.loads(Path(path).read_text(encoding="utf-8"))
    errors = []
    cats = data.get("categories", {})
    seen = set()
    for i, e in enumerate(data.get("entries", [])):
        where = f"entries[{i}] {e.get('test', '?')}"
        if not e.get("test"):
            errors.append(f"{where}: 缺 test")
        if e.get("test") in seen:
            errors.append(f"{where}: 重复")
        seen.add(e.get("test"))
        if e.get("category") not in cats:
            errors.append(f"{where}: category {e.get('category')!r} 不在 categories")
        if e.get("status") not in DOC_STATUSES:
            errors.append(f"{where}: status 必须是 {DOC_STATUSES}")
        for k in ("owner", "reason", "review_due"):
            if not e.get(k):
                errors.append(f"{where}: 缺 {k}")
        if e.get("review_due"):
            try:
                datetime.date.fromisoformat(str(e["review_due"]))
            except ValueError:
                errors.append(f"{where}: review_due 须为合法 YYYY-MM-DD 日期")
        # #965：documented 条目必须显式声明 forbid_crash=true 且提供非空、非通配 expect_fail
        if e.get("forbid_crash") is not True:
            errors.append(f"{where}: documented 项须显式设置 forbid_crash=true（禁止崩溃/超时放行，#965）")
        pats = e.get("expect_fail") or []
        if not isinstance(pats, list) or not pats:
            errors.append(f"{where}: documented 项须写非空 expect_fail（不许无条件放行，#965）")
        else:
            for p in pats:
                try:
                    rx = re.compile(p)
                except re.error as ex:
                    errors.append(f"{where}: expect_fail 正则非法 {p!r}: {ex}")
                    continue
                if rx.search("") is not None:
                    errors.append(f"{where}: expect_fail {p!r} 匹配空串——等于无条件放行（#965）")
    if errors:
        raise Fail("文档化红项名单结构错误：\n  " + "\n  ".join(errors))
    return {e["test"]: e for e in data["entries"]}


def documented_overdue(entries, today=None):
    today = today or datetime.date.today()
    out = []
    for test, e in sorted(entries.items()):
        try:
            due = datetime.date.fromisoformat(str(e["review_due"]))
        except ValueError:
            continue  # 结构校验另行抓
        if due < today:
            out.append((test, e["review_due"]))
    return out


def _review_overdue(reviewed):
    """exempt 项复审是否超期（#501）。缺字段/解析失败返回 False——
    结构错误由 --validate 兜（不在此重复报）。"""
    if not reviewed:
        return False
    try:
        d = datetime.date.fromisoformat(str(reviewed))
    except ValueError:
        return False
    return (datetime.date.today() - d).days > REVIEW_DUE_DAYS


def results_from_junit(path):
    """→ {test: 'pass'|'fail'|'unsafe'|'skip'}，崩溃/超时不得套预算豁免。"""
    out = {}
    for tc in ET.parse(path).getroot().iter("testcase"):
        name = tc.get("name")
        if not name or "\n" in name or "\r" in name or name in out:
            raise Fail(f"JUnit 测试名称无效或重复：{name!r}")
        status = (tc.get("status") or "").lower()
        if tc.find("failure") is not None or tc.find("error") is not None or status == "fail":
            failures = [*tc.findall("failure"), *tc.findall("error")]
            detail = " ".join(str(f.attrib) + " " + (f.text or "") for f in failures)
            out[name] = "unsafe" if UNSAFE_CTEST.search(detail) else "fail"
        elif tc.find("skipped") is not None or status in ("notrun", "disabled"):
            out[name] = "skip"
        else:
            out[name] = "pass"
    if not out:
        raise Fail(f"JUnit 没有测试结果：{path}")
    return out


def results_from_lastfailed(build):
    log = Path(build) / "Testing" / "Temporary" / "LastTestsFailed.log"
    out = {}
    if log.is_file():
        for line in log.read_text(encoding="utf-8", errors="replace").splitlines():
            if ":" in line:
                out[line.split(":", 1)[1].strip()] = "fail"
    return out


def qtest_fail_lines(build, test):
    """→ (FAIL! 消息列表, 输出是否完整)。无输出/崩溃标记 → 不完整。"""
    f = Path(build) / "Testing" / "qtest-first-run" / f"{test}.txt"
    if not f.is_file():
        return [], False
    text = f.read_text(encoding="utf-8", errors="replace")
    fails = [m.group(1) for line in text.splitlines() if (m := FAIL_LINE.match(line))]
    complete = "Totals:" in text and not CRASH.search(text)
    return fails, complete


def classify(entries, results, build, route, documented=None):
    """→ [(kind, test, detail)]，kind ∈ EXEMPT/REGRESSED/UNEXPECTED/STALE/DOCUMENTED"""
    report = []
    documented = documented or {}
    for test, state in sorted(results.items()):
        e = entries.get(test)
        if state in ("fail", "unsafe"):
            if e is None:
                if test in documented:
                    d = documented[test]
                    # #965：documented 条目按 expect_fail / forbid_crash 形态严格校验；
                    # 崩溃/超时/无输出/失败形态变化一律判 UNEXPECTED（红），不放行。
                    if d.get("forbid_crash", True) and state == "unsafe":
                        report.append(("UNEXPECTED", test,
                                       f"[{d['category']}] 文档化红项禁止崩溃/超时放行（forbid_crash=true，#965）"))
                    else:
                        fails, complete = qtest_fail_lines(build, test)
                        pats = [re.compile(p) for p in d["expect_fail"]]
                        odd = [m for m in fails if not any(p.search(m) for p in pats)]
                        if not complete or not fails:
                            report.append(("UNEXPECTED", test,
                                           f"[{d['category']}] 文档化红项 QtTest 输出缺失/不完整/崩溃——禁止放行（#965）"))
                        elif odd:
                            report.append(("UNEXPECTED", test,
                                           f"[{d['category']}] 文档化红项失败形态变化（非预期断言）：{odd[0][:160]}"))
                        else:
                            report.append(("DOCUMENTED", test,
                                           f"[{d['category']}] {d['reason'][:120]}"
                                           f"（owner {d['owner']}，复审 {d['review_due']}）"))
                else:
                    report.append(("UNEXPECTED", test, "不在环境债名单"))
            elif e["status"] == "fixed":
                report.append(("REGRESSED", test, f"[{e['category']}] 已修：{e['fix']}"))
            elif route not in e["routes"]:
                report.append(("UNEXPECTED", test,
                               f"[{e['category']}] 豁免只限路线 {e['routes']}，本轮路线 {route!r}"))
            elif state == "unsafe":
                report.append(("UNEXPECTED", test, "CTest 超时/崩溃/启动失败，禁止预算豁免"))
            else:
                fails, complete = qtest_fail_lines(build, test)
                pats = [re.compile(p) for p in e["expect_fail"]]
                odd = [m for m in fails if not any(p.search(m) for p in pats)]
                if not complete or not fails:
                    report.append(("UNEXPECTED", test,
                                   f"[{e['category']}] QtTest 输出缺失/不完整/崩溃——豁免只认预算断言"))
                elif odd:
                    report.append(("UNEXPECTED", test,
                                   f"[{e['category']}] 非预期断言：{odd[0][:160]}"))
                else:
                    report.append(("EXEMPT", test, f"[{e['category']}] {e['reason']}"))
        elif state == "pass" and e is not None and e["status"] == "exempt":
            report.append(("STALE", test, f"[{e['category']}] 本轮通过——名单可删此条"))
    return report


def perf_labeled_tests(labels_cmake=None):
    """解析 cmake/paleo-test-labels.cmake 中的 _paleo_perf_tests 集合（#965）。"""
    path = Path(labels_cmake) if labels_cmake else REPO / "cmake" / "paleo-test-labels.cmake"
    text = path.read_text(encoding="utf-8", errors="replace")
    m = re.search(r"set\(\s*_paleo_perf_tests\b(.*?)\)", text, re.S)
    if not m:
        raise Fail(f"找不到 _paleo_perf_tests 定义：{path}")
    body = "\n".join(line.split("#", 1)[0] for line in m.group(1).splitlines())
    return set(re.findall(r"[A-Za-z0-9_]+", body))


def validate_documented_not_perf(documented, labels_cmake=None):
    """#965：documented_redset 服务于必过车道（-LE perf），不得残留 perf 标签死条目。"""
    perf_set = perf_labeled_tests(labels_cmake)
    dead = sorted(t for t in documented if t in perf_set)
    if dead:
        raise Fail(f"documented_redset 包含 perf 标签条目（必过车道 -LE perf 下无效）：{dead}")


TEST_CALL_KEYWORDS = {"LIBS", "SOURCES", "MODULE", "TESTS"}


def registered_cmake_tests(root=REPO):
    """CMake 静态注册名并集：add_paleo_test / add_paleo_test_batch TESTS / add_test。
    verify-*.cmake 里的合成 CMake 文本不算注册；条件分支仍按静态并集计。"""
    root = Path(root)
    registered = set()
    files = []
    if (root / "CMakeLists.txt").is_file():
        files.append(root / "CMakeLists.txt")
    files.extend(p for p in sorted((root / "cmake").glob("*.cmake"))
                 if not p.name.startswith("verify-"))
    for path in files:
        text = path.read_text(encoding="utf-8", errors="replace")
        code, _comments = cmake_scan.mask_comments(text)
        for call, body, _sl, _el, _end in cmake_scan.iter_calls(
                code, ["add_paleo_test", "add_paleo_test_batch", "add_test"]):
            tokens = body.split()
            if not tokens:
                continue
            if call == "add_paleo_test":
                registered.add(tokens[0])
                continue
            if call == "add_test":
                if len(tokens) >= 2 and tokens[0].upper() == "NAME":
                    registered.add(tokens[1])
                continue
            mode = None
            for token in tokens[1:]:
                if token in TEST_CALL_KEYWORDS:
                    mode = token
                    continue
                if mode == "TESTS":
                    registered.add(token)
    return registered


def validate_registered(entries):
    """名单里的测试名必须在 CMake 中注册。"""
    registered = registered_cmake_tests()
    missing = [t for t in entries if t not in registered]
    if missing:
        raise Fail(f"名单里的测试未在 CMake 注册：{missing}")


def test_source_path(test):
    """tests 可平铺也可按模块子目录组织；返回首个同名测试源。"""
    tests = REPO / "tests"
    flat = tests / f"{test}.cpp"
    if flat.is_file():
        return flat
    matches = sorted(tests.rglob(f"{test}.cpp"))
    return matches[0] if matches else flat


def compare_runs(entries, first, second):
    """只证明结果收敛；实际平台/依赖路线仍须在 ledger 记录，不能以 Linux 代 Windows。"""
    if set(first) != set(second):
        raise Fail("双遍测试范围不同，不能证明全量稳定")
    missing = set(entries) - set(first)
    if missing:
        raise Fail(f"双遍缺环境债测试（过滤 perf/只跑子集不能验收）：{sorted(missing)}")
    stable_green = [name for name, e in entries.items() if e["status"] == "fixed" and
                    first[name] == second[name] == "pass"]
    if len(stable_green) < 10:
        raise Fail(f"双遍固定项连续绿 {len(stable_green)} < 10：{stable_green}")
    for name, e in entries.items():
        if e["status"] == "fixed" and (first[name] != "pass" or second[name] != "pass"):
            raise Fail(f"已修项 {name} 未连续通过：{first[name]} / {second[name]}")
    return stable_green


def run(argv):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--list", default=str(DEFAULT_LIST))
    ap.add_argument("--doc-list", default=str(DEFAULT_DOC),
                    help="文档化红项名单路径（#475 分诊；selftest 注入合成名单用）")
    ap.add_argument("--build")
    ap.add_argument("--junit")
    evidence = ap.add_mutually_exclusive_group()
    evidence.add_argument("--failed-tests", action="store_true",
                          help="从当前 JUnit 输出失败测试名，每行一个")
    evidence.add_argument("--require-pass", nargs="+",
                          help="要求当前 JUnit 包含给定测试的通过记录")
    ap.add_argument("--compare-build")
    ap.add_argument("--route", default="unknown")
    ap.add_argument("--emit-unexpected")
    ap.add_argument("--strict", action="store_true")
    ap.add_argument("--validate", action="store_true")
    ap.add_argument("--selftest", action="store_true")
    a = ap.parse_args(argv)
    if a.selftest:
        return selftest()
    if a.failed_tests or a.require_pass:
        if not a.junit:
            raise Fail("检查本轮结果需要 --junit")
        results = results_from_junit(a.junit)
        if a.require_pass:
            missing = [name for name in a.require_pass if results.get(name) != "pass"]
            if missing:
                raise Fail(f"重跑缺少通过记录：{', '.join(missing)}")
        else:
            unsafe = [name for name, result in results.items() if result == "unsafe"]
            if unsafe:
                raise Fail(f"本轮出现崩溃或超时：{', '.join(unsafe)}")
            for name, result in results.items():
                if result == "fail":
                    print(name)
        return 0
    entries = load_list(a.list)
    documented = load_documented(a.doc_list)
    if a.validate:
        validate_registered(entries)
        validate_registered(documented)
        validate_documented_not_perf(documented)
        overdue = documented_overdue(documented)
        for test, due in overdue:
            print(f"FAIL 文档化红项 {test} 复审已过期（review_due={due}）——"
                  f"要么补一轮证据续期，要么转正式修复后删条目")
        n_doc = len(documented)
        print(f"env_redset: OK（{len(entries)} 项，"
              f"{sum(e['status'] == 'exempt' for e in entries.values())} 项豁免）；"
              f"文档化红项 {n_doc} 条"
              f"（tools/documented_redset.json，复审过期即红）")
        return 1 if overdue else 0
    if not a.build:
        raise Fail("--build 必填（或 --validate / --selftest）")
    junit = Path(a.junit) if a.junit else Path(a.build) / "Testing" / "ctest-junit.xml"
    if junit.is_file():
        results = results_from_junit(junit)
    else:
        failed_log = Path(a.build) / "Testing" / "Temporary" / "LastTestsFailed.log"
        if not failed_log.is_file():
            raise Fail("没有本轮 JUnit 或 LastTestsFailed.log，不能证明红集合")
        results = results_from_lastfailed(a.build)
    report = classify(entries, results, a.build, a.route, documented)
    n_fail = sum(s in ("fail", "unsafe") for s in results.values())
    if a.compare_build:
        previous = results_from_junit(Path(a.compare_build) / "Testing" / "ctest-junit.xml")
        stable_green = compare_runs(entries, previous, results)
        report += classify(entries, previous, a.compare_build, a.route, documented)
        n_fail += sum(s in ("fail", "unsafe") for s in previous.values())
        print(f"双遍连续绿：{len(stable_green)} 个已修项（需 ledger 确认实际平台与全量范围）")
    for kind, test, detail in report:
        print(f"{kind:<10} {test}: {detail}")
    bad = [t for k, t, _ in report if k in ("REGRESSED", "UNEXPECTED") or (a.strict and k == "STALE")]
    if a.emit_unexpected:
        Path(a.emit_unexpected).write_text("".join(t + "\n" for t in bad), encoding="utf-8")
    n_doc_hit = sum(k == "DOCUMENTED" for k, _, _ in report)
    print(f"env_redset: {n_fail} 红 → {sum(k == 'EXEMPT' for k, _, _ in report)} 豁免 / "
          f"{len(bad)} 不放行（路线 {a.route}）；文档化红项 {len(documented)} 条"
          f"（本轮命中 {n_doc_hit}，详见 tools/documented_redset.json）")
    for test, due in documented_overdue(documented):
        print(f"WARN 文档化红项 {test} 复审已过期（review_due={due}）——"
              f"--validate 档下为红；请续期或转修复")
    # #501：STALE 在非 strict 下也须可见——豁免项本轮通过说明名单可删，静默保留
    # 会让「只增不减」无人复审。strict 语义不变（计红），非 strict 给出 annotation。
    stale = [t for k, t, _ in report if k == "STALE"]
    if stale:
        mode = "已按不放行计（--strict）" if a.strict else "仅提示；CI 加 --strict 即强制出名单（#501）"
        print(f"::warning title=env_redset STALE::豁免名单 {len(stale)} 项本轮通过，应删条目（{mode}）")
        for t in stale:
            print(f"  STALE {t}")
    due = [t for t, e in entries.items()
           if e.get("status") == "exempt" and _review_overdue(e.get("reviewed_utc"))]
    if due:
        print(f"::warning title=env_redset 复审到期::豁免项超 {REVIEW_DUE_DAYS} 天未复审："
              f"{', '.join(sorted(due))}——请重估（出名单或更新 reviewed_utc）")
    return 1 if bad else 0


def main(argv=None):
    try:
        return run(sys.argv[1:] if argv is None else argv)
    except (Fail, OSError, ET.ParseError) as e:
        print(f"FAIL {e}", file=sys.stderr)
        return 1


# ---------------------------------------------------------------- selftest --
def selftest():
    budget = "FAIL!  : CacheLasTests::secondOpen() 'diskMs < 0.5 * coldMs' returned FALSE. " \
             "(disk phase median 1.857ms >= 0.5×cold parse median 2.996ms)\n   Loc: [x.cpp(141)]\n"
    other = "FAIL!  : CacheLasTests::secondOpen() Compared values are not the same\n"
    totals = "Totals: 3 passed, 1 failed, 0 skipped, 0 blacklisted, 12ms\n"
    lst = {
        "schema": 1,
        "categories": {"perf-host": "x", "srsdb": "y"},
        "entries": [
            {"test": "tst_cache_las", "category": "perf-host", "status": "exempt", "routes": ["localdeps"],
             "reviewed_utc": "2026-10-16",
             "reason": "r", "expect_fail": [r"(disk phase|memory load) median [0-9.]+ms >= 0\.5×cold parse median"]},
            {"test": "tst_runtime", "category": "srsdb", "status": "fixed", "fix": "f"},
        ],
    }

    def scenario(results, qtest, route="localdeps", strict=False, entries_json=None,
                 doc_entries=None):
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            (tmp / "list.json").write_text(json.dumps(entries_json or lst, ensure_ascii=False), encoding="utf-8")
            doc = {"schema": 1, "categories": {"golden-tolerance": "g"},
                   "entries": doc_entries or []}
            (tmp / "doc.json").write_text(json.dumps(doc, ensure_ascii=False), encoding="utf-8")
            (tmp / "Testing" / "qtest-first-run").mkdir(parents=True)
            for name, text in qtest.items():
                (tmp / "Testing" / "qtest-first-run" / f"{name}.txt").write_text(text, encoding="utf-8")
            suite = ET.Element("testsuite")
            for name, st in results.items():
                tc = ET.SubElement(suite, "testcase", name=name, status="fail" if st in ("fail", "unsafe") else "run")
                if st in ("fail", "unsafe"):
                    ET.SubElement(tc, "failure", message="Timeout" if st == "unsafe" else "Failed")
                if st == "skip":
                    tc.set("status", "notrun")
                    ET.SubElement(tc, "skipped")
            ET.ElementTree(suite).write(tmp / "junit.xml", encoding="utf-8")
            emit = tmp / "unexpected.txt"
            argv = ["--list", str(tmp / "list.json"), "--doc-list", str(tmp / "doc.json"),
                    "--build", str(tmp), "--junit", str(tmp / "junit.xml"),
                    "--route", route, "--emit-unexpected", str(emit)] + (["--strict"] if strict else [])
            with contextlib.redirect_stdout(io.StringIO()):
                rc = run(argv)
            return rc, emit.read_text(encoding="utf-8").split()

    doc_fail = "FAIL!  : WellCompositeVisualTests::testGoldenImageSampling() 'diffs <= 4' returned FALSE. (17/48 抽样点超容差)\n"
    doc_other = "FAIL!  : WellCompositeVisualTests::testExportPdf() Compared values are not the same\n"
    doc_crash = doc_fail + "Received signal 11 (SIGSEGV)\n"
    doc_entry = {"test": "tst_doc_red", "category": "golden-tolerance", "status": "documented",
                 "owner": "o", "reason": "r", "review_due": "2099-01-01",
                 "forbid_crash": True,
                 "expect_fail": [r"testGoldenImageSampling\(\).*[0-9]+/48 抽样点超容差"]}

    cases = [
        # (说明, results, qtest, route, strict, 期望 rc, 期望不放行集合)
        ("预算断言红+路线匹配 → 豁免", {"tst_cache_las": "fail", "tst_a": "pass"},
         {"tst_cache_las": budget + totals}, "localdeps", False, 0, []),
        ("同红换路线（CI/vendored）→ 不放行", {"tst_cache_las": "fail"},
         {"tst_cache_las": budget + totals}, "vendored", False, 1, ["tst_cache_las"]),
        ("豁免项红在别的断言 → 不放行", {"tst_cache_las": "fail"},
         {"tst_cache_las": budget + other + totals}, "localdeps", False, 1, ["tst_cache_las"]),
        ("豁免项崩溃（无 Totals）→ 不放行", {"tst_cache_las": "fail"},
         {"tst_cache_las": budget}, "localdeps", False, 1, ["tst_cache_las"]),
        ("豁免项无 QtTest 输出 → 不放行", {"tst_cache_las": "fail"}, {}, "localdeps", False, 1, ["tst_cache_las"]),
        ("CTest 超时 + 上轮完整预算输出 → 不放行", {"tst_cache_las": "unsafe"},
         {"tst_cache_las": budget + totals}, "localdeps", False, 1, ["tst_cache_las"]),
        ("已修项再红 → REGRESSED", {"tst_runtime": "fail"}, {}, "localdeps", False, 1, ["tst_runtime"]),
        ("名单外红 → UNEXPECTED", {"tst_new": "fail"}, {}, "localdeps", False, 1, ["tst_new"]),
        ("豁免项转绿 → STALE（非 strict 放行）", {"tst_cache_las": "pass"}, {}, "localdeps", False, 0, []),
        ("豁免项转绿 → STALE（strict 不放行）", {"tst_cache_las": "pass"}, {}, "localdeps", True, 1, ["tst_cache_las"]),
        ("跳过不算红", {"tst_new": "skip"}, {}, "localdeps", False, 0, []),
        # #475 / #965：文档化红项分诊——仅命中 expect_fail 且完整无崩溃才放行；
        # 崩溃/超时/无输出/失败形态变化均须判红（UNEXPECTED）。
        ("文档化红项命中预期失败形态 → DOCUMENTED 分诊放行", {"tst_doc_red": "fail"},
         {"tst_doc_red": doc_fail + totals}, "localdeps", False, 0, []),
        ("文档化红项 CTest 崩溃/超时态 → 拒绝放行（#965）", {"tst_doc_red": "unsafe"},
         {"tst_doc_red": doc_fail + totals}, "localdeps", False, 1, ["tst_doc_red"]),
        ("文档化红项进程崩溃（信号/无 Totals）→ 拒绝放行（#965）", {"tst_doc_red": "fail"},
         {"tst_doc_red": doc_crash}, "localdeps", False, 1, ["tst_doc_red"]),
        ("文档化红项无 QtTest 输出 → 拒绝放行（#965）", {"tst_doc_red": "fail"},
         {}, "localdeps", False, 1, ["tst_doc_red"]),
        ("文档化红项失败形态变化（非预期断言）→ 拒绝放行（#965）", {"tst_doc_red": "fail"},
         {"tst_doc_red": doc_fail + doc_other + totals}, "localdeps", False, 1, ["tst_doc_red"]),
        ("文档化红项 + 名单外红并存 → 名单外仍不放行",
         {"tst_doc_red": "fail", "tst_new": "fail"}, {"tst_doc_red": doc_fail + totals}, "localdeps", False, 1, ["tst_new"]),
    ]
    doc_cases = {
        "文档化红项命中预期失败形态 → DOCUMENTED 分诊放行": [doc_entry],
        "文档化红项 CTest 崩溃/超时态 → 拒绝放行（#965）": [doc_entry],
        "文档化红项进程崩溃（信号/无 Totals）→ 拒绝放行（#965）": [doc_entry],
        "文档化红项无 QtTest 输出 → 拒绝放行（#965）": [doc_entry],
        "文档化红项失败形态变化（非预期断言）→ 拒绝放行（#965）": [doc_entry],
        "文档化红项 + 名单外红并存 → 名单外仍不放行": [doc_entry],
    }
    failures = []
    real_entries = load_list(DEFAULT_LIST)
    green = {name: "pass" for name in real_entries}
    # #420：fixed 条目数从名单实算，不写死——名单增删不再让自检假红。
    fixed = sorted(t for t, e in real_entries.items() if e["status"] == "fixed")
    assert sorted(compare_runs(real_entries, green, green)) == fixed
    for first, second in ((green, {**green, "new_test": "pass"}),
                          ({name: st for name, st in green.items() if name != "tst_aiassist_perf"},
                           {name: st for name, st in green.items() if name != "tst_aiassist_perf"}),
                          (green, {**green, "tst_runtime": "skip"})):
        try:
            compare_runs(real_entries, first, second)
            failures.append("双遍范围/缺项/跳过突变被漏放")
        except Fail:
            pass
    with tempfile.TemporaryDirectory() as tmp:
        with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
            if main(["--build", tmp]) != 1:
                failures.append("无结果文件必须拒绝")
        empty = Path(tmp) / "empty.xml"
        empty.write_text("<testsuite />", encoding="utf-8")
        try:
            results_from_junit(empty)
            failures.append("空 JUnit 必须拒绝")
        except Fail:
            pass
    for desc, results, qtest, route, strict, want_rc, want_bad in cases:
        rc, bad = scenario(results, qtest, route, strict,
                           doc_entries=doc_cases.get(desc))
        if rc != want_rc or sorted(bad) != sorted(want_bad):
            failures.append(f"{desc}: rc={rc} bad={bad}（期望 rc={want_rc} bad={want_bad}）")
    # 结构校验：无条件豁免（空/匹配空串的 expect_fail）与缺 routes 必须拒绝。
    mutations = ((lambda e: e.update(expect_fail=[]), "空 expect_fail"),
                 (lambda e: e.update(expect_fail=[".*"]), "expect_fail='.*'"),
                 (lambda e: e.pop("routes"), "缺 routes"),
                 (lambda e: e.pop("reviewed_utc"), "缺 reviewed_utc"),
                 (lambda e: e.update(reviewed_utc="2026/10/16"), "reviewed_utc 非 ISO"),
                 (lambda e: e.update(status="ignored"), "非法 status"))
    for mutate, desc in mutations:
        bad_list = json.loads(json.dumps(lst))
        mutate(bad_list["entries"][0])
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp) / "l.json"
            p.write_text(json.dumps(bad_list), encoding="utf-8")
            try:
                load_list(p)
                failures.append(f"结构校验漏放：{desc}")
            except Fail:
                pass
    # #475 / #965：documented_redset 结构突变必须拒绝（缺 owner/reason/review_due、
    # 非法日期/状态、缺 forbid_crash=true、缺/过宽 expect_fail）；复审到期必须能抓到。
    doc_mutations = (
        (lambda e: e.pop("owner"), "缺 owner"),
        (lambda e: e.pop("reason"), "缺 reason"),
        (lambda e: e.pop("review_due"), "缺 review_due"),
        (lambda e: e.update(review_due="2099-13-99"), "非法日期"),
        (lambda e: e.update(status="exempt"), "status 越权（豁免只许走 env_redset）"),
        (lambda e: e.pop("forbid_crash"), "缺 forbid_crash（#965）"),
        (lambda e: e.update(forbid_crash=False), "forbid_crash=false 越权放行崩溃（#965）"),
        (lambda e: e.pop("expect_fail"), "缺 expect_fail（#965）"),
        (lambda e: e.update(expect_fail=[]), "空 expect_fail（#965）"),
        (lambda e: e.update(expect_fail=[".*"]), "expect_fail='.*' 过宽（#965）"),
    )
    for mutate, desc in doc_mutations:
        bad_doc = {"schema": 1, "categories": {"golden-tolerance": "g"},
                   "entries": [dict(doc_entry)]}
        mutate(bad_doc["entries"][0])
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp) / "d.json"
            p.write_text(json.dumps(bad_doc), encoding="utf-8")
            try:
                load_documented(p)
                failures.append(f"文档化红项结构校验漏放：{desc}")
            except Fail:
                pass
    # #965：perf 标签条目不得混入 documented_redset（必过车道 -LE perf 下无效）。
    try:
        validate_documented_not_perf({"tst_cache_las": dict(doc_entry, test="tst_cache_las")})
        failures.append("documented_redset 含 perf 标签死条目未被拦截（#965）")
    except Fail:
        pass
    past = dict(doc_entry, test="tst_past", review_due="2000-01-01")
    future = dict(doc_entry, test="tst_future", review_due="2099-12-31")
    overdue = documented_overdue({"tst_past": past, "tst_future": future,
                                  "tst_doc": dict(doc_entry)},
                                 today=datetime.date(2026, 10, 16))
    if overdue != [("tst_past", "2000-01-01")]:
        failures.append(f"documented_overdue 判定异常：{overdue}")
    # #501：复审到期判定——过期算到期、当天/未来不算、缺字段与坏格式不得误报。
    if not (_review_overdue("2020-01-01")
            and not _review_overdue(datetime.date.today().isoformat())
            and not _review_overdue(None) and not _review_overdue("2026/10/16")
            and not _review_overdue("not-a-date")):
        failures.append("复审到期判定（_review_overdue）错误")
    # #980：注册探测必须同时认得单测与合并 runner 的 TESTS 列表，且不能
    # 被 verify-*.cmake 自检夹具里的合成文本骗到。
    with tempfile.TemporaryDirectory() as td:
        fixture = Path(td)
        (fixture / "cmake").mkdir()
        (fixture / "cmake/extra.cmake").write_text(
            "add_paleo_test(tst_plain LIBS paleo_io)\n"
            "add_paleo_test_batch(tst_batch_runner\n"
            "  MODULE io LIBS paleo_io TESTS tst_batch_a tst_batch_b)\n"
            "add_test(NAME tst_manual COMMAND x)\n",
            encoding="utf-8")
        (fixture / "cmake/verify-fixture.cmake").write_text(
            "add_paleo_test(tst_synthetic LIBS paleo_io)\n", encoding="utf-8")
        got = registered_cmake_tests(fixture)
        want = {"tst_plain", "tst_batch_a", "tst_batch_b", "tst_manual"}
        if not want <= got or "tst_synthetic" in got:
            failures.append(f"registered_cmake_tests 合并 runner 解析异常：{sorted(got)}")

    # 仓库真名单必须结构合法且全部已注册；豁免正则须命中各测试源码里的
    # 预算断言文案（样本按 QVERIFY2 消息格式手写，测试文案改了这里会红）。
    samples = {
        "tst_cache_las": ["(disk phase median 1.857ms >= 0.5×cold parse median 2.996ms)",
                          "(memory load median 1.700ms >= 0.5×cold parse median 2.996ms)"],
        "tst_singlefactor_perf": ["(S median 5321 ms)", "(cancel max 1203 ms)", "(cell ratio 9000 / 1200)"],
        "tst_startup_trace": ["(启动比率 qgis_init_share_max 中位 0.2441 > 门 0.2200（基线×2.5，3 轮样本 0.24/0.25/0.24）)"],
    }
    try:
        real = load_list(DEFAULT_LIST)
        validate_registered(real)
        for test, msgs in samples.items():
            pats = [re.compile(p) for p in real[test]["expect_fail"]]
            for m in msgs:
                if not any(p.search(m) for p in pats):
                    failures.append(f"仓库名单 {test} 的 expect_fail 不命中样本 {m!r}")
            if any(p.search("Compared values are not the same") for p in pats):
                failures.append(f"仓库名单 {test} 的 expect_fail 过宽（命中 QCOMPARE 失败）")
        for test in samples:
            src = test_source_path(test).read_text(encoding="utf-8")
            for frag in {"tst_cache_las": ["0.5×cold parse median"], "tst_singlefactor_perf": ["S median", "cell ratio"],
                         "tst_startup_trace": ["启动比率", "中位", "> 门"]}[test]:
                if frag not in src:
                    failures.append(f"{test}.cpp 已无断言文案 {frag!r}——同步 env_redset.json 的 expect_fail")
    except Fail as e:
        failures.append(f"仓库名单：{e}")
    # #475 / #965：仓库 documented_redset.json 必须结构合法、测试名已注册、非 perf、
    # 复审未过期，且 expect_fail 命中真实源码断言文案并拒收 QCOMPARE。
    try:
        real_doc = load_documented(DEFAULT_DOC)
        validate_registered(real_doc)
        validate_documented_not_perf(real_doc)
        if documented_overdue(real_doc):
            failures.append(f"documented_redset 复审已过期：{documented_overdue(real_doc)}")
        if "tst_wellcomposite_visual" in real_doc:
            dpats = [re.compile(p) for p in real_doc["tst_wellcomposite_visual"]["expect_fail"]]
            sample_ok = "WellCompositeVisualTests::testGoldenImageSampling() 'diffs <= 4' returned FALSE. (17/48 抽样点超容差)"
            if not any(p.search(sample_ok) for p in dpats):
                failures.append("documented_redset tst_wellcomposite_visual 的 expect_fail 不命中样本")
            if any(p.search("Compared values are not the same") for p in dpats):
                failures.append("documented_redset tst_wellcomposite_visual 的 expect_fail 过宽")
            src_vis = test_source_path("tst_wellcomposite_visual").read_text(encoding="utf-8")
            if "抽样点超容差" not in src_vis:
                failures.append("tst_wellcomposite_visual.cpp 已无 '抽样点超容差' 文案")
    except Fail as e:
        failures.append(f"文档化红项仓库名单：{e}")
    if failures:
        for f in failures:
            print("SELFTEST FAIL", f)
        return 1
    print(f"check_env_redset selftest: PASS（{len(cases)} 场景 + {len(mutations)} 结构突变 + "
          f"{len(doc_mutations)} 文档化红项结构突变 + perf 死条目校验 + 复审到期判定）")
    return 0


if __name__ == "__main__":
    sys.exit(main())
