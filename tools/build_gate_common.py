#!/usr/bin/env python3
"""Gate（编译门禁，警告档）公共解析：ui 源归属 + add_paleo_test 链接面 + 基线解析。

被 tools/check_ui_target_sources.py（G1）与 tools/check_test_link_policy.py（G2）共用。
规则、豁免格式与升 error 方法见 docs/build-gate.md。

扫描面：CMakeLists.txt + cmake/**/*.cmake（含 cmake/paleo-modules-ui.cmake 基座与
全部 cmake/extra-*.cmake；排除 cmake/verify-*.cmake 自检夹具里的合成 cmake 文本）。
"""
import json
import os
import re
import subprocess
from pathlib import Path

DOC = "docs/build-gate.md"
BASELINE_REL = "tools/build-gate-baseline.json"
UI_SOURCE_RE = re.compile(r"(?<![A-Za-z0-9_./-])(?:\$\{CMAKE_(?:CURRENT_)?SOURCE_DIR\}/)?"
                          r"(src/ui/[A-Za-z0-9_./+-]+\.(?:cpp|cc|cxx|h|hpp|hxx))\b")
UI_FILE_RE = re.compile(r"^src/ui/.+\.(?:cpp|cc|cxx|h|hpp|hxx)$")
SEISMIC_RE = re.compile(r"^src/ui/(?:seismic3d|seismicsection)/")
CPP_EXT = (".cpp", ".cc", ".cxx")
BARE_UI = "paleo_ui"
SEISMIC_TARGET = "paleo_ui_seismic"
# PR-4.1 把剖面对象 dock/inspector/export UI 拆成 paleo_plugin_seismic 内部对象库；
# 它仍是地震域归属（不是裸 paleo_ui），G1 视为合法地震 owner。
SEISMIC_OWNERS = frozenset({
    SEISMIC_TARGET,
    f"{SEISMIC_TARGET}_obj",
    "paleo_ui_seismic_sectionobj_obj",
    "paleo_ui_seismic_sectionobj",
})


def is_seismic_owner(owners):
    return any(o in SEISMIC_OWNERS for o in owners)
# G3 口径：\bpaleo_ui\b 精确匹配，排除 paleo_ui_*（paleo_ui_deps / paleo_ui_seismic …）
HEAVY_LIBS = ("paleo_ui", "paleo_core")
KEYWORDS = {"LIBS", "SOURCES", "MODULE", "TESTS"}


# ---------------------------------------------------------------- cmake 文本
def mask_comments(text):
    """把行注释替换成等长空白（保留换行与行号）。返回 (code, comments)。
    comments[i] = 第 i+1 行的注释正文（不含 #），无注释为 ""。"""
    code_lines, comments = [], []
    for line in text.split("\n"):
        inq = False
        cut = None
        k = 0
        while k < len(line):
            ch = line[k]
            if ch == '"':
                inq = not inq
            elif ch == "\\" and inq:
                k += 1
            elif ch == "#" and not inq:
                cut = k
                break
            k += 1
        if cut is None:
            code_lines.append(line)
            comments.append("")
        else:
            code_lines.append(line[:cut] + " " * (len(line) - cut))
            comments.append(line[cut + 1:].strip())
    return "\n".join(code_lines), comments


def iter_calls(code, names):
    """产出 (name, body, start_line, end_line, end_offset)。括号配对，忽略引号内的调用起点与括号。"""
    in_quote = bytearray(len(code))
    q = False
    k = 0
    while k < len(code):
        ch = code[k]
        if ch == "\\" and q and k + 1 < len(code):
            in_quote[k] = in_quote[k + 1] = 1
            k += 2
            continue
        if ch == '"':
            q = not q
        in_quote[k] = 1 if q else 0
        k += 1
    pat = re.compile(r"(?<![A-Za-z0-9_])(" + "|".join(names) + r")\s*\(", re.I)
    for m in pat.finditer(code):
        if in_quote[m.start()]:
            continue
        i = m.end()
        depth = 1
        j = i
        inq = False
        while j < len(code) and depth:
            ch = code[j]
            if ch == "\\" and inq:
                j += 2
                continue
            if ch == '"':
                inq = not inq
            elif not inq and ch == "(":
                depth += 1
            elif not inq and ch == ")":
                depth -= 1
            j += 1
        start_line = code.count("\n", 0, m.start()) + 1
        end_line = code.count("\n", 0, j) + 1
        yield m.group(1).lower(), code[i:j - 1], start_line, end_line, j


def line_of(code, offset):
    return code.count("\n", 0, offset) + 1


