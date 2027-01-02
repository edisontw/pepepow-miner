/* Research-only hybrid probe. The pinned Core supplies the exact nonlinear
 * terms and independent full-digest comparison. */
#include <errno.h>
#include <fenv.h>
#include <inttypes.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#ifndef PEPEPOW_CORE_HOOHASH_C_PATH
#error "A pinned Core source path is required"
#endif
#include PEPEPOW_CORE_HOOHASH_C_PATH

#define Q28_SCALE (UINT64_C(1) << 28)
#define Q28_MODULUS (UINT64_C(1) << 38)
#define Q28_LIMIT UINT64_C(5497558138)
#define Q28_MAX_TERM 80000.0

enum uncertainty { CERTIFIED = 0, BRANCH = 1, ROW = 2, RANGE = 3 };

/* Only the simple branch uses Q28. UINT64_MAX marks an unsupported term. */
static uint64_t simple_q28[4096][16];

static void prepare_simple_q28(const double matrix[64][64]) {
    for (unsigned cell = 0; cell < 4096; ++cell) {
        for (unsigned nibble = 0; nibble < 16; ++nibble) {
            const double term = matrix[cell / 64][cell % 64] * 0.0001 * (double)nibble;
            simple_q28[cell][nibble] = !isfinite(term) || signbit(term) || term >= 80000.0
                ? UINT64_MAX : (uint64_t)nearbyint(ldexp(term, 28));
        }
    }
}

static int choose_interval(double low, double high, int *complex) {
    if (!isfinite(low) || !isfinite(high) || low < 0.0 || high < low) return 0;
    const double a = low / 1024.0, b = high / 1024.0;
    const double base = floor(a);
    if (base != floor(b)) return 0;
    if (b - base <= 0.02) { *complex = 1; return 1; }
    if (a - base > 0.02) { *complex = 0; return 1; }
    return 0;
}

static void first_hash(const uint8_t *data, size_t length, uint8_t out[32]) {
    blake3_hasher state;
    blake3_hasher_init(&state);
    blake3_hasher_update(&state, data, length);
    blake3_hasher_finalize(&state, out, 32);
}

/* Each interval encloses the strict rounded binary64 product. Any ambiguity
 * falls back for the entire nonce before a digest is published. */
static enum uncertainty certified_digest(const double matrix[64][64],
                                          const uint8_t header[80], uint8_t out[32]) {
    uint8_t first[32], mixed[32], row_bytes[64], final[32];
    double selector_low = 0.0, selector_high = 0.0;
    first_hash(header, 80, first);
    uint32_t xor_word = 0;
    for (unsigned i = 0; i < 8; ++i) xor_word ^= read_uint32_be(first + 4 * i);
    const double nonce_low = (double)(read_uint32_le(header + 76) & 255U);

    for (unsigned row = 0; row < 64; ++row) {
        double low = 0.0, high = 0.0;
        for (unsigned col = 0; col < 64; ++col) {
            int complex;
            if (!choose_interval(selector_low, selector_high, &complex)) return BRANCH;
            const unsigned nibble = (col & 1U) ? (first[col / 2] & 15U) : (first[col / 2] >> 4);
            const double v = (double)nibble;
            double term_low, term_high;
            if (complex) {
                const double input = matrix[row][col] * (double)xor_word * v + nonce_low;
                const double term = SafeComplexTransform(input) * v * 1234.0;
                if (!isfinite(term) || signbit(term) || term >= 80000.0 ||
                    (nibble == 0 && term != 0.0)) return RANGE;
                term_low = term_high = term;
            } else {
                const uint64_t q = simple_q28[row * 64 + col][nibble];
                if (q == UINT64_MAX) return RANGE;
                const double rounded = ldexp((double)q, -28);
                /* RNE is within half a Q28 tick. A zero nibble is exact. */
                const double radius = nibble ? 0x1p-29 : 0.0;
                term_low = fmax(0.0, rounded - radius);
                term_high = rounded + radius;
            }
            /* Widen after each addition to cover binary64 rounding. */
            low = fmax(0.0, nextafter(low + term_low, -INFINITY));
            high = nextafter(high + term_high, INFINITY);
            selector_low = low;
            selector_high = high;
        }
        if (!isfinite(high) || high >= 0x1p53) return RANGE;
        if (floor(low) != floor(high)) return ROW;
        row_bytes[row] = (uint8_t)(uint64_t)floor(low);
    }
    for (unsigned i = 0; i < 32; ++i)
        mixed[i] = first[i] ^ (uint8_t)(row_bytes[2*i] + row_bytes[2*i+1]);
    first_hash(mixed, 32, final);
    for (unsigned i = 0; i < 32; ++i) out[i] = final[31-i];
    return CERTIFIED;
}

