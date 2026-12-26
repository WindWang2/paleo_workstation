#!/usr/bin/env python3
"""#967：正式打包的许可闸门。

许可未闭环的组件不得进入外发产物。当前策略：
- MAMCL 归档内无许可文本，默认阻断正式打包；
- SBM 与 Data_service 均会被静态编入 paleo 二进制，但当前没有可核验的
  再分发许可，默认阻断正式打包；
- Ranuts 文档编辑器（office-editor / libexec/office-editor 载荷）按 #967
  责任人裁决仅内部使用（blocked-owner-decision），默认阻断正式外发包；
- 项目自身 LICENSE/NOTICE 以及随包组件所需的许可文本必须随包；
- 详细许可索引必须是有效 JSON，其引用的证据文本必须存在且 hash 匹配；
- Windows/Linux 运行时装载的 Qt/QGIS/ONNX/FreeXL/Pi 等组件按实际载荷
  检查对应许可证据，而不是只检查两个根许可文件。

内部构建可显式 --allow-unlicensed 或 PALEO_ALLOW_UNLICENSED=1 豁免“未闭环
组件”阻断；该豁免不得用于正式发布，也不豁免任何缺失的许可文件。
"""
import argparse
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import sys

PROJECT_REQUIRED = (
    "share/paleo/licenses/LICENSE",
    "share/paleo/licenses/NOTICE.md",
    "share/paleo/licenses/licensing.md",
    "share/paleo/licenses/components.json",
)

# These sources are compiled into paleo but are invisible to PE/ELF dependency
# closure scans. Their texts are therefore mandatory whenever a paleo binary
# is present, regardless of platform.
VENDORED_REQUIRED = (
    "share/paleo/licenses/segyio/License.md",
    "share/paleo/licenses/segyio/PATCHES.md",
    "share/paleo/licenses/glm/copying.txt",
    "share/paleo/licenses/qgis_attribute_table/COPYING",
    "share/paleo/licenses/qgis_editing/COPYING",
    "share/paleo/licenses/zstd/LICENSE",
    "share/paleo/licenses/zstd/COPYING",
    "share/paleo/licenses/delaunator/LICENSE",
    "share/paleo/licenses/delaunator/NOTICE.txt",
    "share/paleo/licenses/delaunator/THIRD-PARTY-NOTICES",
    "share/paleo/licenses/paleo_io/NOTICE.txt",
)

OFFICE_REQUIRED = (
    "share/paleo/licenses/office-editor/NOTICE.txt",
    "share/paleo/licenses/office-editor/ONLYOFFICE-AGPL-3.0.txt",
    "share/paleo/licenses/office-editor/ONLYOFFICE-NOTICE.txt",
    "share/paleo/licenses/office-editor/ONLYOFFICE-FONT-LICENSES.md",
    "share/paleo/licenses/office-editor/CC-BY-SA-4.0.txt",
    "share/paleo/licenses/office-editor/sheetjs-Apache-2.0.txt",
    "share/paleo/licenses/office-editor/sheetjs-ATTRIBUTION.txt",
    "share/paleo/licenses/office-fonts/index.json",
    "share/paleo/licenses/office-webjs/index.json",
)

FREEXL_NOTICE_FILES = (
    "share/paleo/licenses/freexl/NOTICE.txt",
    "share/paleo/licenses/freexl/LGPL-2.1.txt",
    "share/paleo/licenses/freexl/spreadsheet_compat.patch",
)

ONNX_REQUIRED = (
    "share/paleo/licenses/onnxruntime/LICENSE",
    "share/paleo/licenses/onnxruntime/ThirdPartyNotices.txt",
)

BLOCKED_PATHS = {
    "share/paleo/mamcl": "MAMCL 归档内无许可文本，且 Python 依赖含有专有/未核验组件",
    "share/paleo-external/mamcl": "MAMCL Python 运行时含有未核验及专有 NVIDIA/CUDA 组件",
    "office-editor": "Ranuts 文档编辑器载荷仅内部使用（#967 blocked-owner-decision），不得正式外发",
    "libexec/office-editor": "Ranuts 文档编辑器载荷仅内部使用（#967 blocked-owner-decision），不得正式外发",
}

