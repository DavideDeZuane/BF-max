/* BFmax decoder: AVX2 kernels.
 *
 * Fast BF-max update: autocorrelation table for the dense part of the counter
 * update + scatter of the minority sign (see decode_bfmax_internal.h).
 * This file is compiled with -mavx2 (glob *_avx2.c in
 * cmake/compilation-flags.cmake). It uses at most AVX2 intrinsics.
 */

#include <immintrin.h>

#include "decode_bfmax_internal.h"

// The scatter indices are stored as uint16_t
bike_static_assert(BFMAX_N_BITS <= 65535, bfmax_uint16_scatter_indices);

// Unaligned load/store. Going through void * avoids -Wcast-align (clang).
#define LOADU(p)     _mm256_loadu_si256((const void *)(p))
#define STOREU(p, v) _mm256_storeu_si256((void *)(p), (v))

// Largest multiple of 32 not above R_BITS: the dense update of a block is
// vectorized up to here, the remaining R_BITS % 32 counters are scalar.
#define BFMAX_PV ((R_BITS / BYTES_IN_YMM) * BYTES_IN_YMM)

_INLINE_ uint8_t hmax_u8(IN const __m256i v)
{
  __m128i m =
    _mm_max_epu8(_mm256_castsi256_si128(v), _mm256_extracti128_si256(v, 1));
  m = _mm_max_epu8(m, _mm_srli_si128(m, 8));
  m = _mm_max_epu8(m, _mm_srli_si128(m, 4));
  m = _mm_max_epu8(m, _mm_srli_si128(m, 2));
  m = _mm_max_epu8(m, _mm_srli_si128(m, 1));
  return (uint8_t)_mm_cvtsi128_si32(m);
}

void bfmax_compute_upc_avx2(IN OUT bfmax_state_t *st)
{
  // Plain C, auto-vectorized by the compiler with the flags of this file
  bfmax_compute_upc_common(st);
}

// Max over the N0 * R_BITS real counters (padding excluded)
uint8_t bfmax_max_avx2(IN const bfmax_state_t *st)
{
  const uint8_t *upc = st->upc;
  __m256i        vm  = _mm256_setzero_si256();
  uint32_t       i   = 0;
  for(; i + 32 <= BFMAX_N_BITS; i += 32) {
    vm = _mm256_max_epu8(vm, LOADU(upc + i));
  }
  uint8_t m = hmax_u8(vm);
  for(; i < BFMAX_N_BITS; i++) {
    m = (upc[i] > m) ? upc[i] : m;
  }
  return m;
}

// First index whose counter equals mx
uint32_t bfmax_find_avx2(IN const bfmax_state_t *st, IN const uint8_t mx)
{
  const uint8_t *upc = st->upc;
  const __m256i  v   = _mm256_set1_epi8((char)mx);
  uint32_t       i   = 0;
  for(; i + 64 <= BFMAX_N_BITS; i += 64) {
    const __m256i  lo_v = LOADU(upc + i);
    const __m256i  hi_v = LOADU(upc + i + 32);
    const uint64_t lo =
      (uint32_t)_mm256_movemask_epi8(_mm256_cmpeq_epi8(lo_v, v));
    const uint64_t hi =
      (uint32_t)_mm256_movemask_epi8(_mm256_cmpeq_epi8(hi_v, v));
    const uint64_t m = lo | (hi << 32);
    if(m) {
      return i + (uint32_t)__builtin_ctzll(m);
    }
  }
  for(; i < BFMAX_N_BITS; i++) {
    if(upc[i] == mx) {
      return i;
    }
  }
  return (uint32_t)-1;
}

