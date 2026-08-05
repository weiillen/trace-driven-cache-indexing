# Trace-Driven Cache Indexing Simulator

A C++ cache simulator that compares conventional contiguous LSB indexing with a search-selected address-bit mask. The implementation models a set-associative cache, records hit/miss behavior for benchmark traces, and uses Clock (second-chance) replacement within each set.

This repository presents an academic computer-architecture project as a focused engineering artifact. The original `project.cpp` and `Makefile` are preserved byte-for-byte; the surrounding documentation, demonstration inputs, and generated reports were added only for portfolio presentation.

## What the project demonstrates

- Parsing cache organizations and grouped memory-reference traces
- Address decomposition into block offset, set index, and tag
- Support for non-contiguous set-index bits
- Set-associative cache lookup
- Clock/second-chance replacement
- Exhaustive index-mask exploration with runtime safeguards
- Per-reference and aggregate miss reporting

## Core idea

Conventional caches commonly use the contiguous address bits immediately above the block offset as the set index. That layout is simple, but some address patterns can repeatedly map unrelated blocks to the same set.

This implementation represents the chosen index positions with a bit mask. In search mode, it evaluates alternative combinations of index bits and selects the candidate that minimizes total misses across the loaded benchmark traces, subject to built-in work and time limits.

## Repository structure

```text
.
├── project.cpp                     # Original implementation, unchanged
├── Makefile                        # Original build file, unchanged
├── examples/
│   ├── cache-demo.org              # Portfolio-added cache configuration
│   ├── conflict-trace.lst          # Portfolio-added conflict trace
│   └── README.md
├── results/
│   ├── lsb.rpt                     # Generated with --lsb
│   └── search.rpt                  # Generated with --search
├── docs/
│   ├── DESIGN_NOTES.md
│   └── SOURCE_PRESERVATION.md
├── verification/
│   └── released-test-summary.txt
├── ORIGINAL_FILE_MANIFEST.tsv
└── .gitignore
```

## Build

Requirements:

- a C++ compiler with C++11-or-later support,
- GNU Make.

```bash
make
```

The original Makefile produces an executable named `project`.

## Command-line usage

```bash
./project <cache.org> <reference.lst> <index.rpt> [--lsb|--search]
```

Modes:

- `--lsb`: uses the conventional contiguous index positions directly above the block offset.
- `--search`: searches candidate index masks when the built-in complexity guards allow it.

When the fourth argument is omitted, the original program defaults to search mode.

## Input formats

### Cache configuration

```text
Address_bits: 8
Block_size: 4
Cache_sets: 4
Associativity: 1
```

`Block_size` and `Cache_sets` must be powers of two.

### Reference trace

```text
.benchmark example
00000000
00010000
00100000
.end
```

Each address must be a binary string whose length matches `Address_bits`. Multiple `.benchmark` blocks can appear in one trace file.

## Reproducible demonstration

```bash
make
./project examples/cache-demo.org examples/conflict-trace.lst results/lsb.rpt --lsb
./project examples/cache-demo.org examples/conflict-trace.lst results/search.rpt --search
```

The included conflict trace repeatedly accesses four blocks. With the included direct-mapped four-set organization, conventional LSB indexing maps them to one set, while search mode selects bits that distribute the blocks.

| Mode | Selected index bits | Total misses |
|---|---:|---:|
| LSB indexing | `3 2` | 12 |
| Search-selected indexing | `5 4` | 4 |

This is a deliberately small demonstration of conflict behavior, not a general performance benchmark.

## Algorithm outline

For each memory reference, the simulator:

1. extracts a set index using the selected mask,
2. constructs a tag from all address positions not used by the offset or index,
3. scans the selected set for a valid matching tag,
4. marks a hit line as recently referenced,
5. on a miss, uses an empty way or selects a victim through Clock replacement.

Search mode evaluates candidate masks by simulating all loaded benchmark traces and comparing their aggregate miss counts. The source includes combination-count, estimated-work, and elapsed-time safeguards to prevent impractical searches.

More detail is available in [`docs/DESIGN_NOTES.md`](docs/DESIGN_NOTES.md).

## Verification

The unchanged source was compiled with its original Makefile and checked against all four combinations of the two released cache configurations and two released reference traces. Each generated report passed the supplied verifier. The raw pass summary is retained in [`verification/released-test-summary.txt`](verification/released-test-summary.txt); the course verifier binary itself is not redistributed.

The source hashes and preservation status are recorded in [`ORIGINAL_FILE_MANIFEST.tsv`](ORIGINAL_FILE_MANIFEST.tsv).

## Project scope

This is a trace-driven educational simulator rather than a cycle-accurate processor or complete memory-hierarchy model. It focuses specifically on index selection, cache hits and misses, set associativity, and replacement behavior.
