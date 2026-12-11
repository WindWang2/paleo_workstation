#!/usr/bin/env python3
"""Prepare and verify a repository-pinned local OSGeo4W installation source.

The top-level OSGeo4W ``osgeo4w-setup.exe`` URL is mutable upstream.  The
installer bytes used here therefore come from the locked ``setup`` package
archive (``bin/osgeo4w-setup.exe`` inside that tar), whose size and SHA-256
are pinned like every other package archive.
"""

import argparse
import hashlib
import http.client
import json
import re
import shutil
import sys
import tarfile
import tempfile
import time
import urllib.error
import urllib.request
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from pin_osgeo4w import installed_db_map, parse_setup_ini, resolve_closure

REPO = Path(__file__).resolve().parents[1]
LOCK = REPO / "vendor/osgeo4w-offline.lock.json"
PIN = REPO / "vendor/manifest.json"
SHA256 = re.compile(r"[a-f0-9]{64}\Z")
ARCHIVE = re.compile(r"x86_64/release/(?:[A-Za-z0-9_.+-]+/)+[A-Za-z0-9_.+-]+\.tar\.(?:bz2|xz|gz|zst)\Z")
SETUP = "osgeo4w-setup.exe"
INDEX = "x86_64/setup.ini"
CONTENT = "archives"
INSTALLER_MEMBER = "bin/osgeo4w-setup.exe"
INSTALLER_SOURCE = "setup-package:" + INSTALLER_MEMBER


def digest(path, algorithm="sha256"):
    result = hashlib.new(algorithm)
    with path.open("rb") as source:
        while chunk := source.read(1024 * 1024):
            result.update(chunk)
    return result.hexdigest()


def validate_file(path, row):
    if not path.is_file():
        raise ValueError(f"missing offline archive: {path} (pinned {row['path']})")
    actual_size = path.stat().st_size
    actual_sha256 = digest(path)
    if actual_size != row["size"] or actual_sha256 != row["sha256"]:
        raise ValueError(
            f"size or SHA-256 mismatch: {path} (pinned {row['path']}; "
            f"expected size {row['size']}, actual {actual_size}; "
            f"expected sha256 {row['sha256']}, actual {actual_sha256})")
    return None


def entry(relative, path):
    return {"path": relative, "size": path.stat().st_size, "sha256": digest(path)}


def manifest():
    return json.loads(PIN.read_text(encoding="utf-8"))["deps"]["osgeo4w"]


def archive_path(path):
    if not ARCHIVE.fullmatch(path) or any(x in (".", "..") for x in path.split("/")):
        raise ValueError(f"invalid OSGeo4W archive path: {path!r}")
    return path


def locked_index(text, pin):
    parsed = parse_setup_ini(text)
    closure = resolve_closure(parsed, pin["packages"])
    if closure != pin["closure"] or {name: closure[name] for name in pin["packages"]} != pin["packages"]:
        raise ValueError("OSGeo4W index versions do not match vendor/manifest.json")
    selected = []
    for name, version in sorted(closure.items()):
        fields = parsed[name]["install"].split()
        if len(fields) != 3 or not re.fullmatch(r"[0-9a-f]{32,128}", fields[2]):
            raise ValueError(f"invalid OSGeo4W install record: {name}")
        path, size, upstream_digest = fields
        selected.append((name, version, archive_path(path), int(size), upstream_digest))
    return selected


def extract_installer(package, destination):
    """Extract the pinned setup executable without trusting tar member paths."""
    destination.parent.mkdir(parents=True, exist_ok=True)
    try:
        with tarfile.open(package, "r:*") as archive:
            member = None
            for candidate in archive.getmembers():
                if candidate.name.removeprefix("./") == INSTALLER_MEMBER:
                    member = candidate
                    break
            if member is None or not member.isfile():
                raise ValueError(f"OSGeo4W setup package has no regular {INSTALLER_MEMBER}: {package}")
            source = archive.extractfile(member)
            if source is None:
                raise ValueError(f"OSGeo4W setup package member is unreadable: {INSTALLER_MEMBER}")
            with tempfile.TemporaryDirectory(prefix=".osgeo4w-setup-", dir=destination.parent) as tmp:
                scratch = Path(tmp) / SETUP
                with source, scratch.open("xb") as output:
                    shutil.copyfileobj(source, output)
                scratch.replace(destination)
    except tarfile.TarError as error:
        raise ValueError(f"invalid OSGeo4W setup package {package}: {error}") from error


