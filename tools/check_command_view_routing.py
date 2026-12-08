#!/usr/bin/env python3
# 层：测试壳
"""UI-IA U3：命令 → 中央「面 / 文档」路由登记对账门禁。

背景：Ribbon / Ctrl+K / 文件菜单上的命令都在 `src/services/commandspec.cpp`
登记，但「这条命令触发后中央显示什么」分散在 `paleomainwindow_ribbon.cpp`、
`ribbonpanels.cpp`、`paleomainwindow_pages.cpp::showPage`、
`WorkspaceDockDocuments::open/openDocument` 等处。U3 把这层路由整理成
`docs/progress/ui-ia-u3-cmd-routing-20261208.md` 的登记表；本脚本保证登记表
不落后于 CommandSpec：

  ① 覆盖：CommandSpec 每个命令 id 在登记表中恰好出现一次；登记表不得有
     CommandSpec 之外的 id。新增命令必须先补登记「中央落点」。
  ② 词表：两张登记表的「中央落点」「路由机制」列只能取登记表「词表」小节中声明的词条，
     防止口径漂移（例如把 dock 文档写成「面」）。
  ③ 证据：两张登记表（命令表 + 非命令入口表）「证据」列的每个
     `路径::代码片段` 必须在该文件中真实存在，防止引用了已改名/删除的挂点。

用法：
  tools/check_command_view_routing.py [--root PATH]
  tools/check_command_view_routing.py --selftest
退出码：0 = 通过；1 = 有违规；2 = 用法错误（与 check_layering.py 同约定）。
"""
from __future__ import annotations

import re
import sys
import tempfile
from pathlib import Path

SPEC = "src/services/commandspec.cpp"
DOC = "docs/progress/ui-ia-u3-cmd-routing-20261208.md"

SPEC_ROW_RE = re.compile(r'^\s*\{"([A-Za-z0-9_.]+)",\s*CommandKind::', re.M)
START = "<!-- u3-routing-registry:start -->"
END = "<!-- u3-routing-registry:end -->"
NC_START = "<!-- u3-noncommand-registry:start -->"
NC_END = "<!-- u3-noncommand-registry:end -->"
TARGETS_START = "<!-- u3-vocab-targets:start -->"
TARGETS_END = "<!-- u3-vocab-targets:end -->"
ROUTES_START = "<!-- u3-vocab-routes:start -->"
ROUTES_END = "<!-- u3-vocab-routes:end -->"

ID_RE = re.compile(r"^`([A-Za-z0-9_.]+)`$")
CODE_RE = re.compile(r"`([^`]+)`")


def _block(text: str, start: str, end: str) -> str | None:
    i = text.find(start)
    j = text.find(end, i + len(start)) if i >= 0 else -1
    if i < 0 or j < 0:
        return None
    return text[i + len(start):j]


def _table_rows(block: str) -> list[list[str]]:
    rows = []
    for line in block.splitlines():
        line = line.strip()
        if not line.startswith("|"):
            continue
        cells = [c.strip() for c in line.strip("|").split("|")]
        if all(re.fullmatch(r":?-{2,}:?", c) for c in cells if c):
            continue  # 分隔行
        rows.append(cells)
    return rows[1:] if rows else rows  # 去掉表头


def _vocab(text: str, start: str, end: str) -> set[str]:
    block = _block(text, start, end) or ""
    out = set()
    for row in _table_rows(block):
        m = CODE_RE.search(row[0]) if row else None
        if m:
            out.add(m.group(1))
    return out


def _first_code(cell: str) -> str | None:
    m = CODE_RE.search(cell)
    return m.group(1) if m else None


def _evidence(cell: str) -> list[tuple[str, str]]:
    out = []
    for item in CODE_RE.findall(cell):
        if "::" in item:
            path, snippet = item.split("::", 1)
            out.append((path.strip(), snippet))
    return out


def check(root: Path) -> list[str]:
    errors: list[str] = []
    spec_path = root / SPEC
    doc_path = root / DOC
    if not spec_path.is_file():
        return [f"缺少 {SPEC}"]
    if not doc_path.is_file():
        return [f"缺少 {DOC}"]
    spec_ids = SPEC_ROW_RE.findall(spec_path.read_text(encoding="utf-8"))
    if not spec_ids:
        return [f"{SPEC}: 未解析到任何 CommandSpec 条目（解析口径失效）"]
    dup_spec = sorted({x for x in spec_ids if spec_ids.count(x) > 1})
    if dup_spec:
        errors.append(f"{SPEC}: 命令 id 重复 {dup_spec}")

    doc = doc_path.read_text(encoding="utf-8")
    block = _block(doc, START, END)
    if block is None:
        return errors + [f"{DOC}: 缺少登记表标记 {START} … {END}"]
    targets = _vocab(doc, TARGETS_START, TARGETS_END)
    routes = _vocab(doc, ROUTES_START, ROUTES_END)
    if not targets or not routes:
        errors.append(f"{DOC}: 词表小节为空或缺少标记")

    rows = _table_rows(block)
    seen: dict[str, int] = {}
    for row in rows:
        if len(row) < 7:
            errors.append(f"{DOC}: 登记行少于 7 列：{' | '.join(row)[:80]}")
            continue
        m = ID_RE.match(row[0])
        if not m:
            errors.append(f"{DOC}: 首列不是反引号命令 id：{row[0]}")
            continue
        cid = m.group(1)
        seen[cid] = seen.get(cid, 0) + 1
        target = _first_code(row[3])
        route = _first_code(row[4])
        if target not in targets:
            errors.append(f"{DOC}: {cid} 中央落点 {row[3]!r} 不在词表")
        if route not in routes:
            errors.append(f"{DOC}: {cid} 路由机制 {row[4]!r} 不在词表")
        errors += _check_evidence(root, cid, row[6])

    for cid, n in sorted(seen.items()):
        if n > 1:
            errors.append(f"{DOC}: {cid} 登记了 {n} 次")
    missing = [x for x in spec_ids if x not in seen]
    extra = sorted(set(seen) - set(spec_ids))
    if missing:
        errors.append(f"{DOC}: CommandSpec 有而登记表缺：{missing}（请补一行中央落点）")
    if extra:
        errors.append(f"{DOC}: 登记表有而 CommandSpec 无：{extra}")

    nc = _block(doc, NC_START, NC_END)
    if nc is None:
        errors.append(f"{DOC}: 缺少非命令入口表标记")
    else:
        for row in _table_rows(nc):
            if len(row) < 5:
                errors.append(f"{DOC}: 非命令入口行少于 5 列：{' | '.join(row)[:80]}")
                continue
            target = _first_code(row[2])
            if target not in targets:
                errors.append(f"{DOC}: 非命令入口「{row[0]}」中央落点 {row[2]!r} 不在词表")
            row_routes = CODE_RE.findall(row[3])
            if not row_routes or any(r not in routes for r in row_routes):
                errors.append(f"{DOC}: 非命令入口「{row[0]}」路由机制 {row[3]!r} 不在词表")
            errors += _check_evidence(root, row[0], row[4])
    return errors