# ---------------------------------------------------------------- 文件集合
def list_repo_files(root):
    root = Path(root)
    try:
        out = subprocess.run(["git", "-C", str(root), "ls-files", "-z", "--cached",
                              "--others", "--exclude-standard"],
                             capture_output=True, check=True)
        files = [p for p in out.stdout.decode("utf-8", "replace").split("\0") if p]
        # 已删除但仍在 index 的文件剔除
        files = [p for p in files if (root / p).exists()]
        if files:
            return files
    except (OSError, subprocess.CalledProcessError):
        pass
    files = []
    for dirpath, dirnames, filenames in os.walk(root):
        dirnames[:] = [d for d in dirnames if d not in (".git", "build", "vendor")]
        for fn in filenames:
            files.append(os.path.relpath(os.path.join(dirpath, fn), root).replace(os.sep, "/"))
    return files


def cmake_files(files):
    res = []
    for f in files:
        if f == "CMakeLists.txt":
            res.append(f)
        elif f.startswith("cmake/") and f.endswith(".cmake") and \
                not os.path.basename(f).startswith("verify-"):
            res.append(f)
    return sorted(res)


class Snapshot:
    """某一时刻仓库的 Gate 视角：ui 源归属、磁盘 ui 文件、测试 LIBS。"""

    def __init__(self):
        self.owners = {}        # src/ui/... -> [ {target, cmake, line} ]
        self.ui_files = set()   # 磁盘/索引上的 src/ui/**/*.{cpp,h}
        self.tests = {}         # name -> [ {libs, implicit_core, cmake, line, reasons} ]
        self.targets = set()    # 所有 add_library 的 paleo_* 目标
        self.cmake_scanned = []
        self.label = ""

    def to_baseline(self):
        return {
            "version": 1,
            "owners": {s: sorted({o["target"] for o in v}) for s, v in sorted(self.owners.items())},
            "ui_files": sorted(self.ui_files),
            "tests": {n: sorted({l for e in v for l in e["libs"]} |
                                ({"paleo_core"} if any(e["implicit_core"] for e in v) else set()))
                      for n, v in sorted(self.tests.items())},
        }


REASON_RE = re.compile(r"\b(paleo_ui_source_reason|paleo_ui_link_reason|paleo_core_link_reason)"
                       r"\s*[:：]\s*(.*)$")


def _above_comments(comments, ln):
    """ln 行紧邻上方的连续纯注释行。"""
    res = []
    k = ln - 1
    while 1 <= k <= len(comments) and comments[k - 1] and not code_has_content[k - 1]:
        res.append(k)
        k -= 1
    return res


def _reasons_near(comments, lines, call_start=None):
    """收集给定行（含行尾注释）及其紧邻上方连续注释行中的豁免标记。
    call_start：所属调用的起始行——调用起始行的行尾注释与其上方连续注释也算
    （一条 `# paleo_ui_source_reason:` 写在 target_sources( 上方即可覆盖块内各源）。"""
    found = {}
    probe = set()
    anchors = list(lines) + ([call_start] if call_start else [])
    for ln in anchors:
        probe.add(ln)
        probe.update(_above_comments(comments, ln))
    for ln in sorted(probe):
        if 1 <= ln <= len(comments):
            m = REASON_RE.search(comments[ln - 1])
            if m and m.group(2).strip():
                found.setdefault(m.group(1), m.group(2).strip())
    return found


code_has_content = []  # 由 _parse_cmake_text 设置（模块内临时状态，单线程使用）


def _parse_cmake_text(rel, text, snap):
    global code_has_content
    code, comments = mask_comments(text)
    code_has_content = [bool(l.strip()) for l in code.split("\n")]
    raw_lines = text.split("\n")

    for name, body, sl, el, _ in iter_calls(code, ["add_library", "target_sources"]):
        toks = body.split()
        if not toks:
            continue
        target = toks[0]
        if name == "add_library" and re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]*", target):
            snap.targets.add(target)
        for m in UI_SOURCE_RE.finditer(body):
            ln = sl + body.count("\n", 0, m.start())
            snap.owners.setdefault(m.group(1), []).append(
                {"target": target, "cmake": rel, "line": ln,
                 "reasons": _reasons_near(comments, [ln], call_start=sl)})

    for name, body, sl, el, end_off in iter_calls(code, ["add_paleo_test", "add_paleo_test_batch"]):
        toks = body.split()
        if not toks:
            continue
        fields = _parse_fields(toks[1:])
        test_names = [toks[0]] if name == "add_paleo_test" else fields["TESTS"]
        libs, implicit = _parse_libs(toks[1:])
        # 同行尾注释（原始行）+ 调用覆盖行 + 上方连续注释
        trailing = ""
        if el <= len(raw_lines):
            trailing = comments[el - 1]
        lines = list(range(sl, el + 1))
        reasons = _reasons_near(comments, lines)
        if trailing:
            m = REASON_RE.search(trailing)
            if m and m.group(2).strip():
                reasons.setdefault(m.group(1), m.group(2).strip())
        for tname in test_names:
            if not re.fullmatch(r"[A-Za-z0-9_.+-]+", tname) or tname.startswith("$"):
                continue
            snap.tests.setdefault(tname, []).append(
                {"libs": libs, "implicit_core": implicit, "cmake": rel, "line": sl,
                 "reasons": reasons})


