#!/usr/bin/env bash
# Optional source-built renderer. Provide a prepared Qt6/KF6 development prefix.
set -euo pipefail
task_root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
task_prefix="$task_root/vendor/calligra"
task_build="$task_root/vendor/build/calligra"
task_cache="$task_root/vendor/cache/calligra"
task_jobs=${PALEO_BUILD_JOBS:-8}
[[ "$task_jobs" =~ ^[1-8]$ ]] || { echo 'PALEO_BUILD_JOBS must be 1..8' >&2; exit 1; }
if [ ! -d "${PALEO_KF6_PREFIX:-}" ]; then
  echo 'Set PALEO_KF6_PREFIX to the prepared Qt6 and KF6 development prefix.' >&2
  exit 1
fi
task_kf6=$(realpath -e -- "$PALEO_KF6_PREFIX")
mkdir -p "$task_cache" "$task_build" "$task_prefix"
python3 - "$task_root" <<'PY'
import hashlib, json, os, pathlib, subprocess, sys, tarfile
root = pathlib.Path(sys.argv[1])
dep = json.loads((root / 'vendor/manifest.json').read_text())['deps']['calligra']
for pin in [dep, *dep['build_deps']]:
    archive = root / 'vendor/cache/calligra' / pin['url'].rsplit('/', 1)[1]
    if not archive.exists():
        if os.environ.get('PALEO_VENDOR_OFFLINE') == '1':
            raise SystemExit(f'Missing offline Calligra archive: {archive}')
        subprocess.run(['curl', '-fL', '--retry', '3', '-o', str(archive), pin['url']], check=True)
    if hashlib.file_digest(archive.open('rb'), 'sha256').hexdigest() != pin['sha256']:
        raise SystemExit(f'Checksum mismatch: {archive}; remove this archive and retry')
    directory = pin.get('directory', pin.get('name', 'calligra') + '-' + pin['version'])
    target = root / 'vendor/build/calligra' / directory
    if not target.exists():
        with tarfile.open(archive) as source:
            source.extractall(root / 'vendor/build/calligra', filter='data')
source = root / 'vendor/build/calligra' / dep.get('directory', 'calligra-' + dep['version']) / 'CMakeLists.txt'
bridge = '\ninclude("${PALEO_WORKSTATION_SOURCE}/cmake/CalligraRenderer.cmake")\n'
if bridge.strip() not in source.read_text():
    source.write_text(source.read_text() + bridge)
PY
# 全部版本/目录从 vendor/manifest.json（唯一钉版真源）读取，禁止硬编码。
eval "$(python3 - "$task_root" <<'PY'
import json, pathlib, sys
dep = json.loads((pathlib.Path(sys.argv[1]) / 'vendor/manifest.json').read_text())['deps']['calligra']
def directory(pin):
    return pin.get('directory', pin.get('name', 'calligra') + '-' + pin['version'])
pins = {pin['name']: pin for pin in dep['build_deps']}
print(f"CALLIGRA_VERSION={dep['version']}")
print(f"CALLIGRA_DIR={directory(dep)}")
for key, name in (('ECM_DIR', 'extra-cmake-modules'), ('BOOST_DIR', 'boost'),
                  ('EIGEN_DIR', 'eigen'), ('KDIAGRAM_DIR', 'kdiagram')):
    print(f"{key}={directory(pins[name])}")
PY
)"
task_source="$task_build/$CALLIGRA_DIR"
for task_patch in "$task_root"/vendor/patches/calligra-$CALLIGRA_VERSION-*.patch; do
  if patch -R --dry-run --batch -p1 -d "$task_source" < "$task_patch" >/dev/null 2>&1; then
    continue
  fi
  patch --batch --forward -p1 -d "$task_source" < "$task_patch"
done
task_cmake_prefix="$task_prefix;$task_kf6"
task_launcher=()
if command -v ccache >/dev/null; then task_launcher=(-DCMAKE_CXX_COMPILER_LAUNCHER=ccache); fi
task_common=(-G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$task_prefix"
  -DCMAKE_PREFIX_PATH="$task_cmake_prefix" -DCMAKE_FIND_ROOT_PATH="$task_cmake_prefix"
  -DCMAKE_FIND_ROOT_PATH_MODE_PACKAGE=ONLY -DCMAKE_FIND_ROOT_PATH_MODE_LIBRARY=ONLY
  -DCMAKE_FIND_ROOT_PATH_MODE_INCLUDE=ONLY -DCMAKE_FIND_ROOT_PATH_MODE_PROGRAM=NEVER
  -DBUILD_TESTING=OFF
  '-DCMAKE_INSTALL_RPATH=$ORIGIN;$ORIGIN/../lib;$ORIGIN/../../..' "${task_launcher[@]}")
cmake -S "$task_build/$ECM_DIR" -B "$task_build/ecm" "${task_common[@]}"
cmake --install "$task_build/ecm"
cmake -S "$task_build/$EIGEN_DIR" -B "$task_build/eigen" "${task_common[@]}" -DEIGEN_BUILD_TESTING=OFF -DEIGEN_BUILD_DOC=OFF
cmake --install "$task_build/eigen"
cmake -S "$task_build/$KDIAGRAM_DIR" -B "$task_build/kdiagram" "${task_common[@]}" -DBUILD_EXAMPLES=OFF
cmake --build "$task_build/kdiagram" -j"$task_jobs"
cmake --install "$task_build/kdiagram"
task_products='PART_WORDS PART_SHEETS PART_STAGE FILTER_DOC_TO_ODT FILTER_DOCX_TO_ODT FILTER_XLS_TO_SHEETS FILTER_XLSX_TO_ODS FILTER_PPT_TO_ODP FILTER_PPTX_TO_ODP PLUGIN_PATHSHAPES PLUGIN_PICTURESHAPE PLUGIN_VECTORSHAPE PLUGIN_COLORENGINES PLUGIN_CHARTSHAPE PLUGIN_FORMULASHAPE'
cmake -S "$task_build/$CALLIGRA_DIR" -B "$task_build/build" "${task_common[@]}" \
  -DPALEO_WORKSTATION_SOURCE="$task_root" -DBUILD_DOC=OFF -DBUILD_VC=OFF -DPACKAGERS_BUILD=OFF \
  -DBoost_INCLUDE_DIR="$task_build/$BOOST_DIR" -DPRODUCTSET="$task_products" \
  -DKDE_INSTALL_LIBDIR=lib -DKDE_INSTALL_PLUGINDIR=lib/plugins
cmake --build "$task_build/build" -j"$task_jobs"
cmake --install "$task_build/build"
mkdir -p "$task_prefix/share/licenses/calligra"
cp "$task_build/$CALLIGRA_DIR"/COPYING* "$task_prefix/share/licenses/calligra/"
python3 - "$task_build" "$task_prefix" "$KDIAGRAM_DIR" "$BOOST_DIR" "$EIGEN_DIR" <<'PY'
import pathlib, shutil, sys
source, prefix = map(pathlib.Path, sys.argv[1:3])
for name in sys.argv[3:]:
    target = prefix / 'share/licenses' / name
    target.mkdir(parents=True, exist_ok=True)
    for pattern in ['COPYING*', 'LICENSE*']:
        for notice in (source / name).glob(pattern):
            if notice.is_file():
                shutil.copy2(notice, target / notice.name)
PY
echo "Office renderer ready: $task_prefix/bin/paleo_office_renderer"