def build_lock(cache, filtered_index, pin):
    """Maintainer-only generation using a reviewed OSGeo4W index and cache."""
    original = (cache / INDEX).read_text(encoding="utf-8")
    selected = locked_index(original, pin)
    setup_record = next((row for row in selected if row[0] == "setup"), None)
    if setup_record is None:
        raise ValueError("OSGeo4W closure lacks the setup package required as the installer source")
    blocks = re.split(r"(?m)(?=^@ )", original)
    selected_names = set(pin["closure"])
    filtered = blocks[0] + "".join(re.split(r"(?m)^\[", block, maxsplit=1)[0].rstrip() + "\n\n"
                                   for block in blocks[1:]
                                   if block.splitlines()[0][2:] in selected_names)
    filtered = filtered.rstrip() + "\n"
    if locked_index(filtered, pin) != selected:
        raise ValueError("filtered OSGeo4W index changed the locked closure")

    # The top-level setup.exe download is a moving upstream file.  Pin the
    # byte-identical executable shipped inside the locked setup package instead.
    setup_archive = cache / setup_record[2]
    with tempfile.TemporaryDirectory(prefix="paleo-osgeo4w-generate-") as directory:
        embedded = Path(directory) / SETUP
        extract_installer(setup_archive, embedded)
        installer_entry = entry(SETUP, embedded)

    with filtered_index.open("x", encoding="utf-8", newline="\n") as target:
        target.write(filtered)
    result = {"schema": 1, "site": pin["site"], "setup": installer_entry,
              "index": entry(INDEX, filtered_index), "packages": {}}
    if result["setup"]["sha256"] != pin["installer_sha256"]:
        raise ValueError(
            "setup package embedded installer SHA-256 differs from vendor/manifest.json "
            f"(embedded {result['setup']['sha256']}, manifest {pin['installer_sha256']})")
    for name, version, path, size, upstream_digest in selected:
        file = cache / path
        legacy = {32: "md5", 64: "sha256", 128: "sha512"}.get(len(upstream_digest))
        if not legacy or file.stat().st_size != size or digest(file, legacy) != upstream_digest:
            raise ValueError(f"cache does not match upstream setup index: {path}")
        result["packages"][name] = dict(entry(path, file), version=version)
    return result


def verify_lock(lock, pin, index):
    if lock["schema"] != 1 or lock["site"] != pin["site"] or not lock["site"].startswith("https://"):
        raise ValueError("wrong OSGeo4W lock schema or site")
    if pin.get("installer_source") != INSTALLER_SOURCE:
        raise ValueError(f"manifest installer_source must be {INSTALLER_SOURCE}")
    if "setup" not in pin["packages"]:
        raise ValueError("manifest must declare setup as a direct OSGeo4W package "
                         "because it is the pinned installer source")
    mirrors = pin.get("mirrors", [])
    if (not isinstance(mirrors, list) or not mirrors or len(set(mirrors)) != len(mirrors)
            or any(not isinstance(mirror, str) or not mirror.startswith("https://")
                   for mirror in mirrors)):
        raise ValueError("OSGeo4W mirrors must contain at least one unique https URL")
    if lock["setup"]["path"] != SETUP or lock["setup"]["sha256"] != pin["installer_sha256"]:
        raise ValueError("wrong installer pin")
    if lock["index"]["path"] != INDEX:
        raise ValueError("wrong OSGeo4W index path")
    validate_file(index, lock["index"])
    index_text = index.read_text(encoding="utf-8")
    records = re.findall(r"(?m)^@ (.+)$", index_text)
    if sorted(records) != sorted(pin["closure"]) or re.search(r"(?m)^\[", index_text):
        raise ValueError("offline index must contain exactly one current record per locked package")
    selected = locked_index(index_text, pin)
    expected = {name: (version, path, size) for name, version, path, size, _ in selected}
    actual = {name: (row["version"], archive_path(row["path"]), row["size"])
              for name, row in lock["packages"].items()}
    if actual != expected or len({row[1] for row in actual.values()}) != len(actual):
        raise ValueError("OSGeo4W package lock/index mismatch")
    if "setup" not in lock["packages"]:
        raise ValueError("OSGeo4W lock lacks the setup package required as the installer source")
    for row in [lock["setup"], *lock["packages"].values()]:
        if not isinstance(row["size"], int) or row["size"] <= 0 or not SHA256.fullmatch(row["sha256"]):
            raise ValueError(f"invalid integrity metadata: {row['path']}")


