/* BFmax decoder: the algorithm.
 *
 * At every iteration the bit with the largest number of unsatisfied parity
 * checks is flipped (ties: smallest index), until the syndrome is zero or
 * ITER_MAX_BFMAX flips have been done.
 *
 * This file is architecture agnostic: the heavy kernels (counters, max, find,
 * update) are reached through the bfmax_decode_ctx method table, which is
 * filled at run time with the AVX2 or the portable implementation, like the
 * decode_ctx of the BGF decoder in decode.c.
 */

#include "cleanup.h"
#include "decode.h"
#include "decode_bfmax_internal.h"
#include "decode_internal.h"
#include "gf2x.h"
#include "utilities.h"

_INLINE_ void bfmax_state_cleanup(IN OUT bfmax_state_t *st)
{
  secure_clean((uint8_t *)st, sizeof(*st));
}

// Per-key precomputation: sparse rows/columns and autocorrelation tables
// (about N0 * N0 * D * D byte increments). The tables are skipped by the
// naive variant, which does not use them.
_INLINE_ void bfmax_state_init(OUT bfmax_state_t *st, IN const sk_t *sk)
{
  bike_memset(st->htr, 0, sizeof(st->htr));
  bike_memset(st->h, 0, sizeof(st->h));

  for(uint32_t b = 0; b < N0; b++) {
    for(uint32_t k = 0; k < D; k++) {
      st->htr[b][k] = sk->wlist[b].val[k];
      st->h[b][k]   = (R_BITS - sk->wlist[b].val[k]) % R_BITS;
    }
  }

#if BFMAX_NAIVE_UPDATE
  return;
#endif

  bike_memset(st->A, 0, sizeof(st->A));

  for(uint32_t b = 0; b < N0; b++) {
    for(uint32_t b2 = 0; b2 < N0; b2++) {
      uint8_t *A = st->A[b][b2];
      for(uint32_t k = 0; k < D; k++) {
        for(uint32_t m = 0; m < D; m++) {
          uint32_t t = st->htr[b][k] + st->h[b2][m];
          t -= (t >= R_BITS) ? R_BITS : 0;
          A[t]++;
        }
      }
      // Wrap-around copy: a 32-byte load may straddle the rotation point
      bike_memcpy(A + R_BITS, A, BYTES_IN_YMM);
    }
  }
}

// s = c0 * h0, expanded to one byte per bit
_INLINE_ void bfmax_compute_syndrome(OUT bfmax_state_t *st,
                                     IN const ct_t     *ct,
                                     IN const sk_t     *sk)
{
  DEFER_CLEANUP(pad_r_t c0 = {0}, pad_r_cleanup);
  DEFER_CLEANUP(pad_r_t h0 = {0}, pad_r_cleanup);
  DEFER_CLEANUP(pad_r_t s = {0}, pad_r_cleanup);

  c0.val = ct->c0;
  h0.val = sk->bin[0];
  gf2x_mod_mul(&s, &c0, &h0);

  st->hw = 0;
  for(uint32_t i = 0; i < R_BITS; i++) {
    st->s[i] = (s.val.raw[i >> 3] >> (i & 7)) & 1;
    st->hw += st->s[i];
  }
}

_INLINE_ void toggle_error_bit(IN OUT e_t *e, IN const uint32_t flip)
{
  const uint32_t block = flip / R_BITS;
  const uint32_t bit   = flip - (block * R_BITS);
  e->val[block].raw[bit >> 3] ^= (uint8_t)(1U << (bit & 7));
}

void decode_bfmax_internal(OUT e_t *e, IN const ct_t *ct, IN const sk_t *sk)
{
  // Initialize the BFmax methods struct
  bfmax_decode_ctx ctx;
  bfmax_decode_ctx_init(&ctx);

  DEFER_CLEANUP(bfmax_state_t st, bfmax_state_cleanup);
  bfmax_state_init(&st, sk);

  DMSG("  Computing s.\n");
  bfmax_compute_syndrome(&st, ct, sk);
  ctx.compute_upc(&st);
  uint8_t mx = ctx.max(&st);

  bike_memset(e, 0, sizeof(*e));
  for(uint32_t iter = 0; (iter < (uint32_t)ITER_MAX_BFMAX) && (st.hw != 0);
      iter++) {
    const uint32_t flip = ctx.find(&st, mx);
    toggle_error_bit(e, flip);
    mx = ctx.update(&st, flip);
    DMSG("    Iteration: %u flip: %u hw(s): %d\n", iter, flip, st.hw);
  }
}