PROGRAM_FILES = (
    "paleo.exe", "paleo_selfcheck.exe", "paleo_data_snapshot_worker.exe",
    "bin/paleo.exe", "bin/paleo_selfcheck.exe", "bin/paleo_data_snapshot_worker.exe",
    "bin/paleo", "bin/paleo_selfcheck", "bin/paleo_data_snapshot_worker",
)

COMPILED_UNLICENSED = (
    ("SBM", "vendor/sbm 无上游许可文本；静态编入 paleo 后必然随二进制外流"),
    ("Data_service", "vendor/Data_service 子模块 6913167 无 LICENSE/copyright 许可授权；静态编入 paleo"),
)


class ReleaseLicenseError(ValueError):
    pass


def payload_base(package: Path) -> Path:
    """Return the payload root for direct portable trees and AppDir-style trees."""
    usr = package / "usr"
    if (usr / "share/paleo").exists() or (usr / "bin/paleo").exists():
        return usr
    return package


def has_program(base: Path) -> bool:
    return any((base / name).exists() for name in PROGRAM_FILES)


def missing_exact(base: Path, paths) -> list[str]:
    return [path for path in paths if not (base / path).is_file() or not (base / path).stat().st_size]


def load_license_json(path: Path) -> dict:
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, UnicodeDecodeError, json.JSONDecodeError) as error:
        raise ReleaseLicenseError(f"许可证据索引不是有效 JSON：{path}（{error}）") from error
    if not isinstance(data, dict):
        raise ReleaseLicenseError(f"许可证据索引顶层必须是 object：{path}")
    return data


def safe_corpus_path(root: Path, relative: str) -> Path | None:
    """Resolve a POSIX corpus reference without allowing escape from root."""
    posix = PurePosixPath(relative)
    if not relative or posix.is_absolute() or ".." in posix.parts:
        return None
    return root.joinpath(*posix.parts)


def corpus_reference_problem(root: Path, relative, expected_sha256=None,
                             *, strip_one_final_newline=False) -> str | None:
    if not isinstance(relative, str):
        return f"{root.name}: evidence path is not a string"
    path = safe_corpus_path(root, relative)
    if path is None:
        return f"{root.name}/{relative}: unsafe evidence path"
    if not path.is_file() or not path.stat().st_size:
        return f"{root.name}/{relative}: missing evidence text"
    if expected_sha256:
        data = path.read_bytes()
        if strip_one_final_newline and data.endswith(b"\n"):
            data = data[:-1]
        actual = hashlib.sha256(data).hexdigest()
        if actual != expected_sha256:
            return f"{root.name}/{relative}: sha256 {actual} != {expected_sha256}"
    return None


def validate_office_font_corpus(base: Path) -> list[str]:
    root = base / "share/paleo/licenses/office-fonts"
    index = load_license_json(root / "index.json")
    problems = []
    fonts = index.get("fonts")
    ran_fonts = index.get("ranFonts", [])
    if not isinstance(fonts, list) or not isinstance(ran_fonts, list):
        return ["office-fonts/index.json: fonts/ranFonts must be arrays"]

    # Catalog text files are named for the extracted evidence string before the
    # generator adds its final newline.  ranFonts entries instead preserve exact
    # upstream license-file bytes and therefore use the raw file hash.
    for row in fonts:
        refs = row.get("licenseTextFiles", []) if isinstance(row, dict) else []
        if not isinstance(refs, list):
            problems.append("office-fonts/index.json: licenseTextFiles must be an array")
            continue
        for relative in refs:
            target = PurePosixPath(relative).name.removesuffix(".txt") if isinstance(relative, str) else None
            problem = corpus_reference_problem(
                root, relative, target, strip_one_final_newline=True)
            if problem:
                problems.append(problem)
    for row in ran_fonts:
        refs = row.get("licenseTextFiles", []) if isinstance(row, dict) else []
        if not isinstance(refs, list):
            problems.append("office-fonts/index.json: ranFonts licenseTextFiles must be an array")
            continue
        for relative in refs:
            target = PurePosixPath(relative).name.removesuffix(".txt") if isinstance(relative, str) else None
            problem = corpus_reference_problem(root, relative, target)
            if problem:
                problems.append(problem)
            elif row.get("licenseFileSha256") and row["licenseFileSha256"] != target:
                problems.append(f"office-fonts/{relative}: licenseFileSha256 does not match evidence name")
    return problems


