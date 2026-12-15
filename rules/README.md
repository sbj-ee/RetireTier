# Rules data

Tax and benefit rules live here as data, one file per jurisdiction and tax year:

~~~
rules/
  schema/rules.schema.json   JSON Schema (draft-07)
  us-federal/2027.json       2027 federal tax, Medicare Part B / IRMAA, Social Security, RMD
  us-federal/2026.json       2026 federal rate schedules, standard deduction, Part B premium and IRMAA tiers
  us-federal/2025.json       2025 rate schedules only (for the IRS 2025 Tax Table golden test)
  us-wi/2026.json            Wisconsin 2026 rate schedules
  us-wi/2027.json            pending: falls back to 2026 and is flagged stale
~~~

Every rule cites at least one entry in the file's references table. Each reference records source type, document ID, publisher, https URL, effective tax year, retrieved date and the exact locator (section, table or example). The loader (core/src/rules.cpp) refuses any file where a rule has no reference, cites an unknown one, or a reference is missing a required field.

kind is published (a number printed by the agency for that year), statutory (fixed in law or regulation, not indexed) or projected (estimated by Tierline; must state its method; none exist yet).

Do not add a value without an official source. If a year is not published yet, add a pending file with a status_note and fallback_tax_year instead of guessing.