def native_profile(lock, pin, index, profile_index):
    # Derive the small mirror from the verified full snapshot, sharing every
    # archive pin. Qt SQL and compression use the same family as the desktop.
    verify_lock(lock, pin, index)
    text = index.read_text(encoding="utf-8")
    parsed = parse_setup_ini(text)
    roots = pin["native_packages"]
    expected = resolve_closure(parsed, roots)
    if "qgis" in expected or "gdal" in expected:
        raise ValueError("native OSGeo4W packages unexpectedly require GIS")
    if "setup" not in expected:
        raise ValueError("native OSGeo4W closure lacks the setup package required as the installer source")
    # verify_lock requires the installer source package to be explicit in the
    # direct-package map.  The workstation manifest declares it directly for
    # that reason; the derived native profile must keep the same invariant even
    # though setup otherwise reaches this small closure only as a dependency.
    profile_roots = list(dict.fromkeys([*roots, "setup"]))
    profile_pin = dict(pin, packages={name: expected[name] for name in profile_roots}, closure=expected)
    blocks = re.split(r"(?m)(?=^@ )", text)
    selected = blocks[0] + "".join(block for block in blocks[1:]
                                    if block.splitlines()[0][2:] in expected)
    profile_index.write_text(selected.rstrip() + "\n", encoding="utf-8", newline="\n")
    profile_lock = dict(lock, index=entry(INDEX, profile_index),
                        packages={name: lock["packages"][name] for name in expected})
    return profile_lock, profile_pin


def mirror_urls(pin, path):
    urls = []
    for base in [pin["site"], *pin.get("mirrors", [])]:
        url = base.rstrip("/") + "/" + path
        if url not in urls:
            urls.append(url)
    return urls


def rotate_urls(urls, offset):
    """Rotate reviewed endpoints; the pinned SHA-256 is the trust root either way."""
    offset %= len(urls)
    return urls[offset:] + urls[:offset]


def download(url, path, row):
    with tempfile.TemporaryDirectory(prefix=".osgeo4w-download-", dir=path.parent) as tmp:
        scratch = Path(tmp) / "download"
        with urllib.request.urlopen(url, timeout=60) as source, scratch.open("xb") as output:
            remaining = row["size"]
            while data := source.read(min(1024 * 1024, remaining + 1)):
                remaining -= len(data)
                if remaining < 0:
                    raise ValueError(f"download exceeds pin: {row['path']}")
                output.write(data)
        if remaining:
            raise urllib.error.ContentTooShortError(
                f"download ended {remaining} bytes early: {row['path']}", None)
        validate_file(scratch, row)
        scratch.replace(path)


