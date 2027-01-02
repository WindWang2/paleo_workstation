#!/usr/bin/env python3
# 层边界机械检查（docs/UI_LAYER_PLAN.md W6）。
#
# 用法：
#   check_layering.py [--strict] [--vocab PATH] [--baseline PATH]
#   check_layering.py --selftest
#   check_layering.py --qgs-audit [--strict]           # Qgs 直连审计闸（#472）
#   check_layering.py --transitive [--strict] [--qgis-include PATH]
#                                                        # 传递债闸 + 黄牌清单（#474）
#   check_layering.py --symbol-audit                    # 符号级抽检闸（零基线，#474）
#   check_layering.py --link-audit                      # include 与 target_link_libraries 边一致性闸（零基线，#984）
#   未知参数一律 exit 2（历史上 argv 被静默忽略，--strict 假绿——已修）。
#
# 规则面：
#   1. include 一律先规范化为仓库相对路径再匹配——`../io/x.h`、`../../io/x.h`
#      与 `io/x.h` 归一为 `io/x.h`，防 ../ 前缀绕过。
#   2. 正向（视图层出边）：src/ui/** 只允许 include
#        - io/lasdoc.h          （io/* 白名单制，其余 io/* 一律失败）
#        - metadata/{layermanifest,paleoprojectstore,mapversionstore,
#          releasestore,wellsectionstore,faultsetstore}.h（六头，单点事实在
#          tools/layering_vocab.json——此处只示意，勿再单独枚举维护）
#      且 algorithms/* 一律失败。
#   3. 反向：non_view（见 tools/layering_vocab.json）目录出现 ui/* include 即失败。
#      src/app、src/selfcheck 不扫（组装根/测试壳按契约允许 ui/ 依赖，
#      by design 豁免）。
#   4. QtWidgets 禁令（non_view 去掉 qgis；仅 QGIS 封装豁免）：词表制三类写法——
#      `#include <QtWidgets…>`、`#include <QWidget>` 等单类头、
#      `class Q…;` 前向声明。
#   5. 层标记：每个 src/ 文件头三行内必须有 `// 层：<词表之一>` 且与所属目录对应。
#      词表外置在 tools/layering_vocab.json——新增顶层模块先登记词表
#      （scripts/new_module.sh 会同步），否则全量判违规。
#   6. 数据层禁令：数据层模块禁止 include qgis/*。
#   7. 数据层禁令：数据层模块禁止 include 功能层（workflow/*, linkage/*, ai/*）。
#   8. 组装根禁令：非 app/selfcheck 模块禁止 include app/*——服务定位器
#      不得泄出组装根（#973；测试壳与组装根本身按契约豁免）。
#
# 合法残留走 tools/layering-baseline.txt（格式：每行 `<path>:<rule>`，
# `#` 开头注释）。命中 baseline 的违规降级为提示；baseline 里已修复的条目
# 提示可收缩。收敛方式：修代码后把该行从 baseline 删掉——baseline 只缩不涨。
#
# --strict：闸门语义，防 baseline 回升。以下任一即 fail：
#   - baseline 非空（残留只许收缩，当前已归零，任何新增都是回升）；
#   - baseline 存在可收缩条目（对应违规已修复却仍占着表）。
# 非严格模式维持提示语义（可收缩 NOTE 非 fail）。
#
# `--selftest` 跑内置正/反夹具 + strict 语义夹具（不进 ctest 就是哑护栏）；
# 方向 49 起并含 --transitive / --symbol-audit 两档的正反夹具；#472/#474 起
# 并含 --qgs-audit 与 --transitive 防增长闸的正反夹具。
#
# opt-in 闸门档（方向 49 引入、#472/#474 上闸；与三档闸门互斥执行，
# 不改变三档任何输出）：
#   --transitive：传递闭包黄牌清单——补「QtWidgets 禁令只在直接 include 级
#      成立」的盲区。功能层文件直接 include 的 repo qgis/ 封装头，若该头
#      经 include 闭包（repo 边 + QGIS 自带头边）传递引入 QtWidgets 字面
#      （`<QtWidgets/…>`、`<QGestureEvent>` 等词表单类头），即黄牌并打印
#      完整链。视图层同类边仅「记录」（视图不禁 QtWidgets）。
#      QGIS 头目录定位：--qgis-include > $QGIS_PREFIX/include/qgis >
#      vendor/superbuild/prefix/include/qgis；未定位则仅按 repo 闭包判定
#      （黄牌面收窄，输出 NOTE 说明）。已知实现边界：norm_include 会把
#      `<qgsx.h>` 归一成不存在的 repo 幽灵路径——repo 边必须存在性校验后
#      再回退外部解析。
#      方向 59 起并含「公共头出闸重头」检测：io/* / algorithms/* 头（ui
#      白名单外的全部重头）出现在非实现 TU 的 repo 传递闭包即黄牌并打链
#      ——豁免三类：同模块 TU（io 头对 io TU / algorithms 头对 algorithms
#      TU = 实现 TU）、TU 自身的直接 include（自有选择，直接边的层违规由
#      三档闸门口径管）、app/selfcheck（组装根/测试壳终端消费 by design）。
#      方向 49 时点「刻意不查」的 previewdoc 类门面扇出（38 处）已由方向
#      59 收口 lasparser/qgisprocessingservice 两族；algorithms/* 经 workflow
#      头进 ui 的存量扇出仍是方向 49 递延债面，本检测如实列示。
#      #474 防增长闸：四个计数指标（func_qtwidgets_edges / ui_qtwidgets_notes /
#      heavy_edges / heavy_tus）对 tools/transitive-baseline.txt 只缩不涨——
#      超基线即 exit 1；低于基线打 NOTE 可收缩（--strict 下红，强制收缩后
#      更新基线）。QGIS 头目录未定位时前两个指标不闸（外部边不可解析），
#      heavy_* 只依赖 repo 边，恒可闸。修复手段是删 include 边，不落
#      layering-baseline。
#   --symbol-audit：符号级抽检——非视图层 TU 内 new / std::make_unique /
#      std::make_shared 构造 src/ui 头定义的 Q_OBJECT 类即 fail（exit 1）。
#      词表由 src/ui/**/*.h 扫描生成；这是「不带 include 直接 new」盲区的
#      直接护栏（当前树应零报告）。零基线语义：任何命中即红，等价于
#      baseline=0 的只缩不涨闸，无需 baseline 文件。
#   --qgs-audit：Qgs 直连审计闸（#472）——src/workflow 与 src/ui 中直接
#      include 外部 qgs* 头（basename 匹配 qgs*.h；repo src/qgis/ 封装头
#      不算直连）的文件集合对 tools/qgs-audit-baseline.txt 只缩不涨：
#      新增直连文件即 exit 1；baseline 内文件收敛后打 NOTE 可收缩
#      （--strict 下红）。豁免面 = tools/layering_vocab.json 的
#      qgs_audit_whitelist。口径边界：只审 include 级——`class QgsX;` 前向
#      声明暴露（如 faultinterpretationcontroller.h 接口面）不在本闸内，
#      由符号级/人工评审兜底。

import json
import os
import re
import sys
from collections import deque

from check_module_sources import (
    CPP_EXTENSIONS, CPP_HEADER_EXTENSIONS, CPP_TU_EXTENSIONS,
)

# Windows 控制台缺省 cp1252 无法编码中文输出（CI 上 UnicodeEncodeError
# 即失败）。任何 print 前把三流重配为 UTF-8；非 TTY（ctest 管道）安全。
for _s in (sys.stdout, sys.stderr):
    try:
        if _s and hasattr(_s, "reconfigure"):
            _s.reconfigure(encoding="utf-8", errors="replace")
    except (ValueError, OSError):
        pass

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(REPO, "src")
VOCAB = os.path.join(REPO, "tools", "layering_vocab.json")
BASELINE = os.path.join(REPO, "tools", "layering-baseline.txt")
QGS_BASELINE = os.path.join(REPO, "tools", "qgs-audit-baseline.txt")
PALEO_DATA_BASELINE = os.path.join(REPO, "tools", "paleo-data-include-baseline.txt")
TRANSITIVE_BASELINE = os.path.join(REPO, "tools", "transitive-baseline.txt")
IO_ROLE_FORBID = {}
PALEO_DATA_WHITELIST = set()


def load_vocab(path=VOCAB):
    """词表外置的单点事实；缺失/坏 JSON 直接 exit 2（哑配置不能静默变绿）。"""
    try:
        with open(path, encoding="utf-8") as fh:
            data = json.load(fh)
        layers = {k: str(v) for k, v in data["layers"].items()}
        non_view = [str(x) for x in data["non_view"]]
        ui_io = set(data["ui_io_whitelist"])
        ui_meta = set(data["ui_metadata_whitelist"])
        # qgs_audit_whitelist 可缺省（旧词表兼容）：缺省 = 空豁免面，只会更严。
        qgs_wl = set(str(x) for x in data.get("qgs_audit_whitelist", []))
        global IO_ROLE_FORBID, PALEO_DATA_WHITELIST
        raw_roles = data.get("io_role_forbidden_includes") or {}
        IO_ROLE_FORBID = {}
        if isinstance(raw_roles, dict):
            for role, names in raw_roles.items():
                IO_ROLE_FORBID[str(role)] = []
                for item in names:
                    item_text = str(item).replace("\\", "/").lower()
                    IO_ROLE_FORBID[str(role)].append(
                        item_text if item_text.endswith("/") else os.path.basename(item_text))
        PALEO_DATA_WHITELIST = set(
            str(item) for item in data.get("paleo_data_include_whitelist", []))
    except (OSError, KeyError, TypeError, ValueError) as exc:
        print(f"FAIL 词表 {path} 不可用：{exc}", file=sys.stderr)
        print("       新模块须先登记 tools/layering_vocab.json（scripts/new_module.sh 会同步）。",
              file=sys.stderr)
        sys.exit(2)
    unknown_nv = [d for d in non_view if d not in layers]
    if unknown_nv:
        print(f"FAIL 词表自相矛盾：non_view {unknown_nv} 不在 layers 中", file=sys.stderr)
        sys.exit(2)
    return layers, non_view, ui_io, ui_meta, qgs_wl


LAYERS, NON_VIEW, UI_IO_WHITELIST, UI_METADATA_WHITELIST, QGS_AUDIT_WHITELIST = load_vocab()
LAYER_VOCAB = set(LAYERS.values())
QTWIDGETS_BAN = [d for d in NON_VIEW if d != "qgis"]

# QtWidgets 单类头/前向声明词表（只列控件类；QtCore/QtGui 通用类不在列）。
QTWIDGETS_CLASSES = {
    "QAbstractButton", "QAbstractItemDelegate", "QAbstractItemView",
    "QAbstractScrollArea", "QAbstractSlider", "QAbstractSpinBox",
    "QAction", "QActionGroup", "QButtonGroup", "QCalendarWidget",
    "QCheckBox", "QColumnView", "QComboBox", "QCommandLinkButton",
    "QCompleter", "QDataWidgetMapper", "QDateEdit", "QDateTimeEdit",
    "QDial", "QDialog", "QDialogButtonBox", "QDockWidget",
    "QDoubleSpinBox", "QErrorMessage", "QFileDialog", "QFileSystemModel",
    "QFocusFrame", "QFontComboBox", "QFormLayout", "QFrame",
    "QGesture", "QGestureEvent", "QGraphicsAnchorLayout",
    "QGraphicsEffect", "QGraphicsGridLayout", "QGraphicsItem",
    "QGraphicsLayout", "QGraphicsLayoutItem", "QGraphicsLinearLayout",
    "QGraphicsObject", "QGraphicsPixmapItem", "QGraphicsProxyWidget",
    "QGraphicsRectItem", "QGraphicsScene", "QGraphicsSceneEvent",
    "QGraphicsSimpleTextItem", "QGraphicsTextItem", "QGraphicsView",
    "QGraphicsWidget", "QGridLayout", "QGroupBox", "QHBoxLayout",
    "QHeaderView", "QInputDialog", "QItemDelegate", "QItemEditorFactory",
    "QKeySequenceEdit", "QLCDNumber", "QLabel", "QLayout", "QLayoutItem",
    "QLineEdit", "QListView", "QListWidget", "QListWidgetItem",
    "QMainWindow", "QMdiArea", "QMdiSubWindow", "QMenu", "QMenuBar",
    "QMessageBox", "QOpenGLWidget", "QPanGesture", "QPinchGesture",
    "QPlainTextEdit", "QProgressBar", "QProgressDialog", "QPushButton",
    "QRadioButton", "QRubberBand", "QScrollArea", "QScrollBar",
    "QScroller", "QShortcut", "QSizeGrip", "QSlider", "QSpinBox",
    "QSplashScreen", "QSplitter", "QSplitterHandle", "QStackedLayout",
    "QStackedWidget", "QStatusBar", "QStyle", "QStyleFactory", "QStyleOption",
    "QCommonStyle", "QProxyStyle", "QStyledItemDelegate", "QSwipeGesture",
    "QSystemTrayIcon",
    "QTabBar", "QTabWidget", "QTableView", "QTableWidget",
    "QTableWidgetItem", "QTapGesture", "QTextBrowser", "QTextEdit",
    "QTimeEdit", "QToolBar", "QToolBox", "QToolButton", "QToolTip",
    "QTreeView", "QTreeWidget", "QTreeWidgetItem", "QUndoCommand",
    "QUndoGroup", "QUndoStack", "QUndoView", "QVBoxLayout", "QWhatsThis",
    "QWidget", "QWidgetAction", "QWidgetItem", "QWizard", "QWizardPage",
}

