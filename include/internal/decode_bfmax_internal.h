/* BFmax decoder: data layout and per-architecture method table.
 *
 * The structure mirrors the one of the BGF decoder (decode_internal.h):
 *   - src/decode/decode_bfmax.c           the algorithm, architecture agnostic
 *   - src/decode/decode_bfmax_portable.c  the kernels in plain C
 *   - src/decode/decode_bfmax_avx2.c      the kernels with AVX2 intrinsics
 * The kernels are selected at run time by bfmax_decode_ctx_init(), exactly as
 * decode_ctx_init() does for BGF.
 *
 * There is deliberately no AVX512 kernel: the hand-written code uses at most
 * AVX2. The compiler is still free to use AVX512 when auto-vectorizing if the
 * build targets a CPU that has it (see the MARCH option in
 * cmake/compilation-flags.cmake).
 *
 * Both implementations run the same algorithm (autocorrelation table for the
 * dense part of the counter update + scatter of the minority sign) and break
 * ties in the same way (first counter equal to the maximum), so for the same
 * input they return the same error vector bit by bit.
 */

#pragma once

#include "cpu_features.h"
#include "decoder_params.h"
#include "defs.h"
#include "types.h"
#include "utilities.h"

// BFMAX_NAIVE_UPDATE (CMake: -DBFMAX_NAIVE=ON, requires -DPORTABLE=ON):
// portable variant without the autocorrelation table. Every flip updates the
// counters directly: for each of the D toggled syndrome bits, +-1 on the
// N0 * D columns that check it (N0 * D * D byte updates per flip), then a full
// scan for the new maximum. It returns the same error vector as the other
// implementations and exists to measure the benefit of the table.
#if !defined(BFMAX_NAIVE_UPDATE)
#  define BFMAX_NAIVE_UPDATE 0
#endif

////////////////////////////////////////////////////////////////////////////////
// Sizes
////////////////////////////////////////////////////////////////////////////////
// Number of counters (one per column of H)
#define BFMAX_N_BITS (N0 * R_BITS)
// Counters buffer, padded to a multiple of a YMM register. The padding bytes
// are zero and are never read as counters.
#define BFMAX_UPC_LEN (DIVIDE_AND_CEIL(BFMAX_N_BITS, BYTES_IN_YMM) * BYTES_IN_YMM)
// Rows of the sparse representations, padded to a multiple of 8 uint32_t
#define BFMAX_D_PAD (DIVIDE_AND_CEIL(D, DWORDS_IN_YMM) * DWORDS_IN_YMM)
// Autocorrelation tables: R_BITS entries + 32 bytes of wrap-around copy
// (a 32 byte vector may straddle the rotation point) + slack.
#define BFMAX_A_LEN (R_BITS + 64)
// Scratch for the scatter indices of the AVX2 update (8 lanes at a time)
#define BFMAX_IDX_LEN ((N0 * D * BFMAX_D_PAD) + 32)

////////////////////////////////////////////////////////////////////////////////
// Decoder state
////////////////////////////////////////////////////////////////////////////////
// Everything the decoder touches lives in one struct, so the caller can wipe
// it with a single DEFER_CLEANUP (it is derived from the secret key).
typedef struct bfmax_state_s {
  // Not computed when BFMAX_NAIVE_UPDATE is set.
  // A[b][b2][t] = #{(k, m) : htr[b][k] + h[b2][m] == t (mod R_BITS)}.
  // Flipping bit p of block b changes the counter of column j of block b2 by
  // -A[b][b2][(j - p) mod R_BITS] (+2 for every row that becomes unsatisfied).
  ALIGN(BYTES_IN_YMM) uint8_t A[N0][N0][BFMAX_A_LEN];

  // htr[b][k]: positions of the ones in the first column of block b (wlist)
  // h[b][k]  : (R_BITS - htr[b][k]) mod R_BITS (first row of block b)
  // Lanes in [D, BFMAX_D_PAD) are zero.
  ALIGN(BYTES_IN_YMM) uint32_t htr[N0][BFMAX_D_PAD];
  ALIGN(BYTES_IN_YMM) uint32_t h[N0][BFMAX_D_PAD];

  // Unsatisfied parity-check counters, one byte per column
  ALIGN(BYTES_IN_YMM) uint8_t upc[BFMAX_UPC_LEN];

  // Syndrome, one byte (0/1) per bit, and its Hamming weight
  ALIGN(BYTES_IN_YMM) uint8_t s[R_BITS];
  int32_t hw;

  // Scratch buffer used only by the AVX2 update
  ALIGN(BYTES_IN_YMM) uint16_t idx[BFMAX_IDX_LEN];
} bfmax_state_t;

