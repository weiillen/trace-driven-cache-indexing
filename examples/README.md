# Demonstration input

These two files were added for the portfolio presentation; they were not part of the original submitted source archive.

The trace repeatedly accesses four blocks whose conventional contiguous index bits are identical. With a direct-mapped four-set cache, this produces conflict misses under LSB indexing. The search mode can instead select address bits that distribute the four blocks across the available sets.

From the repository root:

```bash
make
./project examples/cache-demo.org examples/conflict-trace.lst results/lsb.rpt --lsb
./project examples/cache-demo.org examples/conflict-trace.lst results/search.rpt --search
```

Expected summary:

| Mode | Chosen index bits | Cache misses |
|---|---:|---:|
| LSB | `3 2` | 12 |
| Search | `5 4` | 4 |
