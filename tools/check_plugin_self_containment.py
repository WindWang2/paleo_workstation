#!/usr/bin/env python3
"""PR-4.4：插件自包含与 paleo_shell 隔离门禁（阻断档）。

规则（docs/build-gate.md#plugin-self-containment）：
  R1 任何 paleo_plugin_* 不得链接另一个 paleo_plugin_*，也不得链接/内嵌另一个插件的
     内部 *_obj（含把该 *_obj 以 $<TARGET_OBJECTS:> 暴露出来的 INTERFACE 包装，如
     paleo_ui_vdb、paleo_ui_seismic_sectionobj）。
  R2 paleo_shell（含其 OBJECT_LIBS 内的 *_obj）不得链接任何 paleo_plugin_* 或
     插件内部 *_obj / 其 INTERFACE 包装。存量冻结基线 shell_allowed_plugin_internal
     按精确边 "来源->目标" 记录（如 "paleo_ui_shell_wells_obj->paleo_ui_stratigraphy"），
     只缩不涨；同目标被壳层其他对象新增链接即红。
  R3 paleo_shell 的直接 Paleo SHARED 库链接按基线棘轮：只允许
     tools/plugin-self-containment-baseline.json 中 shell_shared_links 列出的库；
     新增域/运行时共享库直链即红。基线中已不再直链的条目 --strict 下要求收缩。
  R4 禁止 paleo_runtime 单体 SHARED 回流：paleo_runtime 必须保持 INTERFACE 伞；
     paleo_store / paleo_io / paleo_python_runtime / paleo_runtime_host 必须存在且为
     SHARED；各子库 TU（自身源 + OBJECT_LIBS 闭包内 .cpp/.cc/.cxx/.c）不得超过基线
     runtime_sublib_max_tu。

输入：cmake/module-sources.json（links）∪ 直接扫描 cmake（复用
tools/check_module_sources.py 的解析器，覆盖清单会丢弃的无源插件，如
paleo_plugin_mapping）；cmake 变量 ${_xxx} 形式的链接列表按 set()/list(APPEND) 展开。
本门禁始终阻断（无 warn 档）。

用法：
  python tools/check_plugin_self_containment.py                 # 检查，违规 exit 1
  python tools/check_plugin_self_containment.py --strict        # 另要求基线收缩到位
  python tools/check_plugin_self_containment.py --write-baseline # 只缩不涨地刷新基线
  python tools/check_plugin_self_containment.py --selftest
退出码：0 = 通过；1 = 违规（或 --strict 下基线可收缩）；2 = 输入/基线不可解析或用法错误。
"""
import argparse
import json
import re
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import check_module_sources as ms  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
BASELINE_REL = "tools/plugin-self-containment-baseline.json"
MANIFEST_REL = "cmake/module-sources.json"
RUNTIME_SUBLIBS = ("paleo_store", "paleo_io", "paleo_python_runtime", "paleo_runtime_host")
CPP_EXT = (".cpp", ".cc", ".cxx", ".c")

if hasattr(sys.stdout, "reconfigure"):
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    sys.stderr.reconfigure(encoding="utf-8", errors="replace")


class InputError(Exception):
    pass


def norm(name):
    name = name.strip().strip('"')
    return name[len("Paleo::"):] if name.startswith("Paleo::") else name


SET_RE = re.compile(r"(?im)^[ \t]*(set|list)[ \t]*\(")


def _balanced(text, open_pos):
    depth, i, in_quote, in_comment = 0, open_pos, False, False
    while i < len(text):
        ch = text[i]
        if in_comment:
            if ch == "\n":
                in_comment = False
        elif in_quote:
            if ch == '"':
                in_quote = False
        elif ch == "#":
            in_comment = True
        elif ch == '"':
            in_quote = True
        elif ch == "(":
            depth += 1
        elif ch == ")":
            depth -= 1
            if depth == 0:
                return text[open_pos + 1:i]
        i += 1
    return text[open_pos + 1:]


def cmake_variables(root):
    root = Path(root)
    files = [root / f for f in ms.FIXED_SCAN_FILES if (root / f).is_file()]
    files += sorted((root / "cmake").glob("extra-*.cmake"))
    if (root / "CMakeLists.txt").is_file():
        files.append(root / "CMakeLists.txt")
    variables = {}
    for path in files:
        text = path.read_text(encoding="utf-8", errors="replace")
        for m in SET_RE.finditer(text):
            body = _balanced(text, m.end() - 1)
            toks = [t.strip('"') for t in re.split(r"\s+", re.sub(r"#[^\n]*", " ", body)) if t.strip()]
            if not toks:
                continue
            if m.group(1).lower() == "set":
                variables.setdefault(toks[0], set()).update(toks[1:])
            elif toks[0].upper() == "APPEND" and len(toks) >= 2:
                variables.setdefault(toks[1], set()).update(toks[2:])
    return variables


