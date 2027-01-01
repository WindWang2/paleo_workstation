#!/usr/bin/env python3
# 层：测试壳
# P3 停靠与 P4 窗口套件封装边界门禁（WORKBENCH_SHELL_PLAN §2）。
#
# 用法：
#   check_docking_boundary.py [--root ROOT]
#   check_docking_boundary.py --selftest
#   未知参数 exit 2。
#
# 规则面：
#   1. ads-encapsulation：src/**/*.{h,hpp,cpp} 剥注释后，src/ui/docking/ 之外禁止
#      #include 任何 ADS 头或出现 `ads::`。
#   2. ads-header-leak：src/ui/docking/**/*.{h,hpp} 头文件本身同样禁止 #include
#      ADS 头或出现 `ads::`（强制 pimpl，ADS 类型只留在 src/ui/docking/*.cpp）。
#   3. qwindowkit-encapsulation：src/**/*.{h,hpp,cpp} 除 src/ui/chrome/ 之外禁止
#      #include <QWKCore/...> / <QWKWidgets/...> 或出现 `QWK::`。
#   4. qwindowkit-header-leak：src/ui/chrome/**/*.{h,hpp} 头文件本身同样禁止
#      #include QWindowKit 头或出现 `QWK::`（强制 pimpl，只留在 *.cpp）。

import re
import shutil
import sys
import tempfile
from pathlib import Path

from check_module_sources import CPP_EXTENSIONS, CPP_HEADER_EXTENSIONS

CPP_COMMENT_RE = re.compile(r"//[^\n]*|/\*.*?\*/", re.S)

ADS_HEADERS = (
    "DockManager.h",
    "DockWidget.h",
    "DockAreaWidget.h",
    "DockContainerWidget.h",
    "FloatingDockContainer.h",
    "DockComponentsFactory.h",
    "ads_globals.h",
    "DockOverlay.h",
    "DockSplitter.h",
    "DockAreaTabBar.h",
    "DockAreaTitleBar.h",
    "DockFocusController.h",
    "DockWidgetTab.h",
    "DockingStateReader.h",
    "FloatingDragPreview.h",
    "IconProvider.h",
    "AutoHideSideBar.h",
    "AutoHideTab.h",
    "AutoHideDockContainer.h",
)

ADS_INC_RE = re.compile(
    r'^\s*#\s*include\s*[<"](?:[^>"]*/)?(?:' + "|".join(re.escape(h) for h in ADS_HEADERS) + r')[>"]',
    re.M,
)
ADS_NS_RE = re.compile(r"\bads::")
QWK_INC_RE = re.compile(r'^\s*#\s*include\s*[<"](?:QWKCore|QWKWidgets)/', re.M)
QWK_NS_RE = re.compile(r"\bQWK::")


def scan_repo(root: Path):
    errors = []
    src_dir = root / "src"
    if not src_dir.is_dir():
        return [f"missing src directory: {src_dir}"]

    for p in sorted(src_dir.rglob("*")):
        if p.suffix not in CPP_EXTENSIONS or not p.is_file():
            continue
        rel = p.relative_to(root).as_posix()
        raw = p.read_text(encoding="utf-8", errors="replace")
        code = CPP_COMMENT_RE.sub(
            lambda m: "".join("\n" if ch == "\n" else " " for ch in m.group()),
            raw,
        )
        in_docking = rel.startswith("src/ui/docking/")
        in_chrome = rel.startswith("src/ui/chrome/")
        is_header = p.suffix in CPP_HEADER_EXTENSIONS

        if not in_docking:
            m = ADS_INC_RE.search(code)
            if m:
                ln = code.count("\n", 0, m.start()) + 1
                errors.append(f"{rel}:{ln}: [ads-encapsulation] ADS include outside src/ui/docking/")
            m = ADS_NS_RE.search(code)
            if m:
                ln = code.count("\n", 0, m.start()) + 1
                errors.append(f"{rel}:{ln}: [ads-encapsulation] ads:: symbol outside src/ui/docking/")
        elif is_header:
            m = ADS_INC_RE.search(code)
            if m:
                ln = code.count("\n", 0, m.start()) + 1
                errors.append(f"{rel}:{ln}: [ads-header-leak] ADS include forbidden in docking public header")
            m = ADS_NS_RE.search(code)
            if m:
                ln = code.count("\n", 0, m.start()) + 1
                errors.append(f"{rel}:{ln}: [ads-header-leak] ads:: symbol forbidden in docking public header")

        if not in_chrome:
            m = QWK_INC_RE.search(code)
            if m:
                ln = code.count("\n", 0, m.start()) + 1
                errors.append(f"{rel}:{ln}: [qwindowkit-encapsulation] QWindowKit include outside src/ui/chrome/")
            m = QWK_NS_RE.search(code)
            if m:
                ln = code.count("\n", 0, m.start()) + 1
                errors.append(f"{rel}:{ln}: [qwindowkit-encapsulation] QWK:: symbol outside src/ui/chrome/")
        elif is_header:
            m = QWK_INC_RE.search(code)
            if m:
                ln = code.count("\n", 0, m.start()) + 1
                errors.append(f"{rel}:{ln}: [qwindowkit-header-leak] QWindowKit include forbidden in chrome public header")
            m = QWK_NS_RE.search(code)
            if m:
                ln = code.count("\n", 0, m.start()) + 1
                errors.append(f"{rel}:{ln}: [qwindowkit-header-leak] QWK:: symbol forbidden in chrome public header")

    return errors


