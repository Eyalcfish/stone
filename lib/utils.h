#pragma once
#include <cstdint>
#include <immintrin.h>

static inline bool calcTT(uint8_t input, uint64_t tt) {
    return (tt >> input) & 1ULL;
}

#if defined(__AVX2__)
// Evaluates a 6-input (or k<=6) LUT truth table across 32 parallel lanes in one __m256i.
// Each byte of v0..v5 must be 0x00 or 0x01. Returns 0x00 or 0x01 per byte lane.
static inline __m256i calcTT6_avx2_32(
    __m256i v0, __m256i v1, __m256i v2,
    __m256i v3, __m256i v4, __m256i v5,
    uint64_t tt
) {
    const __m256i bit_lut = _mm256_setr_epi8(
        1, 2, 4, 8, 16, 32, 64, static_cast<char>(128),
        1, 2, 4, 8, 16, 32, 64, static_cast<char>(128),
        1, 2, 4, 8, 16, 32, 64, static_cast<char>(128),
        1, 2, 4, 8, 16, 32, 64, static_cast<char>(128)
    );
    const __m256i ones = _mm256_set1_epi8(1);

    // bit_idx = v0 + 2*v1 + 4*v2  (in 0..7)
    __m256i v1_x2 = _mm256_add_epi8(v1, v1);
    __m256i v2_x2 = _mm256_add_epi8(v2, v2);
    __m256i v2_x4 = _mm256_add_epi8(v2_x2, v2_x2);
    __m256i bit_idx = _mm256_or_si256(_mm256_or_si256(v0, v1_x2), v2_x4);

    // byte_idx = v3 + 2*v4 + 4*v5 (in 0..7)
    __m256i v4_x2 = _mm256_add_epi8(v4, v4);
    __m256i v5_x2 = _mm256_add_epi8(v5, v5);
    __m256i v5_x4 = _mm256_add_epi8(v5_x2, v5_x2);
    __m256i byte_idx = _mm256_or_si256(_mm256_or_si256(v3, v4_x2), v5_x4);

    __m256i tt_vec = _mm256_set1_epi64x(static_cast<long long>(tt));
    __m256i sel_byte = _mm256_shuffle_epi8(tt_vec, byte_idx);
    __m256i bit_mask = _mm256_shuffle_epi8(bit_lut, bit_idx);
    __m256i hit = _mm256_and_si256(sel_byte, bit_mask);
    return _mm256_and_si256(_mm256_cmpeq_epi8(hit, bit_mask), ones);
}

// Generic k<=6 LUT evaluator across 32 parallel byte lanes (0x00 or 0x01 per lane).
static inline __m256i calcTTK_avx2_32(const __m256i* vals, uint8_t k, uint64_t tt) {
    const __m256i zero = _mm256_setzero_si256();
    __m256i v0 = (k > 0) ? vals[0] : zero;
    __m256i v1 = (k > 1) ? vals[1] : zero;
    __m256i v2 = (k > 2) ? vals[2] : zero;
    __m256i v3 = (k > 3) ? vals[3] : zero;
    __m256i v4 = (k > 4) ? vals[4] : zero;
    __m256i v5 = (k > 5) ? vals[5] : zero;
    return calcTT6_avx2_32(v0, v1, v2, v3, v4, v5, tt);
}
#endif