VAR_RE = re.compile(r"^\$\{([^}]+)\}$")


def expand(link, variables, depth=0):
    m = VAR_RE.match(link)
    if not m or depth > 5:
        return {norm(link)}
    out = set()
    for v in variables.get(m.group(1), ()):
        out |= expand(v, variables, depth + 1)
    return out


def load_graph(root):
    root = Path(root)
    scan = ms.scan(root)
    if scan.get("errors"):
        raise InputError("; ".join(scan["errors"][:5]))
    targets = {}
    for name, data in scan["targets"].items():
        targets[name] = {
            "kind": data.get("artifact_kind", "static"),
            "sources": set(data.get("sources", ())),
            "links": set(data.get("links", ())),
        }
    manifest_path = root / MANIFEST_REL
    if manifest_path.is_file():
        try:
            manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        except json.JSONDecodeError as e:
            raise InputError(f"{MANIFEST_REL} 无法解析：{e}")
        for name, data in manifest.get("modules", {}).items():
            entry = targets.setdefault(name, {"kind": data.get("kind", "static"), "sources": set(), "links": set()})
            entry["links"] |= set(data.get("links", ()))
            entry["sources"] |= set(data.get("sources", ()))
    variables = cmake_variables(root)
    for entry in targets.values():
        links = set()
        for l in entry["links"]:
            links |= expand(l, variables)
        entry["links"] = links
    return targets


def is_plugin(name):
    return name.startswith("paleo_plugin_")


def object_closure(targets, objs):
    """直接 OBJECT_LIBS 集合（不沿对象库之间的用法链接传递——那些只是 include/链接需求，
    不会把对方对象并入本 target；传递会把 paleo_store_obj 算进 paleo_io 等）。"""
    return {o for o in objs if o in targets and targets[o]["kind"] == "object"}


def plugin_internal(targets):
    """返回 (插件列表, {内部 target: 所属插件集合})。"""
    owner = {}
    plugins = sorted(k for k, v in targets.items() if is_plugin(k) and v["kind"] == "plugin")
    for p in plugins:
        direct = [l for l in targets[p]["links"] if l.endswith("_obj")]
        for o in object_closure(targets, direct):
            owner.setdefault(o, set()).add(p)
    for name, v in targets.items():
        if v["kind"] != "interface":
            continue
        wrapped = [l for l in v["links"] if l in owner]
        if wrapped:
            owners = set()
            for w in wrapped:
                owners |= owner[w]
            owner.setdefault(name, set()).update(owners)
    return plugins, owner


def tu_count(targets, lib):
    v = targets[lib]
    objs = object_closure(targets, [l for l in v["links"] if l.endswith("_obj")])
    srcs = {s for s in v["sources"] if s.endswith(CPP_EXT)}
    for o in objs:
        srcs |= {s for s in targets[o]["sources"] if s.endswith(CPP_EXT)}
    return len(srcs)


def shell_shared_links(targets):
    shared = {k for k, v in targets.items() if v["kind"] == "shared"}
    return sorted(l for l in targets["paleo_shell"]["links"] if l in shared and l != "paleo_shell")