INC_RE = re.compile(r'^\s*#\s*include\s*[<"]([^>"]+)[>"]')
# #484 P3：struct 前向声明与 class 同权（词表类经 struct 前置同样暴露符号）。
FWD_RE = re.compile(r'^\s*(?:class|struct)\s+(Q[A-Za-z0-9_]+)\s*;')


def norm_include(file_dir, inc):
    """把 include 归一为仓库相对路径（以 src/ 为根）。失败返回 None。

    顶层目录前缀的 include（如 `ui/...`）按 src 根解析，其余按 file_dir
    解析；两种形式都先 normpath 再校验不逃出 src——否则 `ui/../io/x.h`
    这类写法会保留 `..`，使 top_dir 取到前缀目录而绕过层边界。"""
    top_prefixes = tuple(d + "/" for d in LAYERS)
    if inc.startswith(top_prefixes):
        cand = os.path.normpath(os.path.join(SRC, inc))
    else:
        cand = os.path.normpath(os.path.join(file_dir, inc))
    rel = os.path.relpath(cand, SRC)
    if rel.startswith(".."):
        return None
    return rel.replace(os.sep, "/")


def top_dir(rel):
    return rel.split("/", 1)[0]


def iter_sources():
    for root, _dirs, files in os.walk(SRC):
        for f in sorted(files):
            if f.endswith(CPP_EXTENSIONS):
                yield os.path.join(root, f)


def check_file(path):
    """返回 [(rule, line_no, text)] 违规列表。"""
    rel = os.path.relpath(path, SRC).replace(os.sep, "/")
    layer_dir = top_dir(rel)
    file_dir = os.path.dirname(path)
    violations = []
    try:
        with open(path, encoding="utf-8", errors="replace") as fh:
            lines = fh.read().split("\n")
    except OSError as exc:
        return [("read-error", 0, str(exc))]

    # W5c 层标记：头三行必须有 `// 层：<词表值>` 且与目录所属层严格一致
    head = "\n".join(lines[:3])
    m = re.search(r"//\s*层：\s*([^\n]+)", head)
    tag = m.group(1).strip() if m else None
    expected_layer = LAYERS.get(layer_dir)
    if not tag or tag not in LAYER_VOCAB:
        violations.append(("layer-marker", 0,
                           f"头三行缺 `// 层：<{'|'.join(sorted(LAYER_VOCAB))}>`"))
    elif tag != expected_layer:
        violations.append(("layer-marker-mismatch", 0,
                           f"层标记不匹配：标注为 `// 层：{tag}`，所属目录 `{layer_dir}` 应为 `// 层：{expected_layer}`"))

    # #1027：opt-in。只有头 8 行声明了 io 角色、且词表给出禁表时才查 include。
    io_role = None
    if layer_dir == "io" and IO_ROLE_FORBID:
        role_m = re.search(r"//\s*io\s*角色：\s*(\S+)", "\n".join(lines[:8]))
        if role_m:
            io_role = role_m.group(1).strip()
            if io_role not in IO_ROLE_FORBID:
                violations.append(("io-role-unknown", 0, f"未知 io 角色 `{io_role}`"))
                io_role = None

    for n, line in enumerate(lines, 1):
        inc = INC_RE.match(line)
        if inc:
            norm = norm_include(file_dir, inc.group(1))
            if norm is not None:
                dst = top_dir(norm)
                if layer_dir == "ui":
                    if dst == "io" and norm not in UI_IO_WHITELIST:
                        violations.append(("ui-io-include", n, line.strip()))
                    elif dst == "metadata" and norm not in UI_METADATA_WHITELIST:
                        violations.append(("ui-metadata-include", n, line.strip()))
                    elif dst == "algorithms":
                        violations.append(("ui-algorithms-include", n, line.strip()))
                elif layer_dir in NON_VIEW and dst == "ui":
                    violations.append(("reverse-ui-include", n, line.strip()))
                elif (LAYERS.get(layer_dir) == "数据" or layer_dir in {"domain", "catalog", "io", "metadata", "services", "algorithms"}) and dst == "qgis":
                    violations.append(("data-qgis-include", n, line.strip()))
                elif (LAYERS.get(layer_dir) == "数据" or layer_dir in {"domain", "catalog", "io", "metadata", "services", "algorithms"}) and (LAYERS.get(dst) == "功能" or dst in {"workflow", "linkage", "ai"}):
                    violations.append(("data-functional-include", n, line.strip()))
                # #973：服务定位不得泄出组装根——app/* 只许 app/selfcheck include。
                if layer_dir not in {"app", "selfcheck"} and dst == "app":
                    violations.append(("nonapp-app-include", n, line.strip()))

            if io_role:
                base = os.path.basename(inc.group(1)).lower()
                norm_lower = norm.lower() if norm is not None else ""
                forbidden_hit = False
                for forbidden in IO_ROLE_FORBID.get(io_role, []):
                    # 词表条目以 / 结尾时按 src 顶层目录前缀禁（如 catalog/、metadata/），
                    # 否则沿用逐头 basename 精确禁，避免逐个持久化头猫鼠式登记。
                    if forbidden.endswith("/"):
                        if norm_lower.startswith(forbidden):
                            forbidden_hit = True
                            break
                    elif base == forbidden:
                        forbidden_hit = True
                        break
                if forbidden_hit:
                    violations.append(("io-role-include", n, line.strip()))

            if layer_dir in QTWIDGETS_BAN:
                name = inc.group(1)
                if name.startswith("QtWidgets"):
                    violations.append(("qtwidgets-include", n, line.strip()))
                elif name in QTWIDGETS_CLASSES:
                    violations.append(("qtwidgets-include", n, line.strip()))
        else:
            if layer_dir in QTWIDGETS_BAN:
                fwd = FWD_RE.match(line)
                if fwd and fwd.group(1) in QTWIDGETS_CLASSES:
                    violations.append(("qtwidgets-fwd-decl", n, line.strip()))
    return violations


def load_baseline(path=BASELINE):
    entries = {}
    if not os.path.exists(path):
        return entries
    with open(path, encoding="utf-8") as fh:
        for line in fh:
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            path_, _, rule = line.partition(":")
            entries.setdefault(path_.strip(), set()).add(rule.strip())
    return entries


def load_path_baseline(path):
    """路径集合 baseline（#472 qgs-audit 用）：每行一个 src/ 相对路径。"""
    entries = set()
    if not os.path.exists(path):
        return entries
    with open(path, encoding="utf-8") as fh:
        for line in fh:
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            entries.add(line)
    return entries


def load_metric_baseline(path=TRANSITIVE_BASELINE):
    """计数指标 baseline（#474 --transitive 用）：每行 `<metric>: <int>`。"""
    metrics = {}
    if not os.path.exists(path):
        return metrics
    with open(path, encoding="utf-8") as fh:
        for line in fh:
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            key, _, val = line.partition(":")
            key = key.strip()
            val = val.split("#", 1)[0].strip()
            if key and re.fullmatch(r"-?\d+", val):
                metrics[key] = int(val)
    return metrics


def collect_module_cycles():
    """模块（src/ 顶层目录）include 图中的环 → [(模块列表, [示例边])]。

    review-fix M2：io⇄services、catalog⇄metadata 这类双向依赖逐文件规则抓不到
    （各自方向单看都合法），这里按模块图求强连通分量，任何 ≥2 模块的分量即环。
    无 baseline：当前树已归零，新增环直接红。"""
    edges = {}
    for path in iter_sources():
        rel = os.path.relpath(path, SRC).replace(os.sep, "/")
        src_mod = top_dir(rel)
        if src_mod not in LAYERS:
            continue
        try:
            with open(path, encoding="utf-8", errors="replace") as fh:
                lines = fh.read().split("\n")
        except OSError:
            continue
        for n, line in enumerate(lines, 1):
            inc = INC_RE.match(line)
            if not inc:
                continue
            norm = norm_include(os.path.dirname(path), inc.group(1))
            if norm is None or "/" not in norm:
                continue
            dst = top_dir(norm)
            if dst == src_mod or dst not in LAYERS:
                continue
            edges.setdefault((src_mod, dst), f"src/{rel}:{n} -> {norm}")
    graph = {}
    for a, b in edges:
        graph.setdefault(a, set()).add(b)
        graph.setdefault(b, set())
    index, low, stack, on, sccs = {}, {}, [], set(), []
    counter = [0]

    def strong(v):
        index[v] = low[v] = counter[0]
        counter[0] += 1
        stack.append(v)
        on.add(v)
        for w in sorted(graph[v]):
            if w not in index:
                strong(w)
                low[v] = min(low[v], low[w])
            elif w in on:
                low[v] = min(low[v], index[w])
        if low[v] == index[v]:
            comp = []
            while True:
                w = stack.pop()
                on.discard(w)
                comp.append(w)
                if w == v:
                    break
            if len(comp) > 1:
                sccs.append(sorted(comp))

    for v in sorted(graph):
        if v not in index:
            strong(v)
    out = []
    for comp in sorted(sccs):
        members = set(comp)
        samples = [edges[(a, b)] for (a, b) in sorted(edges)
                   if a in members and b in members]
        out.append((comp, samples))
    return out


def run_check(strict=False, baseline_path=None):
    baseline = load_baseline(baseline_path or BASELINE)
    hits = {}          # baseline 中被命中的条目
    failures = []      # baseline 外的真违规
    for path in iter_sources():
        rel = os.path.relpath(path, SRC).replace(os.sep, "/")
        # 统一正斜杠：os.path.join 在 Windows 产出 src\io/x.cpp 混合分隔符，
        # 与 baseline（正斜杠）永不相等——残留匹配与 selftest 全失效。
        rel_src = "src/" + rel
        for rule, lineno, text in check_file(path):
            if rule in baseline.get(rel_src, set()):
                hits.setdefault(rel_src, set()).add(rule)
                continue
            failures.append((rel_src, rule, lineno, text))

    shrunk = []
    for path, rules in baseline.items():
        missing = rules - hits.get(path, set())
        for rule in sorted(missing):
            shrunk.append(f"{path}:{rule}")

    cycles = collect_module_cycles()
    for comp, samples in cycles:
        print(f"FAIL [module-cycle] 模块依赖成环：{' ⇄ '.join(comp)}")
        for edge in samples:
            print(f"       {edge}")
    for rel_src, rule, lineno, text in sorted(failures):
        print(f"FAIL {rel_src}:{lineno} [{rule}] {text}")
    if cycles:
        print(f"\n{len(cycles)} 个模块依赖环——须削边（下沉共用件/移位），不设 baseline。")
        return 1
    for entry in sorted(shrunk):
        print(f"NOTE baseline 可收缩：{entry}（对应违规已修复，请删除该行）")

    if failures:
        print(f"\n{len(failures)} 处层违规。合法残留须逐行列入 "
              f"tools/layering-baseline.txt（格式 <path>:<rule>），"
              f"修代码后删除对应行——baseline 只缩不涨。")
        return 1
    if shrunk:
        # --strict 下可收缩条目也算 fail：残留只许收缩，修完必须删行。
        if strict:
            print(f"\n--strict：baseline 有 {len(shrunk)} 条可收缩——"
                  f"对应违规已修复，删除这些行后再合入。")
            return 1
        print(f"\n检查通过；baseline 有 {len(shrunk)} 条可收缩（非失败）。")
        return 0
    if strict and baseline:
        # baseline 非空即 fail：当前已归零，任何新增条目都是回升。
        n = sum(len(r) for r in baseline.values())
        print(f"\n--strict：baseline 非空（{n} 条）——已归零的残留清单"
              f"禁止回升，请修代码而非加表项。")
        return 1
    print("检查通过：无层违规。")
    return 0


