#!/usr/bin/env python3
"""#979：生成/校验模块源码归属清单。

第一批裁决口径：
  * 源码归属 = 直接编译该源文件的 first-party CMake target；
  * `paleo_<module>` 静态/对象库是模块 owner，具名域子库（如 paleo_ui_seismic）
    是独立 owner，不再折叠回裸模块名；
  * `paleo` / `paleo_mkproject` / `paleo_selfcheck` 等可执行文件不是模块，
    单独列入 executables——它们可以解释入口/工具源码，但不参与模块归属；
  * 清单是配置无关的静态并集：条件 target/源码（如 ORT 档）也保留归属，
    不代表某个具体 configure 一定生成该 target。

`cmake/module-sources.json` 因此能从单个入口回答「模块有哪些源码、直接链接
什么依赖」。--check 同时要求：清单与扫描一致、src/**/*.{c,cc,cpp,cxx} 全覆盖、模块间
零重复 owner、清单内文件存在。
"""
import argparse
import json
import posixpath
import re
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
MANIFEST = ROOT / "cmake/module-sources.json"

# Windows 裸跑时控制台可能是 cp1252：中文报告行直接 UnicodeEncodeError 假红。
if hasattr(sys.stdout, "reconfigure"):
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    sys.stderr.reconfigure(encoding="utf-8", errors="replace")

# 只扫描真正声明 first-party 生产 target 的清单。verify-*.cmake 里的自测
# 字符串、cmake 模块模板和 Python 闸门不进入归属图。extra-*.cmake 按文件名
# 排序追加；固定文件覆盖根清单拆分出的基础模块、应用入口和树外 Calligra runner。
FIXED_SCAN_FILES = (
    "cmake/paleo-dependencies.cmake",
    "cmake/paleo-modules-data.cmake",
    "cmake/paleo-modules-ui.cmake",
    "cmake/paleo-core-shared.cmake",
    "cmake/paleo-domain-shared.cmake",
    "cmake/paleo-tests.cmake",
)

COMMAND_START = re.compile(
    r"(?im)^[ \t]*(add_library|add_executable|target_sources|target_link_libraries|paleo_add_core_shared|paleo_add_feature_plugin)[ \t]*\(")
UMBRELLA_TARGETS = {"paleo_core", "paleo_ui", "paleo_workflow", "paleo_services", "paleo_qgis"}
TARGET_OBJECTS_RE = re.compile(r"^\$<TARGET_OBJECTS:([^>]+)>$")
# F9-4：源码扩展名单点词表——各源码门禁（layering/file_budget/error_api/
# ui_tokens/i18n/qgis_spread/tidy）统一复用，防 .hpp/.cc/.cxx 能从构建图
# 进入却逃出门禁扫描面。.qrc/.ui 只参与构建清单归属口径。
CPP_HEADER_EXTENSIONS = (".h", ".hh", ".hpp", ".hxx")
CPP_TU_EXTENSIONS = (".c", ".cc", ".cpp", ".cxx")
CPP_EXTENSIONS = CPP_HEADER_EXTENSIONS + CPP_TU_EXTENSIONS
SOURCE_EXTENSIONS = set(CPP_EXTENSIONS) | {".qrc", ".ui"}
LINK_KEYWORDS = {
    "PRIVATE", "PUBLIC", "INTERFACE",
    "debug", "optimized", "general",
    "LINK_PRIVATE", "LINK_PUBLIC",
}
# 兼容伞没有直接编译源，但仍是模块入口；显式保留空 sources/links 面。
ARCHITECTURAL_UMBRELLAS = {"paleo_deps", "paleo_core"}

# paleo_selfcheck 刻意保持最小闭包，不能为复用 portableenvironment.cpp 去链
# paleo_app（会把整个应用栈拉进自检二进制）。这是唯一批准的模块+executable
# 双编译；新增同类复用必须先在 PR 中论证并收窄此处。
ALLOWED_MODULE_EXECUTABLE_REUSE = {
    "src/app/portableenvironment.cpp": [
        {"paleo_app", "paleo_selfcheck"},
        {"paleo_app_obj", "paleo_selfcheck"},
    ],
}

PATH_PREFIXES = (
    "${CMAKE_CURRENT_LIST_DIR}/../",
    "${PALEO_WORKSTATION_SOURCE}/",
    "${CMAKE_SOURCE_DIR}/",
    "${CMAKE_CURRENT_SOURCE_DIR}/",
    "${PROJECT_SOURCE_DIR}/",
)


def is_firstparty_target(name):
    return name == "paleo" or name.startswith("paleo_")


