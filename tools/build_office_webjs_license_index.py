"""Freeze license evidence for ranuts/document's production JavaScript dependency closure.

The generated inventory is intentionally a conservative superset of the exact tree-shaken
browser payload: pnpm reports the production dependency closure for the pinned upstream
workspace, while Vite may omit some of those packages from individual chunks.  Extra
notices are harmless; missing notices are not.  Machine-specific package paths are not
copied into the generated index.
"""
import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_OUTPUT = ROOT / "vendor/licenses/office-webjs"
SCHEMA = "paleo-office-webjs-license-index/v1"
GENERATOR = "tools/build_office_webjs_license_index.py"

LICENSE_NAME = re.compile(r"^(licen[cs]e|copying|copyright|unlicense)([-_.].*)?$", re.IGNORECASE)
NOTICE_NAME = re.compile(
    r"^(notice|attribution|third[-_ ]party[-_ ]notices?)([-_.].*)?$",
    re.IGNORECASE,
)

# pnpm 10 leaves the license field unknown for khroma 2.1.0 even though the package
# root contains a literal MIT license file.  Keep the correction explicit instead of
# silently editing the upstream metadata snapshot.
LICENSE_OVERRIDES = {
    ("khroma", "2.1.0"): (
        "MIT",
        "pnpm metadata reported Unknown; package-root license file is the MIT text",
    )
}

# Some npm artifacts omit the license file even though package metadata and the
# upstream repository are unambiguous.  The frozen supplement is copied into the
# hash-addressed corpus and explicitly marked; it is not misrepresented as an
# npm-artifact file.
UPSTREAM_SUPPLEMENTS = {
    ("@lit-labs/ssr-dom-shim", "1.6.0"): (
        ROOT / "vendor/licenses/embedded/webjs-upstream/lit-BSD-3-Clause.txt",
        "npm artifact omits the license file; supplement frozen from lit/lit upstream LICENSE",
    ),
    ("standardwebhooks", "1.0.0"): (
        ROOT / "vendor/licenses/embedded/webjs-upstream/standardwebhooks-MIT.txt",
        "npm artifact omits the license file; supplement frozen from standard-webhooks libraries/javascript/LICENSE",
    ),
}


def sha256(path):
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def load_pnpm_license_json(upstream, licenses_json):
    if licenses_json:
        return json.loads(licenses_json.read_text(encoding="utf-8"))
    pnpm = shutil.which("pnpm")
    if not pnpm:
        raise ValueError("pnpm is required to collect the production license closure")
    command = [pnpm, "licenses", "list", "--prod", "--json"]
    # Git Bash/corepack commonly installs pnpm as a .CMD shim on Windows.  A
    # batch shim is not a CreateProcess image, so route only that case through
    # the platform shell while keeping normal Unix exec semantics unchanged.
    needs_cmd_shell = os.name == "nt" and pnpm.lower().endswith((".cmd", ".bat"))
    try:
        result = subprocess.run(
            command,
            cwd=upstream,
            check=True,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            encoding="utf-8",
            shell=needs_cmd_shell,
        )
    except (OSError, subprocess.CalledProcessError) as error:
        raise ValueError(f"failed to run {' '.join(command)} in {upstream}: {error}") from error
    return json.loads(result.stdout)


def evidence_kind(name, nested=False):
    if LICENSE_NAME.match(name) or NOTICE_NAME.match(name):
        return "license" if LICENSE_NAME.match(name) else "notice"
    # Some npm artifacts keep mandatory bundled-dependency notices below dist/
    # rather than at package root (for example dashjs *.LICENSE.txt files).
    if nested and re.search(r"licen[cs]e", name, re.IGNORECASE):
        return "license"
    if nested and re.search(r"notice|attribution", name, re.IGNORECASE):
        return "notice"
    return ""