def analyze(targets, baseline):
    findings, notes, shrinkable = [], [], []
    plugins, internal = plugin_internal(targets)

    allowed_shell = set(baseline.get("shell_allowed_plugin_internal", []))
    seen_shell_allowed = set()

    def check_links(who, links, me):
        for l in sorted(links):
            if is_plugin(l) and l in targets and targets[l]["kind"] == "plugin" and l not in me:
                msg = f"{who} 链接了插件 {l}"
            elif l in internal and (internal[l] - me):
                foreign = internal[l] - me
                msg = f"{who} 链接了插件 {', '.join(sorted(foreign))} 的内部 target {l}"
            else:
                continue
            findings.append(msg)

    def check_shell_edges():
        nodes = ["paleo_shell"] + sorted(
            object_closure(targets, [l for l in targets["paleo_shell"]["links"] if l.endswith("_obj")]))
        for src in nodes:
            for l in sorted(targets[src]["links"]):
                if is_plugin(l) and l in targets and targets[l]["kind"] == "plugin":
                    msg = f"paleo_shell 链接了插件 {l}"
                elif l in internal:
                    foreign = internal[l]
                    msg = f"paleo_shell 链接了插件 {', '.join(sorted(foreign))} 的内部 target {l}"
                else:
                    continue
                edge = f"{src}->{l}"
                if edge in allowed_shell:
                    seen_shell_allowed.add(edge)
                    notes.append(f"存量冻结（shell_allowed_plugin_internal，只缩不涨）：{edge}（{msg}）")
                else:
                    findings.append(f"{msg}（边 {edge}）")

    for p in plugins:
        links = set(targets[p]["links"])
        own_objs = [l for l in links if l.endswith("_obj") and l in internal and p in internal[l]]
        for o in object_closure(targets, own_objs):
            links |= targets[o]["links"]
        check_links(p, links, {p})

    if "paleo_shell" not in targets:
        raise InputError("未找到 paleo_shell target")
    check_shell_edges()

    cur_shared = shell_shared_links(targets)
    allowed = set(baseline.get("shell_shared_links", []))
    for l in cur_shared:
        if l not in allowed:
            findings.append(f"paleo_shell 新增直接 Paleo 共享库链接 {l}（基线允许：{', '.join(sorted(allowed))}）")
    stale_shared = sorted(allowed - set(cur_shared))
    if stale_shared:
        shrinkable.append(f"shell_shared_links 可收缩：{', '.join(stale_shared)} 已不再被 paleo_shell 直链")

    stale_allowed = sorted(allowed_shell - seen_shell_allowed)
    if stale_allowed:
        shrinkable.append("shell_allowed_plugin_internal 可收缩：" + ", ".join(stale_allowed) + " 已不再被 paleo_shell 链接")

    rt = targets.get("paleo_runtime")
    if rt is not None and rt["kind"] != "interface":
        findings.append(f"paleo_runtime 回流为 {rt['kind'].upper()} target（必须保持 INTERFACE 兼容伞）")
    tu = {}
    limits = baseline.get("runtime_sublib_max_tu", {})
    for lib in RUNTIME_SUBLIBS:
        if lib not in targets:
            findings.append(f"运行时子库 {lib} 缺失（paleo_runtime 四分拆被回退？）")
            continue
        if targets[lib]["kind"] != "shared":
            findings.append(f"运行时子库 {lib} 不是 SHARED（当前 {targets[lib]['kind']}）")
        tu[lib] = tu_count(targets, lib)
        if lib not in limits:
            findings.append(f"基线缺少 runtime_sublib_max_tu.{lib}")
        elif tu[lib] > limits[lib]:
            findings.append(f"运行时子库 {lib} TU {tu[lib]} > 基线上限 {limits[lib]}")
        elif tu[lib] < limits[lib]:
            shrinkable.append(f"runtime_sublib_max_tu.{lib} 可收紧：{limits[lib]} → {tu[lib]}")
    stats = {"plugins": plugins, "internal": {k: sorted(v) for k, v in sorted(internal.items())},
             "shell_shared": cur_shared, "tu": tu}
    return findings, notes, shrinkable, stats


def load_baseline(path):
    try:
        return json.loads(Path(path).read_text(encoding="utf-8"))
    except FileNotFoundError:
        raise InputError(f"基线不存在：{path}")
    except json.JSONDecodeError as e:
        raise InputError(f"基线无法解析：{path}：{e}")


def run(root=ROOT, baseline_path=None, strict=False):
    root = Path(root)
    try:
        baseline = load_baseline(baseline_path or root / BASELINE_REL)
        targets = load_graph(root)
        findings, notes, shrinkable, st = analyze(targets, baseline)
    except InputError as e:
        print(f"plugin-self-containment：输入错误：{e}")
        return 2
    print(f"plugin-self-containment（阻断档）：插件 {len(st['plugins'])} 个：{', '.join(st['plugins'])}")
    print(f"  插件内部 target {len(st['internal'])} 个：" +
          ", ".join(f"{k}({'+'.join(p.replace('paleo_plugin_', '') for p in v)})" for k, v in st["internal"].items()))
    print(f"  paleo_shell 直接 Paleo 共享库链接 {len(st['shell_shared'])}：{', '.join(st['shell_shared'])}")
    print("  运行时子库 TU：" + ", ".join(f"{k} {v}" for k, v in st["tu"].items())
          + f"；paleo_runtime = {targets.get('paleo_runtime', {}).get('kind', '（不存在）')}")
    for f in findings:
        print(f"FAIL [PSC] {f}")
    for n in notes + shrinkable:
        print(f"NOTE [PSC] {n}")
    if findings:
        print(f"plugin-self-containment：{len(findings)} 条违规 → exit 1")
        return 1
    if strict and shrinkable:
        print("plugin-self-containment：--strict 下基线可收缩 → exit 1（运行 --write-baseline）")
        return 1
    print("plugin-self-containment：通过（0 违规）")
    return 0