def fetch(url, path, row, mirrors=None):
    """Fetch one pinned archive, rotating canonical/mirror URLs on failure.

    Integrity mismatches are retryable here: the final authority is the lock,
    not any individual mirror.  A mirror that serves stale or truncated bytes
    can never publish them because validation happens before ``path`` appears.
    """
    path.parent.mkdir(parents=True, exist_ok=True)
    urls = []
    for candidate in [url, *(mirrors or [])]:
        if candidate not in urls:
            urls.append(candidate)
    errors = []
    for attempt in range(1, 4):
        endpoint = urls[(attempt - 1) % len(urls)]
        try:
            download(endpoint, path, row)
            return
        except urllib.error.HTTPError as error:
            detail = f"HTTP {error.code} {error.reason}"
            errors.append(f"{endpoint}: {detail}")
        except (urllib.error.URLError, TimeoutError, ConnectionError,
                http.client.HTTPException, ValueError) as error:
            detail = str(error) or repr(error)
            errors.append(f"{endpoint}: {detail}")
        if attempt < 3:
            print(f"retry {row['path']} after attempt {attempt} via {endpoint}: {detail}",
                  flush=True)
            time.sleep(attempt)
    details = "; ".join(errors) if errors else "unknown error"
    raise ValueError(
        f"could not fetch pinned OSGeo4W archive {row['path']} after {len(errors)} attempts: {details}")


def quarantine_file(path, root, row):
    stamp = time.strftime("%Y%m%d%H%M%S", time.gmtime())
    target = root / "rejected" / stamp / row["path"]
    if target.exists():
        target = target.with_name(target.name + f".{time.time_ns()}")
    target.parent.mkdir(parents=True, exist_ok=True)
    path.replace(target)
    print(f"quarantined corrupt cached OSGeo4W file {row['path']} -> {target}", flush=True)


def valid_cached_file(path, row, root, offline):
    """Return whether path is valid; quarantine corrupt cached input online."""
    if not path.is_file():
        return False
    try:
        validate_file(path, row)
        return True
    except ValueError as error:
        if offline:
            raise
        print(f"cached OSGeo4W file failed integrity: {error}", flush=True)
        quarantine_file(path, root, row)
        return False


def materialize(lock, pin, index, root, offline):
    # setup scans the whole local source for indexes. Give it an isolated,
    # freshly assembled mirror containing only the locked package records.
    verify_lock(lock, pin, index)
    root.mkdir(parents=True, exist_ok=True)
    setup = root / SETUP
    mirror = root / CONTENT
    mirror.mkdir(exist_ok=True)
    package_items = [(name, mirror / row["path"], row, mirror_urls(pin, row["path"]))
                     for name, row in sorted(lock["packages"].items())]
    permitted = {mirror / INDEX, *(path for _, path, _, _ in package_items)}
    unexpected = [p for p in mirror.rglob("*") if p.is_file() and p not in permitted]
    if unexpected:
        raise ValueError(f"unexpected files under offline mirror: {unexpected[0]}")

    setup_item = next((item for item in package_items if item[0] == "setup"), None)
    if setup_item is None:
        raise ValueError("OSGeo4W lock lacks the setup package required as the installer source")
    _, setup_archive, setup_row, setup_urls = setup_item
    if not valid_cached_file(setup_archive, setup_row, root, offline):
        if offline:
            validate_file(setup_archive, setup_row)
        else:
            fetch(setup_urls[0], setup_archive, setup_row, mirrors=setup_urls[1:])

    # The installer is local data extracted from the verified setup archive;
    # even offline mode may repair a missing/corrupt installer this way.
    if setup.is_file():
        try:
            validate_file(setup, lock["setup"])
        except ValueError as error:
            print(f"cached OSGeo4W installer failed integrity: {error}", flush=True)
            quarantine_file(setup, root, lock["setup"])
    if not setup.is_file():
        extract_installer(setup_archive, setup)
    validate_file(setup, lock["setup"])

    missing = []
    for name, path, row, urls in package_items:
        if name == "setup":
            continue
        if valid_cached_file(path, row, root, offline):
            continue
        if offline:
            validate_file(path, row)
        else:
            missing.append((urls, path, row))
    if missing:
        # Large archives first avoids a long single-file tail.  Rotate the
        # initial canonical/mirror endpoint across the download order so a
        # cold-cache bootstrap uses the reviewed mirror instead of serially
        # concentrating all large transfers on one host; integrity is anchored
        # by the lock either way.
        missing.sort(key=lambda item: item[2]["size"], reverse=True)
        with ThreadPoolExecutor(max_workers=4) as pool:
            pending = []
            for position, (urls, path, row) in enumerate(missing):
                rotated = rotate_urls(urls, position)
                pending.append(pool.submit(fetch, rotated[0], path, row,
                                           mirrors=rotated[1:]))
            for download_task in pending:
                download_task.result()
    dest = mirror / INDEX
    dest.parent.mkdir(parents=True, exist_ok=True)
    if dest.exists():
        validate_file(dest, lock["index"])
    else:
        shutil.copyfile(index, dest)
        validate_file(dest, lock["index"])
    print(f"verified {len(lock['packages'])} locked OSGeo4W archives "
          f"and extracted the installer from the locked setup package", flush=True)


