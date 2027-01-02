#!/usr/bin/env python3
"""PR-1.3：无头 GIS 边界门禁（阻断档）。

规则：
  H1 无头 GIS 目标（paleo_qgis_map_obj / paleo_qgis_edit_obj / paleo_qgis_layout_obj /
     paleo_data_gis）不得直接或经 OBJECT_LIBS 依赖任何 GUI/UI 工具包目标
     （paleo_ui_deps / paleo_data_gis_gui / paleo_qgis_gui* / paleo_qgis_editing* /
     paleo_qgis_attribute_table* / QGIS_GUI_LIB / Qt6::Core5Compat / Qt6::OpenGLWidgets /
     Qt6::UiTools / Qt6::Pdf* / Qt6::WebEngineWidgets），不得 PUBLIC 链接
     Qt6::Widgets / Qt6::PrintSupport / Qt6::Svg（仅因上游 qgis_core 的 QgsApplication /
     QgsLayout / QgsLayoutExporter / QgsLayoutItemPicture 基类允许 PRIVATE），
     且其源文件中不得直接 #include QtWidgets 或 QGIS GUI 头文件。
  H2 功能层共享库（paleo_domain_services / paleo_domain_workflow / paleo_domain_mapping_wf）
     不得 PUBLIC 链接 GUI GIS 目标（paleo_data_gis_gui / paleo_ui_deps / Qt6::Widgets）；
     存量 PRIVATE 边冻结在 tools/headless-gis-baseline.json（只缩不涨，供 PR-1.3b 逐条拆清）。

用法：
  python tools/check_headless_gis.py [--strict]
  python tools/check_headless_gis.py --selftest
"""
import argparse
import json
import re
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BASELINE_REL = "tools/headless-gis-baseline.json"
MANIFEST_REL = "cmake/module-sources.json"

HEADLESS_TARGETS = (
    "paleo_qgis_map_obj",
    "paleo_qgis_edit_obj",
    "paleo_qgis_layout_obj",
    "paleo_data_gis",
)
FUNCTIONAL_SHARED_TARGETS = (
    "paleo_domain_services",
    "paleo_domain_workflow",
    "paleo_domain_mapping_wf",
)
FORBIDDEN_GUI_LINKS = {
    "paleo_ui_deps",
    "paleo_data_gis_gui",
    "paleo_qgis_gui",
    "paleo_qgis_gui_obj",
    "paleo_qgis_editing",
    "paleo_qgis_editing_obj",
    "paleo_qgis_attribute_table",
    "paleo_qgis_attribute_table_obj",
    "Qt6::Core5Compat",
    "Qt6::OpenGLWidgets",
    "Qt6::UiTools",
    "Qt6::Pdf",
    "Qt6::PdfWidgets",
    "Qt6::WebEngineWidgets",
    "${QGIS_GUI_LIB}",
    "QGIS_GUI_LIB",
}
HEADLESS_PRIVATE_ALLOWED = {"Qt6::Widgets", "Qt6::PrintSupport", "Qt6::Svg"}
CORE_DATA_GIS_PRIV_VAR_RE = re.compile(
    r'set\(\s*_paleo_data_gis_private_libs\s+([^)]*)\)', re.S
)
HEADLESS_SHARED_RE = re.compile(
    r'paleo_add_core_shared\(\s*(paleo_data_gis)\b(.*?)\n\)', re.S
)
HEADLESS_TLL_RE = re.compile(
    r'target_link_libraries\(\s*(paleo_qgis_(?:map|edit|layout)_obj)\b(.*?)\)', re.S
)
GUI_INC_RE = re.compile(
    r'^\s*#\s*include\s*[<"](?:'
    r'QtWidgets(?:/|$)|'
    r'Q(?:Widget|Dialog|MainWindow|DockWidget|Menu|ToolBar|ToolButton|PushButton|Label|LineEdit|ComboBox|SpinBox|DoubleSpinBox|TableWidget|TreeWidget|FileDialog|MessageBox|InputDialog|ColorDialog|ProgressDialog|Action|Application|Layout|QVBoxLayout|QHBoxLayout|QGridLayout|QFormLayout)(?:\.h)?|'
    r'(?!qgsattributetableconfig\.h[>"])qgs(?:mapcanvas|maptool|layertreeview|gui|attributetable|rubberband|highlight|vertexmarker|snapindicator|layoutdesigner|layoutview|messagebar|panelwidget|collapsiblegroupbox|projectionselectionwidget|projectionselectiondialog|extentwidget|layerproperties|rasterlayerproperties|vectorlayerproperties|labelingwidget|advanceddigitizing|editorwidgetregistry|processingguiregistry|processingalgorithmwidgetbase|processingparameterswidget|processingwidgetwrapper).*\.h'
    r')[>"]',
    re.M | re.I,
)
SHARED_PRIVATE_RE = re.compile(
    r'paleo_add_core_shared\(\s*(paleo_domain_(?:services|workflow|mapping_wf))\b(.*?)\n\)',
    re.S,
)
DOMAIN_SERVICES_PRIV_VAR_RE = re.compile(
    r'set\(\s*_paleo_domain_services_private\s+([^)]*)\)', re.S
)