def _parse_fields(toks):
    fields = {key: [] for key in KEYWORDS}
    mode = None
    for t in toks:
        if t in KEYWORDS:
            mode = t
            continue
        if mode:
            fields[mode].append(t)
    return fields


def _parse_libs(toks):
    fields = _parse_fields(toks)
    libs = fields["LIBS"]
    return libs, not libs


def snapshot_from_worktree(root):
    root = Path(root)
    snap = Snapshot()
    files = list_repo_files(root)
    snap.ui_files = {f for f in files if UI_FILE_RE.match(f)}
    for rel in cmake_files(files):
        text = (root / rel).read_text(encoding="utf-8", errors="replace")
        snap.cmake_scanned.append(rel)
        _parse_cmake_text(rel, text, snap)
    snap.label = "工作区"
    return snap


def snapshot_from_git(root, ref):
    root = Path(root)
    out = subprocess.run(["git", "-C", str(root), "ls-tree", "-r", "--name-only", "-z", ref],
                         capture_output=True, check=True)
    files = [p for p in out.stdout.decode("utf-8", "replace").split("\0") if p]
    snap = Snapshot()
    snap.ui_files = {f for f in files if UI_FILE_RE.match(f)}
    for rel in cmake_files(files):
        blob = subprocess.run(["git", "-C", str(root), "show", f"{ref}:{rel}"],
                              capture_output=True, check=True)
        snap.cmake_scanned.append(rel)
        _parse_cmake_text(rel, blob.stdout.decode("utf-8", "replace"), snap)
    snap.label = f"git {ref[:12]}"
    return snap


# ---------------------------------------------------------------- 基线解析
class BaselineError(Exception):
    pass


def _git(root, *args):
    return subprocess.run(["git", "-C", str(root), *args], capture_output=True, text=True)


def resolve_baseline(root, base="origin/master", baseline_file=None, mode="auto"):
    """返回 (baseline_dict, 描述)。
    mode: auto = git merge-base 优先，失败回落 baseline 文件；git；file。"""
    root = Path(root)
    git_err = ""
    if mode in ("auto", "git"):
        ok = _git(root, "rev-parse", "--verify", "--quiet", f"{base}^{{commit}}")
        if ok.returncode == 0:
            mb = _git(root, "merge-base", base, "HEAD")
            if mb.returncode == 0 and mb.stdout.strip():
                ref = mb.stdout.strip()
                try:
                    snap = snapshot_from_git(root, ref)
                    return snap.to_baseline(), f"git merge-base({base}, HEAD) = {ref[:12]}"
                except subprocess.CalledProcessError as e:
                    git_err = e.stderr.decode("utf-8", "replace").strip()
            else:
                git_err = mb.stderr.strip()
        else:
            git_err = f"找不到基线 ref {base}"
        if mode == "git":
            raise BaselineError(git_err)
    path = Path(baseline_file) if baseline_file else root / BASELINE_REL
    if not path.is_absolute():
        path = root / path
    if path.is_file():
        data = json.loads(path.read_text(encoding="utf-8"))
        why = f"（git 基线不可用：{git_err}）" if git_err else ""
        try:
            shown = path.relative_to(root).as_posix()
        except ValueError:
            shown = str(path)
        return data, f"baseline 文件 {shown}{why}"
    raise BaselineError(git_err or f"baseline 文件不存在：{path}")


def is_cpp(path):
    return path.endswith(CPP_EXT)


def heavy_hits(libs, implicit_core):
    hits = [l for l in HEAVY_LIBS if l in libs]
    if implicit_core and "paleo_core" not in hits:
        hits.append("paleo_core")
    return hits

def stale_baseline_entries(cur, base):
    """统计回落基线中在当前树已不存在的僵尸条目（owners / ui_files / tests）。"""
    stale_owners = sorted(s for s in base.get("owners", {}) if s not in cur.owners)
    stale_ui_files = sorted(s for s in base.get("ui_files", []) if s not in cur.ui_files)
    stale_tests = sorted(t for t in base.get("tests", {}) if t not in cur.tests)
    return {
        "owners": stale_owners,
        "ui_files": stale_ui_files,
        "tests": stale_tests,
    }
