#include <iostream>     // for cout/cerr (printing to terminal)
#include <fstream>      // for ifstream/ofstream (read/write files)
#include <vector>       // for vector (dynamic arrays)
#include <string>       // for string
#include <algorithm>    // for min()
#include <stdexcept>    // for runtime_error exceptions
#include <chrono>

using namespace std;
typedef unsigned long long ull; // 64-bit unsigned integer (good for addresses/masks)

/* =====================================================================
   Cache Simulator (Final Project)

   What this program does
   ----------------------
   1) Read cache configuration from <cache.org> (M, B, E, A ...)
   2) Read memory reference traces grouped by benchmark from <reference.lst>
   3) Choose an indexing scheme (which address bits become the set index)
   4) Simulate the cache for each benchmark and write <index.rpt>

   Two indexing modes
   ------------------
   --lsb    : Classic 'LSB indexing' (least-significant index bits).
              Index bits are the K bits immediately above the block offset:
              [Offset_bits ... Offset_bits+K-1].
   --search : Try to find a *better* set-index bit mask by searching over
              combinations of K bits (chosen from [Offset_bits ... M-1]).
              The objective is: minimize total misses across ALL benchmarks.
              If the search space is too large, we fall back to --lsb
              to avoid timeouts on hidden test cases.

   Replacement policy
   ------------------
   Each set is A-way set associative. When a miss occurs and the set is full,
   we use the Clock (Second-Chance) replacement algorithm:
     - Each way has a ref bit (0/1).
     - The clock hand moves through ways until it finds ref==0.
     - If ref==1, we clear it (give a 'second chance') and keep moving.

   Key idea: 'Mask' represents which address bits are used as INDEX bits.
   ----------------------------------------------------------------------
   - Mask is a 64-bit value where bit position p corresponds to address bit p.
   - Mask[p]=1 means: use address bit p as part of the set index.
   - Offset bits are always the lowest Offset_bits bits and are NOT in Mask.
   - getIdx() extracts the Masked bits and compresses them into a K-bit number.
   - getTag() takes all remaining bits (not offset, not index) as the tag.

   ===================================================================== */


/* =========================================================
   Global cache parameters (read from cache.org)
   ========================================================= */
int Address_bits = 0;     // M: how many bits in each address string
ull Block_size = 0;       // B: bytes per block (must be power of 2)
ull Cache_sets = 0;       // E: number of sets (must be power of 2)
int Associativity = 0;    // A: ways per set

int Offset_bits = 0;      // O = log2(B)  (how many offset bits)
int Indexing_bits = 0;    // K = log2(E)  (how many index bits)


/* =========================================================
   Benchmark data structure
   Each .benchmark section becomes one Benchmark
   ========================================================= */
/* =========================================================
   Benchmark trace representation
   - A reference.lst file contains multiple '.benchmark <name>' blocks.
   - For each benchmark we store:
       name      : benchmark label (string)
       addr_str  : original binary strings (useful for debugging)
       addr_val  : parsed numeric address values (fast for simulation)
   ========================================================= */
struct Benchmark {
    string name;              // benchmark name
    vector<string> addr_str;  // keep original binary strings for printing
    vector<ull> addr_val;     // numeric version for bit ops
};

vector<Benchmark> BenchList;  // all benchmarks from reference.lst

unsigned long long Total_accesses = 0;

// ===== Search time guard (stop search before timeout) =====
static std::chrono::steady_clock::time_point g_search_start;
static const double SEARCH_TIME_LIMIT_SEC = 35.0; // keep < 60s

static inline bool time_up() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now() - g_search_start).count() > SEARCH_TIME_LIMIT_SEC;
}

// stop flag for search (when time is up)
static bool g_stop_search = false;

/* =========================================================
   Cache structure: Cache is an array of SETS
   Each set has A ways: valid/tag/ref arrays + clock pointer
   ========================================================= */