if hasattr(sys.stdout, "reconfigure"):
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")


def parse_functional_gui_edges(root: Path):
    """Return (public_edges, private_edges) for FUNCTIONAL_SHARED_TARGETS."""
    pub, priv = set(), set()
    p = root / "cmake/paleo-domain-shared.cmake"
    if not p.exists():
        return pub, priv
    txt = p.read_text(encoding="utf-8")
    services_priv_var = set()
    vm = DOMAIN_SERVICES_PRIV_VAR_RE.search(txt)
    if vm:
        services_priv_var = set(re.findall(r'\S+', vm.group(1)))
    for m in SHARED_PRIVATE_RE.finditer(txt):
        target = m.group(1)
        body = m.group(2)
        mode = None
        for tok in re.findall(r'#[^\n]*|\S+', body):
            if tok.startswith("#"):
                continue
            if tok in ("EXPORT_DEFINE", "OBJECT_LIBS", "SOURCES", "LINK_PUBLIC", "LINK_PRIVATE"):
                mode = tok
                continue
            if tok == "${_paleo_domain_services_private}":
                if mode == "LINK_PRIVATE":
                    for x in services_priv_var:
                        if x in FORBIDDEN_GUI_LINKS:
                            priv.add(f"{target}->{x}")
                elif mode == "LINK_PUBLIC":
                    for x in services_priv_var:
                        if x in FORBIDDEN_GUI_LINKS:
                            pub.add(f"{target}->{x}")
                continue
            if tok in FORBIDDEN_GUI_LINKS:
                if mode == "LINK_PUBLIC":
                    pub.add(f"{target}->{tok}")
                elif mode == "LINK_PRIVATE":
                    priv.add(f"{target}->{tok}")
    return pub, priv


def parse_headless_public_widgets(root: Path):
    """Return PUBLIC/INTERFACE Qt6::Widgets edges on headless GIS targets."""
    pub = set()
    p_core = root / "cmake/paleo-core-shared.cmake"
    if p_core.exists():
        txt = p_core.read_text(encoding="utf-8")
        priv_var = set()
        vm = CORE_DATA_GIS_PRIV_VAR_RE.search(txt)
        if vm:
            priv_var = set(re.findall(r'\S+', vm.group(1)))
        for m in HEADLESS_SHARED_RE.finditer(txt):
            target, body = m.group(1), m.group(2)
            mode = None
            for tok in re.findall(r'#[^\n]*|\S+', body):
                if tok.startswith("#"):
                    continue
                if tok in ("EXPORT_DEFINE", "OBJECT_LIBS", "SOURCES", "LINK_PUBLIC", "LINK_PRIVATE"):
                    mode = tok
                    continue
                vals = priv_var if tok == "${_paleo_data_gis_private_libs}" else {tok}
                for v in vals:
                    if v in HEADLESS_PRIVATE_ALLOWED and mode == "LINK_PUBLIC":
                        pub.add(f"{target}->{v}")
                    elif v in FORBIDDEN_GUI_LINKS:
                        pub.add(f"{target}->{v}({mode})")
    # paleo_qgis_(map|edit|layout)_obj 的 target_link_libraries 分散在
    # paleo-modules-data.cmake 与 extra-*.cmake（edit/layout 在
    # extra-domain-mapping.cmake）；扫描全量 cmake 文件（跳过 verify-*
    # 自检夹具），只看单一文件会漏掉 edit/layout 的 PUBLIC 链接。
    cmake_files = [root / "CMakeLists.txt"]
    cmake_dir = root / "cmake"
    if cmake_dir.is_dir():
        cmake_files.extend(sorted(cmake_dir.glob("*.cmake")))
    for p_mod in cmake_files:
        if not p_mod.is_file() or p_mod.name.startswith("verify-"):
            continue
        txt = p_mod.read_text(encoding="utf-8", errors="replace")
        for m in HEADLESS_TLL_RE.finditer(txt):
            target, body = m.group(1), m.group(2)
            mode = None
            for tok in re.findall(r'#[^\n]*|\S+', body):
                if tok.startswith("#"):
                    continue
                if tok in ("PUBLIC", "PRIVATE", "INTERFACE"):
                    mode = tok
                    continue
                if tok in HEADLESS_PRIVATE_ALLOWED and mode in ("PUBLIC", "INTERFACE", None):
                    pub.add(f"{target}->{tok}")
    return pub