def validate_office_webjs_corpus(base: Path) -> list[str]:
    root = base / "share/paleo/licenses/office-webjs"
    index = load_license_json(root / "index.json")
    packages = index.get("packages")
    if not isinstance(packages, list):
        return ["office-webjs/index.json: packages must be an array"]
    problems = []
    for package in packages:
        instances = package.get("instances", []) if isinstance(package, dict) else []
        if not isinstance(instances, list):
            problems.append(f"office-webjs {package.get('name', '?')}: instances must be an array")
            continue
        for instance in instances:
            files = instance.get("files", []) if isinstance(instance, dict) else []
            if not isinstance(files, list):
                problems.append(f"office-webjs {package.get('name', '?')}: files must be an array")
                continue
            for evidence in files:
                if not isinstance(evidence, dict):
                    problems.append("office-webjs evidence row is not an object")
                    continue
                problem = corpus_reference_problem(
                    root, evidence.get("text"), evidence.get("sha256"))
                if problem:
                    problems.append(problem)
    return problems


def validate_osgeo4w_corpus(base: Path) -> list[str]:
    root = base / "share/paleo/licenses/osgeo4w"
    index = load_license_json(root / "index.json")
    packages = index.get("packages")
    if not isinstance(packages, dict):
        return ["osgeo4w/index.json: packages must be an object"]
    problems = []
    for name, package in packages.items():
        texts = package.get("licenseTexts", []) if isinstance(package, dict) else []
        if not isinstance(texts, list):
            problems.append(f"osgeo4w {name}: licenseTexts must be an array")
            continue
        for evidence in texts:
            if not isinstance(evidence, dict):
                problems.append(f"osgeo4w {name}: license text row is not an object")
                continue
            problem = corpus_reference_problem(
                root, evidence.get("path"), evidence.get("sha256"))
            if problem:
                problems.append(problem)
    return problems


def validate_appimage_runtime_corpus(base: Path) -> list[str]:
    root = base / "share/paleo/licenses/appimage-runtime"
    index = load_license_json(root / "index.json")
    license_row = index.get("license")
    if not isinstance(license_row, dict):
        return ["appimage-runtime/index.json: license must be an object"]
    problem = corpus_reference_problem(
        root, license_row.get("path"), license_row.get("sha256"))
    return [problem] if problem else []


def validate_evidence_corpora(base: Path, *, office_required: bool, windows_payload: bool,
                              appimage: bool) -> None:
    problems = []
    office_index = base / "share/paleo/licenses/office-fonts/index.json"
    webjs_index = base / "share/paleo/licenses/office-webjs/index.json"
    osgeo_index = base / "share/paleo/licenses/osgeo4w/index.json"
    appimage_index = base / "share/paleo/licenses/appimage-runtime/index.json"
    if office_required or office_index.is_file():
        problems.extend(validate_office_font_corpus(base))
    if office_required or webjs_index.is_file():
        problems.extend(validate_office_webjs_corpus(base))
    if windows_payload or osgeo_index.is_file():
        problems.extend(validate_osgeo4w_corpus(base))
    if appimage or appimage_index.is_file():
        problems.extend(validate_appimage_runtime_corpus(base))
    if problems:
        preview = "\n  ".join(problems[:20])
        extra = f"\n  ... 另有 {len(problems) - 20} 项" if len(problems) > 20 else ""
        raise ReleaseLicenseError(
            "许可证据索引引用的文件缺失或哈希不匹配：\n  " + preview + extra)


