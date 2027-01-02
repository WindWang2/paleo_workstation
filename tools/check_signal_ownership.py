#!/usr/bin/env python3
# 信号所有权闸（#989）：状态/意图信号由所属对象自己发出，UI 不直接触发
# workflow 内部信号、部件不替宿主伪发信号。扫描 src/**/*.cpp,h 代码里的
# `emit <obj>->` 形式的外部发射（注释/字符串举例不算）——除两类
# 有书面裁决的合法惯例外一律判红：
#
#   1. self / guard —— 所有者本人在异步续体（任务完成回调、守卫指针）里
#      发自己的信号。obj 表达式就是所有者自身，所有权未越界。
#   2. m_project —— 仅限 src/qgis/qgisprojectservice_async.cpp：服务代替
#      QGIS 框架完成工程读取的外科恢复后，按框架契约补发 readProject /
#      readProjectWithContext 生命周期信号（框架内部监听赖此重绑定）。
#
# 其余任何形式（emit m_canvas-> / emit m_host-> / emit panel_-> /
# emit m_owner-> / emit tool-> / emit combo-> …）都是替别的对象伪发信号——
# 正确做法是所属对象提供 notify*/report* 方法或级联函数，外部直调方法、
# 由所有者自己 emit（先例：ConstraintWorkflow::notifyConstraintAdded、
# WellCompositeCanvas::notifyViewportChanged）。
#
#   check_signal_ownership.py [--root PATH]
#   check_signal_ownership.py --selftest
"""信号所有权闸：除自续体/框架驱动两类裁决外，禁止 emit <obj>-> 伪发。"""
import argparse
import re
import sys
import tempfile
from pathlib import Path

from check_module_sources import CPP_EXTENSIONS

if hasattr(sys.stdout, "reconfigure"):
    sys.stdout.reconfigure(errors="replace")
    sys.stderr.reconfigure(errors="replace")

REPO = Path(__file__).resolve().parents[1]