def analyze(root: Path, baseline: dict):
    findings, shrinkable = [], []
    manifest = json.loads((root / MANIFEST_REL).read_text(encoding="utf-8"))
    mods = manifest["modules"]

    for tgt in HEADLESS_TARGETS:
        info = mods.get(tgt)
        if not info:
            findings.append(f"headless 目标缺失：{tgt}")
            continue
        for link in sorted(info.get("links", [])):
            if link in FORBIDDEN_GUI_LINKS:
                findings.append(f"H1: headless 目标 {tgt} 链接了 GUI 依赖 {link}")
        for src in sorted(info.get("sources", [])):
            fp = root / src
            if fp.is_file():
                hit = GUI_INC_RE.search(fp.read_text(encoding="utf-8", errors="replace"))
                if hit:
                    findings.append(f"H1: headless 源 {src} 直接包含了 GUI 头：{hit.group(0).strip()}")

    for edge in sorted(parse_headless_public_widgets(root)):
        findings.append(f"H1: headless 目标禁止 PUBLIC 链接 GUI/Widgets：{edge}")

    pub_edges, priv_edges = parse_functional_gui_edges(root)
    for edge in sorted(pub_edges):
        findings.append(f"H2: 功能层共享库禁止 PUBLIC 依赖 GUI 目标：{edge}")

    allowed_priv = set(baseline.get("functional_private_gui_edges", []))
    for edge in sorted(priv_edges - allowed_priv):
        findings.append(f"H2: 功能层共享库新增 PRIVATE GUI 依赖：{edge}")
    for edge in sorted(allowed_priv - priv_edges):
        shrinkable.append(f"functional_private_gui_edges 可收缩：{edge}")

    return findings, shrinkable


def run(root: Path, strict: bool = False) -> int:
    baseline = json.loads((root / BASELINE_REL).read_text(encoding="utf-8"))
    findings, shrinkable = analyze(root, baseline)
    for f in findings:
        print(f"FAIL [HEADLESS-GIS] {f}")
    for s in shrinkable:
        print(f"NOTE [HEADLESS-GIS] {s}")
    if findings:
        print(f"headless-gis：{len(findings)} 条违规 → exit 1")
        return 1
    if strict and shrinkable:
        print(f"headless-gis：--strict 下有 {len(shrinkable)} 条可收缩基线 → exit 1")
        return 1
    print(f"headless-gis：通过（0 违规，冻结 PRIVATE 边 {len(baseline.get('functional_private_gui_edges', []))} 条）")
    return 0