def evidence_candidates(package_dir):
    """Return root license files plus curated nested distribution notices.

    A recursive free-for-all would pick up API helpers named ``licenses.js`` or
    license-maintenance scripts.  Nested evidence is limited to distribution,
    font, and explicitly licensed embedded-source locations where bundlers put
    notices that must survive downstream minification.
    """
    for child in sorted(package_dir.iterdir(), key=lambda item: item.name.casefold()):
        if child.is_file() and evidence_kind(child.name):
            yield child, child.name
    for pattern in (
        "dist/**/*LICENSE*",
        "dist/**/*licen[cs]e*",
        "dist/**/*NOTICE*",
        "dist/**/*notice*",
        "dist/**/*THIRD_PARTY*",
        "src/internal/qs/LICENSE*",
        "src/license_header",
    ):
        for child in sorted(package_dir.glob(pattern), key=lambda item: item.as_posix().casefold()):
            if child.is_file() and evidence_kind(child.name, nested=True):
                yield child, child.relative_to(package_dir).as_posix()


def pnpm_store_key(path):
    parts = path.parts
    try:
        index = parts.index(".pnpm")
    except ValueError:
        return ""
    if index + 1 < len(parts):
        return parts[index + 1]
    return ""


def copy_text(path, texts_dir):
    digest = sha256(path)
    relative = f"texts/{digest}.txt"
    target = texts_dir / f"{digest}.txt"
    if not target.exists():
        shutil.copyfile(path, target)
    return digest, relative, path.stat().st_size


def package_instances(grouped):
    flattened = {}
    for metadata_license, packages in sorted(grouped.items()):
        for package in packages:
            name = package["name"]
            versions = package.get("versions", [])
            paths = package.get("paths", [])
            if len(versions) != len(paths):
                raise ValueError(f"pnpm license entry has mismatched versions/paths for {name}")
            entry = flattened.setdefault(
                name,
                {
                    "name": name,
                    "author": package.get("author", ""),
                    "homepage": package.get("homepage", ""),
                    "description": package.get("description", ""),
                    "instances": [],
                },
            )
            for version, package_path in zip(versions, paths):
                entry["instances"].append(
                    {
                        "version": version,
                        "metadataLicense": package.get("license", metadata_license),
                        "path": Path(package_path),
                    }
                )
    return [flattened[name] for name in sorted(flattened, key=str.casefold)]