/* =========================================================
   Cache data structure
   - We model the cache as an array of sets: Cache[set_index].
   - Each set has 'Associativity' ways.
   - For each way we store:
       valid[way] : whether the line contains a valid block
       tag[way]   : the tag bits for that block
       ref[way]   : reference bit used by Clock replacement
   - clock_ptr is the 'hand' for the Clock algorithm.
   ========================================================= */
struct cache_line {
    vector<int> valid;   // valid[way] = 1 means line is filled
    vector<ull> tag;     // tag[way]   = tag bits stored
    vector<int> ref;     // ref[way]   = Clock "reference bit"
    int clock_ptr;       // pointer for Clock replacement
};
vector<cache_line> Cache; // Cache[set_index] gives a set


/* =========================================================
   Small helper: trim spaces from a line
   ========================================================= */
static inline string trim(const string &s) {
    size_t b = 0;
    while (b < s.size() && isspace((unsigned char)s[b])) b++; // skip leading spaces

    size_t e = s.size();
    while (e > b && isspace((unsigned char)s[e - 1])) e--;    // skip trailing spaces

    return s.substr(b, e - b); // return middle part
}

/* power of two check: 1,2,4,8,... */
static inline bool is_power_of_two(ull x) {
    // x & (x-1) == 0 only for powers of two (and also x=0, so we check x first)
    return x && ((x & (x - 1)) == 0);
}

/* integer log2 for power-of-two x */
static inline int log2_int(ull x) {
    int k = 0;
    while ((1ULL << k) < x) k++; // count shifts until 2^k reaches x
    return k;
}

/* convert "010101" into number */
/* ---------------------------------------------------------
   parse_binary_string("0101..."): convert a binary address string into
   an unsigned integer (ull).
   This makes the simulation faster than working on strings.
   --------------------------------------------------------- */
static ull parse_binary_string(const string &bits) {
    ull v = 0;
    for (size_t i = 0; i < bits.size(); i++) {
        char c = bits[i];
        if (c != '0' && c != '1')
            throw runtime_error("Non-binary address: " + bits);

        v = (v << 1) | (ull)(c - '0'); // shift left and add new bit
    }
    return v;
}

/* reset cache before each benchmark simulation */
/* ---------------------------------------------------------
   reset_cache(): reset ALL sets/ways to 'empty' state.
   We call this at the start of each benchmark so benchmarks are independent.
   --------------------------------------------------------- */
static void reset_cache() {
    for (ull s = 0; s < Cache_sets; s++) {
        Cache[s].valid.assign(Associativity, 0); // all empty
        Cache[s].tag.assign(Associativity, 0);   // tag doesn't matter if invalid
        Cache[s].ref.assign(Associativity, 0);   // Clock ref bits cleared
        Cache[s].clock_ptr = 0;                  // clock hand starts at 0
    }
}

/* =========================================================
   getTag(): works even when index bits are NOT contiguous
   Idea:
   - "used bits" = offset bits + the chosen index bits in Mask
   - tag = all remaining bits (compressed in order)
   ========================================================= */
/* =========================================================
   getTag(addr, Mask) -> tag value stored in the cache line

   If index bits are non-contiguous, we cannot just do a simple shift.
   So we 'compress' all remaining bits in order:
     used bits = offset bits (lowest Offset_bits) + Masked index bits
     tag bits  = all other address bits (preserve relative order)
   ========================================================= */
static ull getTag(ull addr, ull Mask) {
    // used bits = offset bits + index bits in Mask
    ull used_mask = 0;

    // mark offset bits [0..O-1]
    if (Offset_bits > 0) used_mask |= ((1ULL << Offset_bits) - 1ULL);

    // mark index bits
    used_mask |= Mask;

    // compress remaining bits from high -> low
    ull tag = 0;
    for (int pos = Address_bits - 1; pos >= 0; pos--) {
        if ((used_mask >> pos) & 1ULL) continue;          // skip offset/index bits
        tag = (tag << 1) | ((addr >> pos) & 1ULL);
    }
    return tag;
}