def iter_commands(text):
    """yield (command, invocation)；忽略注释/引号内的括号。"""
    for match in COMMAND_START.finditer(text):
        start = match.start()
        pos = match.end() - 1  # 指向开括号
        depth = 0
        in_quote = False
        in_comment = False
        escaped = False
        end = None
        i = pos
        while i < len(text):
            ch = text[i]
            if in_comment:
                if ch == "\n":
                    in_comment = False
            elif in_quote:
                if escaped:
                    escaped = False
                elif ch == "\\":
                    escaped = True
                elif ch == '"':
                    in_quote = False
            else:
                if ch == "#":
                    in_comment = True
                elif ch == '"':
                    in_quote = True
                elif ch == "(":
                    depth += 1
                elif ch == ")":
                    depth -= 1
                    if depth == 0:
                        end = i + 1
                        break
            i += 1
        if end is not None:
            yield match.group(1), text[start:end]


def split_cmake_args(invocation):
    """拆分 command(...) 参数；去掉注释与最外层引号。"""
    body = invocation[invocation.find("(") + 1:invocation.rfind(")")]
    args = []
    current = []
    in_quote = False
    in_comment = False
    escaped = False
    for ch in body:
        if in_comment:
            if ch == "\n":
                in_comment = False
                if current:
                    args.append("".join(current))
                    current = []
            continue
        if in_quote:
            if escaped:
                current.append(ch)
                escaped = False
            elif ch == "\\":
                escaped = True
            elif ch == '"':
                in_quote = False
            else:
                current.append(ch)
            continue
        if ch == "#":
            in_comment = True
            continue
        if ch == '"':
            in_quote = True
            continue
        if ch.isspace():
            if current:
                args.append("".join(current))
                current = []
            continue
        current.append(ch)
    if current:
        args.append("".join(current))
    return args


def normalize_path(token):
    token = token.strip().strip('"')
    for prefix in PATH_PREFIXES:
        if token.startswith(prefix):
            token = token[len(prefix):]
            break
    token = posixpath.normpath(token)
    if token == ".":
        return ""
    while token.startswith("./"):
        token = token[2:]
    return token


def firstparty_source(token):
    path = normalize_path(token)
    if not path.startswith(("src/", "resources/")):
        return None
    if Path(path).suffix.lower() not in SOURCE_EXTENSIONS:
        return None
    return path


def normalize_target(token):
    return token.strip().strip('"')


def scan(root=ROOT):
    """扫描构建清单，返回 targets、未知附件和扫描文件列表。"""
    root = Path(root)
    files = []
    for rel in FIXED_SCAN_FILES:
        path = root / rel
        if path.is_file():
            files.append(path)
    files.extend(sorted((root / "cmake").glob("extra-*.cmake")))

    targets = {}
    attachments = {}
    errors = []

    def target_entry(name):
        return targets.setdefault(name, {
            "kind": None,
            "artifact_kind": "static",
            "sources": set(),
            "links": set(),
        })

    for path in files:
        text = path.read_text(encoding="utf-8", errors="replace")
        for command, invocation in iter_commands(text):
            args = split_cmake_args(invocation)
            if len(args) < 1:
                continue
            target = normalize_target(args[0])
            if not is_firstparty_target(target):
                continue
            if command in {"add_library", "add_executable"}:
                entry = target_entry(target)
                kind = "library" if command == "add_library" else "executable"
                if entry["kind"] and entry["kind"] != kind:
                    errors.append(f"{path}: target {target} 同时声明为 {entry['kind']} 与 {kind}")
                entry["kind"] = kind
                if command == "add_library":
                    lib_kw = next((t for t in args[1:3] if t in {"STATIC", "SHARED", "MODULE", "OBJECT", "INTERFACE"}), None)
                    if lib_kw == "SHARED":
                        entry["artifact_kind"] = "shared"
                    elif lib_kw == "MODULE":
                        entry["artifact_kind"] = "plugin"
                    elif lib_kw == "OBJECT":
                        entry["artifact_kind"] = "object"
                    elif lib_kw == "INTERFACE":
                        entry["artifact_kind"] = "interface"
                for token in args[1:]:
                    obj_m = TARGET_OBJECTS_RE.match(token.strip())
                    if obj_m:
                        entry["links"].add(obj_m.group(1))
                        continue
                    source = firstparty_source(token)
                    if source:
                        entry["sources"].add(source)
            elif command == "paleo_add_core_shared":
                entry = target_entry(target)
                entry["kind"] = "library"
                entry["artifact_kind"] = "shared"
                section = ""
                for token in args[1:]:
                    if token in {"EXPORT_DEFINE", "OBJECT_LIBS", "LINK_PUBLIC", "LINK_PRIVATE", "SOURCES"}:
                        section = token
                        continue
                    if section in {"OBJECT_LIBS", "LINK_PUBLIC", "LINK_PRIVATE"}:
                        if token not in LINK_KEYWORDS:
                            entry["links"].add(token)
                    elif section == "SOURCES":
                        source = firstparty_source(token)
                        if source:
                            entry["sources"].add(source)
            elif command == "paleo_add_feature_plugin":
                entry = target_entry(target)
                entry["kind"] = "library"
                entry["artifact_kind"] = "plugin"
                section = ""
                for token in args[1:]:
                    if token in {"OUTPUT_DIR", "OBJECT_LIBS", "SOURCES", "LINK_PUBLIC", "LINK_PRIVATE"}:
                        section = token
                        continue
                    if section in {"OBJECT_LIBS", "LINK_PUBLIC", "LINK_PRIVATE"}:
                        if token not in LINK_KEYWORDS:
                            entry["links"].add(token)
                    elif section == "SOURCES":
                        source = firstparty_source(token)
                        if source:
                            entry["sources"].add(source)
            elif command == "target_sources":
                attachments.setdefault(target, []).append(str(path.relative_to(root)))
                entry = target_entry(target)
                for token in args[1:]:
                    obj_m = TARGET_OBJECTS_RE.match(token.strip())
                    if obj_m:
                        entry["links"].add(obj_m.group(1))
                        continue
                    source = firstparty_source(token)
                    if source:
                        entry["sources"].add(source)
            elif command == "target_link_libraries":
                entry = target_entry(target)
                for token in args[1:]:
                    dep = token.strip().strip('"')
                    if dep and dep not in LINK_KEYWORDS:
                        entry["links"].add(dep)

    for target in sorted(attachments):
        if targets.get(target, {}).get("kind") is None:
            errors.append(f"target_sources/target_link_libraries 指向未声明的 first-party target：{target}"
                          f"（{', '.join(sorted(set(attachments[target])))}）")
    return {"targets": targets, "errors": errors, "files": files}


