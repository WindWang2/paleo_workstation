#!/usr/bin/env bash
# P0 ui-shell spike：按 deps.lock.json 下载第三方源到 vendor/cache/ui-shell/。
# 已存在且 sha256 匹配的包跳过下载；解包目录 src/<name>/ 由 CMakeLists 引用。
set -euo pipefail

SPIKE_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "${SPIKE_DIR}/../.." && pwd)"
CACHE="${ROOT}/vendor/cache/ui-shell"
LOCK="${SPIKE_DIR}/deps.lock.json"
SRC="${CACHE}/src"

mkdir -p "${SRC}"

if ! command -v python >/dev/null 2>&1; then
  echo "fetch.sh: python not found" >&2
  exit 1
fi

python - "$LOCK" "$CACHE" <<'PY'
import hashlib, json, os, sys, tarfile, urllib.request

lock_path, cache = sys.argv[1], sys.argv[2]
src_dir = os.path.join(cache, "src")
with open(lock_path, encoding="utf-8") as f:
    packages = json.load(f)["packages"]

for pkg in packages:
    name, repo, ref, want = pkg["name"], pkg["repo"], pkg["ref"], pkg["sha256"]
    tgz = os.path.join(cache, f"{name}-{ref}.tar.gz")
    url = f"https://codeload.github.com/{repo}/tar.gz/{ref}"

    def digest(path):
        h = hashlib.sha256()
        with open(path, "rb") as fp:
            for chunk in iter(lambda: fp.read(1 << 20), b""):
                h.update(chunk)
        return h.hexdigest()

    if os.path.exists(tgz) and digest(tgz) == want:
        print(f"{name}: cached")
    else:
        print(f"{name}: downloading {url}")
        urllib.request.urlretrieve(url, tgz)
        got = digest(tgz)
        if got != want:
            os.remove(tgz)
            sys.exit(f"{name}: sha256 mismatch {got} != {want}")

    # 短目录名：QWK 生成的转发头用多段 ../ 相对 include，长名会顶破 MSVC MAX_PATH。
    dest = os.path.join(src_dir, name)
    stamp = os.path.join(dest, ".unpacked-sha256")
    if os.path.exists(stamp) and open(stamp).read().strip() == want:
        print(f"{name}: unpacked")
        continue
    top = f"{repo.split('/')[1]}-{ref}/"
    os.makedirs(dest, exist_ok=True)
    with tarfile.open(tgz) as tf:
        members = [m for m in tf.getmembers() if m.name.startswith(top)]
        for m in members:
            m.name = m.name[len(top):]
            if m.name:
                tf.extract(m, dest, filter="data")
    with open(stamp, "w") as f:
        f.write(want)
    print(f"{name}: unpacked to {dest}")
PY