# ---------------- opt-in 诊断档（方向 49）：--transitive / --symbol-audit ----------------
# 只在显式传参时执行；无参 / --strict / --selftest 三档的行为与输出零变化。

FUNCTIONAL_DIRS = ("workflow", "linkage", "ai")
QGIS_INCLUDE_FALLBACK = os.path.join(REPO, "vendor", "superbuild",
                                     "prefix", "include", "qgis")
TRANSITIVE_NODE_CAP = 4000

_INC_CACHE = {}


def file_includes(path):
    """[(行号, include 字面)]，带缓存；读不了的文件按无 include 处理。"""
    if path not in _INC_CACHE:
        try:
            with open(path, encoding="utf-8", errors="replace") as fh:
                _INC_CACHE[path] = [(n, m.group(1)) for n, line in enumerate(fh, 1)
                                    for m in [INC_RE.match(line)] if m]
        except OSError:
            _INC_CACHE[path] = []
    return _INC_CACHE[path]


def find_qgis_include_dir(explicit=None):
    """QGIS 自带头目录：--qgis-include > $QGIS_PREFIX/include/qgis > 仓内 vendor 默认。"""
    cands = []
    if explicit:
        cands.append(explicit)
    env = os.environ.get("QGIS_PREFIX")
    if env:
        cands.append(os.path.join(env, "include", "qgis"))
    cands.append(QGIS_INCLUDE_FALLBACK)
    for c in cands:
        if c and os.path.isdir(c):
            return c
    return None


def is_qtwidgets_literal(inc):
    return inc.startswith("QtWidgets") or inc in QTWIDGETS_CLASSES


def widget_chain(wrapper_rel, qgis_inc, cap=TRANSITIVE_NODE_CAP):
    """repo qgis 头起的 include BFS（repo 边 + 外部 qgs 边）。

    返回到 QtWidgets 字面的最短链 [wrapper, …, '<字面>@行']，无则 None。
    repo 边必须文件存在——norm_include 会把 `<qgsx.h>` 归一成不存在的
    repo 幽灵路径（如 qgis/qgsmaptool.h），须回退到外部 qgs 解析。
    """
    def node_path(node):
        return os.path.join(SRC, node[1]) if node[0] == "repo" \
            else os.path.join(qgis_inc, node[1])

    start = ("repo", wrapper_rel)
    seen = {start}
    prev = {}
    queue = deque([start])
    visited = 0
    while queue and visited < cap:
        node = queue.popleft()
        visited += 1
        for n, inc in file_includes(node_path(node)):
            if is_qtwidgets_literal(inc):
                chain = [f"<{inc}>@{n}"]
                cur = node
                while cur != start:
                    chain.append(cur[1] if cur[0] == "repo" else f"[qgs] {cur[1]}")
                    cur = prev[cur]
                return [wrapper_rel] + list(reversed(chain))
            nxt = None
            if node[0] == "repo":
                rel = norm_include(os.path.dirname(node_path(node)), inc)
                if rel is not None and os.path.exists(os.path.join(SRC, rel)):
                    nxt = ("repo", rel)
            if nxt is None and qgis_inc and inc.endswith(".h") \
                    and not inc.startswith(("Qt", "qgis")):
                base = os.path.basename(inc)
                if os.path.exists(os.path.join(qgis_inc, base)):
                    nxt = ("ext", base)
            if nxt and nxt not in seen:
                seen.add(nxt)
                prev[nxt] = node
                queue.append(nxt)
    return None


def iter_files_under(dirs):
    for d in dirs:
        root = os.path.join(SRC, d)
        for dirpath, _dirs, files in os.walk(root):
            for f in sorted(files):
                if f.endswith(CPP_EXTENSIONS):
                    yield os.path.join(dirpath, f)


# ---------------- 方向 59：--transitive 升级「公共头出闸重头」检测 ----------------
# io/* / algorithms/* 头（ui io 白名单外）出现在非实现 TU 的 repo 传递闭包
# 即黄牌。豁免：同模块 TU（实现侧）、TU 自身直接 include、app/selfcheck
# （组装根/测试壳终端消费 by design）。白名单复用 ui_io_whitelist 单点事实
# （当前 io/lasdoc.h——纯类型门面，本身即「轻」）。

HEAVY_ROOTS = ("io/", "algorithms/")
HEAVY_EXEMPT_DIRS = {"app", "selfcheck"}


def repo_closure(start_rel, cap=TRANSITIVE_NODE_CAP):
    """start_rel 起的 repo 内部 include BFS 闭包（边须存在性校验）。

    返回 (seen 集, prev 链)。与 widget_chain 的 repo 边同口径：norm_include
    归一出的幽灵路径（不存在的文件）不算边。
    """
    seen = {start_rel}
    prev = {start_rel: None}
    queue = deque([start_rel])
    visited = 0
    while queue and visited < cap:
        cur = queue.popleft()
        visited += 1
        path = os.path.join(SRC, cur)
        for _n, inc in file_includes(path):
            rel = norm_include(os.path.dirname(path), inc)
            if rel and rel not in seen and os.path.exists(os.path.join(SRC, rel)):
                seen.add(rel)
                prev[rel] = cur
                queue.append(rel)
    return seen, prev


def collect_heavy_fanout():
    """(--transitive 的重头出闸数据面) → [(tu_rel, heavy_rel, chain_str)]。"""
    hits = []
    for root, _dirs, files in os.walk(SRC):
        for f in sorted(files):
            if not f.endswith(CPP_TU_EXTENSIONS):
                continue
            tu_rel = os.path.relpath(os.path.join(root, f), SRC).replace(os.sep, "/")
            tu_top = tu_rel.split("/", 1)[0]
            if tu_top in HEAVY_EXEMPT_DIRS:
                continue
            tu_path = os.path.join(SRC, tu_rel)
            direct = {norm_include(os.path.dirname(tu_path), inc)
                      for _n, inc in file_includes(tu_path)}
            direct.discard(None)
            seen, prev = repo_closure(tu_rel)
            for h in sorted(x for x in seen
                            if x.startswith(HEAVY_ROOTS)
                            and x not in UI_IO_WHITELIST):
                if h.split("/", 1)[0] == tu_top or h in direct:
                    continue
                chain = [h]
                cur = prev[h]
                while cur is not None:
                    chain.append(cur)
                    cur = prev[cur]
                chain.reverse()
                hits.append((tu_rel, h, " -> ".join(chain)))
    return hits


def collect_transitive(qgis_inc_arg=None):
    """(--transitive 的数据面) → (inc_dir, func_hits, ui_widget_notes)。"""
    inc_dir = find_qgis_include_dir(qgis_inc_arg)
    chain_cache = {}

    def chain_of(wrapper):
        if wrapper not in chain_cache:
            chain_cache[wrapper] = widget_chain(wrapper, inc_dir)
        return chain_cache[wrapper]

    func_hits, ui_widget_notes = [], []
    for path in iter_files_under(FUNCTIONAL_DIRS + ("ui",)):
        rel = os.path.relpath(path, SRC).replace(os.sep, "/")
        from_ui = rel.startswith("ui/")
        for n, inc in file_includes(path):
            norm = norm_include(os.path.dirname(path), inc)
            if norm is None or not norm.startswith("qgis/") \
                    or not os.path.exists(os.path.join(SRC, norm)):
                continue
            chain = chain_of(norm)
            if chain:
                entry = f"{rel}:{n} → {' -> '.join(chain)}"
                (ui_widget_notes if from_ui else func_hits).append(entry)
    return inc_dir, func_hits, ui_widget_notes


def eval_metric_gates(current, baseline, strict=False, gated=None):
    """#474 防增长闸：current/baseline 为 metric->int，gated 为本轮实际参与
    闸门的指标集（QGIS 头目录未定位时 func/ui 两指标不闸）。
    超基线 → FAIL；低于基线 → NOTE 可收缩（strict 下红）；缺指标登记 → FAIL。
    返回 exit code（0/1）。"""
    rc = 0
    gated = set(current) if gated is None else gated
    shrunk = []
    for m in sorted(current):
        if m not in gated:
            continue
        base = baseline.get(m)
        if base is None:
            print(f"FAIL 指标 {m} 不在 tools/transitive-baseline.txt——"
                  f"新指标必须先登记基线（只缩不涨闸不许无基线指标）")
            rc = 1
        elif current[m] > base:
            print(f"FAIL {m}: {current[m]} > baseline {base}——传递债只缩不涨"
                  f"（修复手段是删 include 边，不是改基线）")
            rc = 1
        elif current[m] < base:
            print(f"NOTE {m}: {current[m]} < baseline {base}——可收缩，"
                  f"请同步下调 tools/transitive-baseline.txt")
            shrunk.append(m)
    if strict and shrunk:
        print(f"--strict：transitive baseline 有 {len(shrunk)} 条可收缩"
              f"（{', '.join(shrunk)}）——收缩后更新基线再合入。")
        rc = 1
    return rc


def run_transitive(qgis_inc_arg=None, strict=False, baseline_path=None):
    inc_dir, func_hits, ui_widget_notes = collect_transitive(qgis_inc_arg)
    heavy_hits = collect_heavy_fanout()
    print("NOTE --transitive：传递闭包黄牌清单 + #474 防增长闸"
          f"（基线 tools/{os.path.basename(baseline_path or TRANSITIVE_BASELINE)}，只缩不涨）")
    if inc_dir:
        print(f"     QGIS 头目录：{inc_dir}")
    else:
        print("     QGIS 头目录未定位（用 --qgis-include 或环境变量 QGIS_PREFIX 指定后"
              "可解析外部 qgs 边）；本次仅按 repo 闭包判定，黄牌面收窄，"
              "func_qtwidgets_edges / ui_qtwidgets_notes 两指标不闸。")
    for e in func_hits:
        print(f"黄牌 {e}")
    for e in ui_widget_notes:
        print(f"记录 {e}（视图层不禁 QtWidgets，仅记录）")
    # 重头出闸按（重头 × 出闸头）聚合展示：出闸头 = 链上直接 include 重头的
    # 那个 repo 头（债的归属点）；逐 TU 明细以计数给出，代表链示形态。
    edges = {}
    for tu, heavy, chain in heavy_hits:
        steps = chain.split(" -> ")
        # 直接 include 的重头已在 collect_heavy_fanout 豁免，链长恒 ≥3；
        # steps[-2] 即链上直接 include 重头的 repo 头（出闸责任人）。
        key = (heavy, steps[-2])
        entry = edges.setdefault(key, {"tus": set(), "chain": steps})
        entry["tus"].add(tu)
    for (heavy, carrier) in sorted(edges):
        e = edges[(heavy, carrier)]
        print(f"黄牌(重头出闸) {heavy} 经 {carrier} 出闸 → {len(e['tus'])} TU；"
              f"代表链：{' -> '.join(e['chain'])}")
    n_edges = len(edges)
    n_tus = len({tu for tu, _h, _c in heavy_hits})
    n_heavy = len({h for _t, h, _c in heavy_hits})
    print(f"--transitive 小计：功能层 QtWidgets 黄牌 {len(func_hits)} 处；"
          f"视图层 QtWidgets 边记录 {len(ui_widget_notes)} 处；"
          f"重头出闸黄牌 {n_edges} 条出闸边（{n_heavy} 个重头 × {n_tus} 个受染 TU）。")
    # ---- #474 防增长闸：四指标对 tools/transitive-baseline.txt 只缩不涨 ----
    baseline = load_metric_baseline(baseline_path or TRANSITIVE_BASELINE)
    current = {
        "func_qtwidgets_edges": len(func_hits),
        "ui_qtwidgets_notes": len(ui_widget_notes),
        "heavy_edges": n_edges,
        "heavy_tus": n_tus,
    }
    gated = set(current)
    if inc_dir is None:
        # 外部 qgs 边不可解析时这两个指标口径不完整，闸了必假红。
        gated -= {"func_qtwidgets_edges", "ui_qtwidgets_notes"}
    return eval_metric_gates(current, baseline, strict=strict, gated=gated)