/* =========================================================
   INPUT: Parse cache.org
   ========================================================= */
/* =========================================================
   parse_cache_config(cache.org)
   Reads global cache parameters from a config file.

   Expected format (order does not matter):
     Address_bits: <M>
     Block_size:   <B>
     Cache_sets:   <E>
     Associativity:<A>

   After reading:
     Offset_bits   = log2(B)
     Indexing_bits = log2(E)  (also called K)
     Cache is allocated as vector<cache_line> of length E
   ========================================================= */
void parse_cache_config(const string &path_cache) {
    ifstream fin(path_cache);
    if (!fin) throw runtime_error("Cannot open config file: " + path_cache);

    string line;
    while (getline(fin, line)) {
        line = trim(line);
        if (line.empty()) continue;

        size_t p = line.find(':');               // format like "Block_size: 16"
        if (p == string::npos) continue;

        string key = trim(line.substr(0, p));
        string val = trim(line.substr(p + 1));

        if (key == "Address_bits") Address_bits = stoi(val);
        else if (key == "Block_size") Block_size = stoull(val);
        else if (key == "Cache_sets") Cache_sets = stoull(val);
        else if (key == "Associativity") Associativity = stoi(val);
    }

    // sanity checks
    if (Address_bits <= 0 || Address_bits > 63)
        throw runtime_error("Address_bits must be 1..63");

    if (!is_power_of_two(Block_size) || !is_power_of_two(Cache_sets))
        throw runtime_error("Block_size and Cache_sets must be powers of two.");

    // derive bit counts
    Offset_bits = log2_int(Block_size);  // O
    Indexing_bits = log2_int(Cache_sets); // K

    // allocate cache sets and reset contents
    Cache.assign(Cache_sets, cache_line());
    reset_cache();
}

/* =========================================================
   INPUT: Parse reference.lst (benchmarks and addresses)
   ========================================================= */
/* =========================================================
   parse_reference_list(reference.lst)
   Reads memory references grouped by benchmark.

   File structure:
     .benchmark <name>
     <binary address string>
     <binary address string>
     ...
     .end

   For each address line we store both the string and numeric form.
   ========================================================= */
void parse_reference_list(const string &path_ref) {
    ifstream fin(path_ref);
    if (!fin) throw runtime_error("Cannot open reference list: " + path_ref);

    BenchList.clear();
    Total_accesses = 0;

    Benchmark cur;     // current benchmark being built
    bool in_bench = false;

    string line;
    while (getline(fin, line)) {
        line = trim(line);
        if (line.empty()) continue;

        if (line.rfind(".benchmark", 0) == 0) {  // starts with ".benchmark"
            if (in_bench) BenchList.push_back(cur); // push previous if weird format

            cur = Benchmark();
            in_bench = true;

            cur.name = trim(line.substr(string(".benchmark").size()));
            if (cur.name.empty()) cur.name = "noname";

        } else if (line == ".end") {
            if (in_bench) {
                BenchList.push_back(cur);
                cur = Benchmark();
                in_bench = false;
            }

        } else {
            // address line
            if (!in_bench) continue; // ignore addresses outside .benchmark... .end

            if ((int)line.size() != Address_bits)
                throw runtime_error("Address length != Address_bits: " + line);

            cur.addr_str.push_back(line);               // keep string
            cur.addr_val.push_back(parse_binary_string(line)); // convert to number
            Total_accesses++;
        }
    }

}

/* =========================================================
   CORE: Index Calculator
   getIdx(): build index from Mask bits (compressed)
   Example: Mask picks bits {7,4,2}, then index = addr[7]addr[4]addr[2]
   ========================================================= */