def any_file(base: Path, pattern: str) -> bool:
    return any(path.is_file() for path in base.glob(pattern))


def conditional_missing(base: Path, *, appimage=False) -> list[str]:
    missing = []
    program = has_program(base)
    if program:
        missing.extend(missing_exact(base, VENDORED_REQUIRED))
    if program or (base / "office-editor").exists() or (base / "libexec/office-editor").exists():
        missing.extend(missing_exact(base, OFFICE_REQUIRED))

    freexl_present = ((base / "paleo_freexl.dll").exists()
                      or (base / "bin/paleo_freexl.dll").exists()
                      or (base / "bin/libpaleo_freexl.so").exists())
    if freexl_present:
        missing.extend(missing_exact(base, FREEXL_NOTICE_FILES))
        if not ((base / "share/paleo/licenses/freexl/COPYING").is_file()
                or (base / "share/paleo/licenses/freexl/freexl-2.0.0/COPYING").is_file()):
            missing.append("share/paleo/licenses/freexl/COPYING")

    onnx_present = (any_file(base, "onnxruntime*.dll")
                    or any_file(base, "bin/onnxruntime*.dll")
                    or any_file(base, "plugins/*paleo_plugin_onnx.*")
                    or any_file(base, "lib/libonnxruntime*.so*")
                    or any_file(base, "lib64/libonnxruntime*.so*"))
    if onnx_present:
        missing.extend(missing_exact(base, ONNX_REQUIRED))

    pi_generations = base / "libexec/pi-agent/generations"
    if pi_generations.is_dir():
        for node in sorted(pi_generations.glob("*/bin/node*")):
            generation = node.parent.parent
            for relative in (
                "licenses/node/LICENSE.txt",
                "licenses/pi/LICENSE.txt",
                "licenses/third-party/esbuild.LICENSE.md",
                "licenses/third-party/THIRD_PARTY_NOTICES/typebox-LICENSE",
            ):
                if not (generation / relative).is_file():
                    missing.append((generation / relative).relative_to(base).as_posix())

    windows_payload = any_file(base, "*.exe") or any_file(base, "bin/*.exe") or any_file(base, "Qt6Core*.dll")
    if windows_payload:
        missing.extend(missing_exact(base, (
            "share/paleo/licenses/osgeo4w/index.json",
            "share/paleo/licenses/osgeo4w-runtime-map.json",
        )))
        if not any_file(base, "share/paleo/licenses/qt/sbom/qtbase-*.spdx.json"):
            missing.append("share/paleo/licenses/qt/sbom/qtbase-*.spdx.json")
        if not ((base / "share/paleo/licenses/qgis/LICENSE").is_file()
                or (base / "share/paleo/licenses/qgis/COPYING").is_file()):
            missing.append("share/paleo/licenses/qgis/LICENSE")

    if appimage:
        missing.extend(missing_exact(base, (
            "share/paleo/licenses/appimage-runtime/LICENSE",
            "share/paleo/licenses/appimage-runtime/index.json",
        )))

    linux_payload = (base / "bin/paleo").exists()
    if linux_payload:
        deb_copyrights = list((base / "share/paleo/licenses/deb").glob("*/copyright"))
        source_qgis = list((base / "share/paleo/licenses/source-build/qgis").glob("*"))
        if not deb_copyrights and not source_qgis:
            missing.append("share/paleo/licenses/deb/*/copyright")
        qgis_deb = any("qgis" in path.parent.name for path in deb_copyrights)
        if not qgis_deb and not source_qgis:
            missing.append("share/paleo/licenses/deb/qgis*/copyright or source-build/qgis")
        if (base / "share/certs/ca-bundle.pem").exists() and not (
                base / "share/paleo/licenses/ca-certificates/copyright").is_file():
            missing.append("share/paleo/licenses/ca-certificates/copyright")
    return sorted(dict.fromkeys(missing))


