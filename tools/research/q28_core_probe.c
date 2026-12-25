/* Research-only conditional Q28 certificate. The pinned Core is included
 * unmodified so its matrix and nonlinear functions supply the term semantics. */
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

static int choose_branch(uint64_t q, uint64_t radius, int *complex) {
    if (q >= Q28_MODULUS || radius > q || radius >= Q28_MODULUS - q) return 0;
    if (q + radius <= Q28_LIMIT) { *complex = 1; return 1; }
    if (q - radius > Q28_LIMIT) { *complex = 0; return 1; }
    return 0;
}

static void first_hash(const uint8_t *data, size_t length, uint8_t out[32]) {
    blake3_hasher state;
    blake3_hasher_init(&state);
    blake3_hasher_update(&state, data, length);
    blake3_hasher_finalize(&state, out, 32);
}

/* Return a reason before publishing any digest if the interval is uncertain. */
static enum uncertainty certified_digest(const double matrix[64][64],
                                          const uint8_t header[80], uint8_t out[32]) {
    uint8_t first[32], mixed[32], row_bytes[64], final[32];
    uint64_t selector = 0, selector_radius = 0;
    first_hash(header, 80, first);
    uint32_t xor_word = 0;
    for (unsigned i = 0; i < 8; ++i) xor_word ^= read_uint32_be(first + 4 * i);
    const double nonce_low = (double)(read_uint32_le(header + 76) & 255U);

    for (unsigned row = 0; row < 64; ++row) {
        uint64_t sum = 0, radius = 0;
        for (unsigned col = 0; col < 64; ++col) {
            int complex;
            if (!choose_branch(selector, selector_radius, &complex)) return BRANCH;
            const unsigned nibble = (col & 1U) ? (first[col / 2] & 15U) : (first[col / 2] >> 4);
            const double v = (double)nibble;
            double term;
            if (complex) {
                const double input = matrix[row][col] * (double)xor_word * v + nonce_low;
                term = SafeComplexTransform(input) * v * 1234.0;
            } else {
                term = matrix[row][col] * 0.0001 * v;
            }
            if (!isfinite(term) || signbit(term) || term >= Q28_MAX_TERM ||
                (nibble == 0 && term != 0.0)) return RANGE;
            const uint64_t increment = (uint64_t)nearbyint(ldexp(term, 28));
            sum = (sum + increment) & (Q28_MODULUS - 1);
            radius += (nibble != 0);
            selector = sum;
            selector_radius = radius;
        }
        const uint64_t fraction = sum & (Q28_SCALE - 1);
        if (radius > fraction || radius >= Q28_SCALE - fraction) return ROW;
        row_bytes[row] = (uint8_t)(sum >> 28);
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