def run_selftest() -> int:
    tmp = Path(tempfile.mkdtemp(prefix="docking_boundary_selftest_"))
    try:
        (tmp / "src" / "ui" / "docking").mkdir(parents=True)
        (tmp / "src" / "ui" / "chrome").mkdir(parents=True)
        # Valid files
        (tmp / "src" / "ui" / "docking" / "dockhost.h").write_text(
            "// ads:: mentioned in comment is allowed\nclass DockHost {};\n", encoding="utf-8"
        )
        (tmp / "src" / "ui" / "docking" / "dockhost.cpp").write_text(
            "#include <DockManager.h>\nvoid f() { ads::CDockManager *m = nullptr; (void)m; }\n",
            encoding="utf-8",
        )
        (tmp / "src" / "ui" / "chrome" / "titlebar.h").write_text(
            "// QWK:: mentioned in comment is allowed\nclass TitleBar {};\n",
            encoding="utf-8",
        )
        (tmp / "src" / "ui" / "chrome" / "titlebar.cpp").write_text(
            "#include <QWKWidgets/widgetwindowagent.h>\nvoid g() { QWK::WidgetWindowAgent *a = nullptr; (void)a; }\n",
            encoding="utf-8",
        )
        errs = scan_repo(tmp)
        assert not errs, f"unexpected valid-case errors: {errs}"

        # Violations: ADS outside docking, ADS in docking header, QWK outside chrome, QWK in chrome header
        (tmp / "src" / "ui" / "leak.cpp").write_text(
            "#include <DockWidget.h>\nvoid f() { ads::CDockWidget *w = nullptr; (void)w; }\n",
            encoding="utf-8",
        )
        (tmp / "src" / "ui" / "docking" / "bad.h").write_text(
            "#include <FloatingDockContainer.h>\nnamespace ads { class CDockManager; }\n",
            encoding="utf-8",
        )
        (tmp / "src" / "ui" / "badchrome.cpp").write_text(
            "#include <QWKCore/qwkglobal.h>\nvoid h() { QWK::WindowFlag f; (void)f; }\n",
            encoding="utf-8",
        )
        (tmp / "src" / "ui" / "chrome" / "bad.h").write_text(
            "#include <QWKWidgets/widgetwindowagent.h>\nvoid bad(QWK::WidgetWindowAgent *a);\n",
            encoding="utf-8",
        )
        errs = scan_repo(tmp)
        assert any("ads-encapsulation" in e and "leak.cpp" in e for e in errs), errs
        assert any("ads-header-leak" in e and "bad.h" in e for e in errs), errs
        assert any("qwindowkit-encapsulation" in e and "badchrome.cpp" in e for e in errs), errs
        assert any("qwindowkit-header-leak" in e and "chrome/bad.h" in e for e in errs), errs
        assert len(errs) >= 7, errs
        print("check_docking_boundary selftest: OK")
        return 0
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def main(argv) -> int:
    root = Path(__file__).resolve().parent.parent
    selftest = False
    i = 0
    while i < len(argv):
        arg = argv[i]
        if arg == "--selftest":
            selftest = True
        elif arg == "--root" and i + 1 < len(argv):
            i += 1
            root = Path(argv[i]).resolve()
        else:
            print(f"unknown argument: {arg}", file=sys.stderr)
            return 2
        i += 1
    if selftest:
        return run_selftest()
    errors = scan_repo(root)
    for err in errors:
        print(f"ERROR: {err}", file=sys.stderr)
    print(f"check_docking_boundary: {len(errors)} errors")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