def check_release_licenses(package, allow_unlicensed=False):
    package = Path(package)
    base = payload_base(package)
    appimage = (package / "AppRun").is_file()
    missing = (missing_exact(base, PROJECT_REQUIRED)
               + conditional_missing(base, appimage=appimage))
    if missing:
        raise ReleaseLicenseError(
            "正式包缺少许可/归属文件：\n  " + "\n  ".join(sorted(dict.fromkeys(missing))))

    # Project and detailed corpus indexes are release inputs, not decorative JSON.
    # Parse them and validate every frozen evidence reference they carry; this is
    # what makes a partially copied office-webjs/osgeo4w/office-fonts tree fail.
    load_license_json(base / "share/paleo/licenses/components.json")
    program = has_program(base)
    office_required = (program or (base / "office-editor").exists()
                       or (base / "libexec/office-editor").exists())
    windows_payload = any_file(base, "*.exe") or any_file(base, "bin/*.exe") or any_file(base, "Qt6Core*.dll")
    validate_evidence_corpora(
        base,
        office_required=office_required,
        windows_payload=windows_payload,
        appimage=appimage,
    )

    blocked = [(path, reason) for path, reason in BLOCKED_PATHS.items()
               if (base / path).exists()]
    if has_program(base):
        blocked.extend((name, reason) for name, reason in COMPILED_UNLICENSED)
    if blocked and not allow_unlicensed:
        details = "\n  ".join(f"{path}：{reason}" for path, reason in blocked)
        raise ReleaseLicenseError(
            "正式包包含许可未闭环组件，已拒绝外发：\n  " + details +
            "\n内部构建可显式设置 PALEO_ALLOW_UNLICENSED=1；正式发布前必须取得授权、替换组件，"
            "或由责任人明确记录可外发口径。")
    if blocked:
        print("WARNING: 已豁免许可未闭环组件（仅限内部构建，不得正式外发）")
    print(f"release-licenses：许可文件齐备；阻断组件 {len(blocked)} 个"
          + ("（已豁免）" if blocked and allow_unlicensed else ""))
    return 0


def write_fixture(root: Path, relative: str):
    target = root / relative
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_text("fixture", encoding="utf-8")


def write_json_fixture(root: Path, relative: str, data):
    target = root / relative
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_text(json.dumps(data), encoding="utf-8")


def write_corpus_fixtures(base: Path):
    """Write minimal schema-valid corpus indexes plus matching evidence files."""
    write_json_fixture(base, "share/paleo/licenses/components.json", {})

    font_payload = b"font evidence fixture"
    font_name = hashlib.sha256(font_payload).hexdigest()
    font_root = base / "share/paleo/licenses/office-fonts"
    (font_root / "texts").mkdir(parents=True, exist_ok=True)
    (font_root / f"texts/{font_name}.txt").write_bytes(font_payload + b"\n")
    write_json_fixture(font_root, "index.json", {
        "fonts": [{"licenseTextFiles": [f"texts/{font_name}.txt"]}],
        "ranFonts": [],
    })

    webjs_payload = b"webjs evidence fixture"
    webjs_name = hashlib.sha256(webjs_payload).hexdigest()
    webjs_root = base / "share/paleo/licenses/office-webjs"
    (webjs_root / "texts").mkdir(parents=True, exist_ok=True)
    (webjs_root / f"texts/{webjs_name}.txt").write_bytes(webjs_payload)
    write_json_fixture(webjs_root, "index.json", {
        "packages": [{
            "name": "fixture",
            "instances": [{
                "files": [{
                    "text": f"texts/{webjs_name}.txt",
                    "sha256": webjs_name,
                }],
            }],
        }],
    })
    return {
        "office-font": font_root / f"texts/{font_name}.txt",
        "office-webjs": webjs_root / f"texts/{webjs_name}.txt",
    }