// Mask indicates WHICH address bit positions are used as indexing bits.
// We compress those bits (from high->low) into a K-bit index number.
/* =========================================================
   getIdx(addr, Mask)  -> set index (0 ... Cache_sets-1)

   Mask tells us WHICH address bit positions are used for indexing.
   Important: index bits may be non-contiguous when --search is used.

   Implementation idea:
     - Scan address bits from MSB down to LSB.
     - Whenever Mask has a 1 at that bit position, append that bit to idx.
     - Result is a K-bit number (K = Indexing_bits).
   ========================================================= */
ull getIdx(ull addr, ull Mask) {
    ull idx = 0;

    for (int pos = Address_bits - 1; pos >= 0; pos--) { // scan high -> low
        if ((Mask >> pos) & 1ULL) {                     // if pos is an index bit
            idx = (idx << 1) | ((addr >> pos) & 1ULL);  // append that bit
        }
    }
    return idx; // should be 0..(2^K - 1)
}

/* =========================================================
   Clock replacement (second-chance)
   - if ref=0 => evict
   - if ref=1 => set to 0 and move on
   ========================================================= */
/* =========================================================
   clock_replacement(set) -> victim way index

   Clock (Second-Chance) algorithm in one set:
     while ref[clock_ptr] == 1:
         ref[clock_ptr] = 0   // give a second chance
         clock_ptr = (clock_ptr + 1) % A
     victim = clock_ptr
     clock_ptr = (clock_ptr + 1) % A  // advance after selecting
   ========================================================= */
int clock_replacement(cache_line &cache_set) {
    while (true) {
        int p = cache_set.clock_ptr;           // current hand position
        if (cache_set.ref[p] == 0) {           // found victim
            cache_set.clock_ptr = (p + 1) % Associativity;
            return p;
        } else {                                // second chance
            cache_set.ref[p] = 0;
            cache_set.clock_ptr = (p + 1) % Associativity;
        }
    }
}

/* =========================================================
   CORE: Cache Updater
   update_Cache(): one memory access
   returns 1 = hit, 0 = miss
   ========================================================= */
/* =========================================================
   update_Cache(addr, line, Mask) -> 1 if HIT, 0 if MISS

   This is the core per-access simulation step:
     1) Decode address into (set index, tag) using Mask.
     2) Search all ways in that set for a matching (valid && tag).
        - If found => HIT, set ref bit to 1 and return 1.
     3) If not found => MISS.
        - If an empty way exists, use it.
        - Otherwise choose a victim using clock_replacement().
     4) Fill the chosen way with the new tag and set ref=1.

   Note: 'line' parameter is unused here; it exists because some templates
   pass the line number of the trace, but we only need the address.
   ========================================================= */
int update_Cache(ull addr, int /*line*/, ull Mask) {
    ull idx = getIdx(addr, Mask);          // which set
    ull tag = getTag(addr, Mask);          // which tag

    cache_line &set = Cache[idx];          // reference to that set

    // 1) HIT check: tag match in any valid way
    for (int w = 0; w < Associativity; w++) {
        if (set.valid[w] && set.tag[w] == tag) {
            set.ref[w] = 1;                // mark as recently used
            return 1;                      // hit
        }
    }

    // 2) MISS: find empty way first
    int victim = -1;
    for (int w = 0; w < Associativity; w++) {
        if (!set.valid[w]) {               // empty spot
            victim = w;
            break;
        }
    }

    // 3) if full, use Clock
    if (victim == -1) victim = clock_replacement(set);

    // 4) fill/replace
    set.valid[victim] = 1;
    set.tag[victim] = tag;
    set.ref[victim] = 1;

    return 0;                              // miss
}

/* =========================================================
   LSB mask: the normal cache indexing bits = [O ... O+K-1]
   ========================================================= */
/* ---------------------------------------------------------
   lsb_mask(): build the classic contiguous index-bit Mask
   Index bits are [Offset_bits ... Offset_bits+Indexing_bits-1].
   --------------------------------------------------------- */
static ull lsb_mask() {
    ull mask = 0;
    for (int b = Offset_bits; b <= Offset_bits + Indexing_bits - 1; b++) {
        mask |= (1ULL << b);               // set bit b in mask
    }
    return mask;
}

