#!/usr/bin/env python3
"""#955：校验 OSGeo4W manifest / 离线索引 / 离线锁三者一致。"""
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from osgeo4w_offline import verify_lock, manifest


def run():
    pin = manifest()
    lock = json.loads((ROOT / "vendor/osgeo4w-offline.lock.json").read_text(encoding="utf-8"))
    verify_lock(lock, pin, ROOT / "vendor/osgeo4w-setup.ini")
    print(f"osgeo4w-lock：{len(lock['packages'])} 个包的 manifest/index/lock 一致")
    return 0


if __name__ == "__main__":
    sys.exit(run())