UI_CLASS_DECL_RE = re.compile(r"\bclass\s+([A-Za-z_]\w*)")
_CODE_ONLY_RE = re.compile(
    r'"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'|//[^\n]*|/\*.*?\*/', re.S)


def strip_comments_and_strings(text):
    """注释与字符串字面整体替换为空白（保留换行，行号不漂移）。"""
    return _CODE_ONLY_RE.sub(
        lambda m: re.sub(r"[^\n]", " ", m.group()), text)


def ui_qobject_vocab():
    """src/ui/**/*.h 中带 Q_OBJECT 的类名集合（符号级抽检的目标词表）。"""
    vocab = set()
    for path in iter_files_under(("ui",)):
        if not path.endswith(".h"):
            continue
        try:
            with open(path, encoding="utf-8", errors="replace") as fh:
                lines = fh.read().split("\n")
        except OSError:
            continue
        last = None
        for line in lines:
            m = UI_CLASS_DECL_RE.search(line)
            if m and not line.strip().endswith(";"):
                last = m.group(1)
            if "Q_OBJECT" in line and last:
                vocab.add(last)
    return vocab


def collect_symbol_audit():
    """(--symbol-audit 的数据面) → (vocab, hits)；hits = [(rel, 行号, 文本, 构造写法)]。"""
    vocab = ui_qobject_vocab()
    hits = []
    if not vocab:
        return vocab, hits
    name_alt = "|".join(sorted(vocab))
    new_re = re.compile(r"\bnew\s+(" + name_alt + r")\s*[({;]")
    make_re = re.compile(r"\bstd::(?:make_unique|make_shared)<\s*(" + name_alt + r")\s*>")
    for path in iter_files_under(NON_VIEW):
        try:
            with open(path, encoding="utf-8", errors="replace") as fh:
                raw = fh.read()
        except OSError:
            continue
        rel = os.path.relpath(path, SRC).replace(os.sep, "/")
        for n, line in enumerate(strip_comments_and_strings(raw).split("\n"), 1):
            for m in new_re.finditer(line):
                hits.append((rel, n, line.strip(), f"new {m.group(1)}"))
            for m in make_re.finditer(line):
                hits.append((rel, n, line.strip(), f"make_*<{m.group(1)}>"))
    return vocab, hits


def run_symbol_audit():
    vocab, hits = collect_symbol_audit()
    print(f"NOTE --symbol-audit：符号级抽检闸（ui Q_OBJECT 词表 {len(vocab)} 类；"
          f"零基线——任何命中即红，等价 baseline=0 的只缩不涨闸，#474）")
    if not vocab:
        print("FAIL --symbol-audit：ui 词表为空——扫描面异常，拒绝静默通过")
        return 2
    for rel, n, text, what in hits:
        print(f"FAIL {rel}:{n} [symbol-ui-construct] {what}（非视图层构造 ui 类）：{text}")
    if hits:
        print(f"\n{len(hits)} 处非视图层符号级 ui 构造——include 级护栏挡不住的"
              f"「直接 new」回流，须改意图信号/壳持有。")
        return 1
    print("符号级抽检通过：非视图层零 ui 类构造（零基线维持）。")
    return 0


# ---------------- #472：--qgs-audit（Qgs 直连越过封装层审计闸） ----------------
# docs/PALEO_QGIS_PLAN.md §2：QGIS API 只许经 src/qgis/ 封装层散布——「以后
# 无论迁移到 QGIS 4.x，只修改这一层」。本闸冻结现状（tools/qgs-audit-baseline.txt
# 记录直连文件清单，只缩不涨），新增直连即红；收敛后删行。

QGS_HEADER_RE = re.compile(r"^(?:qgs[a-z0-9_]*|qgis)\.h$")  # qgis.h 同为外部 QGIS 头（2026-10-27 盲区修复）


def collect_qgs_audit():
    """(--qgs-audit 数据面) → 直连外部 qgs* 头的文件集合（非视图全部模块，
    qgs_audit_whitelist 豁免后；返回 src/ 相对路径）。
    repo src/qgis/ 封装头（归一后落在 qgis/ 且文件存在）不算直连。
    E-2（full-audit-20261021）：扫描面从 workflow+ui 扩到全部非视图模块
    （domain/catalog/io/metadata/services/algorithms/workflow/linkage/ai）——
    此前 algorithms/linkage/services 的 qgs* 直连对三道闸全部隐形（外部
    <qgs*.h> 经 norm_include 归一成幽灵同目录路径后任何 include 规则都不
    触发）。新增面按 #539 初冻口径入 qgs-audit-baseline.txt。"""
    offenders = set()
    for path in iter_files_under(("domain", "catalog", "io", "metadata",
                                  "services", "algorithms", "workflow",
                                  "linkage", "ai", "ui")):
        rel = "src/" + os.path.relpath(path, SRC).replace(os.sep, "/")
        if rel in QGS_AUDIT_WHITELIST:
            continue
        for _n, inc in file_includes(path):
            norm = norm_include(os.path.dirname(path), inc)
            if norm is not None and top_dir(norm) == "qgis" \
                    and os.path.exists(os.path.join(SRC, norm)):
                continue  # 封装层通道：合法
            if QGS_HEADER_RE.match(os.path.basename(inc)):
                offenders.add(rel)
                break
    return offenders


def run_qgs_audit(strict=False, baseline_path=None):
    baseline = load_path_baseline(baseline_path or QGS_BASELINE)
    offenders = collect_qgs_audit()
    new = sorted(offenders - baseline)
    shrunk = sorted(baseline - offenders)
    residue = sorted(offenders & baseline)
    for p in new:
        print(f"FAIL {p} 直连外部 qgs* 头（越过 src/qgis 封装层——"
              f"docs/PALEO_QGIS_PLAN.md §2：QGIS 迁移成本只许落在 src/qgis）")
    for p in shrunk:
        print(f"NOTE baseline 可收缩：{p}（该文件已无 qgs* 直连，请删除该行）")
    print(f"qgs-audit：直连 qgs* 头文件 {len(offenders)}"
          f"（baseline {len(baseline)}，残留 {len(residue)}，新增 {len(new)}，"
          f"可收缩 {len(shrunk)}）——现状冻结、只缩不涨；豁免面见 "
          f"tools/layering_vocab.json qgs_audit_whitelist。")
    if new:
        print("\n新增直连须改走 src/qgis/ 封装（或经 qgs_audit_whitelist 显式裁决），"
              "并把对应文件从 baseline 收缩——不许加行。")
        return 1
    if strict and shrunk:
        print(f"\n--strict：qgs-audit baseline 有 {len(shrunk)} 条可收缩——"
              f"收敛后删除对应行再合入。")
        return 1
    return 0


# ---------------- #970：paleo_data 直连冻结（不进已归零的 layering-baseline） ----------------
# 视图改走 services 入口之后，新的 `#include <paleo_data/...>` 不得再冒出来。
# 现状文件写入 tools/paleo-data-include-baseline.txt，只缩不涨。白名单为空。

def collect_paleo_data_includes():
    """直接 include paleo_data/ 的 src 文件（src/ 相对路径，含 src/ 前缀）。"""
    offenders = set()
    for path in iter_sources():
        rel = "src/" + os.path.relpath(path, SRC).replace(os.sep, "/")
        if rel in PALEO_DATA_WHITELIST:
            continue
        try:
            with open(path, encoding="utf-8", errors="replace") as fh:
                for line in fh:
                    inc = INC_RE.match(line)
                    if inc and "paleo_data/" in inc.group(1).replace("\\", "/"):
                        offenders.add(rel)
                        break
        except OSError:
            continue
    return offenders


def run_paleo_data_audit(strict=False, baseline_path=None):
    baseline = load_path_baseline(baseline_path or PALEO_DATA_BASELINE)
    offenders = collect_paleo_data_includes()
    new = sorted(offenders - baseline)
    shrunk = sorted(baseline - offenders)
    for path in new:
        print(f"FAIL {path} 直接 include paleo_data/（#970：新代码走已有服务入口，"
              f"不把 Data Service 会话再散进新文件）")
    for path in shrunk:
        print(f"NOTE baseline 可收缩：{path}（已无 paleo_data 直连，请删除该行）")
    print(f"paleo-data-include：直连 {len(offenders)}（baseline {len(baseline)}，"
          f"新增 {len(new)}，可收缩 {len(shrunk)}）——现状冻结、只缩不涨。")
    if new:
        return 1
    if strict and shrunk:
        print(f"\n--strict：paleo_data baseline 有 {len(shrunk)} 条可收缩——"
              f"收敛后删除对应行再合入。")
        return 1
    return 0


# ---------------- #984：--link-audit（include 与 target_link_libraries 边一致性闸） ----------------
# 静态解析 CMakeLists.txt + cmake/*.cmake（跳过 verify-*.cmake）里的
# add_library / target_sources / target_link_libraries，核对：
#   1) paleo_* 库链接图本身单向无环；
#   2) src/ 中每一条跨模块 #include 边（selfcheck 测试壳除外）都有对应的
#      target_link_libraries 传递链接边（模块主库或拥有该头/对应 .cpp 的子库），
#      防止仅靠 inline/伞目标偶然补链的隐式依赖。

CMAKE_CMD_RE = re.compile(
    r"\b(add_library|add_executable|target_sources|target_link_libraries|paleo_add_core_shared|paleo_add_feature_plugin)\s*\(([^)]*)\)",
    re.S,
)
CMAKE_LINK_KEYWORDS = {"PUBLIC", "PRIVATE", "INTERFACE"}
UMBRELLA_TARGETS = {"paleo_core", "paleo_ui", "paleo_workflow", "paleo_services", "paleo_qgis"}
TARGET_OBJECTS_RE = re.compile(r"^\$<TARGET_OBJECTS:([^>]+)>$")


def _dir_to_module_target(layer_dir):
    if layer_dir in ("catalog", "metadata"):
        return "paleo_store"
    return f"paleo_{layer_dir}"


def _parse_cmake_targets_detailed(repo_root):
    """解析 CMakeLists.txt 与 cmake/*.cmake → (defined_targets, file_to_targets, target_links, library_targets, interface_targets)。"""
    cmake_files = []
    root_cm = os.path.join(repo_root, "CMakeLists.txt")
    if os.path.isfile(root_cm):
        cmake_files.append(root_cm)
    cmake_dir = os.path.join(repo_root, "cmake")
    if os.path.isdir(cmake_dir):
        for name in sorted(os.listdir(cmake_dir)):
            if name.endswith(".cmake") and not name.startswith("verify-") and name != "paleo-shared-module.cmake":
                cmake_files.append(os.path.join(cmake_dir, name))

    defined_targets = set()
    library_targets = set()
    interface_targets = set()
    file_to_targets = {}
    target_links = {}

    for cf in cmake_files:
        try:
            with open(cf, encoding="utf-8", errors="replace") as fh:
                raw = fh.read()
        except OSError:
            continue
        stripped = "\n".join(line.split("#", 1)[0] for line in raw.splitlines())
        for m in CMAKE_CMD_RE.finditer(stripped):
            cmd, body = m.group(1), m.group(2)
            tokens = [t.strip('"') for t in re.split(r"\s+", body.strip()) if t]
            if not tokens:
                continue
            tgt = tokens[0]
            if cmd in ("add_library", "add_executable"):
                defined_targets.add(tgt)
                if cmd == "add_library":
                    library_targets.add(tgt)
                    if "INTERFACE" in tokens[1:3]:
                        interface_targets.add(tgt)
                for tok in tokens[1:]:
                    norm = tok.replace("\\", "/")
                    for pfx in ("${CMAKE_CURRENT_LIST_DIR}/../src/", "${CMAKE_SOURCE_DIR}/src/"):
                        if norm.startswith(pfx):
                            norm = "src/" + norm[len(pfx):]
                    if norm.startswith("src/"):
                        file_to_targets.setdefault(norm, set()).add(tgt)
            elif cmd == "paleo_add_core_shared":
                defined_targets.add(tgt)
                library_targets.add(tgt)
                section = ""
                for tok in tokens[1:]:
                    if tok in ("EXPORT_DEFINE", "OBJECT_LIBS", "LINK_PUBLIC", "LINK_PRIVATE", "SOURCES"):
                        section = tok
                        continue
                    if section in ("OBJECT_LIBS", "LINK_PUBLIC", "LINK_PRIVATE"):
                        if tok not in CMAKE_LINK_KEYWORDS and not tok.startswith(("$", "-")):
                            target_links.setdefault(tgt, set()).add(tok)
                    elif section == "SOURCES":
                        norm = tok.replace("\\", "/")
                        for pfx in ("${CMAKE_CURRENT_LIST_DIR}/../src/", "${CMAKE_SOURCE_DIR}/src/"):
                            if norm.startswith(pfx):
                                norm = "src/" + norm[len(pfx):]
                        if norm.startswith("src/"):
                            file_to_targets.setdefault(norm, set()).add(tgt)
            elif cmd == "paleo_add_feature_plugin":
                defined_targets.add(tgt)
                library_targets.add(tgt)
                section = ""
                for tok in tokens[1:]:
                    if tok in ("OUTPUT_DIR", "OBJECT_LIBS", "SOURCES", "LINK_PUBLIC", "LINK_PRIVATE"):
                        section = tok
                        continue
                    if section in ("OBJECT_LIBS", "LINK_PUBLIC", "LINK_PRIVATE"):
                        if tok not in CMAKE_LINK_KEYWORDS and not tok.startswith(("$", "-")):
                            target_links.setdefault(tgt, set()).add(tok)
                    elif section == "SOURCES":
                        norm = tok.replace("\\", "/")
                        for pfx in ("${CMAKE_CURRENT_LIST_DIR}/../src/", "${CMAKE_SOURCE_DIR}/src/"):
                            if norm.startswith(pfx):
                                norm = "src/" + norm[len(pfx):]
                        if norm.startswith("src/"):
                            file_to_targets.setdefault(norm, set()).add(tgt)
            elif cmd == "target_sources":
                for tok in tokens[1:]:
                    obj_m = TARGET_OBJECTS_RE.match(tok)
                    if obj_m:
                        target_links.setdefault(tgt, set()).add(obj_m.group(1))
                        continue
                    norm = tok.replace("\\", "/")
                    for pfx in ("${CMAKE_CURRENT_LIST_DIR}/../src/", "${CMAKE_SOURCE_DIR}/src/"):
                        if norm.startswith(pfx):
                            norm = "src/" + norm[len(pfx):]
                    if norm.startswith("src/"):
                        file_to_targets.setdefault(norm, set()).add(tgt)
            elif cmd == "target_link_libraries":
                for tok in tokens[1:]:
                    if tok in CMAKE_LINK_KEYWORDS or tok.startswith(("$", "-")):
                        continue
                    target_links.setdefault(tgt, set()).add(tok)
    return defined_targets, file_to_targets, target_links, library_targets, interface_targets


def _parse_cmake_targets(repo_root):
    """解析 CMakeLists.txt 与 cmake/*.cmake → (defined_targets, file_to_targets, target_links)。"""
    defined_targets, file_to_targets, target_links, _lib, _iface = _parse_cmake_targets_detailed(repo_root)
    return defined_targets, file_to_targets, target_links


def _find_link_cycles(defined_targets, target_links):
    """CMake paleo_* 库链接图的强连通分量（≥2 节点即环）。"""
    graph = {}
    for tgt in defined_targets:
        if not tgt.startswith("paleo_"):
            continue
        graph.setdefault(tgt, set())
        for dst in target_links.get(tgt, ()):
            if dst in defined_targets and dst.startswith("paleo_"):
                graph[tgt].add(dst)
                graph.setdefault(dst, set())
    index, low, stack, on, sccs = {}, {}, [], set(), []
    counter = [0]

    def strong(v):
        index[v] = low[v] = counter[0]
        counter[0] += 1
        stack.append(v)
        on.add(v)
        for w in sorted(graph[v]):
            if w not in index:
                strong(w)
                low[v] = min(low[v], low[w])
            elif w in on:
                low[v] = min(low[v], index[w])
        if low[v] == index[v]:
            comp = []
            while True:
                w = stack.pop()
                on.discard(w)
                comp.append(w)
                if w == v:
                    break
            if len(comp) > 1:
                sccs.append(sorted(comp))

    for v in sorted(graph):
        if v not in index:
            strong(v)
    return sorted(sccs)


def collect_link_audit(repo_root=None, src_root=None):
    """(--link-audit 数据面) → (cycles, missing_edges, umbrella_links)。

    missing_edges: [(src_target, dst_module_target, [示例 include 列表])]
    umbrella_links: [(non_umbrella_lib_target, umbrella_interface_target)]
    """
    repo_root = repo_root or REPO
    src_root = src_root or os.path.join(repo_root, "src")
    defined_targets, file_to_targets, target_links, library_targets, interface_targets = (
        _parse_cmake_targets_detailed(repo_root)
    )
    cycles = _find_link_cycles(defined_targets, target_links)
    umbrella_links = [
        (tgt, dst)
        for tgt in sorted(library_targets)
        if tgt.startswith("paleo_") and tgt not in UMBRELLA_TARGETS
        for dst in sorted(target_links.get(tgt, ()))
        if dst in UMBRELLA_TARGETS and dst in interface_targets
    ]

    closure_cache = {}

    def link_closure(tgt):
        if tgt not in closure_cache:
            seen = {tgt}
            stack = [tgt]
            while stack:
                cur = stack.pop()
                for nxt in target_links.get(cur, ()):
                    if nxt not in seen:
                        seen.add(nxt)
                        stack.append(nxt)
            closure_cache[tgt] = seen
        return closure_cache[tgt]

    def _norm_with_src(file_dir, inc):
        top_prefixes = tuple(d + "/" for d in LAYERS)
        if inc.startswith(top_prefixes):
            cand = os.path.normpath(os.path.join(src_root, inc))
        else:
            cand = os.path.normpath(os.path.join(file_dir, inc))
        rel = os.path.relpath(cand, src_root)
        if rel.startswith(".."):
            return None
        return rel.replace(os.sep, "/")

    def link_satisfies(cl, dst_dir, dst_norm):
        dst_mod = _dir_to_module_target(dst_dir)
        if dst_mod in cl or f"{dst_mod}_obj" in cl:
            return True
        # 子库（如 paleo_services_toolresults / paleo_services_query）拥有对应头或 .cpp
        hdr_rel = "src/" + dst_norm
        for sub in file_to_targets.get(hdr_rel, ()):
            if sub in cl:
                return True
        if dst_norm.endswith(CPP_HEADER_EXTENSIONS):
            stem = dst_norm.rsplit(".", 1)[0]
            for ext in CPP_TU_EXTENSIONS:
                for sub in file_to_targets.get("src/" + stem + ext, ()):
                    if sub in cl:
                        return True
        return False

    missing = {}
    if os.path.isdir(src_root):
        for root, _dirs, files in os.walk(src_root):
            for fname in sorted(files):
                if not fname.endswith(CPP_EXTENSIONS):
                    continue
                path = os.path.join(root, fname)
                rel = os.path.relpath(path, src_root).replace(os.sep, "/")
                sdir = top_dir(rel)
                if sdir not in LAYERS or sdir == "selfcheck":
                    continue
                smod = _dir_to_module_target(sdir)
                owners = file_to_targets.get("src/" + rel) or {smod}
                try:
                    with open(path, encoding="utf-8", errors="replace") as fh:
                        lines = fh.read().split("\n")
                except OSError:
                    continue
                for lineno, line in enumerate(lines, 1):
                    m = INC_RE.match(line)
                    if not m:
                        continue
                    norm = _norm_with_src(os.path.dirname(path), m.group(1))
                    if norm is None or "/" not in norm:
                        continue
                    if not os.path.exists(os.path.join(src_root, norm)):
                        continue
                    ddir = top_dir(norm)
                    if ddir not in LAYERS or ddir == sdir:
                        continue
                    dmod = _dir_to_module_target(ddir)
                    if smod == dmod:
                        continue
                    for owner in sorted(owners):
                        if owner not in defined_targets:
                            continue
                        if not link_satisfies(link_closure(owner), ddir, norm):
                            missing.setdefault((owner, dmod), []).append(
                                f"src/{rel}:{lineno} -> {norm}"
                            )
    missing_list = [(src_t, dst_t, samples) for (src_t, dst_t), samples in sorted(missing.items())]
    return cycles, missing_list, umbrella_links


def run_link_audit(repo_root=None, src_root=None):
    cycles, missing, umbrella_links = collect_link_audit(repo_root=repo_root, src_root=src_root)
    for comp in cycles:
        print(f"FAIL [link-cycle] CMake 目标链接成环：{' ⇄ '.join(comp)}")
    for src_t, dst_t, samples in missing:
        print(f"FAIL [link-missing] {src_t} include 了 {dst_t} 头文件但未在 target_link_libraries 声明链接"
              f"（共 {len(samples)} 处，例：{samples[0]}）")
    for src_t, dst_t in umbrella_links:
        print(f"FAIL [link-umbrella] 非伞模块库 {src_t} 不得直接链接兼容伞 {dst_t}（请改链精确子库）")
    if cycles or missing or umbrella_links:
        print(f"\n--link-audit 未通过：{len(cycles)} 个链接环，{len(missing)} 条隐式头文件依赖缺少链接声明，"
              f"{len(umbrella_links)} 条非伞库直连兼容伞（#984）。")
        return 1
    print("link-audit 通过：CMake target_link_libraries 无环，所有跨模块 include 均有显式链接边，且无非伞库直连兼容伞（#984）。")
    return 0


def selftest():
    """内置夹具：正/反违规 + ../ 前缀 + 前向声明 + 层标记 + strict 语义。"""
    import contextlib
    import io
    import tempfile

    cases = [
        # (path, content, expected rules)
        ("ui/pages/x.cpp",
         '// 层：视图\n#include "../../io/lasparser.h"\n',
         {"ui-io-include"}),
        ("ui/pages/x.cpp",
         '// 层：视图\n#include "../../io/lasdoc.h"\n',
         set()),
        ("ui/pages/x.cpp",
         '// 层：视图\n#include "../../metadata/paleoprojectfile.h"\n',
         {"ui-metadata-include"}),
        ("ui/pages/x.cpp",
         '// 层：视图\n#include "../../metadata/layermanifest.h"\n',
         set()),
        ("ui/pages/x.cpp",
         '// 层：视图\n#include "../../algorithms/faciespolygonize.h"\n',
         {"ui-algorithms-include"}),
        ("ui/pages/x.cpp",
         '// 层：视图\n#include "../../catalog/datacatalog.h"\n',
         set()),
        ("workflow/x.cpp",
         '// 层：功能\n#include "../ui/pages/pagepanels.h"\n',
         {"reverse-ui-include"}),
        # #973：服务定位不得泄出组装根——app/* 只许 app/selfcheck include
        ("ui/pages/x.cpp",
         '// 层：视图\n#include "../../app/appcontext.h"\n',
         {"nonapp-app-include"}),
        ("workflow/x.cpp",
         '// 层：功能\n#include "../app/appcontext.h"\n',
         {"nonapp-app-include"}),
        ("app/x.cpp",
         '// 层：组装根\n#include "appcontext.h"\n',
         set()),
        ("selfcheck/x.cpp",
         '// 层：测试壳\n#include "../app/portableenvironment.h"\n',
         set()),
        ("linkage/x.h",
         '// 层：功能\nclass QTabWidget;\n',
         {"qtwidgets-fwd-decl"}),
        # #484 P3：QStyle 家族补词表 + struct 前向声明同权
        ("services/x.h",
         '// 层：数据\n#include <QStyle>\n',
         {"qtwidgets-include"}),
        ("services/x.h",
         '// 层：数据\nstruct QProxyStyle;\n',
         {"qtwidgets-fwd-decl"}),
        ("services/x.h",
         '// 层：数据\nstruct NotAQtWidget;\n',
         set()),
        ("linkage/x.h",
         '// 层：功能\nstruct QCommonStyle;\n',
         {"qtwidgets-fwd-decl"}),
        ("linkage/x.h",
         '// 层：功能\nclass QgsMapLayer;\n',
         set()),
        ("io/x.cpp",
         '// 层：数据\n#include <QWidget>\n',
         {"qtwidgets-include"}),
        ("io/x.cpp",
         '// 层：数据\n#include <QtWidgets/QDialog>\n',
         {"qtwidgets-include"}),
        ("io/x.cpp",
         '// 层：数据\n#include "../qgis/qgislayerservice.h"\n',
         {"data-qgis-include"}),
        ("io/x.cpp",
         '// 层：数据\n#include "../workflow/sectionworkbench.h"\n',
         {"data-functional-include"}),
        # F9-3：顶层目录前缀 + `..` 必须归一后再判层，不得绕过层边界。
        ("ui/pages/x.cpp",
         '// 层：视图\n#include "ui/../io/lasparser.h"\n',
         {"ui-io-include"}),
        ("ui/pages/x.cpp",
         '// 层：视图\n#include "ui/../metadata/paleoprojectfile.h"\n',
         {"ui-metadata-include"}),
        ("workflow/x.cpp",
         '// 层：功能\n#include "workflow/../ui/pages/pagepanels.h"\n',
         {"reverse-ui-include"}),
        ("io/x.cpp",
         '// 层：数据\n#include "io/../qgis/qgislayerservice.h"\n',
         {"data-qgis-include"}),
        ("workflow/x.cpp",
         '// 层：功能\n#include "workflow/../app/appcontext.h"\n',
         {"nonapp-app-include"}),
        ("domain/x.cpp",
         '// 层：数据\n#include "../linkage/linkagewidget.h"\n',
         {"data-functional-include"}),
        ("qgis/x.cpp",
         '// 层：QGIS 封装\n#include <QWidget>\n',
         set()),  # qgis 豁免 QtWidgets
        ("qgis/x.cpp",
         '// 层：QGIS 封装\n#include "../ui/x.h"\n',
         {"reverse-ui-include"}),  # qgis 不豁免 ui/
        ("app/x.cpp",
         '// 层：组装根\n#include "../ui/pages/pagepanels.h"\n#include <QWidget>\n',
         set()),  # app 豁免（by design）
        ("selfcheck/main.cpp",
         '// 层：测试壳\n#include "../ui/pages/pagepanels.h"\n',
         set()),  # selfcheck 豁免（by design）
        ("ui/pages/x.cpp",
         '#include "pageshared.h"\n',
         {"layer-marker"}),
        ("ui/pages/x.cpp",
         '// 层：视图\n#include "pageshared.h"\n#include <QTabWidget>\n',
         set()),  # ui 自身用 QtWidgets 合法
        ("services/x.cpp",
         '// 层：功能\n#include <QString>\n',
         {"layer-marker-mismatch"}),
        # #1027：未声明角色的 io 文件 include 编排头仍绿；声明后越界变红。
        ("io/plain.cpp",
         '// 层：数据\n#include "dataimportservice.h"\n',
         set()),
        ("io/parser.h",
         '// 层：数据\n// io 角色：解析\n#include "lasdoc.h"\n',
         set()),
        ("io/parser.h",
         '// 层：数据\n// io 角色：解析\n#include "dataimportservice.h"\n',
         {"io-role-include"}),
        ("io/parser_catalog.h",
         '// 层：数据\n// io 角色：解析\n#include "../catalog/importledger.h"\n',
         {"io-role-include"}),
        ("io/parser_metadata.h",
         '// 层：数据\n// io 角色：解析\n#include "../metadata/wellsectionstore.h"\n',
         {"io-role-include"}),
        ("io/store.h",
         '// 层：数据\n// io 角色：持久化\n#include "ingestplan.h"\n',
         {"io-role-include"}),
        ("io/store.h",
         '// 层：数据\n// io 角色：持久化\n#include "../metadata/paleoprojectstore.h"\n',
         set()),
        ("io/orch.h",
         '// 层：数据\n// io 角色：导入编排\n#include "../catalog/datacatalog.h"\n',
         set()),
        ("io/typo.h",
         '// 层：数据\n// io 角色：不是角色\n#include <QString>\n',
         {"io-role-unknown"}),
    ]

    global SRC
    orig_src = SRC
    failures = 0
    with tempfile.TemporaryDirectory() as tmp:
        SRC = tmp
        for rel, content, expected in cases:
            path = os.path.join(tmp, rel)
            os.makedirs(os.path.dirname(path), exist_ok=True)
            open(path, "w", encoding="utf-8").write(content)
            got = {rule for rule, _n, _t in check_file(path)}
            if got != expected:
                print(f"SELFTEST FAIL {rel}: 期望 {sorted(expected)} "
                      f"实得 {sorted(got)}")
                failures += 1
        # ---- 词表外置回归：新目录登记词表后按登记层检查，未登记会被
        # layer-marker 判违规（new_module.sh 的同步义务就是为此存在）----
        geo = os.path.join(tmp, "geophysics", "x.cpp")
        os.makedirs(os.path.dirname(geo), exist_ok=True)
        open(geo, "w", encoding="utf-8").write('// 层：数据\n#include "../ui/x.h"\n')
        unregistered = {rule for rule, _n, _t in check_file(geo)}
        LAYERS["geophysics"] = "数据"
        NON_VIEW.append("geophysics")
        QTWIDGETS_BAN.append("geophysics")
        registered = {rule for rule, _n, _t in check_file(geo)}
        del LAYERS["geophysics"]
        NON_VIEW.remove("geophysics")
        QTWIDGETS_BAN.remove("geophysics")
        if "layer-marker-mismatch" not in unregistered:
            print("SELFTEST FAIL 词表: 未登记新目录必须被 layer-marker 判违规")
            failures += 1
        if registered != {"reverse-ui-include"}:
            print(f"SELFTEST FAIL 词表: 登记后应按登记层检查，实得 {sorted(registered)}")
            failures += 1

        # F9-4：.hpp/.cc/.cxx 等非 .h/.cpp 扩展名同样进入扫描面。
        for rel, text in (
            ("ui/pages/extra.hpp", '// 层：视图\n#include "../../io/lasparser.h"\n'),
            ("workflow/extra.cc", '// 层：功能\n#include "../ui/pages/pagepanels.h"\n'),
            ("io/extra.cxx", '// 层：数据\n#include <QWidget>\n'),
        ):
            p = os.path.join(tmp, rel)
            os.makedirs(os.path.dirname(p), exist_ok=True)
            open(p, "w", encoding="utf-8").write(text)
        scanned = {os.path.relpath(p, tmp).replace(os.sep, "/")
                   for p in iter_sources()}
        for rel in ("ui/pages/extra.hpp", "workflow/extra.cc", "io/extra.cxx"):
            if rel not in scanned:
                print(f"SELFTEST FAIL 扩展名: iter_sources 未覆盖 {rel}")
                failures += 1
        file_scanned = {os.path.relpath(p, tmp).replace(os.sep, "/")
                        for p in iter_files_under(("ui", "workflow", "io"))}
        for rel in ("ui/pages/extra.hpp", "workflow/extra.cc", "io/extra.cxx"):
            if rel not in file_scanned:
                print(f"SELFTEST FAIL 扩展名: iter_files_under 未覆盖 {rel}")
                failures += 1

    # ---- strict 语义夹具：需要干净扫描树，与上面的违规夹具分树跑 ----
    # TRANSITIVE_BASELINE / QGS_BASELINE 同在此树内换临时基线（#472/#474）。
    global BASELINE, TRANSITIVE_BASELINE, QGS_BASELINE
    orig_baseline = BASELINE
    with tempfile.TemporaryDirectory() as tmp2:
        SRC = tmp2
        BASELINE = os.path.join(tmp2, "baseline.txt")

        def write_baseline(text):
            open(BASELINE, "w", encoding="utf-8").write(text)

        def rc_of(strict):
            return run_check(strict=strict, baseline_path=BASELINE)

        # (a) 全净 + baseline 空：非严格/严格都过
        write_baseline("# empty\n")
        if rc_of(False) != 0 or rc_of(True) != 0:
            print("SELFTEST FAIL strict: 全净+空 baseline 应双绿")
            failures += 1
        # (b) 注入违例 + baseline 空：双红
        os.makedirs(os.path.join(tmp2, "io"), exist_ok=True)
        vio = os.path.join(tmp2, "io", "bad.cpp")
        open(vio, "w", encoding="utf-8").write('// 层：数据\n#include <QWidget>\n')
        if rc_of(False) != 1 or rc_of(True) != 1:
            print("SELFTEST FAIL strict: 注入违例应双红")
            failures += 1
        # (c) 违例 + baseline 命中：非严格绿（残留合法），strict 红（baseline 回升）
        write_baseline("src/io/bad.cpp:qtwidgets-include\n")
        if rc_of(False) != 0:
            print("SELFTEST FAIL strict: 命中 baseline 的残留非严格模式应绿")
            failures += 1
        if rc_of(True) != 1:
            print("SELFTEST FAIL strict: baseline 新增条目在 strict 下必须红（防回升）")
            failures += 1
        # (d) 违例已修 + baseline 未删（可收缩）：非严格绿+NOTE，strict 红
        open(vio, "w", encoding="utf-8").write('// 层：数据\n#include <QString>\n')
        if rc_of(False) != 0:
            print("SELFTEST FAIL strict: 可收缩条目非严格模式应绿")
            failures += 1
        if rc_of(True) != 1:
            print("SELFTEST FAIL strict: 可收缩条目在 strict 下必须红（强制删行）")
            failures += 1
        open(vio, "w", encoding="utf-8").write('// 层：数据\n#include <QString>\n')
        write_baseline("# empty\n")
        # (e) review-fix M2：模块双向 include（各自方向单看合法）→ 模块环，双红
        os.makedirs(os.path.join(tmp2, "services"), exist_ok=True)
        cyc_a = os.path.join(tmp2, "io", "cyc.cpp")
        cyc_b = os.path.join(tmp2, "services", "cyc.cpp")
        open(cyc_a, "w", encoding="utf-8").write('// 层：数据\n#include "../services/cyc.h"\n')
        open(cyc_b, "w", encoding="utf-8").write('// 层：数据\n#include "../io/cyc.h"\n')
        if rc_of(False) != 1 or rc_of(True) != 1:
            print("SELFTEST FAIL module-cycle: io⇄services 双向 include 应双红")
            failures += 1
        os.remove(cyc_b)
        if rc_of(False) != 0:
            print("SELFTEST FAIL module-cycle: 单向 include 不应报环")
            failures += 1
        os.remove(cyc_a)
        os.remove(vio)

        # ---- 方向 49：--transitive 夹具（黄牌正例/clean 反例/幽灵边/视图双面）----
        def put(rel, text):
            p = os.path.join(tmp2, rel)
            os.makedirs(os.path.dirname(p), exist_ok=True)
            open(p, "w", encoding="utf-8").write(text)

        qinc = os.path.join(tmp2, "qgis_inc")
        put("qgis_inc/qgsfake_tool.h", "#include <QGestureEvent>\n")
        put("qgis_inc/qgsok.h", "#include <QString>\n")
        put("qgis_inc/qgsdeep_chain.h", '#include "qgssecond.h"\n')
        put("qgis_inc/qgssecond.h", "#include <QWidget>\n")
        put("qgis/wtool.h", '// 层：QGIS 封装\n#include <qgsfake_tool.h>\n')
        put("qgis/mid.h", '// 层：QGIS 封装\n#include <qgsdeep_chain.h>\n')
        put("qgis/deep.h", '// 层：QGIS 封装\n#include "mid.h"\n')
        put("qgis/direct.h", '// 层：QGIS 封装\n#include <QWidget>\n')
        put("qgis/clean.h", '// 层：QGIS 封装\n#include <qgsok.h>\n')
        put("qgis/ghost.h", '// 层：QGIS 封装\n#include <qgsnotthere.h>\n')
        put("linkage/x.cpp", '// 层：功能\n#include "../qgis/wtool.h"\n')
        put("linkage/deep.cpp", '// 层：功能\n#include "../qgis/deep.h"\n')
        put("linkage/ghost.cpp", '// 层：功能\n#include "../qgis/ghost.h"\n')
        put("linkage/ok.cpp", '// 层：功能\n#include "../qgis/clean.h"\n')
        put("workflow/d.cpp", '// 层：功能\n#include "qgis/direct.h"\n')
        put("ui/w.cpp", '// 层：视图\n#include "../qgis/wtool.h"\n')

        ch = widget_chain("qgis/wtool.h", qinc)
        if not (ch and ch[0] == "qgis/wtool.h" and ch[1] == "[qgs] qgsfake_tool.h"
                and ch[-1].startswith("<QGestureEvent>")):
            print("SELFTEST FAIL transitive: qgs 外部边应链到 QtWidgets 字面")
            failures += 1
        ch = widget_chain("qgis/deep.h", qinc)
        if not (ch and len(ch) == 5 and ch[1] == "qgis/mid.h"
                and ch[3] == "[qgs] qgssecond.h" and ch[-1].startswith("<QWidget>")):
            print("SELFTEST FAIL transitive: repo→repo→qgs→qgs→QtWidgets 多跳链")
            failures += 1
        if widget_chain("qgis/clean.h", qinc) is not None:
            print("SELFTEST FAIL transitive: 纯 QtCore 外部链不应判 widget-bearing")
            failures += 1
        if widget_chain("qgis/ghost.h", qinc) is not None:
            print("SELFTEST FAIL transitive: 幽灵 repo 路径（norm_include 归一出的"
                  "不存在文件）不得崩溃或误报")
            failures += 1
        if widget_chain("qgis/wtool.h", None) is not None:
            print("SELFTEST FAIL transitive: 无 QGIS 头目录时仅 repo 闭包（黄牌面收窄）")
            failures += 1
        _inc, func_hits, ui_widget_notes = collect_transitive(qinc)
        func_set = {e.split(" → ")[0] for e in func_hits}
        if func_set != {"linkage/x.cpp:2", "linkage/deep.cpp:2", "workflow/d.cpp:2"}:
            print(f"SELFTEST FAIL transitive: 功能层黄牌面 {sorted(func_set)} 与预期不符")
            failures += 1
        if len(ui_widget_notes) != 1 or not ui_widget_notes[0].startswith("ui/w.cpp:2"):
            print(f"SELFTEST FAIL transitive: 视图层 QtWidgets 记录面 {ui_widget_notes}")
            failures += 1

        # ---- 方向 59：--transitive 重头出闸夹具（正例 + 四类豁免反例）----
        put("io/heavy.h", "// 层：数据\n")
        put("io/lasdoc.h", "// 层：数据\n")  # 名字即白名单单点事实（ui_io_whitelist）
        put("services/facade.h", '// 层：数据\n#include "../io/heavy.h"\n')
        put("services/facade_light.h", '// 层：数据\n#include "../io/lasdoc.h"\n')
        put("ui/victim.cpp", '// 层：视图\n#include "../services/facade.h"\n')
        put("ui/own_choice.cpp", '// 层：视图\n#include "../io/heavy.h"\n')
        put("io/impl.cpp", '// 层：数据\n#include "../services/facade.h"\n')
        put("ui/light.cpp", '// 层：视图\n#include "../services/facade_light.h"\n')
        put("app/wired.cpp", '// 层：组装根\n#include "../services/facade.h"\n')
        put("selfcheck/probe.cpp", '// 层：测试壳\n#include "../services/facade.h"\n')

        heavy_map = {(tu, h): chain for tu, h, chain in collect_heavy_fanout()}
        if ("ui/victim.cpp", "io/heavy.h") not in heavy_map:
            print("SELFTEST FAIL heavy-fanout: 门面扇出的 ui TU 必须黄牌（io/heavy.h）")
            failures += 1
        else:
            ch = heavy_map[("ui/victim.cpp", "io/heavy.h")]
            if not (ch.startswith("ui/victim.cpp") and "services/facade.h" in ch
                    and ch.endswith("io/heavy.h")):
                print(f"SELFTEST FAIL heavy-fanout: 链形态异常：{ch}")
                failures += 1
        victim_set = {tu for tu, _h in heavy_map}
        if victim_set != {"ui/victim.cpp"}:
            print(f"SELFTEST FAIL heavy-fanout: 命中面 {sorted(victim_set)} 应仅"
                  f" ui/victim.cpp（直接 include/同模块/白名单/app+selfcheck 四类豁免不触发）")
            failures += 1

        # ---- 方向 49：--symbol-audit 夹具（new / make_unique 正例 + 注释反例）----
        put("ui/foopanel.h", '// 层：视图\nclass QWidget;\nclass FooPanel {\n  Q_OBJECT\n};\n')
        put("workflow/n.cpp", '// 层：功能\nauto *p = new FooPanel(this);\n')
        put("workflow/m.cpp", '// 层：功能\nauto q = std::make_unique<FooPanel>();\n')
        put("io/c.cpp", '// 层：数据\n// auto *x = new FooPanel(this);\nnew OtherThing();\n')
        put("qgis/k.cpp", '// 层：QGIS 封装\nFooPanel on_stack;\n')
        vocab, sym_hits = collect_symbol_audit()
        if "FooPanel" not in vocab:
            print("SELFTEST FAIL symbol-audit: ui Q_OBJECT 词表未收 FooPanel")
            failures += 1
        if "QWidget" in vocab:
            print("SELFTEST FAIL symbol-audit: 前向声明不得进 ui Q_OBJECT 词表")
            failures += 1
        if {h[0] for h in sym_hits} != {"workflow/n.cpp", "workflow/m.cpp"}:
            print(f"SELFTEST FAIL symbol-audit: 命中面 {[h[0] for h in sym_hits]}"
                  f" 应为 n/m 两处（注释/非词表/栈构造不计）")
            failures += 1

        # ---- #474：eval_metric_gates 纯逻辑夹具（等/涨/缩/缺指标/跳过）----
        gate_bl = {"a": 5, "b": 5}
        if eval_metric_gates({"a": 5, "b": 5}, gate_bl) != 0:
            print("SELFTEST FAIL transitive-gate: 等于基线应绿")
            failures += 1
        if eval_metric_gates({"a": 6, "b": 5}, gate_bl) != 1:
            print("SELFTEST FAIL transitive-gate: 超基线必须红")
            failures += 1
        if eval_metric_gates({"a": 4, "b": 5}, gate_bl) != 0:
            print("SELFTEST FAIL transitive-gate: 可收缩非严格应绿")
            failures += 1
        if eval_metric_gates({"a": 4, "b": 5}, gate_bl, strict=True) != 1:
            print("SELFTEST FAIL transitive-gate: 可收缩严格必须红（强制收缩基线）")
            failures += 1
        if eval_metric_gates({"a": 5, "c": 1}, gate_bl) != 1:
            print("SELFTEST FAIL transitive-gate: 未登记指标必须红（不许无基线闸）")
            failures += 1
        if eval_metric_gates({"a": 5, "c": 99}, gate_bl, gated={"a"}) != 0:
            print("SELFTEST FAIL transitive-gate: gated 外指标不参与闸（QGIS 头缺位降级）")
            failures += 1

        # ---- #474：--transitive 防增长闸端到端夹具（本树 func=3/notes=1/edges=1/tus=1）----
        orig_trans_bl = TRANSITIVE_BASELINE
        TRANSITIVE_BASELINE = os.path.join(tmp2, "transitive-baseline.txt")

        def write_tbl(text):
            open(TRANSITIVE_BASELINE, "w", encoding="utf-8").write(text)

        def trans_rc(qinc=None, strict=False):
            with contextlib.redirect_stdout(io.StringIO()):
                return run_transitive(qinc, strict=strict,
                                      baseline_path=TRANSITIVE_BASELINE)

        write_tbl("func_qtwidgets_edges: 3\nui_qtwidgets_notes: 1\n"
                  "heavy_edges: 1\nheavy_tus: 1\n")
        if trans_rc(qinc) != 0:
            print("SELFTEST FAIL transitive-gate: 端到端等于基线应绿")
            failures += 1
        write_tbl("func_qtwidgets_edges: 2\nui_qtwidgets_notes: 1\n"
                  "heavy_edges: 1\nheavy_tus: 1\n")
        if trans_rc(qinc) != 1:
            print("SELFTEST FAIL transitive-gate: 端到端超基线必须红")
            failures += 1
        write_tbl("func_qtwidgets_edges: 4\nui_qtwidgets_notes: 1\n"
                  "heavy_edges: 1\nheavy_tus: 1\n")
        if trans_rc(qinc) != 0 or trans_rc(qinc, strict=True) != 1:
            print("SELFTEST FAIL transitive-gate: 端到端可收缩 非严格绿/严格红")
            failures += 1
        # QGIS 头目录缺位：func/ui 两指标不闸，heavy_* 仍闸。
        write_tbl("func_qtwidgets_edges: 99\nui_qtwidgets_notes: 99\n"
                  "heavy_edges: 1\nheavy_tus: 1\n")
        if trans_rc(None) != 0:
            print("SELFTEST FAIL transitive-gate: 无 QGIS 头目录时 func/ui 指标应跳过")
            failures += 1
        write_tbl("func_qtwidgets_edges: 99\nui_qtwidgets_notes: 99\n"
                  "heavy_edges: 0\nheavy_tus: 0\n")
        if trans_rc(None) != 1:
            print("SELFTEST FAIL transitive-gate: 无 QGIS 头目录时 heavy_* 仍必须闸")
            failures += 1
        TRANSITIVE_BASELINE = orig_trans_bl

        # ---- #472：--qgs-audit 夹具（直连/封装头/白名单/baseline 三态）----
        put("workflow/qdirect.cpp",
            '// 层：功能\n#include <qgsmaplayer.h>\n')
        put("ui/qdirect.cpp",
            '// 层：视图\n#include <qgsrasterlayer.h>\n')
        off = collect_qgs_audit()
        if off != {"src/workflow/qdirect.cpp", "src/ui/qdirect.cpp"}:
            print(f"SELFTEST FAIL qgs-audit: 直连面 {sorted(off)} 与预期不符"
                  f"（repo qgis/ 封装头与无 qgs 头文件不计）")
            failures += 1
        QGS_AUDIT_WHITELIST.add("src/ui/qdirect.cpp")
        try:
            if collect_qgs_audit() != {"src/workflow/qdirect.cpp"}:
                print("SELFTEST FAIL qgs-audit: 词表白名单条目必须豁免")
                failures += 1
        finally:
            QGS_AUDIT_WHITELIST.discard("src/ui/qdirect.cpp")

        orig_qgs_bl = QGS_BASELINE
        QGS_BASELINE = os.path.join(tmp2, "qgs-audit-baseline.txt")

        def qgs_rc(strict=False):
            with contextlib.redirect_stdout(io.StringIO()):
                return run_qgs_audit(strict=strict, baseline_path=QGS_BASELINE)

        def write_qgsbl(text):
            open(QGS_BASELINE, "w", encoding="utf-8").write(text)

        write_qgsbl("# empty\n")
        if qgs_rc() != 1:
            print("SELFTEST FAIL qgs-audit: baseline 外新增直连必须红")
            failures += 1
        write_qgsbl("src/ui/qdirect.cpp\nsrc/workflow/qdirect.cpp\n")
        if qgs_rc() != 0 or qgs_rc(strict=True) != 0:
            print("SELFTEST FAIL qgs-audit: 命中 baseline 的残留应双绿")
            failures += 1
        put("workflow/qdirect.cpp", '// 层：功能\n#include <QString>\n')
        # 整表清空而非按键 pop：os.path.join(SRC, "workflow/qdirect.cpp") 在
        # Windows 上得 "src\\workflow/qdirect.cpp"，与 os.walk 产生的缓存键
        # "src\\workflow\\qdirect.cpp" 不等，pop 落空 → 旧 include 残留，
        # 「可收缩严格必须红」夹具在 windows job 恒红。
        _INC_CACHE.clear()
        if qgs_rc() != 0:
            print("SELFTEST FAIL qgs-audit: 可收缩条目非严格应绿")
            failures += 1
        if qgs_rc(strict=True) != 1:
            print("SELFTEST FAIL qgs-audit: 可收缩条目严格必须红（强制删行）")
            failures += 1
        QGS_BASELINE = orig_qgs_bl

        # ---- #984：--link-audit 夹具（显式链接/隐式头依赖缺失/子库链接/链接环）----
        la_root = os.path.join(tmp2, "link_audit_repo")
        def put_la(rel, text):
            p = os.path.join(la_root, rel)
            os.makedirs(os.path.dirname(p), exist_ok=True)
            open(p, "w", encoding="utf-8").write(text)

        put_la("src/algorithms/a.h", "// 层：数据\n")
        put_la("src/io/reader.cpp", '// 层：数据\n#include "../algorithms/a.h"\n')
        put_la("src/services/svc.h", "// 层：数据\n")
        put_la("src/services/sub.h", "// 层：数据\n")
        put_la("src/services/sub.cpp", "// 层：数据\n")
        put_la("src/ai/tool.cpp", '// 层：功能\n#include "../services/svc.h"\n#include "../services/sub.h"\n')
        put_la("CMakeLists.txt",
               "add_library(paleo_algorithms STATIC src/algorithms/a.h)\n"
               "add_library(paleo_io STATIC src/io/reader.cpp)\n"
               "target_link_libraries(paleo_io PUBLIC paleo_algorithms)\n"
               "add_library(paleo_services_sub STATIC src/services/sub.cpp)\n"
               "add_library(paleo_services STATIC src/services/svc.h)\n"
               "target_link_libraries(paleo_services PUBLIC paleo_services_sub)\n"
               "add_library(paleo_ai STATIC src/ai/tool.cpp)\n"
               "target_link_libraries(paleo_ai PUBLIC paleo_services)\n")
        with contextlib.redirect_stdout(io.StringIO()):
            if run_link_audit(la_root) != 0:
                print("SELFTEST FAIL link-audit: 显式链接齐全应绿")
                failures += 1
        # 移除 paleo_io -> paleo_algorithms 链接边 → 必须红
        put_la("CMakeLists.txt",
               "add_library(paleo_algorithms STATIC src/algorithms/a.h)\n"
               "add_library(paleo_io STATIC src/io/reader.cpp)\n"
               "add_library(paleo_services_sub STATIC src/services/sub.cpp)\n"
               "add_library(paleo_services STATIC src/services/svc.h)\n"
               "target_link_libraries(paleo_services PUBLIC paleo_services_sub)\n"
               "add_library(paleo_ai STATIC src/ai/tool.cpp)\n"
               "target_link_libraries(paleo_ai PUBLIC paleo_services)\n")
        with contextlib.redirect_stdout(io.StringIO()):
            if run_link_audit(la_root) != 1:
                print("SELFTEST FAIL link-audit: io 缺 algorithms 链接边必须红")
                failures += 1
        # F9-3：顶层前缀 + `..` 的 include 同样要归一后校验链接边。
        put_la("src/io/reader.cpp", '// 层：数据\n#include "io/../algorithms/a.h"\n')
        with contextlib.redirect_stdout(io.StringIO()):
            if run_link_audit(la_root) != 1:
                print("SELFTEST FAIL link-audit: 顶层前缀 ../ 必须归一后判缺链红")
                failures += 1
        put_la("src/io/reader.cpp", '// 层：数据\n#include "../algorithms/a.h"\n')
        # 仅链子库 paleo_services_sub 但 include 了 services/svc.h（非子库所有）→ 必须红
        put_la("CMakeLists.txt",
               "add_library(paleo_algorithms STATIC src/algorithms/a.h)\n"
               "add_library(paleo_io STATIC src/io/reader.cpp)\n"
               "target_link_libraries(paleo_io PUBLIC paleo_algorithms)\n"
               "add_library(paleo_services_sub STATIC src/services/sub.cpp)\n"
               "add_library(paleo_services STATIC src/services/svc.h)\n"
               "target_link_libraries(paleo_services PUBLIC paleo_services_sub)\n"
               "add_library(paleo_ai STATIC src/ai/tool.cpp)\n"
               "target_link_libraries(paleo_ai PUBLIC paleo_services_sub)\n")
        with contextlib.redirect_stdout(io.StringIO()):
            if run_link_audit(la_root) != 1:
                print("SELFTEST FAIL link-audit: ai 缺 paleo_services 链接边必须红")
                failures += 1
        # 若 tool.cpp 只 include sub.h，则链 paleo_services_sub 应绿
        put_la("src/ai/tool.cpp", '// 层：功能\n#include "../services/sub.h"\n')
        with contextlib.redirect_stdout(io.StringIO()):
            if run_link_audit(la_root) != 0:
                print("SELFTEST FAIL link-audit: 链精确子库应满足该子库头 include")
                failures += 1
        # 链接成环 paleo_io <-> paleo_services → 必须红
        put_la("CMakeLists.txt",
               "add_library(paleo_algorithms STATIC src/algorithms/a.h)\n"
               "add_library(paleo_io STATIC src/io/reader.cpp)\n"
               "target_link_libraries(paleo_io PUBLIC paleo_algorithms paleo_services)\n"
               "add_library(paleo_services_sub STATIC src/services/sub.cpp)\n"
               "add_library(paleo_services STATIC src/services/svc.h)\n"
               "target_link_libraries(paleo_services PUBLIC paleo_services_sub paleo_io)\n"
               "add_library(paleo_ai STATIC src/ai/tool.cpp)\n"
               "target_link_libraries(paleo_ai PUBLIC paleo_services_sub)\n")
        with contextlib.redirect_stdout(io.StringIO()):
            if run_link_audit(la_root) != 1:
                print("SELFTEST FAIL link-audit: CMake 目标链接成环必须红")
                failures += 1
        # 非伞模块库 paleo_ai 直接链接 INTERFACE 兼容伞 paleo_services → 必须红
        put_la("CMakeLists.txt",
               "add_library(paleo_algorithms STATIC src/algorithms/a.h)\n"
               "add_library(paleo_io STATIC src/io/reader.cpp)\n"
               "target_link_libraries(paleo_io PUBLIC paleo_algorithms)\n"
               "add_library(paleo_services_sub STATIC src/services/sub.cpp)\n"
               "add_library(paleo_services INTERFACE)\n"
               "target_link_libraries(paleo_services INTERFACE paleo_services_sub)\n"
               "add_library(paleo_ai STATIC src/ai/tool.cpp)\n"
               "target_link_libraries(paleo_ai PUBLIC paleo_services)\n")
        with contextlib.redirect_stdout(io.StringIO()):
            if run_link_audit(la_root) != 1:
                print("SELFTEST FAIL link-audit: 非伞库直连 INTERFACE 兼容伞必须红")
                failures += 1
        # 可执行/测试目标链接兼容伞 paleo_services，且 paleo_core INTERFACE 聚合兼容伞，而 paleo_ai 只链子库 → 应绿
        put_la("src/tests_dummy.cpp", "// 测试壳\n")
        put_la("CMakeLists.txt",
               "add_library(paleo_algorithms STATIC src/algorithms/a.h)\n"
               "add_library(paleo_io STATIC src/io/reader.cpp)\n"
               "target_link_libraries(paleo_io PUBLIC paleo_algorithms)\n"
               "add_library(paleo_services_sub STATIC src/services/sub.cpp)\n"
               "add_library(paleo_services INTERFACE)\n"
               "target_link_libraries(paleo_services INTERFACE paleo_services_sub)\n"
               "add_library(paleo_ai STATIC src/ai/tool.cpp)\n"
               "target_link_libraries(paleo_ai PUBLIC paleo_services_sub)\n"
               "add_library(paleo_core INTERFACE)\n"
               "target_link_libraries(paleo_core INTERFACE paleo_services paleo_ai)\n"
               "add_executable(tst_demo src/tests_dummy.cpp)\n"
               "target_link_libraries(tst_demo PRIVATE paleo_services)\n")
        with contextlib.redirect_stdout(io.StringIO()):
            if run_link_audit(la_root) != 0:
                print("SELFTEST FAIL link-audit: 可执行目标及兼容伞聚合应绿")
                failures += 1
        # Phase 3 OBJECT 库互链（*_obj）与 SHARED 汇总（paleo_add_core_shared）应绿
        put_la("CMakeLists.txt",
               "add_library(paleo_algorithms INTERFACE)\n"
               "add_library(paleo_algorithms_obj OBJECT src/algorithms/a.h)\n"
               "add_library(paleo_io INTERFACE)\n"
               "add_library(paleo_io_obj OBJECT src/io/reader.cpp)\n"
               "target_link_libraries(paleo_io_obj PUBLIC paleo_algorithms_obj)\n"
               "paleo_add_core_shared(paleo_core_sdk OBJECT_LIBS paleo_algorithms_obj paleo_io_obj)\n"
               "target_link_libraries(paleo_algorithms INTERFACE paleo_core_sdk)\n"
               "target_link_libraries(paleo_io INTERFACE paleo_core_sdk)\n")
        with contextlib.redirect_stdout(io.StringIO()):
            if run_link_audit(la_root) != 0:
                print("SELFTEST FAIL link-audit: OBJECT 同层 *_obj + paleo_add_core_shared 应绿")
                failures += 1
    # #970：paleo_data 直连用独立 baseline，不进已归零的 layering-baseline。
    paleo_cases = 0
    with tempfile.TemporaryDirectory() as pd_tmp:
        SRC = pd_tmp
        os.makedirs(os.path.join(pd_tmp, "ui"))
        open(os.path.join(pd_tmp, "ui", "a.cpp"), "w", encoding="utf-8").write(
            '#include <paleo_data/service.h>\n')
        open(os.path.join(pd_tmp, "ui", "b.cpp"), "w", encoding="utf-8").write(
            '#include <QString>\n')
        pd_base = os.path.join(pd_tmp, "pd.txt")

        def pd_rc(text, strict):
            open(pd_base, "w", encoding="utf-8").write(text)
            with contextlib.redirect_stdout(io.StringIO()):
                return run_paleo_data_audit(strict=strict, baseline_path=pd_base)

        paleo_cases = 3
        if pd_rc("# empty\n", False) != 1:
            print("SELFTEST FAIL paleo_data: 新直连必须红")
            failures += 1
        if pd_rc("src/ui/a.cpp\n", True) != 0:
            print("SELFTEST FAIL paleo_data: 冻结等值严格应绿")
            failures += 1
        if pd_rc("src/ui/a.cpp\nsrc/ui/gone.cpp\n", True) != 1:
            print("SELFTEST FAIL paleo_data: 可收缩在 strict 下必须红")
            failures += 1
    BASELINE = orig_baseline
    SRC = orig_src
    if failures:
        print(f"selftest：{failures} 处夹具失败")
        return 1
    print(f"selftest 通过：{len(cases)} 文件夹具（含 io 角色）+ 2 词表外置夹具 + "
          f"5 strict 语义夹具 + 7 transitive 夹具 + 3 重头出闸夹具 + "
          f"2 symbol-audit 夹具 + 6 transitive 闸门逻辑夹具 + "
          f"5 transitive 闸门端到端夹具 + 6 qgs-audit 夹具 + 7 link-audit 夹具 + "
          f"{paleo_cases} paleo_data 夹具全部命中预期。")
    return 0


def main(argv=None):
    argv = list(sys.argv[1:] if argv is None else argv)
    strict = False
    vocab = VOCAB
    baseline = None
    transitive = False
    symbol_audit = False
    qgs_audit = False
    link_audit = False
    qgis_include = None
    it = iter(argv)
    for a in it:
        if a == "--selftest":
            return selftest()
        if a == "--strict":
            strict = True
        elif a == "--vocab":
            vocab = next(it, None)
            if not vocab:
                print("FAIL --vocab 需要路径参数", file=sys.stderr)
                return 2
        elif a == "--baseline":
            baseline = next(it, None)
            if not baseline:
                print("FAIL --baseline 需要路径参数", file=sys.stderr)
                return 2
        elif a == "--transitive":
            transitive = True
        elif a == "--symbol-audit":
            symbol_audit = True
        elif a == "--qgs-audit":
            qgs_audit = True
        elif a == "--link-audit":
            link_audit = True
        elif a == "--qgis-include":
            qgis_include = next(it, None)
            if not qgis_include:
                print("FAIL --qgis-include 需要路径参数", file=sys.stderr)
                return 2
            if not os.path.isdir(qgis_include):
                # 显式指定即显式意图：路径不存在直接红，不静默回退 vendor 默认
                print(f"FAIL --qgis-include 目录不存在：{qgis_include}", file=sys.stderr)
                return 2
        elif a in ("-h", "--help"):
            print(__doc__)
            return 0
        else:
            # 真实 argv 校验：未知参数一律 exit 2（--strict 假绿的根因是全静默忽略）
            print(f"FAIL 未知参数：{a}\n"
                  f"       用法：check_layering.py [--strict] [--vocab PATH] "
                  f"[--baseline PATH] | --selftest | --qgs-audit [--strict] "
                  f"| --transitive [--strict] [--qgis-include PATH] | --symbol-audit | --link-audit",
                  file=sys.stderr)
            return 2
    # #472/#474/#984：闸门档现已自带 baseline 或零基线；--strict 对它们语义是「可收缩条目
    # 也红」（与三档闸门同口径），允许组合。--baseline 仍是三档闸门专属
    # （layering-baseline 自定义路径），避免与各闸门基线文件混淆。
    if baseline is not None and (transitive or symbol_audit or qgs_audit or link_audit):
        print("FAIL --baseline 是三档闸门（layering-baseline）专属参数，"
              "与 --qgs-audit/--transitive/--symbol-audit/--link-audit 互斥——"
              "后几者的基线文件固定在 tools/ 下或采用零基线。", file=sys.stderr)
        return 2
    if qgis_include and not transitive:
        print("FAIL --qgis-include 只对 --transitive 有意义", file=sys.stderr)
        return 2
    global SRC
    if vocab != VOCAB:
        # 自定义词表：替换模块级单点事实（selftest 也走这条路注入临时词表）
        _layers, _nv, _io, _meta, _qwl = load_vocab(vocab)
        LAYERS.clear()
        LAYERS.update(_layers)
        NON_VIEW[:] = _nv
        UI_IO_WHITELIST.clear()
        UI_IO_WHITELIST.update(_io)
        UI_METADATA_WHITELIST.clear()
        UI_METADATA_WHITELIST.update(_meta)
        QGS_AUDIT_WHITELIST.clear()
        QGS_AUDIT_WHITELIST.update(_qwl)
        LAYER_VOCAB.clear()
        LAYER_VOCAB.update(set(_layers))
        QTWIDGETS_BAN.clear()
        QTWIDGETS_BAN.extend(d for d in NON_VIEW if d != "qgis")
    if transitive or symbol_audit or qgs_audit or link_audit:
        # 闸门档：替代默认扫描执行（三档闸门口径不受影响，另跑即可）
        rc = 0
        if transitive:
            rc = max(rc, run_transitive(qgis_include, strict=strict))
        if symbol_audit:
            rc = max(rc, run_symbol_audit())
        if qgs_audit:
            rc = max(rc, run_qgs_audit(strict=strict))
        if link_audit:
            rc = max(rc, run_link_audit())
        return rc
    rc = run_check(strict=strict, baseline_path=baseline)
    # #970：默认路径与 --strict 同时跑 paleo_data 直连闸。不放进 run_check，
    # 避免 selftest 夹具树（以及已归零的 layering-baseline）被这份冻结清单牵动。
    return max(rc, run_paleo_data_audit(strict=strict))


if __name__ == "__main__":
    sys.exit(main())
