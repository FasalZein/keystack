# PsychoScript experiment (not linked into the launcher)

- `core/`: [anomalyco/psychoscript](https://github.com/anomalyco/psychoscript/tree/aebf7d674d4c1467d543d125d1b00e3827797ac8/blood/psychoscript) package and all its core tests, MIT (see core/LICENSE). **No** OS host, CLI, FFI or shared library.
- `regex/`: [anomalyco/blood pkg/regex](https://github.com/anomalyco/blood/tree/v0.0.26/pkg/regex), MIT (see regex/LICENSE and regex/UNICODE-LICENSE.txt). This replaces the v0.0.23 dependency in PsychoScript's upstream build.

Run `libs/psychoscript/import.sh /path/to/psychoscript /path/to/blood` from the repository root with local clones containing those exact revisions. It imports into absent directories and compares existing copies without overwriting them. There are no source patches. Build and test via [src/exthost](../../src/exthost/README.md), not the main workspace.
