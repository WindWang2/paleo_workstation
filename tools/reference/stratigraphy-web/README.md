# Frozen stratigraphy Web numeric reference

The production runtime is C++. This directory only freezes the numeric oracle used to
port the independent Web project's clustering, sequence and crosswell algorithms.

Reference root used for the initial freeze:

```text
C:\Users\wangj.KEVIN\projects\独立Web项目_20261004
```

The root is not a runtime dependency. `reference_manifest.json` records the source files
and SHA-256 values accepted by the generator. Generated fixtures are committed under
`tests/fixtures/stratigraphy-web/`; no Python object, pickle, database or absolute source
path is required by C++ tests.

## Environment

Use a clean virtual environment outside the repository. The initial evaluation used
Python 3.13.9, NumPy 2.4.4, SciPy 1.16.3, scikit-learn 1.7.2, Shapely 2.1.2 and
pandas 2.3.3. W0 must lock the actual clean-environment versions before accepting new
golden output.

```bash
python -m venv /tmp/paleo-stratigraphy-ref
/tmp/paleo-stratigraphy-ref/bin/pip install -r tools/reference/stratigraphy-web/requirements.txt
```

Windows generation must use `PYTHONUTF8=1`; numeric libraries are pinned to one thread.

## Generate

```bash
PYTHONUTF8=1 OPENBLAS_NUM_THREADS=1 OMP_NUM_THREADS=1 MKL_NUM_THREADS=1 \
python tools/reference/stratigraphy-web/generate_golden.py \
  --reference /path/to/独立Web项目_20261004 \
  --out tests/fixtures/stratigraphy-web/numeric_golden.json \
  --manifest tools/reference/stratigraphy-web/reference_manifest.json
```

`--check` regenerates into a temporary directory and compares bytes without changing the
committed fixture.

## Compare

```bash
python tools/reference/stratigraphy-web/compare_golden.py \
  tests/fixtures/stratigraphy-web/numeric_golden.json /path/to/candidate.json
```

The comparator checks case identity, array shape, null mask and numeric tolerance. It
never rewrites the golden.

## Real 28-well acceptance packet

The real data stays outside the repository. `generate_real_golden.py` reads the frozen
workspace registry and raw CSV logs, then writes a portable JSON input packet and a Web
golden. The packet contains only numeric curves, frames and manual cycle endpoints; it
does not copy the source CSV files.

```bash
PYTHONUTF8=1 PYTHONWARNINGS=ignore OPENBLAS_NUM_THREADS=1 OMP_NUM_THREADS=1 MKL_NUM_THREADS=1 \
python tools/reference/stratigraphy-web/generate_real_golden.py \
  --reference /path/to/独立Web项目_20261004 \
  --input-out build/stratigraphy-real/input.json \
  --golden-out build/stratigraphy-real/golden.json \
  --provenance-out build/stratigraphy-real/provenance.json
```

Run the C++ acceptance test with the generated packet:

```bash
PALEO_STRATIGRAPHY_WEB_REAL_INPUT="$PWD/build/stratigraphy-real/input.json" \
PALEO_STRATIGRAPHY_WEB_REAL_GOLDEN="$PWD/build/stratigraphy-real/golden.json" \
PALEO_STRATIGRAPHY_WEB_REAL_REPORT="$PWD/build/stratigraphy-real/report.json" \
ctest --test-dir build -R '^tst_stratigraphy_web_real$' --output-on-failure
```

Without the two input variables the test skips explicitly; a skip is not counted as a
pass. The report records the input SHA-256, per-stage timings, accepted route count,
conflict count and peak working set. No Python runtime is used by the C++ test or by the
production algorithm.