def selftest():
    import tempfile
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        for path in PROJECT_REQUIRED:
            write_fixture(root, path)
        write_corpus_fixtures(root)
        check_release_licenses(root)

        # A MAMCL payload is blocked even when root project notices are present.
        (root / "share/paleo/mamcl").mkdir(parents=True)
        try:
            check_release_licenses(root)
        except ReleaseLicenseError as error:
            assert "MAMCL" in str(error), error
        else:
            raise AssertionError("MAMCL 必须阻断正式打包")
        check_release_licenses(root, allow_unlicensed=True)

        # Compiled-in unresolved components are blocked independently of MAMCL.
        (root / "share/paleo/mamcl").rmdir()
        write_fixture(root, "bin/paleo")
        try:
            check_release_licenses(root, allow_unlicensed=True)
        except ReleaseLicenseError as error:
            assert "segyio" in str(error), error
        else:
            raise AssertionError("缺少静态 vendored 许可文本必须阻断，即使豁免未授权组件")
        for path in VENDORED_REQUIRED + OFFICE_REQUIRED:
            write_fixture(root, path)
        corpus_files = write_corpus_fixtures(root)
        write_fixture(root, "share/paleo/licenses/deb/qgis/copyright")
        try:
            check_release_licenses(root)
        except ReleaseLicenseError as error:
            assert "SBM" in str(error) and "Data_service" in str(error), error
        else:
            raise AssertionError("SBM/Data_service 未闭环必须阻断正式打包")
        check_release_licenses(root, allow_unlicensed=True)

        corpus_files["office-webjs"].unlink()
        try:
            check_release_licenses(root, allow_unlicensed=True)
        except ReleaseLicenseError as error:
            assert "office-webjs" in str(error), error
        else:
            raise AssertionError("office-webjs 索引引用的许可文本缺失必须阻断")

        (root / PROJECT_REQUIRED[0]).unlink()
        try:
            check_release_licenses(root, allow_unlicensed=True)
        except ReleaseLicenseError as error:
            assert "LICENSE" in str(error), error
        else:
            raise AssertionError("缺少项目 LICENSE 必须阻断")

    # Ranuts office-editor payload is internal-only (#967 owner decision).
    for payload_rel in ("office-editor", "libexec/office-editor", "usr/libexec/office-editor"):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            base = root / "usr" if payload_rel.startswith("usr/") else root
            for path in PROJECT_REQUIRED + OFFICE_REQUIRED:
                write_fixture(base, path)
            write_corpus_fixtures(base)
            (root / payload_rel).mkdir(parents=True)
            try:
                check_release_licenses(root)
            except ReleaseLicenseError as error:
                assert "Ranuts" in str(error), error
            else:
                raise AssertionError(f"{payload_rel} 载荷必须阻断正式外发包")
            check_release_licenses(root, allow_unlicensed=True)
            (base / "share/paleo/licenses/office-editor/NOTICE.txt").unlink()
            try:
                check_release_licenses(root, allow_unlicensed=True)
            except ReleaseLicenseError as error:
                assert "许可" in str(error), error
            else:
                raise AssertionError("内部豁免不得豁免缺失的许可文件")

    # AppDir-style trees use usr/ as their payload base.
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        for path in PROJECT_REQUIRED:
            write_fixture(root, "usr/" + path)
        write_corpus_fixtures(root / "usr")
        check_release_licenses(root)
        write_fixture(root, "usr/bin/paleo")
        for path in VENDORED_REQUIRED + OFFICE_REQUIRED:
            write_fixture(root, "usr/" + path)
        write_corpus_fixtures(root / "usr")
        write_fixture(root, "usr/share/paleo/licenses/deb/qgis/copyright")
        try:
            check_release_licenses(root)
        except ReleaseLicenseError as error:
            assert "SBM" in str(error), error
        else:
            raise AssertionError("AppDir paleo 二进制必须触发静态组件闸门")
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
