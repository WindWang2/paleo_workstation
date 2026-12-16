#!/usr/bin/env python3
from __future__ import annotations
import argparse, json, re, sys
from pathlib import Path
ROOT = Path(__file__).resolve().parents[1]
INCLUDE_RE = re.compile(r'#\s*include\s*[<"]([^>"]+)[>"]')
QGS_RE = re.compile(r'(^|/)(qgs|qgis)', re.I)

def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument('--root', type=Path, default=ROOT)
    args = ap.parse_args()
    allow = set(json.loads((args.root / 'tools' / 'algorithms_qgs_allowlist.json').read_text(encoding='utf-8')))
    bad = []
    for p in (args.root / 'src' / 'algorithms').rglob('*'):
        if p.suffix not in {'.cpp', '.h', '.hpp', '.cc', '.cxx'}:
            continue
        rel = str(p.relative_to(args.root)).replace('\\', '/')
        if rel in allow:
            continue
        text = p.read_text(encoding='utf-8', errors='replace')
        for m in INCLUDE_RE.finditer(text):
            if QGS_RE.search(m.group(1)):
                bad.append((rel, m.group(1)))
    if bad:
        print('algorithms-pure Qgs include 违规：')
        for rel, h in bad[:50]:
            print(f'  {rel} -> {h}')
        return 1
    print('algorithms-pure：无 Qgs include（白名单外）')
    return 0

if __name__ == '__main__':
    sys.exit(main())