def check_installed(database, expected):
    actual = installed_db_map(database.read_text(encoding="utf-8"))
    missing = sorted(set(expected) - set(actual))
    unexpected = sorted(set(actual) - set(expected))
    changed = sorted(p for p in actual.keys() & expected.keys() if actual[p] != expected[p])
    problems = []
    if missing:
        problems.append("missing packages: " + ", ".join(
            f"{name} expected {expected[name]}" for name in missing))
    if unexpected:
        problems.append("unexpected packages: " + ", ".join(
            f"{name} installed {actual[name]}" for name in unexpected))
    if changed:
        problems.append("version drift: " + ", ".join(
            f"{name} expected {expected[name]} installed {actual[name]}" for name in changed))
    if problems:
        raise ValueError("installed OSGeo4W differs from pin (" + "; ".join(problems) + ")")
    print(f"installed OSGeo4W matches all {len(expected)} package versions")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="action", required=True)
    generate = commands.add_parser("generate")
    for option in ("cache", "index", "lock"):
        generate.add_argument("--" + option, required=True, type=Path)
    prepare = commands.add_parser("prepare")
    prepare.add_argument("--cache", required=True, type=Path)
    prepare.add_argument("--offline", action="store_true")
    prepare.add_argument("--native", action="store_true")
    check = commands.add_parser("check-installed")
    check.add_argument("database", type=Path)
    check.add_argument("--native", action="store_true")
    args = parser.parse_args()
    pin = manifest()
    try:
        if args.action == "generate":
            rows = build_lock(args.cache, args.index, pin)
            with args.lock.open("x", encoding="utf-8", newline="\n") as out:
                out.write(json.dumps(rows, indent=2, sort_keys=True) + "\n")
        elif args.action == "prepare":
            lock = json.loads(LOCK.read_text(encoding="utf-8"))
            index = REPO / "vendor/osgeo4w-setup.ini"
            if args.native:
                with tempfile.TemporaryDirectory(prefix="paleo-osgeo4w-native-") as directory:
                    profile_index = Path(directory) / "setup.ini"
                    profile_lock, profile_pin = native_profile(lock, pin, index, profile_index)
                    materialize(profile_lock, profile_pin, profile_index, args.cache, args.offline)
            else:
                materialize(lock, pin, index, args.cache, args.offline)
        else:
            expected = pin["closure"]
            if args.native:
                lock = json.loads(LOCK.read_text(encoding="utf-8"))
                index = REPO / "vendor/osgeo4w-setup.ini"
                verify_lock(lock, pin, index)
                expected = resolve_closure(parse_setup_ini(index.read_text(encoding="utf-8")),
                                           pin["native_packages"])
            check_installed(args.database, expected)
    except (OSError, KeyError, TypeError, ValueError) as error:
        parser.exit(1, f"offline OSGeo4W: {error}\n")


if __name__ == "__main__":
    main()
