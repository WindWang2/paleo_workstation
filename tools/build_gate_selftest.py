#!/usr/bin/env python3
"""Gate G1/G2 解析器与输出模板自检（合成 git 夹具，不触碰真实仓库）。

入口：python tools/check_ui_target_sources.py --selftest
      python tools/check_test_link_policy.py --selftest
夹具同时钉住 agent-ready 输出字段：违规文件/测试、当前 owner/LIBS、期望 target、
豁免注释格式、文档锚点、下一条命令。
"""
import contextlib
import io
import os
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

# Windows 裸跑时控制台可能是 cp1252：中文报告行直接 UnicodeEncodeError 假红
# （与 check_layering.py / check_docs_drift.py 同款守卫）。
if hasattr(sys.stdout, "reconfigure"):
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    sys.stderr.reconfigure(encoding="utf-8", errors="replace")
import check_test_link_policy as g2  # noqa: E402
import check_ui_target_sources as g1  # noqa: E402

BASE_CMAKE = """\
add_library(paleo_ui STATIC
  src/ui/paleomainwindow.cpp
  src/ui/seismic3d/seismic3dviewpanel.cpp   # 基座地震源
)
target_sources(paleo_ui PRIVATE src/ui/seismicsection/seismicsectioncanvas.cpp)
target_sources(paleo_batchjobpanel PRIVATE src/ui/batchjobpanel.cpp)
"""
BASE_EXTRA = """\
add_paleo_test(tst_stock_ui LIBS paleo_ui)
add_paleo_test(tst_stock_services LIBS paleo_services)
add_paleo_test(tst_stock_deps LIBS paleo_ui_deps)
add_paleo_test(tst_stock_legacy)
"""
BASE_FILES = {
    "CMakeLists.txt": "project(fixture)\n",
    "cmake/paleo-modules-ui.cmake": BASE_CMAKE,
    "cmake/extra-fixture.cmake": BASE_EXTRA,
    "src/ui/paleomainwindow.cpp": "//\n",
    "src/ui/paleomainwindow.h": "//\n",
    "src/ui/seismic3d/seismic3dviewpanel.cpp": "//\n",
    "src/ui/seismicsection/seismicsectioncanvas.cpp": "//\n",
    "src/ui/batchjobpanel.cpp": "//\n",
}


def _git(root, *args):
    env = dict(os.environ, GIT_AUTHOR_NAME="t", GIT_AUTHOR_EMAIL="t@x",
               GIT_COMMITTER_NAME="t", GIT_COMMITTER_EMAIL="t@x")
    return subprocess.run(["git", "-C", str(root), *args], capture_output=True, text=True, env=env)


def make_repo(tmp, files=BASE_FILES, commit=True):
    root = Path(tmp)
    for rel, text in files.items():
        p = root / rel
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(text, encoding="utf-8")
    _git(root, "init", "-q")
    if commit:
        _git(root, "add", "-A")
        _git(root, "commit", "-q", "-m", "base")
        _git(root, "branch", "-M", "master")
        _git(root, "update-ref", "refs/remotes/origin/master", "HEAD")
    return root


def append(root, rel, text):
    p = Path(root) / rel
    p.parent.mkdir(parents=True, exist_ok=True)
    with p.open("a", encoding="utf-8") as f:
        f.write(text)


def write(root, rel, text="//\n"):
    p = Path(root) / rel
    p.parent.mkdir(parents=True, exist_ok=True)
    p.write_text(text, encoding="utf-8")


def capture(fn, *a, **kw):
    buf = io.StringIO()
    with contextlib.redirect_stdout(buf):
        rc = fn(*a, **kw)
    return rc, buf.getvalue()


class Checker:
    def __init__(self, name):
        self.name = name
        self.cases = 0
        self.fails = []

    def expect(self, desc, cond, detail=""):
        self.cases += 1
        if not cond:
            self.fails.append(f"{desc}{('：' + detail) if detail else ''}")

    def done(self):
        if self.fails:
            print(f"{self.name} selftest: FAIL（{len(self.fails)}/{self.cases}）")
            for f in self.fails:
                print("  -", f)
            return 1
        print(f"{self.name} selftest: PASS（{self.cases} 夹具）")
        return 0


