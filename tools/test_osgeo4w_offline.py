import hashlib
import io
import json
import tarfile
import tempfile
import unittest
import urllib.error
from pathlib import Path
from unittest.mock import patch

from ensure_qgis_resources import Fail, osgeo4w_database
from osgeo4w_prefix import RECEIPT, check as check_prefix, upgrade_legacy_pdal
from build_pdal_arrow import PLUGINS, STAMP
from osgeo4w_offline import (INSTALLER_MEMBER, INSTALLER_SOURCE, build_lock,
                             check_installed, fetch, materialize, native_profile,
                             rotate_urls, verify_lock)


def tar_bz2(files):
    output = io.BytesIO()
    with tarfile.open(fileobj=output, mode="w:bz2") as archive:
        for name, payload in files.items():
            info = tarfile.TarInfo(name)
            info.size = len(payload)
            archive.addfile(info, io.BytesIO(payload))
    return output.getvalue()


def install_record(path, payload):
    return f"install: {path} {len(payload)} {hashlib.sha256(payload).hexdigest()}\n"


class OfflinePackagesTest(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.original = self.root / "original"
        self.cache = self.root / "cache"
        self.index = self.root / "setup.ini"
        self.archive = "x86_64/release/sample/sample-1-2.tar.bz2"
        self.setup_archive = "x86_64/release/setup/setup-1-0.tar.bz2"
        self.archive_file = self.original / self.archive
        self.setup_archive_file = self.original / self.setup_archive
        self.archive_file.parent.mkdir(parents=True)
        self.setup_archive_file.parent.mkdir(parents=True)
        self.sample_payload = b"archive"
        self.setup_payload = tar_bz2({INSTALLER_MEMBER: b"setup"})
        self.archive_file.write_bytes(self.sample_payload)
        self.setup_archive_file.write_bytes(self.setup_payload)
        (self.original / "x86_64").mkdir(parents=True, exist_ok=True)
        (self.original / "x86_64/setup.ini").write_text(
            "arch: x86_64\n\n"
            "@ sample\n"
            "version: 1-2\n"
            "requires: setup\n"
            + install_record(self.archive, self.sample_payload)
            + "[prev]\nversion: 1-1\n\n"
            "@ setup\n"
            "version: 1-0\n"
            + install_record(self.setup_archive, self.setup_payload)
            + "\n@ unused\nversion: 2-0\n",
            encoding="utf-8",
        )
        packages = {"sample": "1-2", "setup": "1-0"}
        closure = {"sample": "1-2", "setup": "1-0"}
        self.pin = {"site": "https://example.invalid",
                    "mirrors": ["https://mirror.example.invalid"],
                    "installer_url": "https://example.invalid/setup",
                    "installer_source": INSTALLER_SOURCE,
                    "installer_sha256": hashlib.sha256(b"setup").hexdigest(),
                    "native_packages": ["sample"],
                    "packages": packages, "closure": closure}
        self.lock = build_lock(self.original, self.index, self.pin)

    def prepare(self, offline=True):
        return materialize(self.lock, self.pin, self.index, self.cache, offline=offline)

    def cache_archive(self, archive):
        return self.cache / "archives" / archive

    def test_offline_verifies_bytes_extracts_installer_and_rejects_extra_index(self):
        with patch("osgeo4w_offline.urllib.request.urlopen", side_effect=AssertionError("network")):
            with self.assertRaisesRegex(ValueError, "missing offline archive"):
                self.prepare()
            setup = self.cache_archive(self.setup_archive)
            setup.parent.mkdir(parents=True)
            setup.write_bytes(b"corrupt")
            with self.assertRaisesRegex(ValueError, "SHA-256 mismatch"):
                self.prepare()
            setup.write_bytes(self.setup_payload)
            with self.assertRaisesRegex(ValueError, "missing offline archive"):
                self.prepare()
            archive = self.cache_archive(self.archive)
            archive.parent.mkdir(parents=True)
            archive.write_bytes(b"corrupt")
            with self.assertRaisesRegex(ValueError, "SHA-256 mismatch"):
                self.prepare()
            archive.write_bytes(self.sample_payload)
            self.prepare()
            installer = self.cache / "osgeo4w-setup.exe"
            self.assertEqual(installer.read_bytes(), b"setup")
            installer.write_bytes(b"mutable-top-level-bytes")
            self.prepare()
            self.assertEqual(installer.read_bytes(), b"setup")
            self.assertNotIn("[prev]", self.index.read_text(encoding="utf-8"))
            self.assertNotIn("@ unused", self.index.read_text(encoding="utf-8"))
            (archive.parent / "setup.ini").write_text("unexpected", encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "unexpected files"):
                self.prepare()

    def test_lock_verification_requires_package_installer_source_and_https_mirrors(self):
        verify_lock(self.lock, self.pin, self.index)
        mutable = dict(self.pin, installer_source="top-level-osgeo4w-setup.exe")
        with self.assertRaisesRegex(ValueError, "installer_source"):
            verify_lock(self.lock, mutable, self.index)
        indirect_setup = dict(self.pin, packages={"sample": "1-2"})
        with self.assertRaisesRegex(ValueError, "direct OSGeo4W package"):
            verify_lock(self.lock, indirect_setup, self.index)
        bad_mirrors = dict(self.pin, mirrors=["http://mirror.example.invalid"])
        with self.assertRaisesRegex(ValueError, "https URL"):
            verify_lock(self.lock, bad_mirrors, self.index)
        no_mirrors = dict(self.pin, mirrors=[])
        with self.assertRaisesRegex(ValueError, "at least one"):
            verify_lock(self.lock, no_mirrors, self.index)

    def test_native_profile_retains_setup_as_installer_source(self):
        profile_index = self.root / "native-setup.ini"
        profile_lock, profile_pin = native_profile(self.lock, self.pin, self.index, profile_index)
        self.assertEqual(profile_pin["native_packages"], ["sample"])
        self.assertEqual(profile_pin["packages"], {"sample": "1-2", "setup": "1-0"})
        self.assertEqual(set(profile_lock["packages"]), {"sample", "setup"})

        native_cache = self.root / "native-cache"
        for source, relative in ((self.setup_archive_file, self.setup_archive),
                                 (self.archive_file, self.archive)):
            target = native_cache / "archives" / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(source.read_bytes())
        materialize(profile_lock, profile_pin, profile_index, native_cache, offline=True)
        self.assertEqual((native_cache / "osgeo4w-setup.exe").read_bytes(), b"setup")

    def test_truncated_download_retries_before_publishing(self):
        destination = self.cache / self.archive
        data = self.archive_file.read_bytes()
        with patch("osgeo4w_offline.urllib.request.urlopen",
                   side_effect=[io.BytesIO(data[:3]), io.BytesIO(data)]) as get:
            with patch("osgeo4w_offline.time.sleep"):
                fetch("https://example.invalid/archive", destination, self.lock["packages"]["sample"])
        self.assertEqual(get.call_count, 2)
        self.assertEqual(destination.read_bytes(), data)
        self.assertEqual(list(destination.parent.iterdir()), [destination])

    def test_reviewed_endpoint_rotation(self):
        endpoints = ["https://site.invalid/p", "https://mirror.invalid/p"]
        self.assertEqual(rotate_urls(endpoints, 0), endpoints)
        self.assertEqual(rotate_urls(endpoints, 1),
                         ["https://mirror.invalid/p", "https://site.invalid/p"])
        self.assertEqual(rotate_urls(endpoints, 2), endpoints)

    def test_integrity_mismatch_retries_and_rotates_to_mirror(self):
        destination = self.cache / "mirror-sample"
        row = self.lock["packages"]["sample"]
        good = self.archive_file.read_bytes()
        bad = b"X" * len(good)
        canonical = "https://example.invalid/" + row["path"]
        mirror = "https://mirror.example.invalid/" + row["path"]
        with patch("osgeo4w_offline.urllib.request.urlopen",
                   side_effect=[io.BytesIO(bad), io.BytesIO(good)]) as get:
            with patch("osgeo4w_offline.time.sleep"):
                fetch(canonical, destination, row, mirrors=[mirror])
        self.assertEqual([call.args[0] for call in get.call_args_list], [canonical, mirror])
        self.assertEqual(destination.read_bytes(), good)

    def test_http_failure_rotates_to_mirror(self):
        destination = self.cache / "mirror-fallback-sample"
        row = self.lock["packages"]["sample"]
        good = self.archive_file.read_bytes()
        canonical = "https://example.invalid/" + row["path"]
        mirror = "https://mirror.example.invalid/" + row["path"]
        missing = urllib.error.HTTPError(canonical, 404, "gone", {}, None)
        with patch("osgeo4w_offline.urllib.request.urlopen",
                   side_effect=[missing, io.BytesIO(good)]) as get:
            with patch("osgeo4w_offline.time.sleep"):
                fetch(canonical, destination, row, mirrors=[mirror])
        self.assertEqual([call.args[0] for call in get.call_args_list], [canonical, mirror])
        self.assertEqual(destination.read_bytes(), good)

    def test_corrupt_online_cache_is_quarantined_and_refetched(self):
        for source, target in ((self.setup_archive_file, self.cache_archive(self.setup_archive)),
                               (self.archive_file, self.cache_archive(self.archive))):
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(source.read_bytes())
        self.prepare()
        archive = self.cache_archive(self.archive)
        archive.write_bytes(b"X" * len(self.sample_payload))
        with patch("osgeo4w_offline.urllib.request.urlopen",
                   return_value=io.BytesIO(self.sample_payload)):
            self.prepare(offline=False)
        self.assertEqual(archive.read_bytes(), self.sample_payload)
        rejected = list((self.cache / "rejected").rglob("sample-1-2.tar.bz2"))
        self.assertEqual(len(rejected), 1)
        self.assertEqual(rejected[0].read_bytes(), b"X" * len(self.sample_payload))

    def test_prefix_reuse_requires_original_files_and_profile(self):
        prefix = self.root / "prefix"
        prefix.mkdir()
        database = prefix / "srs.db"
        database.write_bytes(b"initial")
        with self.assertRaisesRegex(ValueError, "Missing"):
            check_prefix(prefix, False)
        check_prefix(prefix, False, record=True)
        check_prefix(prefix, False)
        with self.assertRaisesRegex(ValueError, "inputs changed"):
            check_prefix(prefix, True)
        database.write_bytes(b"changed")
        with self.assertRaisesRegex(ValueError, "srs.db"):
            check_prefix(prefix, False)
        database.unlink()
        with self.assertRaisesRegex(ValueError, "srs.db"):
            check_prefix(prefix, False)

    def test_verified_legacy_prefix_upgrade_retries_only_its_two_plugins(self):
        prefix = self.root / "prefix"
        binary = prefix / "bin"
        binary.mkdir(parents=True)
        unrelated = binary / "gdal.dll"
        unrelated.write_bytes(b"original")
        for dll in PLUGINS.values():
            (binary / dll).write_bytes(b"upstream")
        check_prefix(prefix, False, record=True)
        receipt = prefix / RECEIPT
        original = json.loads(receipt.read_text(encoding="utf-8"))
        source_lock = original["locks"].pop("pdal_arrow")
        receipt.write_text(json.dumps(original), encoding="utf-8")

        def interrupted():
            (binary / PLUGINS["Reader"]).write_bytes(b"rebuilt")
            raise OSError("writer is open")

        unrelated.write_bytes(b"changed")
        with self.assertRaisesRegex(ValueError, "gdal.dll"):
            upgrade_legacy_pdal(prefix, self.fail)
        unrelated.write_bytes(b"original")
        with self.assertRaisesRegex(OSError, "writer is open"):
            upgrade_legacy_pdal(prefix, interrupted)
        self.assertEqual(json.loads(receipt.read_text(encoding="utf-8")), original)

        def complete():
            for dll in PLUGINS.values():
                (binary / dll).write_bytes(b"rebuilt")
            (prefix / STAMP).write_text(source_lock, encoding="ascii")

        upgrade_legacy_pdal(prefix, complete)
        check_prefix(prefix, False)
        upgrade_legacy_pdal(prefix, self.fail)

    def test_recover_only_locked_windows_srs(self):
        # Build a real, digest-locked package and index with the production name.
        payload = b"windows-crs"
        pkg = "qgis-common"
        with tarfile.open(self.archive_file, "w:bz2") as archive:
            info = tarfile.TarInfo("./apps/qgis/resources/srs.db")
            info.size = len(payload)
            archive.addfile(info, io.BytesIO(payload))
        raw = self.archive_file.read_bytes()
        index = self.original / "x86_64/setup.ini"
        index.write_text(
            "arch: x86_64\n\n"
            f"@ {pkg}\n"
            "version: 1-2\n"
            "requires: setup\n"
            + install_record(self.archive, raw)
            + "\n@ setup\n"
            "version: 1-0\n"
            + install_record(self.setup_archive, self.setup_payload),
            encoding="utf-8")
        packages = {pkg: "1-2", "setup": "1-0"}
        closure = {pkg: "1-2", "setup": "1-0"}
        pin = dict(self.pin, packages=packages, closure=closure)
        locked_index = self.root / "osgeo4w-setup.ini"
        lock = build_lock(self.original, locked_index, pin)
        lockfile = self.root / "lock.json"
        lockfile.write_text(json.dumps(lock))
        cached = self.cache_archive(self.archive)
        cached.parent.mkdir(parents=True)
        cached.write_bytes(raw)
        prefix = self.root / "qgis"
        prefix.mkdir()
        with patch("ensure_qgis_resources.LOCK", lockfile), patch("ensure_qgis_resources.manifest", return_value=pin):
            with self.assertRaisesRegex(Fail, "Missing or damaged"):
                osgeo4w_database(prefix, self.cache, check_only=True)
            target = osgeo4w_database(prefix, self.cache)
            self.assertEqual(target.read_bytes(), payload)
            target.write_bytes(b"corrupt")
            cached.write_bytes(b"broken")
            with self.assertRaisesRegex(ValueError, "SHA-256 mismatch"):
                osgeo4w_database(prefix, self.cache)
            self.assertEqual(target.read_bytes(), b"corrupt")
            cached.write_bytes(raw)
            osgeo4w_database(prefix, self.cache)
            osgeo4w_database(prefix, self.cache, check_only=True)
            self.assertEqual(target.read_bytes(), payload)

    def test_exact_installed_versions_report_drift_details(self):
        database = self.root / "installed.db"
        exact = ("sample sample-1-2.tar.bz2 0\n"
                 "setup setup-1-0.tar.bz2 0\n")
        for content, reason in (("INSTALLED.DB 2\nsample sample-1-1.tar.bz2 0\n", "differs"),
                                ("INSTALLED.DB 2\n" + exact * 2, "duplicate")):
            with self.subTest(reason=reason):
                database.write_text(content, encoding="utf-8")
                with self.assertRaisesRegex(ValueError, reason):
                    check_installed(database, self.pin["closure"])
        database.write_text("INSTALLED.DB 2\n" + exact, encoding="utf-8")
        check_installed(database, self.pin["closure"])

        database.write_text("INSTALLED.DB 2\nsample sample-1-1.tar.bz2 0\nextra extra-9-1.tar.bz2 0\n",
                            encoding="utf-8")
        with self.assertRaises(ValueError) as caught:
            check_installed(database, self.pin["closure"])
        message = str(caught.exception)
        self.assertIn("missing packages: setup expected 1-0", message)
        self.assertIn("unexpected packages: extra installed 9-1", message)
        self.assertIn("version drift: sample expected 1-2 installed 1-1", message)


if __name__ == "__main__":
    unittest.main()