def selftest() -> int:
    ok_all = True

    def check(name, cond, detail=""):
        nonlocal ok_all
        print(f"  {'PASS' if cond else 'FAIL'} {name}" + (f" ({detail})" if not cond and detail else ""))
        ok_all = ok_all and cond

    with tempfile.TemporaryDirectory() as tmp:
        r = Path(tmp)
        (r / "cmake").mkdir()
        (r / "tools").mkdir()
        (r / "src/qgis").mkdir(parents=True)
        (r / "src/qgis/core.cpp").write_text("#include <qgsproject.h>\n", encoding="utf-8")
        (r / "cmake/module-sources.json").write_text(json.dumps({
            "modules": {
                "paleo_qgis_map_obj": {"sources": ["src/qgis/core.cpp"], "links": ["paleo_deps"]},
                "paleo_qgis_edit_obj": {"sources": [], "links": ["paleo_qgis_map_obj"]},
                "paleo_qgis_layout_obj": {"sources": [], "links": ["paleo_qgis_map_obj"]},
                "paleo_data_gis": {"sources": [], "links": ["paleo_deps", "paleo_qgis_map_obj"]},
            }
        }), encoding="utf-8")
        (r / "cmake/paleo-domain-shared.cmake").write_text(
            "set(_paleo_domain_services_private paleo_data_gis_gui)\n"
            "paleo_add_core_shared(paleo_domain_services\n"
            "  LINK_PUBLIC paleo_data_gis\n"
            "  LINK_PRIVATE ${_paleo_domain_services_private}\n)\n",
            encoding="utf-8",
        )
        (r / BASELINE_REL).write_text(json.dumps({
            "version": 1,
            "functional_private_gui_edges": ["paleo_domain_services->paleo_data_gis_gui"],
        }), encoding="utf-8")
        check("干净夹具通过", run(r, strict=True) == 0)

        (r / "src/qgis/core.cpp").write_text("#include <qgsmapcanvas.h>\n", encoding="utf-8")
        check("headless 源包含 GUI 头被拦截", run(r, strict=True) == 1)
        (r / "src/qgis/core.cpp").write_text("#include <qgsproject.h>\n", encoding="utf-8")

        (r / "cmake/module-sources.json").write_text(json.dumps({
            "modules": {
                "paleo_qgis_map_obj": {"sources": ["src/qgis/core.cpp"], "links": ["paleo_deps", "paleo_ui_deps"]},
                "paleo_qgis_edit_obj": {"sources": [], "links": ["paleo_qgis_map_obj"]},
                "paleo_qgis_layout_obj": {"sources": [], "links": ["paleo_qgis_map_obj"]},
                "paleo_data_gis": {"sources": [], "links": ["paleo_deps", "paleo_qgis_map_obj"]},
            }
        }), encoding="utf-8")
        check("headless 目标链接 paleo_ui_deps 被拦截", run(r, strict=True) == 1)
        (r / "cmake/module-sources.json").write_text(json.dumps({
            "modules": {
                "paleo_qgis_map_obj": {"sources": ["src/qgis/core.cpp"], "links": ["paleo_deps"]},
                "paleo_qgis_edit_obj": {"sources": [], "links": ["paleo_qgis_map_obj"]},
                "paleo_qgis_layout_obj": {"sources": [], "links": ["paleo_qgis_map_obj"]},
                "paleo_data_gis": {"sources": [], "links": ["paleo_deps", "paleo_qgis_map_obj"]},
            }
        }), encoding="utf-8")

        (r / "cmake/paleo-domain-shared.cmake").write_text(
            "paleo_add_core_shared(paleo_domain_workflow\n"
            "  LINK_PUBLIC paleo_data_gis paleo_data_gis_gui\n)\n",
            encoding="utf-8",
        )
        check("功能层 PUBLIC 链接 GUI 被拦截且 --strict 报可收缩", run(r, strict=True) == 1)

        (r / "cmake/paleo-domain-shared.cmake").write_text(
            "set(_paleo_domain_services_private paleo_data_gis_gui)\n"
            "paleo_add_core_shared(paleo_domain_services\n"
            "  LINK_PUBLIC paleo_data_gis\n"
            "  LINK_PRIVATE ${_paleo_domain_services_private}\n)\n",
            encoding="utf-8",
        )
        (r / "cmake/paleo-core-shared.cmake").write_text(
            "set(_paleo_data_gis_private_libs Qt6::Widgets)\n"
            "paleo_add_core_shared(paleo_data_gis\n"
            "  LINK_PUBLIC paleo_core_sdk\n"
            "  LINK_PRIVATE ${_paleo_data_gis_private_libs}\n)\n",
            encoding="utf-8",
        )
        check("headless 目标 PRIVATE Qt6::Widgets 通过", run(r, strict=True) == 0)

        (r / "cmake/paleo-core-shared.cmake").write_text(
            "paleo_add_core_shared(paleo_data_gis\n"
            "  LINK_PUBLIC paleo_core_sdk Qt6::Widgets\n)\n",
            encoding="utf-8",
        )
        check("headless 目标 PUBLIC Qt6::Widgets 被拦截", run(r, strict=True) == 1)

        # edit/layout 的 TLL 位于 extra-*.cmake：PRIVATE 允许、PUBLIC 必须拦截。
        (r / "cmake/paleo-core-shared.cmake").write_text(
            "set(_paleo_data_gis_private_libs Qt6::Widgets)\n"
            "paleo_add_core_shared(paleo_data_gis\n"
            "  LINK_PUBLIC paleo_core_sdk\n"
            "  LINK_PRIVATE ${_paleo_data_gis_private_libs}\n)\n",
            encoding="utf-8",
        )
        (r / "cmake/extra-domain-mapping.cmake").write_text(
            "target_link_libraries(paleo_qgis_layout_obj\n"
            "  PUBLIC paleo_qgis_map_obj Qt6::Core\n"
            "  PRIVATE Qt6::Widgets Qt6::PrintSupport Qt6::Svg\n)\n",
            encoding="utf-8",
        )
        check("extra-*.cmake 中 layout PRIVATE Qt6::Widgets 通过", run(r, strict=True) == 0)
        (r / "cmake/extra-domain-mapping.cmake").write_text(
            "target_link_libraries(paleo_qgis_layout_obj\n"
            "  PUBLIC paleo_qgis_map_obj Qt6::Core Qt6::Widgets\n)\n",
            encoding="utf-8",
        )
        check("extra-*.cmake 中 layout PUBLIC Qt6::Widgets 被拦截", run(r, strict=True) == 1)

    print(f"check_headless_gis selftest: {'PASS' if ok_all else 'FAIL'}")
    return 0 if ok_all else 1


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--root", default=str(ROOT))
    ap.add_argument("--strict", action="store_true")
    ap.add_argument("--selftest", action="store_true")
    a = ap.parse_args(argv)
    if a.selftest:
        return selftest()
    return run(Path(a.root), a.strict)


if __name__ == "__main__":
    sys.exit(main())
