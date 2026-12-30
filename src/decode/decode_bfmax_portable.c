/* BFmax decoder: portable kernels (plain C, no intrinsics).
 *
 * Same algorithm and same tie-breaking as decode_bfmax_avx2.c, so the two
 * implementations return identical error vectors.
 */

#include "decode_bfmax_internal.h"

void bfmax_compute_upc_port(IN OUT bfmax_state_t *st)
{
  bfmax_compute_upc_common(st);
}

uint8_t bfmax_max_port(IN const bfmax_state_t *st)
{
  uint8_t mx = 0;
  for(size_t i = 0; i < BFMAX_N_BITS; i++) {
    mx = (st->upc[i] > mx) ? st->upc[i] : mx;
  }
  return mx;
}

uint32_t bfmax_find_port(IN const bfmax_state_t *st, IN const uint8_t mx)
{
  for(uint32_t i = 0; i < BFMAX_N_BITS; i++) {
    if(st->upc[i] == mx) {
      return i;
    }
  }
  return (uint32_t)-1;
}

// sb[j] -= A[(j - pos) mod R_BITS]  (or += when !neg), returns max(sb[j])
//
// size_t indices and restrict pointers let the compiler vectorize these loops
// (see bfmax_compute_upc_common()).
_INLINE_ uint8_t dense_update(IN OUT uint8_t *restrict sb,
                              IN const uint8_t *restrict A,
                              IN const size_t pos,
                              IN const int    neg,
                              IN uint8_t      mx)
{
  // j <  pos: (j - pos) mod R_BITS = R_BITS - pos + j
  // j >= pos: (j - pos) mod R_BITS = j - pos
  const uint8_t *restrict s1 = &A[R_BITS - pos];
  if(neg) {
    for(size_t j = 0; j < pos; j++) {
      sb[j] = (uint8_t)(sb[j] - s1[j]);
      mx    = (sb[j] > mx) ? sb[j] : mx;
    }
    for(size_t j = pos; j < R_BITS; j++) {
      sb[j] = (uint8_t)(sb[j] - A[j - pos]);
      mx    = (sb[j] > mx) ? sb[j] : mx;
    }
  } else {
    for(size_t j = 0; j < pos; j++) {
      sb[j] = (uint8_t)(sb[j] + s1[j]);
      mx    = (sb[j] > mx) ? sb[j] : mx;
    }
    for(size_t j = pos; j < R_BITS; j++) {
      sb[j] = (uint8_t)(sb[j] + A[j - pos]);
      mx    = (sb[j] > mx) ? sb[j] : mx;
    }
  }
  return mx;
}

uint8_t bfmax_update_port(IN OUT bfmax_state_t *st, IN const uint32_t flip)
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

  // 2) Minority sign -> scatter, majority -> dense table.
  //    Usual case (more rows become satisfied): dense -A, +2 on the rows that
  //    became unsatisfied. Otherwise: dense +A, -2 on the rows that became
  //    satisfied.
  const int       neg = cnt[1] <= cnt[0];
  const uint32_t *sr  = rows[neg];
  const uint32_t  ns  = cnt[neg];
  const uint8_t   d2  = neg ? 2 : (uint8_t)-2;

  // 3) Scatter
  for(uint32_t b2 = 0; b2 < N0; b2++) {
    uint8_t *upc_b2 = &st->upc[b2 * R_BITS];
    for(uint32_t i = 0; i < ns; i++) {
      for(uint32_t m = 0; m < D; m++) {
        uint32_t c = st->h[b2][m] + sr[i];
        c -= (c >= R_BITS) ? R_BITS : 0;
        upc_b2[c] = (uint8_t)(upc_b2[c] + d2);
      }
    }
  }

  // 4) Dense rotated table, fused with the max for the next iteration
  uint8_t mx = 0;
  for(uint32_t b2 = 0; b2 < N0; b2++) {
    mx = dense_update(&st->upc[b2 * R_BITS], st->A[b][b2], pos, neg, mx);
  }
  return mx;
}

// Naive update (no autocorrelation table), see BFMAX_NAIVE_UPDATE
uint8_t bfmax_update_port_naive(IN OUT bfmax_state_t *st, IN const uint32_t flip)
{
  const uint32_t b   = flip / R_BITS;
  const uint32_t pos = flip - (b * R_BITS);

  for(size_t k = 0; k < D; k++) {
    // Toggle the syndrome bit of row r
    size_t r = st->htr[b][k] + pos;
    r -= (r >= R_BITS) ? R_BITS : 0;
    const uint8_t s = (st->s[r] ^= 1);

    // Row r became unsatisfied: +1 on the columns that check it, else -1
    const uint8_t delta = s ? 1 : (uint8_t)-1;
    st->hw += s ? 1 : -1;

    for(size_t b2 = 0; b2 < N0; b2++) {
      uint8_t *upc_b2 = &st->upc[b2 * R_BITS];
      for(size_t m = 0; m < D; m++) {
        size_t c = st->h[b2][m] + r;
        c -= (c >= R_BITS) ? R_BITS : 0;
        upc_b2[c] = (uint8_t)(upc_b2[c] + delta);
      }
    }
  }

  // Full scan for the maximum of the next iteration
  return bfmax_max_port(st);
}
