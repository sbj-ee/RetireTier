#!/usr/bin/env python3
"""Validate every rules file against rules/schema/rules.schema.json.

The C++ loader enforces the same rules plus cross-reference checks; this
script keeps the published JSON Schema honest.
"""
import json
import pathlib
import sys

import jsonschema

ROOT = pathlib.Path(__file__).resolve().parent.parent
schema = json.loads((ROOT / "rules/schema/rules.schema.json").read_text())
jsonschema.Draft7Validator.check_schema(schema)
validator = jsonschema.Draft7Validator(schema)

failures = 0
files = sorted(p for p in (ROOT / "rules").glob("us-*/*.json"))
for path in files:
    doc = json.loads(path.read_text())
    errors = sorted(validator.iter_errors(doc), key=lambda e: list(e.path))
    for err in errors:
        failures += 1
        print(f"FAIL {path.relative_to(ROOT)}: {'/'.join(map(str, err.path))}: {err.message}")
    if not errors:
        print(f"OK   {path.relative_to(ROOT)}")
if not files:
    print("no rules files found")
    sys.exit(1)
sys.exit(1 if failures else 0)