static int nibble_hex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int parse_u32(const char *s, uint32_t *out) {
    char *end;
    if (!*s) return 0;
    for (const char *p = s; *p; ++p) if (*p < '0' || *p > '9') return 0;
    errno = 0;
    const unsigned long long value = strtoull(s, &end, 10);
    if (errno || *end || value > UINT32_MAX) return 0;
    *out = (uint32_t)value;
    return 1;
}

static int meets(const uint8_t digest[32], unsigned bits) {
    for (unsigned i = 0; i < bits; ++i)
        if (digest[31 - i/8] & (1U << (7 - i%8))) return 0;
    return 1;
}

static void print_hex(FILE *f, const uint8_t *bytes, unsigned count) {
    for (unsigned i = 0; i < count; ++i) fprintf(f, "%02x", bytes[i]);
}

int main(int argc, char **argv) {
    uint8_t header[80], seed[32];
    uint32_t start, count;
    if (argc != 9 || strcmp(argv[1], "--header-hex") || strlen(argv[2]) != 160 ||
        strcmp(argv[3], "--nonce-start") || !parse_u32(argv[4], &start) ||
        strcmp(argv[5], "--nonce-count") || !parse_u32(argv[6], &count) ||
        !count || count > 10000 || (uint64_t)start + count > (UINT64_C(1) << 32) ||
        strcmp(argv[7], "--output") || fegetround() != FE_TONEAREST) {
        fprintf(stderr, "invalid arguments or rounding mode\n"); return 64;
    }
    for (unsigned i = 0; i < 80; ++i) {
        int high = nibble_hex(argv[2][2*i]), low = nibble_hex(argv[2][2*i+1]);
        if (high < 0 || low < 0) { fprintf(stderr, "invalid header\n"); return 64; }
        header[i] = (uint8_t)((high << 4) | low);
    }
    const int stdout_stream = strcmp(argv[8], "-") == 0;
#ifdef _WIN32
    if (stdout_stream && _setmode(_fileno(stdout), _O_BINARY) == -1) return 1;
#endif
    FILE *stream = stdout_stream ? stdout : fopen(argv[8], "wbx");
    FILE *report = stdout_stream ? stderr : stdout;
    if (!stream) { perror("output"); return 1; }
    memset(header + 76, 0, 4);
    first_hash(header, 80, seed);
    double matrix[64][64];
    generateHoohashMatrix(seed, matrix);
    prepare_simple_q28(matrix);
    uint32_t reasons[4] = {0}, positives[3] = {0};
    const unsigned bits[3] = {4, 8, 12};
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t nonce = start + i;
        for (unsigned j = 0; j < 4; ++j) header[76+j] = (uint8_t)(nonce >> (8*j));
        uint8_t expected[32], actual[32];
        hoohashv110(header, 80, expected);
        const enum uncertainty reason = certified_digest(matrix, header, actual);
        ++reasons[reason];
        if (reason != CERTIFIED) memcpy(actual, expected, 32);
        if (memcmp(expected, actual, 32) != 0) {
            fprintf(stderr, "certified mismatch nonce=%" PRIu32 " header=", nonce);
            print_hex(stderr, header, 80); fprintf(stderr, " expected="); print_hex(stderr, expected, 32);
            fprintf(stderr, " actual="); print_hex(stderr, actual, 32); fprintf(stderr, "\n");
            fclose(stream); return 1;
        }
        for (unsigned j = 0; j < 3; ++j) positives[j] += meets(actual, bits[j]);
        if (fwrite(actual, 1, 32, stream) != 32) { fclose(stream); return 1; }
    }
    if (fclose(stream) != 0) return 1;
    fprintf(report, "{\"count\":%" PRIu32 ",\"certified\":%" PRIu32 ",\"branch_fallback\":%" PRIu32
           ",\"row_fallback\":%" PRIu32 ",\"range_fallback\":%" PRIu32
           ",\"mismatches\":0,\"target_positives\":[%" PRIu32 ",%" PRIu32 ",%" PRIu32 "]}\n",
           count, reasons[0], reasons[1], reasons[2], reasons[3], positives[0], positives[1], positives[2]);
    return 0;
}