def inventory_from_scan(scan_result):
    """把扫描结果裁成模块/可执行文件两列，过滤 vendor-only 与依赖伞 target。"""
    modules = {}
    executables = {}
    for target, data in sorted(scan_result["targets"].items()):
        sources = sorted(data["sources"])
        links = sorted(data["links"])
        if data["kind"] == "library":
            artifact_kind = data.get("artifact_kind", "static")
            if not sources and artifact_kind != "shared" and target not in ARCHITECTURAL_UMBRELLAS:
                continue
            modules[target] = {
                "kind": artifact_kind,
                "sources": sources,
                "links": links,
            }
        elif data["kind"] == "executable" and sources:
            executables[target] = {"sources": sources, "links": links}
    return {
        "version": 3,
        "policy": {
            "owner": "direct first-party compile target",
            "modules": "paleo_* libraries; named domain sublibraries and runtime plugins are independent owners",
            "kinds": ["static", "object", "shared", "plugin", "interface"],
            "executables": "entry-point/tool targets are not module owners",
            "configuration": "static union of conditional branches; not a per-configure target list",
        },
        "modules": modules,
        "executables": executables,
    }


def validate_inventory(inventory, root=ROOT):
    root = Path(root)
    errors = []

    reverse = {}
    for section in ("modules", "executables"):
        for target, data in inventory[section].items():
            for source in data["sources"]:
                reverse.setdefault(source, []).append((section, target))

    for source, owners in sorted(reverse.items()):
        module_owners = sorted(target for section, target in owners if section == "modules")
        if len(module_owners) > 1:
            errors.append(f"跨模块重复归属：{source} -> {', '.join(module_owners)}")
            continue
        if len(owners) > 1:
            allowed_sets = ALLOWED_MODULE_EXECUTABLE_REUSE.get(source, [])
            actual = {target for _section, target in owners}
            if actual not in allowed_sets:
                errors.append(f"同一源文件被多个 target 直接编译：{source} -> "
                              + ", ".join(f"{section}/{target}" for section, target in owners))

    for section in ("modules", "executables"):
        for target, data in inventory[section].items():
            for source in data["sources"]:
                if not (root / source).is_file():
                    errors.append(f"清单文件不存在：{source}（{section}/{target}）")

    owned_tu = {source for source in reverse
                if source.startswith("src/")
                and Path(source).suffix.lower() in CPP_TU_EXTENSIONS}
    all_tu = {p.relative_to(root).as_posix()
              for p in (root / "src").rglob("*")
              if p.is_file() and p.suffix.lower() in CPP_TU_EXTENSIONS} \
        if (root / "src").is_dir() else set()
    for source in sorted(all_tu - owned_tu):
        errors.append(f"src/**/*.{{c,cc,cpp,cxx}} 无 first-party owner：{source}")

    plugin_targets = {
        t for t, data in inventory["modules"].items() if data.get("kind") == "plugin"
    }
    for t in sorted(plugin_targets):
        for link in inventory["modules"][t]["links"]:
            if link in plugin_targets:
                errors.append(f"插件不得链接其他插件：{t} -> {link}")
            if link in UMBRELLA_TARGETS:
                errors.append(f"插件不得直接链接兼容伞：{t} -> {link}")
    return errors