def write_baseline(root=ROOT, baseline_path=None):
    root = Path(root)
    path = Path(baseline_path or root / BASELINE_REL)
    try:
        targets = load_graph(root)
        old = load_baseline(path) if path.is_file() else None
    except InputError as e:
        print(f"plugin-self-containment：输入错误：{e}")
        return 2
    if "paleo_shell" not in targets:
        print("plugin-self-containment：输入错误：未找到 paleo_shell")
        return 2
    cur_shared = shell_shared_links(targets)
    _, internal = plugin_internal(targets)
    shell_nodes = ["paleo_shell"] + sorted(
        object_closure(targets, [l for l in targets["paleo_shell"]["links"] if l.endswith("_obj")]))
    cur_allowed = sorted({
        f"{src}->{l}"
        for src in shell_nodes
        for l in targets[src]["links"]
        if (l in internal) or (is_plugin(l) and l in targets and targets[l]["kind"] == "plugin")
    })
    tu = {lib: tu_count(targets, lib) for lib in RUNTIME_SUBLIBS if lib in targets}
    if old:
        grown = sorted(set(cur_shared) - set(old.get("shell_shared_links", [])))
        grown += sorted(set(cur_allowed) - set(old.get("shell_allowed_plugin_internal", [])))
        grown += [f"{k} {v}>{old['runtime_sublib_max_tu'].get(k)}" for k, v in tu.items()
                  if k in old.get("runtime_sublib_max_tu", {}) and v > old["runtime_sublib_max_tu"][k]]
        if grown:
            print("plugin-self-containment：--write-baseline 拒绝上涨：" + ", ".join(grown))
            return 1
    out = {
        "version": 1,
        "note": "PR-4.4 插件自包含/壳隔离基线，只缩不涨。刷新：python tools/check_plugin_self_containment.py --write-baseline",
        "shell_shared_links": cur_shared,
        "shell_allowed_plugin_internal": cur_allowed,
        "runtime_sublib_max_tu": tu,
    }
    path.write_text(json.dumps(out, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    print(f"plugin-self-containment：已写入 {path}")
    return 0


FIXTURE_CMAKE = """
add_library(paleo_core_sdk SHARED src/a.cpp)
add_library(paleo_ui_kit SHARED src/b.cpp)
add_library(paleo_runtime_host SHARED)
add_library(paleo_store SHARED)
add_library(paleo_io SHARED)
add_library(paleo_python_runtime SHARED)
add_library(paleo_domain_ui_workspace SHARED src/c.cpp)
add_library(paleo_runtime INTERFACE)
target_link_libraries(paleo_runtime INTERFACE paleo_store paleo_io paleo_python_runtime paleo_runtime_host)
add_library(paleo_store_obj OBJECT src/store1.cpp src/store2.cpp)
add_library(paleo_io_obj OBJECT src/io1.cpp)
add_library(paleo_services_core_obj OBJECT src/core1.cpp)
add_library(paleo_py_obj OBJECT src/py1.cpp)
target_link_libraries(paleo_store PRIVATE paleo_store_obj)
target_link_libraries(paleo_io PRIVATE paleo_io_obj)
target_link_libraries(paleo_runtime_host PRIVATE paleo_services_core_obj)
target_link_libraries(paleo_python_runtime PRIVATE paleo_py_obj)

add_library(paleo_ui_alpha_obj OBJECT src/plugins/alpha.cpp)
add_library(paleo_ui_alpha INTERFACE)
target_sources(paleo_ui_alpha INTERFACE $<TARGET_OBJECTS:paleo_ui_alpha_obj>)
add_library(paleo_beta_wiring_obj OBJECT src/plugins/beta.cpp)
paleo_add_feature_plugin(paleo_plugin_alpha
  OBJECT_LIBS paleo_ui_alpha_obj
  SOURCES src/plugins/alphaplugin.cpp
  LINK_PRIVATE paleo_core_sdk)
paleo_add_feature_plugin(paleo_plugin_beta
  OBJECT_LIBS paleo_beta_wiring_obj
  LINK_PRIVATE paleo_core_sdk)
add_library(paleo_shell_obj OBJECT src/shell.cpp)
paleo_add_core_shared(paleo_shell
  OBJECT_LIBS paleo_shell_obj
  LINK_PUBLIC paleo_core_sdk paleo_ui_kit paleo_runtime_host)
"""

FIXTURE_BASELINE = {"version": 1, "shell_shared_links": ["paleo_core_sdk", "paleo_runtime_host", "paleo_ui_kit"],
                    "runtime_sublib_max_tu": {"paleo_store": 2, "paleo_io": 1, "paleo_python_runtime": 1,
                                              "paleo_runtime_host": 1}}


def _make_fixture(tmp, extra=""):
    root = Path(tmp)
    (root / "cmake").mkdir(parents=True, exist_ok=True)
    (root / "tools").mkdir(parents=True, exist_ok=True)
    (root / "cmake/extra-fixture.cmake").write_text(FIXTURE_CMAKE + extra, encoding="utf-8")
    (root / "cmake/module-sources.json").write_text(json.dumps({"version": 3, "modules": {}}), encoding="utf-8")
    (root / BASELINE_REL).write_text(json.dumps(FIXTURE_BASELINE), encoding="utf-8")
    return root


def selftest():
    import contextlib
    import io
    cases = []

    def case(name, extra="", expect_rc=1, needle=None, manifest=None):
        with tempfile.TemporaryDirectory() as tmp:
            root = _make_fixture(tmp, extra)
            if manifest is not None:
                (root / "cmake/module-sources.json").write_text(json.dumps({"version": 3, "modules": manifest}),
                                                             encoding="utf-8")
            buf = io.StringIO()
            with contextlib.redirect_stdout(buf):
                rc = run(root)
            out = buf.getvalue()
            cases.append((name, rc == expect_rc and (needle is None or needle in out), out))

    case("干净夹具通过", expect_rc=0, needle="通过")
    case("插件链接另一插件", "target_link_libraries(paleo_plugin_alpha PRIVATE paleo_plugin_beta)\n",
         needle="paleo_plugin_alpha 链接了插件 paleo_plugin_beta")
    case("插件链接另一插件内部 obj", "target_link_libraries(paleo_plugin_beta PRIVATE paleo_ui_alpha_obj)\n",
         needle="内部 target paleo_ui_alpha_obj")
    case("插件链接另一插件内部 obj 的 INTERFACE 包装",
         "target_link_libraries(paleo_plugin_beta PRIVATE paleo_ui_alpha)\n",
         needle="内部 target paleo_ui_alpha")
    case("无源插件（仅 OBJECT_LIBS）内部 obj 被别的插件链接",
         "target_link_libraries(paleo_plugin_alpha PRIVATE paleo_beta_wiring_obj)\n",
         needle="paleo_plugin_alpha 链接了插件 paleo_plugin_beta 的内部 target paleo_beta_wiring_obj")
    case("壳直链插件", "target_link_libraries(paleo_shell PRIVATE paleo_plugin_alpha)\n",
         needle="paleo_shell 链接了插件 paleo_plugin_alpha")
    case("壳 OBJECT_LIBS 内的 obj 链接插件内部 obj",
         "target_link_libraries(paleo_shell_obj PRIVATE paleo_beta_wiring_obj)\n",
         needle="paleo_shell 链接了插件 paleo_plugin_beta 的内部 target paleo_beta_wiring_obj")
    case("壳经变量列表链接插件内部包装",
         "set(_sneaky paleo_ui_alpha)\ntarget_link_libraries(paleo_shell PRIVATE ${_sneaky})\n",
         needle="内部 target paleo_ui_alpha")
    with tempfile.TemporaryDirectory() as tmp:
        root = _make_fixture(
            tmp,
            "add_library(paleo_shell_extra_obj OBJECT src/extra.cpp)\n"
            "target_link_libraries(paleo_shell PRIVATE paleo_shell_extra_obj)\n"
            "target_link_libraries(paleo_shell_obj PRIVATE paleo_ui_alpha)\n"
            "target_link_libraries(paleo_shell_extra_obj PRIVATE paleo_ui_alpha)\n")
        b = dict(FIXTURE_BASELINE, shell_allowed_plugin_internal=["paleo_shell_obj->paleo_ui_alpha"])
        (root / BASELINE_REL).write_text(json.dumps(b), encoding="utf-8")
        buf = io.StringIO()
        with contextlib.redirect_stdout(buf):
            rc = run(root)
        out = buf.getvalue()
        cases.append(("精确边豁免不放行壳层其他对象到同一目标的新增链接",
                      rc == 1 and "paleo_shell_extra_obj->paleo_ui_alpha" in out
                      and "paleo_shell_obj->paleo_ui_alpha" in out and "存量冻结" in out, out))
    case("壳新增域共享库直链", "target_link_libraries(paleo_shell PRIVATE paleo_domain_ui_workspace)\n",
         needle="新增直接 Paleo 共享库链接 paleo_domain_ui_workspace")
    case("清单 links 中的回流也被抓",
         manifest={"paleo_shell": {"kind": "shared", "sources": [], "links": ["paleo_plugin_beta"]}},
         needle="paleo_shell 链接了插件 paleo_plugin_beta")
    case("paleo_runtime 回流 SHARED", "add_library(paleo_runtime SHARED src/rt.cpp)\n",
         needle="paleo_runtime 回流为 SHARED")
    case("运行时子库 TU 超上限", "target_sources(paleo_io_obj PRIVATE src/io2.cpp)\n",
         needle="paleo_io TU 2 > 基线上限 1")

    def quiet(fn, *a, **k):
        buf = io.StringIO()
        with contextlib.redirect_stdout(buf):
            rc = fn(*a, **k)
        return rc, buf.getvalue()

    with tempfile.TemporaryDirectory() as tmp:
        root = _make_fixture(tmp)
        p = root / "cmake/extra-fixture.cmake"
        p.write_text(p.read_text(encoding="utf-8").replace("add_library(paleo_python_runtime SHARED)", ""),
                     encoding="utf-8")
        rc, out = quiet(run, root)
        cases.append(("运行时子库缺失/非 SHARED", rc == 1 and "paleo_python_runtime" in out and "FAIL" in out, out))

    with tempfile.TemporaryDirectory() as tmp:
        root = _make_fixture(tmp)
        b = dict(FIXTURE_BASELINE)
        b["runtime_sublib_max_tu"] = dict(b["runtime_sublib_max_tu"], paleo_store=5)
        (root / BASELINE_REL).write_text(json.dumps(b), encoding="utf-8")
        rc_lax, out1 = quiet(run, root)
        rc_strict, out2 = quiet(run, root, strict=True)
        rc_w, out3 = quiet(write_baseline, root)
        after = json.loads((root / BASELINE_REL).read_text(encoding="utf-8"))
        cases.append(("宽松 TU 上限：默认 NOTE，--strict 红，--write-baseline 收紧",
                      rc_lax == 0 and rc_strict == 1 and rc_w == 0
                      and after["runtime_sublib_max_tu"]["paleo_store"] == 2, out1 + out2 + out3))
        b["shell_shared_links"] = ["paleo_core_sdk"]
        (root / BASELINE_REL).write_text(json.dumps(b), encoding="utf-8")
        rc_w2, out4 = quiet(write_baseline, root)
        cases.append(("--write-baseline 拒绝上涨", rc_w2 == 1, out4))
        (root / BASELINE_REL).unlink()
        rc_missing, out5 = quiet(run, root)
        cases.append(("基线缺失 exit 2", rc_missing == 2, out5))

    failed = 0
    for name, ok, out in cases:
        print(f"  {'PASS' if ok else 'FAIL'} {name}")
        if not ok:
            failed += 1
            print(out)
    print(f"check_plugin_self_containment selftest: {'PASS' if not failed else 'FAIL'}（{len(cases)} 夹具）")
    return 1 if failed else 0


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--root", default=str(ROOT))
    ap.add_argument("--baseline", default=None)
    ap.add_argument("--strict", action="store_true")
    ap.add_argument("--write-baseline", action="store_true")
    ap.add_argument("--selftest", action="store_true")
    a = ap.parse_args(argv)
    if a.selftest:
        return selftest()
    if a.write_baseline:
        return write_baseline(Path(a.root), a.baseline)
    return run(Path(a.root), a.baseline, a.strict)


if __name__ == "__main__":
    sys.exit(main())