// sb[j] -= A[(j - pos) mod R_BITS]  (or += when !neg); returns running max
_INLINE_ __m256i dense_update(IN OUT uint8_t   *sb,
                              IN const uint8_t *A,
                              IN const uint32_t pos,
                              IN const int      neg,
                              IN __m256i        vmax,
                              IN OUT uint8_t   *smax)
{
  // j < pos reads A[R_BITS - pos + j]; the overrun into the wrap-around copy
  // of A is correct. j >= pos reads A[j - pos].
  const uint8_t *s1    = &A[R_BITS - pos];
  uint32_t       split = (pos + 31) & ~31U;
  if(split > BFMAX_PV) {
    split = BFMAX_PV;
  }
  uint32_t j = 0;
  if(neg) {
    for(; j < split; j += 32) {
      const __m256i x = _mm256_sub_epi8(LOADU(sb + j), LOADU(s1 + j));
      STOREU(sb + j, x);
      vmax = _mm256_max_epu8(vmax, x);
    }
    for(; j < BFMAX_PV; j += 32) {
      const __m256i x = _mm256_sub_epi8(LOADU(sb + j), LOADU(&A[j - pos]));
      STOREU(sb + j, x);
      vmax = _mm256_max_epu8(vmax, x);
    }
  } else {
    for(; j < split; j += 32) {
      const __m256i x = _mm256_add_epi8(LOADU(sb + j), LOADU(s1 + j));
      STOREU(sb + j, x);
      vmax = _mm256_max_epu8(vmax, x);
    }
    for(; j < BFMAX_PV; j += 32) {
      const __m256i x = _mm256_add_epi8(LOADU(sb + j), LOADU(&A[j - pos]));
      STOREU(sb + j, x);
      vmax = _mm256_max_epu8(vmax, x);
    }
  }
  // R_BITS % 32 tail, stays inside the block
  for(; j < R_BITS; j++) {
    uint32_t t = j + R_BITS - pos;
    t -= (t >= R_BITS) ? R_BITS : 0;
    sb[j] = neg ? (uint8_t)(sb[j] - A[t]) : (uint8_t)(sb[j] + A[t]);
    *smax = (sb[j] > *smax) ? sb[j] : *smax;
  }
  return vmax;
}

uint8_t bfmax_update_avx2(IN OUT bfmax_state_t *st, IN const uint32_t flip)
{
  const uint32_t b   = flip / R_BITS;
  const uint32_t pos = flip - (b * R_BITS);

  // 1) Toggle the D syndrome bits, split the rows by their new value
  uint32_t rows[2][D];
  uint32_t cnt[2] = {0, 0};
  for(uint32_t k = 0; k < D; k++) {
    uint32_t r = st->htr[b][k] + pos;
    r -= (r >= R_BITS) ? R_BITS : 0;
    const uint8_t s   = (st->s[r] ^= 1);
    rows[s][cnt[s]++] = r;
  }
  st->hw += (int32_t)cnt[1] - (int32_t)cnt[0];

  // 2) Minority sign -> scatter, majority -> dense table
  const int       neg = cnt[1] <= cnt[0];
  const uint32_t *sr  = rows[neg];
  const uint32_t  ns  = cnt[neg];
  const uint8_t   d2  = neg ? 2 : (uint8_t)-2;

  // 3a) All the scatter targets with AVX2 into a uint16_t buffer...
  const __m256i vR  = _mm256_set1_epi32(R_BITS);
  uint16_t     *idx = st->idx;
  uint32_t      n   = 0;
  for(uint32_t b2 = 0; b2 < N0; b2++) {
    const __m256i voff = _mm256_set1_epi32((int)(b2 * R_BITS));
    for(uint32_t i = 0; i < ns; i++) {
      const __m256i vr = _mm256_set1_epi32((int)sr[i]);
      for(uint32_t m = 0; m < BFMAX_D_PAD; m += 8) {
        __m256i c =
          _mm256_add_epi32(_mm256_load_si256((const void *)&st->h[b2][m]), vr);
        c = _mm256_min_epu32(c, _mm256_sub_epi32(c, vR)); // mod R_BITS
        c = _mm256_add_epi32(c, voff);
        const __m128i p = _mm_packus_epi32(_mm256_castsi256_si128(c),
                                           _mm256_extracti128_si256(c, 1));
        // lanes >= D are overwritten by the next row or ignored
        _mm_storeu_si128((void *)&idx[n + m], p);
      }
      n += D;
    }
  }
  // 3b) ...then a tight byte read-modify-write loop
  uint8_t *upc = st->upc;
  uint32_t i   = 0;
  for(; i + 4 <= n; i += 4) {
    upc[idx[i]] += d2;
    upc[idx[i + 1]] += d2;
    upc[idx[i + 2]] += d2;
    upc[idx[i + 3]] += d2;
  }
  for(; i < n; i++) {
    upc[idx[i]] += d2;
  }

  // 4) Dense rotated table, fused with the max for the next iteration
  __m256i vmax = _mm256_setzero_si256();
  uint8_t smax = 0;
  for(uint32_t b2 = 0; b2 < N0; b2++) {
    vmax = dense_update(&upc[b2 * R_BITS], st->A[b][b2], pos, neg, vmax, &smax);
  }
  const uint8_t mv = hmax_u8(vmax);
  return (mv > smax) ? mv : smax;
}