def scan_inventory(root=ROOT):
    scan_result = scan(root)
    inventory = inventory_from_scan(scan_result)
    errors = list(scan_result["errors"])
    errors.extend(validate_inventory(inventory, root))
    return inventory, errors


def load_manifest(path=MANIFEST):
    if not path.is_file():
        return {}
    return json.loads(path.read_text(encoding="utf-8"))


def write_manifest(inventory, path=MANIFEST):
    path.write_text(json.dumps(inventory, indent=2, ensure_ascii=False) + "\n",
                    encoding="utf-8")


def summarize(inventory):
    module_count = len(inventory["modules"])
    exe_count = len(inventory["executables"])
    module_sources = sum(len(v["sources"]) for v in inventory["modules"].values())
    exe_sources = sum(len(v["sources"]) for v in inventory["executables"].values())
    links = sum(len(v["links"]) for v in inventory["modules"].values())
    return module_count, exe_count, module_sources, exe_sources, links


def run(root=ROOT, check=False):
    manifest = Path(root) / "cmake" / "module-sources.json"
    inventory, errors = scan_inventory(root)
    if not check:
        write_manifest(inventory, manifest)
        module_count, exe_count, module_sources, exe_sources, links = summarize(inventory)
        print(f"module-sources：已写入 {module_count} 个模块 / {exe_count} 个可执行目标；"
              f"模块源 {module_sources}、可执行源 {exe_sources}、直接链接项 {links}")
        if errors:
            print("FAIL 生成的归属图仍有结构错误：")
            for error in errors[:80]:
                print("  -", error)
            return 1
        return 0

    expected = load_manifest(manifest)
    if inventory != expected:
        print("FAIL cmake/module-sources.json 与构建清单不一致")
        print("  运行 python tools/check_module_sources.py 更新清单后复核")
        return 1
    if errors:
        print(f"FAIL 模块源码归属结构错误：{len(errors)} 条")
        for error in errors[:80]:
            print("  -", error)
        return 1
    module_count, exe_count, module_sources, exe_sources, links = summarize(inventory)
    print(f"module-sources：{module_count} 个模块 / {exe_count} 个可执行目标，"
          f"模块源 {module_sources}、可执行源 {exe_sources}、直接链接项 {links}；"
          "清单一致，src/**/*.{c,cc,cpp,cxx} 全覆盖，无跨模块重复源码")
    return 0


