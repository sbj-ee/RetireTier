# Changelog

All notable changes to this project are documented in this file.
The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and the project uses [Semantic Versioning](https://semver.org/).

## [Unreleased]

## [0.1.0] - not yet released

### Added

- Repository created with license, README, security policy and changelog.
- C++20 / CMake engine scaffold: Qt-free tierline-core library and tierline-cli.
- Integer-cent Money and exact Decimal types.
- Rules-as-data JSON schema, loader and validator. A value with no official reference fails to load.
- Rules files: 2027 federal tax, Part B premium and IRMAA tiers, Social Security and RMD rules; 2025 federal rate schedules; Wisconsin 2026 rate schedules; Wisconsin 2027 marked pending (falls back to 2026, flagged stale).
- Federal bracket tax, IRS Tax Table method, standard deduction with additional amounts.
- Medicare start month; per-spouse Part B IRMAA with the two-year lookback and three-year fallback.
- RMD applicable age (1959 reserved), first RMD year, required beginning date, Uniform Lifetime divisor and amount.
- Taxable Social Security per Pub. 915 Worksheet 1.
- Unit tests, a staggered-Medicare joint-couple golden test, and 16 real-world golden fixtures from IRS, CMS, SSA and Wisconsin DOR publications.
- GitHub Actions CI on ubuntu-22.04 and macOS.