def build_index(upstream, grouped, output):
    packages = []
    missing_package_root_license_files = []
    unresolved_license_files = []
    upstream_supplements = []
    license_counts = Counter()
    file_count = 0
    texts_dir = output / "texts"
    texts_dir.mkdir(parents=True, exist_ok=True)

    for package in package_instances(grouped):
        out_package = {
            "name": package["name"],
            "author": package.get("author", ""),
            "homepage": package.get("homepage", ""),
            "description": package.get("description", ""),
            "instances": [],
        }
        for instance in package["instances"]:
            path = instance["path"]
            version = instance["version"]
            license_expression = instance["metadataLicense"]
            override = LICENSE_OVERRIDES.get((package["name"], version))
            override_note = ""
            if override:
                license_expression, override_note = override
            license_counts[license_expression] += 1

            out_instance = {
                "version": version,
                "license": license_expression,
                "metadataLicense": instance["metadataLicense"],
                "pnpmStoreKey": pnpm_store_key(path),
                "packageJsonSha256": "",
                "files": [],
            }
            if override_note:
                out_instance["licenseOverrideNote"] = override_note
            if not path.is_dir():
                out_instance["error"] = "package path missing when inventory was generated"
                missing_package_root_license_files.append(f"{package['name']}@{version}: package path missing")
                unresolved_license_files.append(f"{package['name']}@{version}: package path missing")
            else:
                package_json = path / "package.json"
                if package_json.is_file():
                    out_instance["packageJsonSha256"] = sha256(package_json)
                seen_sources = set()
                for child, source_name in evidence_candidates(path):
                    if source_name in seen_sources:
                        continue
                    seen_sources.add(source_name)
                    kind = evidence_kind(child.name, nested="/" in source_name)
                    digest, relative, size = copy_text(child, texts_dir)
                    out_instance["files"].append(
                        {
                            "kind": kind,
                            "sourceName": source_name,
                            "text": relative,
                            "sha256": digest,
                            "bytes": size,
                        }
                    )
                    file_count += 1
                if not any(item["kind"] == "license" for item in out_instance["files"]):
                    missing_package_root_license_files.append(f"{package['name']}@{version}")
                    supplement = UPSTREAM_SUPPLEMENTS.get((package["name"], version))
                    if supplement and supplement[0].is_file():
                        supplement_path, supplement_note = supplement
                        digest, relative, size = copy_text(supplement_path, texts_dir)
                        out_instance["files"].append(
                            {
                                "kind": "license",
                                "sourceName": supplement_path.relative_to(ROOT).as_posix(),
                                "text": relative,
                                "sha256": digest,
                                "bytes": size,
                                "provenance": "upstream-supplement",
                                "note": supplement_note,
                            }
                        )
                        file_count += 1
                        upstream_supplements.append(f"{package['name']}@{version}")
                if not any(item["kind"] == "license" for item in out_instance["files"]):
                    unresolved_license_files.append(f"{package['name']}@{version}")
            out_package["instances"].append(out_instance)
        packages.append(out_package)

    lockfile = upstream / "pnpm-lock.yaml"
    package_json = upstream / "package.json"
    index = {
        "schema": SCHEMA,
        "generator": GENERATOR,
        "upstream": {
            "repository": "https://github.com/ranuts/document",
            "commit": "82cb9f68617383c1b3a00865a5880069cbdf2d92",
            "version": "v0.0.6",
            "licenseSnapshotCommand": "pnpm licenses list --prod --json",
            "pnpmLockSha256": sha256(lockfile) if lockfile.is_file() else "",
            "packageJsonSha256": sha256(package_json) if package_json.is_file() else "",
        },
        "scope": {
            "relationship": "conservative production-dependency superset",
            "explanation": (
                "pnpm reports production dependencies for the pinned upstream workspace. "
                "Vite tree-shaking can omit some packages from the shipped chunks, so this "
                "closure is intentionally over-inclusive. Workspace-local ranuts packages "
                "are covered by the ranuts/document AGPL license rather than listed as npm "
                "dependencies; OnlyOffice runtime assets, fonts, Monaco and SheetJS are "
                "separate rows in vendor/licenses/components.json."
            ),
            "notClearance": (
                "This inventory freezes license metadata and text evidence. It does not by "
                "itself prove that every nested third-party notice inside every package is "
                "complete, nor does it replace AGPL/LGPL corresponding-source obligations."
            ),
        },
        "summary": {
            "packageNames": len(packages),
            "packageInstances": sum(len(item["instances"]) for item in packages),
            "evidenceFileReferences": file_count,
            "uniqueTextFiles": len(list(texts_dir.glob("*.txt"))),
            "licenseInstanceCounts": dict(sorted(license_counts.items())),
            "instancesMissingPackageRootLicenseFile": missing_package_root_license_files,
            "instancesUsingUpstreamLicenseSupplement": upstream_supplements,
            "instancesUnresolvedLicenseFile": unresolved_license_files,
        },
        "packages": packages,
    }
    return index


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("upstream", type=Path, help="pinned ranuts/document source checkout")
    parser.add_argument("--output", type=Path, default=DEFAULT_OUTPUT)
    parser.add_argument(
        "--licenses-json",
        type=Path,
        help="reuse a previously captured pnpm licenses list --prod --json file",
    )
    args = parser.parse_args()

    upstream = args.upstream.resolve()
    if not (upstream / "pnpm-lock.yaml").is_file():
        raise ValueError(f"{upstream} is not a ranuts/document source checkout")
    output = args.output
    if (output / "texts").exists():
        shutil.rmtree(output / "texts")
    output.mkdir(parents=True, exist_ok=True)
    grouped = load_pnpm_license_json(upstream, args.licenses_json)
    index = build_index(upstream, grouped, output)
    target = output / "index.json"
    target.write_text(
        json.dumps(index, ensure_ascii=False, indent=2) + "\n",
        encoding="utf-8",
        newline="\n",
    )
    summary = index["summary"]
    print(
        "office-webjs inventory: "
        f"{summary['packageNames']} package names, "
        f"{summary['packageInstances']} instances, "
        f"{summary['uniqueTextFiles']} unique evidence texts, "
        f"{len(summary['instancesUnresolvedLicenseFile'])} unresolved instances after upstream supplements"
    )


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, json.JSONDecodeError) as error:
        sys.exit(f"office-webjs license inventory failed: {error}")