def selftest_g1():
    c = Checker("check_ui_target_sources")
    # (a) 干净树：无新增 → 0
    with tempfile.TemporaryDirectory() as tmp:
        root = make_repo(tmp)
        rc, out = capture(g1.run, root)
        c.expect("干净树 warn 档 exit 0", rc == 0, out)
        c.expect("干净树无 NOTE 违规", "NOTE [G1] 新增" not in out, out)

    # (b) 新增地震 cpp 挂裸 paleo_ui：warn NOTE 含 fix；error exit 1
    with tempfile.TemporaryDirectory() as tmp:
        root = make_repo(tmp)
        write(root, "src/ui/seismic3d/newseis.cpp")
        append(root, "cmake/extra-fixture.cmake",
               "target_sources(paleo_ui PRIVATE src/ui/seismic3d/newseis.cpp)\n")
        rc, out = capture(g1.run, root)
        c.expect("新增地震源挂 paleo_ui：warn exit 0", rc == 0, out)
        c.expect("输出点名文件", "文件：src/ui/seismic3d/newseis.cpp" in out, out)
        c.expect("输出当前 owner", "当前 owner：paleo_ui（cmake/extra-fixture.cmake:" in out, out)
        c.expect("输出期望 paleo_ui_seismic", "期望 target：paleo_ui_seismic" in out, out)
        c.expect("输出豁免格式", "# paleo_ui_source_reason:" in out, out)
        c.expect("输出文档锚点", "docs/build-gate.md#g1" in out, out)
        rc, out = capture(g1.run, root, level="error")
        c.expect("error 档 exit 1 且 FAIL", rc == 1 and "FAIL [G1]" in out, out)

    # (c) 新增非地震 cpp 挂 paleo_ui + 行尾豁免 → 已豁免，error 档也 0
    with tempfile.TemporaryDirectory() as tmp:
        root = make_repo(tmp)
        write(root, "src/ui/pages/glue.cpp")
        append(root, "cmake/extra-fixture.cmake",
               "target_sources(paleo_ui PRIVATE src/ui/pages/glue.cpp)  # paleo_ui_source_reason: 壳侧粘合\n")
        rc, out = capture(g1.run, root, level="error")
        c.expect("行尾豁免：error 档 exit 0", rc == 0 and "已豁免：paleo_ui_source_reason: 壳侧粘合" in out, out)

    # (d) 块上方豁免覆盖块内多源
    with tempfile.TemporaryDirectory() as tmp:
        root = make_repo(tmp)
        append(root, "cmake/extra-fixture.cmake",
               "# paleo_ui_source_reason: 块级\n"
               "target_sources(paleo_ui PRIVATE\n  src/ui/a1.cpp\n  src/ui/a2.cpp)\n")
        rc, out = capture(g1.run, root, level="error")
        c.expect("块上方豁免覆盖块内源", rc == 0 and out.count("已豁免：") == 2, out)

    # (e) 新增 cpp 未登记 → NOTE 未登记 + 下一条命令
    with tempfile.TemporaryDirectory() as tmp:
        root = make_repo(tmp)
        write(root, "src/ui/lonely.cpp")
        rc, out = capture(g1.run, root)
        c.expect("未登记新 cpp 报 NOTE", "未登记到任何 target" in out and "src/ui/lonely.cpp" in out, out)
        c.expect("未登记给出 target_sources 写法", "target_sources(<paleo_ui_domain> PRIVATE src/ui/lonely.cpp)" in out, out)

    # (f) 新增源挂具名子库 paleo_ui_seismic → 不报
    with tempfile.TemporaryDirectory() as tmp:
        root = make_repo(tmp)
        append(root, "cmake/extra-fixture.cmake",
               "add_library(paleo_ui_seismic STATIC)\n"
               "target_sources(paleo_ui_seismic PRIVATE src/ui/seismic3d/ok.cpp)\n")
        rc, out = capture(g1.run, root, level="error")
        c.expect("新增源挂 paleo_ui_seismic 不报", rc == 0 and "NOTE [G1] 新增" not in out, out)

    # (g) 注释掉的 target_sources 不算登记
    with tempfile.TemporaryDirectory() as tmp:
        root = make_repo(tmp)
        write(root, "src/ui/commented.cpp")
        append(root, "cmake/extra-fixture.cmake",
               "# target_sources(paleo_ui PRIVATE src/ui/commented.cpp)\n")
        rc, out = capture(g1.run, root)
        c.expect("注释行不算归属 → 未登记", "未登记到任何 target" in out, out)

    # (h) --seismic-enforce：存量地震源也断言
    with tempfile.TemporaryDirectory() as tmp:
        root = make_repo(tmp)
        rc, out = capture(g1.run, root, seismic_enforce=True)
        c.expect("enforce：存量地震源 FAIL exit 1", rc == 1 and out.count("FAIL [G1]") == 2, out)
        # 迁移后
        text = (root / "cmake/paleo-modules-ui.cmake").read_text(encoding="utf-8")
        text = text.replace("  src/ui/seismic3d/seismic3dviewpanel.cpp   # 基座地震源\n", "")
        (root / "cmake/paleo-modules-ui.cmake").write_text(text, encoding="utf-8")
        text = text.replace("target_sources(paleo_ui PRIVATE src/ui/seismicsection/seismicsectioncanvas.cpp)\n", "")
        (root / "cmake/paleo-modules-ui.cmake").write_text(text, encoding="utf-8")
        append(root, "cmake/extra-ui-seismic.cmake",
               "add_library(paleo_ui_seismic STATIC)\n"
               "target_sources(paleo_ui_seismic PRIVATE\n"
               "  src/ui/seismic3d/seismic3dviewpanel.cpp\n"
               "  src/ui/seismicsection/seismicsectioncanvas.cpp)\n")
        rc, out = capture(g1.run, root, seismic_enforce=True)
        c.expect("enforce：迁移到 paleo_ui_seismic 后 exit 0", rc == 0, out)

    # (i) git 基线不可用 → 回落 baseline 文件；两者皆无 → exit 2 + 下一步
    with tempfile.TemporaryDirectory() as tmp:
        root = make_repo(tmp)
        _git(root, "update-ref", "-d", "refs/remotes/origin/master")
        rc, out = capture(g1.run, root)
        c.expect("无 git 基线且无 baseline 文件 → exit 2", rc == 2 and "下一步" in out, out)
        capture(g1.write_baseline, root)
        write(root, "src/ui/seismic3d/newseis.cpp")
        append(root, "cmake/extra-fixture.cmake",
               "target_sources(paleo_ui PRIVATE src/ui/seismic3d/newseis.cpp)\n")
        rc, out = capture(g1.run, root)
        c.expect("回落 baseline 文件仍能抓新增", "baseline 文件" in out and "newseis.cpp" in out, out)

    # (j) 已提交的新源（分支提交）也算新增
    with tempfile.TemporaryDirectory() as tmp:
        root = make_repo(tmp)
        write(root, "src/ui/committed.cpp")
        append(root, "cmake/extra-fixture.cmake",
               "target_sources(paleo_ui PRIVATE src/ui/committed.cpp)\n")
        _git(root, "add", "-A")
        _git(root, "commit", "-q", "-m", "feature")
        rc, out = capture(g1.run, root)
        c.expect("分支已提交的新源算新增", "src/ui/committed.cpp" in out, out)
    return c.done()