////////////////////////////////////////////////////////////////////////////////
// Shared scalar helpers (instantiated in every kernel file, so each copy is
// compiled - and possibly auto-vectorized - with the flags of that file)
////////////////////////////////////////////////////////////////////////////////

// upc[j] = sum_r s[r] * H[r][j], computed block by block from the sparse
// columns. Also clears the padding of the counters buffer.
_INLINE_ void bfmax_compute_upc_common(IN OUT bfmax_state_t *st)
{
  bike_memset(st->upc, 0, sizeof(st->upc));

  // - size_t indices: with uint32_t, (idx + j) may wrap around, so the compiler
  //   sees a gather instead of a contiguous access and does not vectorize.
  // - restrict: upc and s are distinct fields of *st, but the compiler can't
  //   prove that the byte stores to upc don't modify s.
  // Without these the inner loops are scalar (decoding about 2x slower).
  const uint8_t *restrict s = st->s;
  for(size_t b = 0; b < N0; b++) {
    uint8_t *restrict upc_b = &st->upc[b * R_BITS];
    for(size_t k = 0; k < D; k++) {
      const size_t idx  = st->htr[b][k];
      const size_t wrap = R_BITS - idx;
      for(size_t j = 0; j < wrap; j++) {
        upc_b[j] += s[idx + j];
      }
      for(size_t j = wrap; j < R_BITS; j++) {
        upc_b[j] += s[j - wrap];
      }
    }
  }
}

////////////////////////////////////////////////////////////////////////////////
// Kernels
////////////////////////////////////////////////////////////////////////////////
// compute_upc: fills st->upc from st->s.
// max        : largest counter.
// find       : index of the first counter equal to mx (mx must be present).
// update     : flips bit `flip` (in [0, N0 * R_BITS)) of the error: updates
//              st->s, st->hw and st->upc and returns the new largest counter.

void     bfmax_compute_upc_port(IN OUT bfmax_state_t *st);
uint8_t  bfmax_max_port(IN const bfmax_state_t *st);
uint32_t bfmax_find_port(IN const bfmax_state_t *st, IN uint8_t mx);
uint8_t  bfmax_update_port(IN OUT bfmax_state_t *st, IN uint32_t flip);
uint8_t  bfmax_update_port_naive(IN OUT bfmax_state_t *st, IN uint32_t flip);

#if defined(X86_64)
void     bfmax_compute_upc_avx2(IN OUT bfmax_state_t *st);
uint8_t  bfmax_max_avx2(IN const bfmax_state_t *st);
uint32_t bfmax_find_avx2(IN const bfmax_state_t *st, IN uint8_t mx);
uint8_t  bfmax_update_avx2(IN OUT bfmax_state_t *st, IN uint32_t flip);
#endif // X86_64

// BFmax methods struct (the BFmax counterpart of decode_ctx)
typedef struct bfmax_decode_ctx_st {
  void (*compute_upc)(IN OUT bfmax_state_t *st);
  uint8_t (*max)(IN const bfmax_state_t *st);
  uint32_t (*find)(IN const bfmax_state_t *st, IN uint8_t mx);
  uint8_t (*update)(IN OUT bfmax_state_t *st, IN uint32_t flip);
} bfmax_decode_ctx;

_INLINE_ void bfmax_decode_ctx_init(bfmax_decode_ctx *ctx)
{
  // With -DPORTABLE=ON, cpu_features_init() reports no x86 extension, so the
  // portable kernels are selected here as in every other dispatcher.
#if defined(X86_64)
  if(is_avx2_enabled()) {
    ctx->compute_upc = bfmax_compute_upc_avx2;
    ctx->max         = bfmax_max_avx2;
    ctx->find        = bfmax_find_avx2;
    ctx->update      = bfmax_update_avx2;
  } else
#endif
  {
    ctx->compute_upc = bfmax_compute_upc_port;
    ctx->max         = bfmax_max_port;
    ctx->find        = bfmax_find_port;
#if BFMAX_NAIVE_UPDATE
    ctx->update = bfmax_update_port_naive;
#else
    ctx->update = bfmax_update_port;
#endif
  }
}