/* count total misses for a given Mask */
static unsigned long long simulate_misses(ull Mask) {
    unsigned long long miss = 0;

    for (size_t bi = 0; bi < BenchList.size(); bi++) {
        const Benchmark &bm = BenchList[bi];

        reset_cache();                      // each benchmark runs from empty cache

        for (size_t i = 0; i < bm.addr_val.size(); i++) {
            if ((i & 4095ULL) == 0 && time_up()) {  // check every 4096 accesses
                g_stop_search = true;
                return ~0ULL; // make this mask look terrible
            }
            int hit = update_Cache(bm.addr_val[i], (int)i, Mask);
            if (!hit) miss++;
        }

    }
    return miss;
}

/* nCr with a cutoff (so search doesn't blow up) */
static unsigned long long nCr_clamp(int n, int r, unsigned long long limit) {
    if (r < 0 || r > n) return 0;
    r = min(r, n - r);

    __int128 ans = 1;                       // bigger type to avoid overflow
    for (int i = 1; i <= r; i++) {
        ans = ans * (n - r + i) / i;        // compute combination step
        if (ans > limit) return limit + 1;  // stop early if too big
    }
    return (unsigned long long)ans;
}

/* =========================================================
   best_mask_simple():
   - try all combinations of K bits (from [O ... M-1])
   - pick the Mask with smallest miss count
   - BUT if too many combos, return LSB mask (safe)
   ========================================================= */
/* =========================================================
   best_mask_simple() -> chosen Mask for indexing

   Search strategy (exhaustive, but with a safety guard):
     - Candidate bit positions are [Offset_bits ... Address_bits-1].
       (We never choose offset bits because they are within a block.)
     - We need to choose exactly K = Indexing_bits of these positions.
     - For each combination, build Mask and compute total misses using
       simulate_misses(). Keep the Mask with the smallest miss count.

   Complexity guard:
     If C(numCandidates, K) is too large (above LIMIT), we skip the search
     and return lsb_mask() immediately. This is crucial for hidden cases.
   ========================================================= */
static ull best_mask_simple() {
    ull best = lsb_mask();                               // start with baseline

    // candidate bit positions that CAN be used for indexing:
    // skip offset bits, so start from Offset_bits
    vector<int> cand;
    for (int p = Offset_bits; p < Address_bits; p++)
        cand.push_back(p);

    int n = (int)cand.size();
    int k = Indexing_bits;

    const unsigned long long LIMIT = 50000; // safety for grading time
    unsigned long long combos = nCr_clamp(n, k, LIMIT);
    if (combos > LIMIT) {
        return best; // too many combinations -> just use LSB
    }

    // also guard by (combos * total_accesses)
    const unsigned long long WORK_LIMIT = 5000000ULL; // tune if needed
    __int128 work = (__int128)combos * (__int128)Total_accesses;
    if (work > WORK_LIMIT) {
        return best; // too expensive overall -> fallback to LSB
    }

    // start timer AFTER we know search is allowed
    g_search_start = std::chrono::steady_clock::now();
    g_stop_search = false;

    // baseline misses (only computed when we actually plan to search)
    unsigned long long best_miss = simulate_misses(best);


    ull cur_best = best;
    unsigned long long cur_best_miss = best_miss;

    // recursion helper (static struct avoids std::function)
    struct DFS {
        static void run(
            int start, int left,
            const vector<int> &cand,
            ull curMask,
            ull &cur_best,
            unsigned long long &cur_best_miss
        ) {
            // EARLY EXIT: stop recursion as soon as time is up
            if (g_stop_search || time_up()) { g_stop_search = true; return; }
            
            if (left == 0) {
                unsigned long long m = simulate_misses(curMask);
                if (m < cur_best_miss) {
                    cur_best_miss = m;
                    cur_best = curMask;
                }
                return;
            }

            int n = (int)cand.size();
            for (int i = start; i <= n - left; i++) {
                if (g_stop_search || time_up()) { g_stop_search = true; break; }

                run(i + 1, left - 1, cand,
                    curMask | (1ULL << cand[i]),
                    cur_best, cur_best_miss);

                if (g_stop_search) break;
            }

        }
    };

    DFS::run(0, k, cand, 0, cur_best, cur_best_miss);
    return cur_best;
}