def selftest_g2():
    c = Checker("check_test_link_policy")
    with tempfile.TemporaryDirectory() as tmp:
        root = make_repo(tmp)
        rc, out = capture(g2.run, root)
        c.expect("干净树 warn 档 exit 0", rc == 0 and "无新增重链" in out, out)
        c.expect("存量 paleo_ui 计数排除 paleo_ui_deps", "存量 LIBS 含裸 paleo_ui 1（" in out, out)

    # 新增测试 LIBS paleo_ui / 省略 LIBS（默认 paleo_core）/ paleo_ui_deps
    with tempfile.TemporaryDirectory() as tmp:
        root = make_repo(tmp)
        append(root, "cmake/extra-fixture.cmake",
               "add_paleo_test(tst_new_ui LIBS paleo_services paleo_ui)\n"
               "add_paleo_test(tst_new_core)\n"
               "add_paleo_test(tst_new_deps LIBS paleo_ui_deps)\n"
               "add_paleo_test(tst_new_multi\n  LIBS paleo_workflow\n  paleo_ui)\n"
               "add_paleo_test_batch(tst_batch_runner\n"
               "  MODULE ui\n"
               "  LIBS paleo_ui\n"
               "  TESTS tst_batch_one tst_batch_two\n"
               "  SOURCES tests/ui/tst_batch_one.cpp tests/ui/tst_batch_two.cpp)\n")
        rc, out = capture(g2.run, root)
        c.expect("warn 档 exit 0", rc == 0, out)
        c.expect("抓到新增 LIBS paleo_ui", "测试：tst_new_ui（" in out, out)
        c.expect("抓到省略 LIBS 默认 paleo_core",
                 "测试：tst_new_core（" in out and "省略 LIBS" in out, out)
        c.expect("多行 LIBS 也能抓到", "测试：tst_new_multi（" in out, out)
        c.expect("batch TESTS 逐项展开", "测试：tst_batch_one（" in out and "测试：tst_batch_two（" in out, out)
        c.expect("batch runner 本身不算测试", "tst_batch_runner" not in out, out)
        c.expect("paleo_ui_deps 不报", "tst_new_deps" not in out, out)
        c.expect("输出豁免格式", "# paleo_ui_link_reason:" in out and "# paleo_core_link_reason:" in out, out)
        c.expect("输出文档锚点", "docs/build-gate.md#g2" in out, out)
        rc, out = capture(g2.run, root, level="error")
        c.expect("error 档 exit 1", rc == 1 and "FAIL [G2]" in out, out)

    # 豁免：同行尾 / 上方注释
    with tempfile.TemporaryDirectory() as tmp:
        root = make_repo(tmp)
        append(root, "cmake/extra-fixture.cmake",
               "add_paleo_test(tst_ex1 LIBS paleo_ui)  # paleo_ui_link_reason: needs Widgets shell\n"
               "# paleo_core_link_reason: legacy umbrella\n"
               "add_paleo_test(tst_ex2)\n")
        rc, out = capture(g2.run, root, level="error")
        c.expect("两种豁免写法均生效", rc == 0 and out.count("已豁免：") == 2, out)

    # 既有测试新加上 paleo_ui
    with tempfile.TemporaryDirectory() as tmp:
        root = make_repo(tmp)
        p = root / "cmake/extra-fixture.cmake"
        p.write_text(p.read_text(encoding="utf-8").replace(
            "add_paleo_test(tst_stock_services LIBS paleo_services)",
            "add_paleo_test(tst_stock_services LIBS paleo_services paleo_ui)"), encoding="utf-8")
        rc, out = capture(g2.run, root)
        c.expect("既有测试新加重链被抓", "既有测试新加上重库 paleo_ui" in out and "tst_stock_services" in out, out)

    # 注释中的 add_paleo_test 不算
    with tempfile.TemporaryDirectory() as tmp:
        root = make_repo(tmp)
        append(root, "cmake/extra-fixture.cmake", "#   add_paleo_test(tst_foo LIBS paleo_ui)\n")
        rc, out = capture(g2.run, root, level="error")
        c.expect("注释样例不算测试", rc == 0, out)
    return c.done()


if __name__ == "__main__":
    rc1 = selftest_g1()
    rc2 = selftest_g2()
    sys.exit(rc1 or rc2)
