# Design notes

## Address decomposition

The simulator supports both conventional and non-contiguous indexing. A 64-bit mask indicates which address positions form the set index.

- `getIdx()` extracts the selected address bits and compresses them into a set number.
- `getTag()` removes block-offset and selected index positions, then compresses the remaining address bits into a tag.

This approach keeps the address decomposition valid even when the selected index bits are not adjacent.

## Cache representation

The cache is represented as an array of sets. Each set stores per-way arrays for:

- validity,
- tag values,
- Clock reference bits,
- the current Clock hand.

Every access scans the ways in one set for a valid matching tag. A miss first uses an invalid way; when the set is full, the Clock replacement procedure chooses a victim.

## Index-bit search

Search mode enumerates combinations of exactly `log2(Cache_sets)` address positions above the block offset. For each candidate mask, the program simulates all loaded benchmarks and retains the mask with the smallest aggregate miss count.

The original implementation includes three runtime safeguards:

1. no more than 50,000 candidate combinations,
2. no more than 5,000,000 estimated candidate-access operations,
3. a 35-second search timer.

When the estimated search is too expensive, the program returns the conventional LSB mask. If the timer expires during an allowed search, it keeps the best mask found so far; that value is initialized to the LSB mask.

## Scope and limitations

- Address width is limited to 1-63 bits.
- Block size and number of sets must be powers of two.
- Benchmarks begin with an empty cache and are simulated independently.
- Search mode is exhaustive only when the runtime guards permit it.
- The output contains one hit/miss line per memory reference, so reports can become large.