/* =========================================================
   output(): produce index.rpt in required format
   ========================================================= */
/* =========================================================
   output(index.rpt, Mask)
   Runs the cache simulation for each benchmark and writes results:
     - prints which address bit positions were chosen as INDEX bits
     - for each benchmark: prints per-access HIT/MISS line
     - prints total hits/misses at the end
   ========================================================= */
void output(const string &path_rpt, ull Mask) {
    ofstream fout(path_rpt);
    static char outbuf[1 << 20];
    fout.rdbuf()->pubsetbuf(outbuf, sizeof(outbuf));

    if (!fout) throw runtime_error("Cannot open output file: " + path_rpt);

    // header
    fout << "Address bits: " << Address_bits << "\n";
    fout << "Block size: " << Block_size << "\n";
    fout << "Cache sets: " << Cache_sets << "\n";
    fout << "Associativity: " << Associativity << "\n\n";

    fout << "Offset bit count: " << Offset_bits << "\n";
    fout << "Indexing bit count: " << Indexing_bits << "\n";

    // print which address bit positions are used as index bits
    fout << "Indexing bits:";
    for (int pos = Address_bits - 1; pos >= 0; pos--) {
        if ((Mask >> pos) & 1ULL) fout << " " << pos;
    }
    fout << "\n\n";

    unsigned long long total_miss = 0;

    // simulate each benchmark and print hit/miss for each access
    for (size_t bi = 0; bi < BenchList.size(); bi++) {
        const Benchmark &bm = BenchList[bi];
        reset_cache();

        fout << ".benchmark " << bm.name << "\n";

        for (size_t i = 0; i < bm.addr_val.size(); i++) {
            int hit = update_Cache(bm.addr_val[i], (int)i, Mask);
            if (!hit) total_miss++;

            fout << bm.addr_str[i] << " " << (hit ? "hit" : "miss") << "\n";
        }

        fout << ".end\n\n";
    }

    fout << "Total cache miss count: " << total_miss << "\n";
}

/* =========================================================
   main(): command line interface
   ./project cache.org reference.lst index.rpt [--lsb|--search]
   ========================================================= */
/* =========================================================
   main() program flow
     1) Parse config + trace files
     2) Decide Mask based on mode:
          --lsb    => lsb_mask()
          --search => best_mask_simple() (may fallback to lsb_mask())
     3) Produce index.rpt by running output()
   ========================================================= */
int main(int argc, char **argv) {
    ios::sync_with_stdio(false);
    cin.tie(nullptr);

    // Must have 3 file args, optional 4th mode arg
    if (argc != 4 && argc != 5) {
        cerr << "Usage: ./project <cache.org> <reference.lst> <index.rpt> [--lsb|--search]\n";
        return 1;
    }

    try {
        parse_cache_config(argv[1]);   // read cache settings
        parse_reference_list(argv[2]); // read benchmarks + addresses

        string mode = "--search";         // default = search
        if (argc == 5) mode = argv[4];

        ull bestMask;
        if (mode == "--lsb" || mode == "lsb") {
            bestMask = lsb_mask();           // always fast
        } else if (mode == "--search" || mode == "search") {
            bestMask = best_mask_simple();   // search (but might fallback to LSB)
        } else {
            throw runtime_error("Unknown option: " + mode);
        }

        output(argv[3], bestMask);     // write index.rpt
        return 0;

    } catch (const exception &e) {
        cerr << "Error: " << e.what() << "\n";
        return 1;
    }
}