# `emit x->signal`（对象表达式限简单标识符；`emit this->`/括号链不存在于本仓，
# 若将来出现请先评审语义再决定是否扩词表——见文件头惯例裁决）。
EMIT_RE = re.compile(r"\bemit\s+([A-Za-z_]\w*)\s*->\s*([A-Za-z_]\w*)")
# 注释与字符串整体抹成空白（保留换行，行号不漂移）——文档里举例
# `emit x->y` 不是代码发射，不能误伤；真正代码仍按原行列报出。
_CODE_ONLY_RE = re.compile(
    r'"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'|//[^\n]*|/\*.*?\*/', re.S)


def _code_only(raw):
    return _CODE_ONLY_RE.sub(lambda m: re.sub(r"[^\n]", " ", m.group()), raw)

# 惯例 1：所有者本人经 self/guard 别名发自己的信号（全仓合法）。
SELF_ALIASES = frozenset({"self", "guard"})
# 惯例 2：QGIS 生命周期驱动——逐文件 + 逐信号裁决，带理由，不得扩散。
FRAMEWORK_DRIVING = {
    "src/qgis/qgisprojectservice_async.cpp": {
        "m_project": frozenset({"readProject", "readProjectWithContext"}),
    },
}


def violations(root):
    """→ [(rel, lineno, obj, line)] 所有不在裁决白名单里的外部发射。"""
    out = []
    srcdir = Path(root) / "src"
    if not srcdir.is_dir():
        return out
    for path in sorted(srcdir.rglob("*")):
        if path.suffix not in CPP_EXTENSIONS or not path.is_file():
            continue
        rel = str(path.relative_to(root)).replace("\\", "/")
        allowed_self = SELF_ALIASES
        allowed_fw = FRAMEWORK_DRIVING.get(rel, {})
        raw = path.read_text(encoding="utf-8", errors="replace")
        code_lines = _code_only(raw).splitlines()
        raw_lines = raw.splitlines()
        for lineno, line in enumerate(code_lines, 1):
            for match in EMIT_RE.finditer(line):
                obj, sig = match.group(1), match.group(2)
                if obj in allowed_self or sig in allowed_fw.get(obj, frozenset()):
                    continue
                out.append((rel, lineno, obj, raw_lines[lineno - 1].strip()))
    return out


def run(root):
    bad = violations(root)
    for rel, lineno, obj, line in bad:
        print(f"FAIL {rel}:{lineno}: emit {obj}-> 是替别的对象伪发信号（#989）——"
              f"信号所有权在所属对象：给它加 notify*/report* 方法或级联函数，"
              f"外部直调方法、由所有者自己 emit。命中行：{line[:120]}")
    print(f"signal-ownership：扫描 src/**/*.cpp,h，违规 {len(bad)} 处"
          f"（合法惯例：self/guard 自续体；m_project 框架驱动仅限 "
          f"{'/'.join(FRAMEWORK_DRIVING)}）。")
    return 1 if bad else 0


def selftest():
    cases = []

    def check(desc, files, want):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            for rel, content in files.items():
                p = root / rel
                p.parent.mkdir(parents=True, exist_ok=True)
                p.write_text(content, encoding="utf-8")
            import contextlib
            import io as _io
            with contextlib.redirect_stdout(_io.StringIO()):
                rc = run(root)
        cases.append((desc, rc, want))

    check("裸自发射全绿", {"src/a.cpp": "void f() { emit changed(); }\n"}, 0)
    check("self 自续体绿", {"src/a.cpp": "auto l = [self] { emit self->done(); };\n"}, 0)
    check("guard 自续体绿", {"src/a.cpp": "auto l = [guard] { emit guard->done(); };\n"}, 0)
    check("宿主伪发红", {"src/ui/x.cpp": "emit m_host->hoverReadoutChanged(t);\n"}, 1)
    check("画布伪发红", {"src/ui/x.cpp": "emit m_canvas->userViewportNavigated();\n"}, 1)
    check("工具伪发红", {"src/ui/x.cpp": "emit m_sitingPickTool->cancelled();\n"}, 1)
    check("combo 伪发红", {"src/ui/x.cpp": "emit sys->currentIndexChanged(i);\n"}, 1)
    check("框架驱动裁决内绿",
          {"src/qgis/qgisprojectservice_async.cpp": "emit m_project->readProject(doc);\n"}, 0)
    check("框架驱动同对象未裁决信号红",
          {"src/qgis/qgisprojectservice_async.cpp": "emit m_project->layerWasAdded();\n"}, 1)
    check("框架驱动出裁决文件即红",
          {"src/qgis/other.cpp": "emit m_project->readProject(doc);\n"}, 1)
    check("头文件同样扫描", {"src/ui/x.h": "void f() { emit panel_->xChanged(); }\n"}, 1)
    check("注释示例不误伤",
          {"src/ui/x.cpp": "// emit m_host->hoverReadoutChanged(t);\n"
                            "/* emit m_canvas->userViewportNavigated(); */\n"}, 0)
    check("字符串示例不误伤",
          {"src/ui/x.cpp": "auto s = QStringLiteral(\"emit m_host->hoverReadoutChanged(t)\");\n"}, 0)
    check("非 src 目录不扫", {"tests/x.cpp": "emit combo->activated(1);\n"}, 0)
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        target = root / "src" / "ui" / "x.cpp"
        target.parent.mkdir(parents=True)
        target.write_text("emit a->x(); emit b->y();\n", encoding="utf-8")
        cases.append(("同一行多处伪发都计入", 0 if len(violations(root)) == 2 else 1, 0))
    failures = [f"{d}: rc={r} 期望 {w}" for d, r, w in cases if r != w]
    if failures:
        for item in failures:
            print("SELFTEST FAIL", item)
        return 1
    print(f"check_signal_ownership selftest: PASS（{len(cases)} 夹具）")
    return 0


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--root", default=str(REPO))
    ap.add_argument("--selftest", action="store_true")
    args = ap.parse_args(argv)
    if args.selftest:
        return selftest()
    return run(Path(args.root).resolve())


if __name__ == "__main__":
    sys.exit(main())