def selftest():
    """合成夹具正反向验证解析器与结构闸门。"""
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        (root / "cmake").mkdir()
        for rel in [
            "src/workflow/a.cpp", "src/workflow/b.cpp", "src/app/main.cpp",
            "src/app/portableenvironment.cpp", "src/selfcheck/main.cpp",
            "resources/x.qrc",
        ]:
            path = root / rel
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text("// fixture\n", encoding="utf-8")
        (root / "cmake/paleo-modules-ui.cmake").write_text(
            "add_library(paleo_workflow STATIC src/workflow/a.cpp)\n"
            "target_sources(paleo_workflow PRIVATE\n"
            "  ${CMAKE_CURRENT_LIST_DIR}/../src/workflow/b.cpp resources/x.qrc)\n"
            "target_link_libraries(paleo_workflow PUBLIC paleo_services Qt6::Core)\n"
            "add_library(paleo_app STATIC src/app/portableenvironment.cpp)\n"
            "add_executable(paleo src/app/main.cpp)\n"
            "add_executable(paleo_selfcheck src/selfcheck/main.cpp)\n"
            "target_sources(paleo_selfcheck PRIVATE src/app/portableenvironment.cpp)\n",
            encoding="utf-8")
        inventory, errors = scan_inventory(root)
        assert not errors, errors
        wf = inventory["modules"]["paleo_workflow"]
        assert wf["sources"] == [
            "resources/x.qrc", "src/workflow/a.cpp", "src/workflow/b.cpp"]
        assert wf["links"] == ["Qt6::Core", "paleo_services"]
        assert inventory["executables"]["paleo"]["sources"] == ["src/app/main.cpp"]
        assert "paleo_selfcheck" in inventory["executables"]

        # 反向 1：跨模块重复 owner 必须红。
        (root / "cmake/extra-dup.cmake").write_text(
            "add_library(paleo_services STATIC src/workflow/a.cpp)\n",
            encoding="utf-8")
        _inventory, errors = scan_inventory(root)
        assert any("跨模块重复归属" in e for e in errors), errors
        (root / "cmake/extra-dup.cmake").unlink()

        # 反向 2：src/**/*.cpp 无 owner 必须红。
        orphan = root / "src/workflow/orphan.cpp"
        orphan.write_text("// orphan\n", encoding="utf-8")
        _inventory, errors = scan_inventory(root)
        assert any("无 first-party owner" in e and "orphan.cpp" in e for e in errors), errors
        orphan.unlink()
        # F9-4：非 .cpp TU 扩展名同样必须全覆盖。
        orphan_cc = root / "src/workflow/orphan.cc"
        orphan_cc.write_text("// orphan cc\n", encoding="utf-8")
        _inventory, errors = scan_inventory(root)
        assert any("无 first-party owner" in e and "orphan.cc" in e for e in errors), errors
        orphan_cc.unlink()

        # v3 正向：paleo_add_core_shared + paleo_add_feature_plugin 必须精确归类 kind。
        for rel in ("src/domain/d.cpp", "src/ai/plug.cpp", "src/ai/peer.cpp"):
            p = root / rel
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_text("// plugin fixture\n", encoding="utf-8")
        (root / "cmake/extra-shared.cmake").write_text(
            "add_library(paleo_domain_obj OBJECT src/domain/d.cpp)\n"
            "paleo_add_core_shared(paleo_core_sdk EXPORT_DEFINE PALEO_CORE_SDK_EXPORTS\n"
            "  OBJECT_LIBS paleo_domain_obj LINK_PUBLIC Qt6::Core)\n"
            "paleo_add_feature_plugin(paleo_plugin_demo SOURCES src/ai/plug.cpp\n"
            "  LINK_PRIVATE paleo_core_sdk Qt6::Core)\n"
            "paleo_add_feature_plugin(paleo_plugin_peer SOURCES src/ai/peer.cpp\n"
            "  LINK_PRIVATE paleo_core_sdk Qt6::Core)\n",
            encoding="utf-8")
        inv_v3, errors = scan_inventory(root)
        assert inv_v3["version"] == 3, inv_v3
        assert inv_v3["modules"]["paleo_core_sdk"]["kind"] == "shared", inv_v3["modules"]["paleo_core_sdk"]
        assert inv_v3["modules"]["paleo_plugin_demo"]["kind"] == "plugin", inv_v3["modules"]["paleo_plugin_demo"]
        assert "paleo_domain_obj" in inv_v3["modules"]["paleo_core_sdk"]["links"]
        assert not errors, errors

        # v3 反向 1：插件互链必须红。
        (root / "cmake/extra-shared.cmake").write_text(
            "paleo_add_feature_plugin(paleo_plugin_demo SOURCES src/ai/plug.cpp\n"
            "  LINK_PRIVATE paleo_plugin_peer Qt6::Core)\n"
            "paleo_add_feature_plugin(paleo_plugin_peer SOURCES src/ai/peer.cpp\n"
            "  LINK_PRIVATE Qt6::Core)\n",
            encoding="utf-8")
        _inv, errors = scan_inventory(root)
        assert any("插件不得链接其他插件" in e for e in errors), errors

        # v3 反向 2：插件直连兼容伞必须红。
        (root / "cmake/extra-shared.cmake").write_text(
            "paleo_add_feature_plugin(paleo_plugin_demo SOURCES src/ai/plug.cpp\n"
            "  LINK_PRIVATE paleo_workflow Qt6::Core)\n"
            "paleo_add_feature_plugin(paleo_plugin_peer SOURCES src/ai/peer.cpp\n"
            "  LINK_PRIVATE Qt6::Core)\n",
            encoding="utf-8")
        _inv, errors = scan_inventory(root)
        assert any("插件不得直接链接兼容伞" in e for e in errors), errors
    print("check_module_sources selftest: OK")
    return 0


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--root", default=str(ROOT))
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--selftest", action="store_true")
    args = parser.parse_args(argv)
    if args.selftest:
        return selftest()
    return run(Path(args.root), check=args.check)


if __name__ == "__main__":
    sys.exit(main())
