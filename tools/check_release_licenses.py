#!/usr/bin/env python3
"""#967：正式打包的许可闸门。

许可未闭环的组件不得进入外发产物。当前策略：
- MAMCL 归档内无许可文本，默认阻断正式打包；
- SBM 为内部资产，不随包外流；
- 项目自身 LICENSE/NOTICE 必须随包。

内部构建可显式 --allow-unlicensed 或 PALEO_ALLOW_UNLICENSED=1 豁免，
但该豁免不得用于正式发布。
"""
import argparse
import os
import sys
from pathlib import Path

BLOCKED = {
    "share/paleo/mamcl": "MAMCL 归档内无许可文本（NOTICE.md 标记为待定）",
}
REQUIRED = (
    "share/paleo/licenses/LICENSE",
    "share/paleo/licenses/NOTICE.md",
)


class ReleaseLicenseError(ValueError):
    pass


def check_release_licenses(package, allow_unlicensed=False):
    package = Path(package)
    missing = [path for path in REQUIRED if not (package / path).is_file()]
    if missing:
        raise ReleaseLicenseError(
            "正式包缺少项目许可文件：\n  " + "\n  ".join(missing))
    blocked = [(path, reason) for path, reason in BLOCKED.items()
               if (package / path).exists()]
    if blocked and not allow_unlicensed:
        details = "\n  ".join(f"{path}：{reason}" for path, reason in blocked)
        raise ReleaseLicenseError(
            "正式包包含许可未闭环组件，已拒绝外发：\n  " + details +
            "\n内部构建可显式设置 PALEO_ALLOW_UNLICENSED=1；正式发布前必须取得授权或替换组件。")
    if blocked:
        print("WARNING: 已豁免许可未闭环组件（仅限内部构建，不得正式外发）")
    print(f"release-licenses：项目许可齐备；阻断组件 {len(blocked)} 个"
          + ("（已豁免）" if blocked and allow_unlicensed else ""))
    return 0


def selftest():
    import tempfile
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        for path in REQUIRED:
            target = root / path
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_text("fixture", encoding="utf-8")
        check_release_licenses(root)
        blocked = root / "share/paleo/mamcl"
        blocked.mkdir(parents=True)
        try:
            check_release_licenses(root)
        except ReleaseLicenseError as error:
            assert "MAMCL" in str(error), error
        else:
            raise AssertionError("未授权组件必须阻断正式打包")
        check_release_licenses(root, allow_unlicensed=True)
        (root / REQUIRED[0]).unlink()
        try:
            check_release_licenses(root, allow_unlicensed=True)
        except ReleaseLicenseError as error:
            assert "LICENSE" in str(error), error
        else:
            raise AssertionError("缺少项目 LICENSE 必须阻断")
    print("check_release_licenses selftest: PASS")
    return 0


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--package", type=Path)
    parser.add_argument("--allow-unlicensed", action="store_true")
    parser.add_argument("--selftest", action="store_true")
    args = parser.parse_args(argv)
    if args.selftest:
        return selftest()
    if not args.package:
        parser.error("--package is required")
    allow = args.allow_unlicensed or os.environ.get("PALEO_ALLOW_UNLICENSED") == "1"
    try:
        return check_release_licenses(args.package, allow)
    except ReleaseLicenseError as error:
        print(f"FAIL {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