def _check_evidence(root: Path, label: str, cell: str) -> list[str]:
    errs = []
    for path, snippet in _evidence(cell):
        p = root / path
        if not p.is_file():
            errs.append(f"{DOC}: {label} 证据文件不存在：{path}")
        elif snippet not in p.read_text(encoding="utf-8", errors="replace"):
            errs.append(f"{DOC}: {label} 证据片段在 {path} 中找不到：{snippet}")
    return errs


def selftest() -> int:
    spec = '\n'.join([
        'const Row kRows[] = {',
        '    {"a.one", CommandKind::View, "x", T, T, kUi},',
        '    {"b.two", CommandKind::Command, "x", T, T, kUi},',
        '};',
    ])
    vocab_t = f"{TARGETS_START}\n| 词条 | 含义 |\n| --- | --- |\n| `面:X` | x |\n{TARGETS_END}\n"
    vocab_r = f"{ROUTES_START}\n| 词条 | 含义 |\n| --- | --- |\n| `showPage` | x |\n{ROUTES_END}\n"
    header = "| 命令 ID | 命令族 | 入口 | 中央落点 | 路由机制 | 条件 | 证据 |\n| --- | --- | --- | --- | --- | --- | --- |\n"
    good_rows = ("| `a.one` | f | e | `面:X` | `showPage` | c | `src/a.cpp::alpha();` |\n"
                 "| `b.two` | f | e | `面:X` | `showPage` | c | — |\n")
    nc = f"{NC_START}\n| 入口 | 触发 | 中央落点 | 路由 | 证据 |\n| --- | --- | --- | --- | --- |\n| n | t | `面:X` | `showPage` | `src/a.cpp::alpha();` |\n{NC_END}\n"

    def build(rows: str) -> str:
        return vocab_t + vocab_r + START + "\n" + header + rows + END + "\n" + nc

    cases = {
        "good": (build(good_rows), 0),
        "missing": (build("| `a.one` | f | e | `面:X` | `showPage` | c | — |\n"), 1),
        "extra": (build(good_rows + "| `c.three` | f | e | `面:X` | `showPage` | c | — |\n"), 1),
        "dup": (build(good_rows + "| `b.two` | f | e | `面:X` | `showPage` | c | — |\n"), 1),
        "bad_target": (build(good_rows.replace("| `面:X` | `showPage` | c | — |", "| `面:Y` | `showPage` | c | — |")), 1),
        "bad_route": (build(good_rows.replace("| `面:X` | `showPage` | c | — |", "| `面:X` | `openDock` | c | — |")), 1),
        "bad_evidence": (build(good_rows.replace("alpha();", "beta();")), 1),
    }
    failures = 0
    for name, (doc, expect_fail) in cases.items():
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            (root / "src" / "services").mkdir(parents=True)
            (root / "src" / "a.cpp").write_text("void f(){ alpha(); }\n", encoding="utf-8")
            (root / SPEC).write_text(spec, encoding="utf-8")
            (root / DOC).parent.mkdir(parents=True)
            (root / DOC).write_text(doc, encoding="utf-8")
            errs = check(root)
            failed = 1 if errs else 0
            if failed != expect_fail:
                failures += 1
                print(f"selftest {name}: 期望{'红' if expect_fail else '绿'}，实得 {errs}")
    print("selftest:", "通过" if not failures else f"{failures} 个夹具不符")
    return 1 if failures else 0


def main(argv: list[str]) -> int:
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    root = Path(__file__).resolve().parents[1]
    args = argv[1:]
    if args == ["--selftest"]:
        return selftest()
    if len(args) == 2 and args[0] == "--root":
        root = Path(args[1])
    elif args:
        print(__doc__)
        return 2
    errs = check(root)
    if errs:
        print("命令→视图路由登记对账：失败")
        for e in errs:
            print("  -", e)
        return 1
    print(f"命令→视图路由登记对账：通过（{DOC}）")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
