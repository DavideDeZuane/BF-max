#include "decode.h"
#include "cleanup.h"
#include "decode_internal.h"
#include "gf2x.h"
#include "utilities.h"
#include "decode_helpers.h"

#define MAX_IT_PICKYFIX (ITER_MAX_PICKYFIX)
#define COUNTING_SORT_BUCKETS            (8)
#define COUNTING_LEVELS                  (3)
#define FIXFLIP_HEAD_N_FLIPS (55)

ALIGN(64) typedef struct fixflip_upc_s { uint8_t blocks[N0][R_QWORDS * 64]; } fixflip_upc_t;

typedef struct compressed_idx_dv_s {
    idx_t val[D];
} compressed_idx_dv_t;
typedef compressed_idx_dv_t compressed_idx_dv_ar_t[N0];

typedef struct fixflip_threshold_s {
    uint8_t threshold;
    uint8_t n_equal_threshold;
    uint32_t total_equal_threshold;
} fixflip_threshold_t;

#define LOG2(v)                                                      \
    ((v) <= 1                                                        \
         ? 0                                                         \
         : ((v) <= 2                                                 \
                ? 1                                                  \
                : ((v) <= 4                                          \
                       ? 2                                           \
                       : ((v) <= 8                                   \
                              ? 3                                    \
                              : ((v) <= 16                           \
                                     ? 4                             \
                                     : ((v) <= 32                    \
                                            ? 5                      \
                                            : ((v) <= 64             \
                                                   ? 6               \
                                                   : ((v) <= 128 ? 7 \
                                                                 : ((v) <= 256 ? 8 : 9)))))))))

void compute_syndrome(OUT syndrome_t *syndrome,
                      IN const pad_r_t *c0,
                      IN const pad_r_t *h0,
                      IN const decode_ctx *ctx)
{
  DEFER_CLEANUP(pad_r_t pad_s, pad_r_cleanup);

  gf2x_mod_mul(&pad_s, c0, h0);

  bike_memcpy((uint8_t *)syndrome->qw, pad_s.val.raw, R_BYTES);
  ctx->dup(syndrome);
}

_INLINE_ void recompute_syndrome(OUT syndrome_t *syndrome,
                                 IN const pad_r_t *c0,
                                 IN const pad_r_t *h0,
                                 IN const pad_r_t *pk,
                                 IN const e_t *e,
                                 IN const decode_ctx *ctx)
{
  DEFER_CLEANUP(pad_r_t tmp_c0, pad_r_cleanup);
  DEFER_CLEANUP(pad_r_t e0 = {0}, pad_r_cleanup);
  DEFER_CLEANUP(pad_r_t e1 = {0}, pad_r_cleanup);

  e0.val = e->val[0];
  e1.val = e->val[1];

  // tmp_c0 = pk * e1 + c0 + e0
  gf2x_mod_mul(&tmp_c0, &e1, pk);
  gf2x_mod_add(&tmp_c0, &tmp_c0, c0);
  gf2x_mod_add(&tmp_c0, &tmp_c0, &e0);

  // Recompute the syndrome using the updated ciphertext
  // (compute_syndrome already duplicates it: no second ctx->dup needed)
  compute_syndrome(syndrome, &tmp_c0, h0, ctx);
}

// Function:  unslice_upc
// ----------------------
//
// Converts a bitsliced representation of the UPCs to an array.
//
// Input Arguments
//  - upc_t *upc: UPC counters in bit-sliced format, as used by BIKE's original Additional
//                implementation
// Ouput Argument
//  - uint8_t upc_raw[]: An array where each of the R_BITS UPC counters for one of the N0 blocks
//                       will be stored.
//
// NOTICE: In total, there are 2*R_BITS UPC counters. Therefore, this function must be
// called N0 = 2 times.
//
// Byte i of the result = bit i of b (0 or 1). Carry-free: replicate b in the 8
// bytes, keep bit i in byte i, then move each byte's bit to position 0.
_INLINE_ uint64_t
spread_bits(uint8_t b) {
    const uint64_t y = ((uint64_t)b * 0x0101010101010101ULL) & 0x8040201008040201ULL;
    return ((y + 0x7F7F7F7F7F7F7F7FULL) >> 7) & 0x0101010101010101ULL;
}

// The counters of 8 columns are built at once: byte l of acc is the counter
// of column 8k + l (each slice j adds its bit with weight 2^j). The bits of
// the last byte beyond R_BITS are cleared, so upc_raw[R_BITS .. 8*R_BYTES)
// is zero, as with the original bit-by-bit loop.
_INLINE_ void
unslice_upc(OUT uint8_t *upc_raw, IN upc_t *upc) {
    for (size_t k = 0; k < R_BYTES; k++) {
        uint64_t acc = 0;
        for (uint32_t j = 0; j < SLICES; j++) {
            acc |= spread_bits(upc->slice[j].u.r.val.raw[k]) << j;
        }
        if (k == R_BYTES - 1) {
            acc &= (R_BITS % 8) ? ((1ULL << (8 * (R_BITS % 8))) - 1) : ~0ULL;
        }
        memcpy(&upc_raw[8 * k], &acc, sizeof(acc));  // little endian
    }
}

// Function:  get_upc
// ------------------
//
// Computes the UPC values for each of the 2*R_BITS bits given the syndrome and the secret key.
//
// Input Arguments
//  - syndrome_t *syndrome: The syndrome used to compute the UPC
//  - compressed_idx_dv_ar_t wlist: The secret sparse matrix H in compressed format
// Ouput Argument
//  - fixflip_upc_t *ff_upc: The UPC counters
//
// Implementation:
//      This function is adapted from BIKE's additional implementation.
//      First, it does the computations in bitsliced, as done by Tung Chou's QcBits
//      (https://eprint.iacr.org/2019/150).
//      Then we unslice the UPC values to each of the N0 blocks using the
//      unslice_upc function above.
//
// NOTICE: We preserved the comments from the function ctrs, by BIKE
// Additional Implementation's authors.
//
void
get_upc(OUT fixflip_upc_t *ff_upc,
        IN const syndrome_t *           syndrome,
        IN const compressed_idx_d_ar_t wlist,
        IN const decode_ctx * ctx
      ) {
    DEFER_CLEANUP(syndrome_t rotated_syndrome = {0}, syndrome_cleanup);
    DEFER_CLEANUP(upc_t upc, upc_cleanup);

    for (uint32_t i = 0; i < N0; i++) {
        // Comment from BIKE Additional Implementation:
        // UPC must start from zero at every iteration
        memset(&upc, 0, sizeof(upc));

        // Comment from BIKE Additional Implementation:
        // 1) Right-rotate the syndrome for every secret key set bit index
        //    Then slice-add it to the UPC array.
        for (size_t j = 0; j < D; j++) {
            ctx->rotate_right(&rotated_syndrome, syndrome, wlist[i].val[j]);
            ctx->bit_sliced_adder(&upc, &rotated_syndrome, LOG2_MSB(j + 1));
        }
        unslice_upc(ff_upc->blocks[i], &upc);
    }
}

// Function:  partial_count
// -----------------------
//
// Given a list of integers in {0, 1, ..., 7}, counts them into 8 buckets.
// The count is truncated after 255 occurrences. That is, if 1 appears
// 256 times or more, then count[1] will be equal to 255.
//
// Input Argument:
//  - uint16_t *reduced_upcs: The values in {0, ..., 7} to be counted
//
// Output Argument:
//  - uint8_t *counts: The array with the partial counts
//
// Implementation:
//      To perform the count in constant time, we use a 64bit integer variable `counters`.
//      Each block of 8 bits of `counters` represents one counting bucket.
//      Initially, counters == 0, that is:
//      counters = 0x00|0x00|0x00|0x00|0x00|0x00|0x00
//
//      Suppose reduced_upcs[0] = 3. Then we sum 0x01 << 3 to counters, obtaining
//      counters = 0x00|0x00|0x00|0x00|0x01|0x00|0x00
//
//      We must be careful not to overflow to the next block, when performing this sum.
//      Therefore, the value to be added
//
_INLINE_ void
partial_count(OUT uint8_t *counts, IN uint16_t *reduced_upcs) {
    uint64_t counters = 0;

    for (uint32_t index = 0; index < 2 * R_BITS; index++) {
        uint32_t tgt_col        = reduced_upcs[index];
        uint32_t valid_col_mask = 1 + secure_l32_mask(tgt_col, COUNTING_SORT_BUCKETS);

        // BE CAREFUL: We assume the CPU uses a barrel shifter, otherwise tgt_col, which
        // is sensible, may leak.
        // tgt_col is 0xFF for the counters outside the range: reduce the shift
        // modulo 64 (what x86 does in hardware) to avoid undefined behaviour;
        // the value is masked out by valid_col_mask anyway.
        const uint32_t shift = (tgt_col * COUNTING_SORT_BUCKETS) & 63;
        uint8_t val = counters >> shift;

        uint32_t not_FF_mask = ~(secure_cmp32(val, 0xFF));

        // Convert 32 bits mask to 64 bits
        uint64_t mask = (uint32_t)((valid_col_mask & not_FF_mask) + 1U) - 1ULL;

        counters += (uint64_t)(mask << shift);
    }
    for (uint32_t i = 0; i < COUNTING_SORT_BUCKETS; i++) {
        counts[i] = (uint8_t)(counters >> i * COUNTING_SORT_BUCKETS);
    }
}

_INLINE_ uint8_t
upc_for_index(fixflip_upc_t *ff_upc, uint32_t index) {
    return ff_upc->blocks[index / R_BITS][index % R_BITS];
}

_INLINE_ void
decompress_e(OUT uint8_t e_decomp[], IN e_t *e) {
    for (uint32_t i = 0; i < N0; i++) {
        for (uint32_t j = 0; j < R_BYTES; j++) {
            size_t nblocks = j < (R_BYTES - 1) ? 8 : R_BITS % 8;
            for (uint32_t k = 0; k < nblocks; k++) {
                e_decomp[i * R_BITS + j * 8 + k] = (e->val[i].raw[j] >> k) % 2;
            }
        }
    }
}

_INLINE_ void
compress_e(OUT e_t *e, IN uint8_t e_decomp[]) {
    for (uint32_t i = 0; i < N0; i++) {
        for (uint32_t j = 0; j < R_BYTES; j++) {
            e->val[i].raw[j] = 0;

            size_t nblocks = j < (R_BYTES - 1) ? 8 : R_BITS % 8;
            for (uint32_t k = 0; k < nblocks; k++) {
                e->val[i].raw[j] |= (e_decomp[i * R_BITS + j * 8 + k] << k);
            }
        }
    }
}

/* Performs a partial counting sort over reduced_upcs in ff_upc and stores the
 * sorting counters in counts. The resolution of the counting sort is given
 * by parameter n_counting_step, where n_counting_step = 0 is equal to the
 * lowest resolution.
 */
void
reduce_upcs_then_count(OUT uint8_t *counts,
                       IN fixflip_upc_t *ff_upc,
                       IN uint32_t       base,
                       IN uint32_t       step) {

    uint16_t reduced_upcs[2 * R_BITS] = {0};
    uint32_t division_by_step_shift   = LOG2(step);

    // This loop is responsible for reducing the UPC counters. That is, it will take
    // an UPC in {0, 1, ..., 255} to {0, 1, ..., 7}.
    // The rule for this reduction depends on base and
    // Block by block: avoids a division and a modulo per counter
    uint32_t index = 0;
    for (uint32_t blk = 0; blk < N0; blk++) {
        const uint8_t *upcs = ff_upc->blocks[blk];
        for (uint32_t j = 0; j < R_BITS; j++, index++) {
            uint8_t reduced_upc = upcs[j];

            uint8_t greater_mask = ~secure_l32_mask(base + step * 8 - 1, reduced_upc);
            uint8_t lower_mask   = ~secure_l32_mask(reduced_upc, base);

            reduced_upc -= base;
            reduced_upc = reduced_upc >> division_by_step_shift; // reduced_upc /= step;

            // if (reduced_upc > base + step * 8 || reduced_upc < base) reduced_upc = 0xFF;
            reduced_upc |= (lower_mask | greater_mask);

            reduced_upcs[index] = reduced_upc;
        }
    }
    partial_count(counts, reduced_upcs);
}


// Function:  find_threshold_bucket
// --------------------------------
//
// Given a list of counting buckets (counts) whose UPC ranges starts at a certain value (base),
// and a target number of flips (nflips), this function finds out which of the buckets contains
// the threshold.
//
// Suppose n_flips = 40 and counts is the following vector:
// counts = [10, 20, 30, 40, 40, 30, 20, 10]
//
// The function runs through counts in reversed order until it finds a number >= n_flips of
// counters. Therefore, in this case, the function returns Bucket 5.
//
// Input Arguments:
//  -uint8_t    counts[]: The values of the 8 counting buckets
//  -uint32_t   n_flips: The target number of flips
//
// Output Arguments:
//  -uint8_t *threshold_bucket: The bucket where the threshold lives
//  -uint32_t *n_gt_threshold: The current count of UPC counters that are greater than the
//                             maximum value in the range represented by the current
//                             threshold_bucket. (Remember that, on each call
//                             find_threshold_bucket, the resolution of the buckets in `counts`
//                             is increased by a factor of 8.)
//
_INLINE_ void
find_threshold_bucket(OUT uint8_t *threshold_bucket,
                      OUT uint32_t *n_gt_threshold,
                      IN uint8_t    counts[],
                      IN uint32_t   n_flips) {
    uint32_t sum                         = 0;
    uint32_t found_threshold_bucket_mask = 0;

    for (uint32_t k = 0; k < COUNTING_SORT_BUCKETS; k++) {
        // Runs through UPC buckets in reversed order
        uint8_t current_bucket = COUNTING_SORT_BUCKETS - 1 - k;

        // Sums the number counters of each bucket.
        // The idea is that the bucket where the threshold lives is the first one in which
        // sum + *n_gt_threshold >= n_flips, when buckets are accounted in reversed order.
        sum += counts[current_bucket];

        // Updates the threshold bucket only if ~found_threshold_bucket_mask
        *threshold_bucket = (current_bucket & (~found_threshold_bucket_mask)) |
                            (*threshold_bucket & found_threshold_bucket_mask);

        // This mask is equal to 0xFFFFFFFFFF only once in the loop
        uint32_t is_this_the_threshold_bucket_mask =
            (~secure_l32_mask(n_flips - 1, *n_gt_threshold + sum)) &
            (~found_threshold_bucket_mask);

        // Do not be fooled by the += below!
        // The value of *n_gt_threshold is updated exactly once, because it depends on
        // is_this_the_threshold_bucket_mask to be == 0xFFFFFFFF
        *n_gt_threshold += (sum - counts[current_bucket]) & is_this_the_threshold_bucket_mask;

        found_threshold_bucket_mask |= is_this_the_threshold_bucket_mask;
    }
}


// Function:  get_fixflip_threshold
// --------------------------------
//
// Finds the FixFlip threshold data used by fixflip_iter to flip a fixed number (n_flips) of bits.
// Remember that the FixFlip threshold data is defined not only by a threshold number, but by a
// pair: (tau, n_tau), which, in this implementation is represented by the type
// fixflip_threshold_t defined in fixflip.h as follows:
//      typedef struct fixflip_threshold_s {
//          uint8_t  threshold;                     // Represents threshold tau
//          uint8_t  n_equal_threshold;             // Represents n_tau
//      } fixflip_threshold_t;
//
//  Function fixflip_iter then flips n_flips bits doing the following:
//      - If the bit UPC counter is greater than `threshold`: flip the bit
//      - Flip only `n_equal_threshold` bits whose UPC counter is equal `threshold`
//
// Input Arguments:
//  - fixflip_upc_t *ff_upc: The UPC counter values
//  - uint32_t       n_flips: The number of bits to be flipped
//
// Output Argument:
//  - fixflip_threshold_t *ff_threshold: The fixflip threshold data to be used by fixflip_iter
//                                       when deciding which bits to flip.
//
//  Implementation:
//      This function performs COUNTING_LEVELS = 3 rounds of countings to find the threshold
//      values. In each level, the resolution of the counting buckets the search gets smaller. In
//      the first iteration each bucket represents a range of numbers, and by the last iteration
//      buckets represents only one number. The idea is that each iteration decides in which
//      bucket the threshold lives, and this bucket is expanded in the next iteration.
//
void
get_fixflip_threshold(OUT fixflip_threshold_t *ff_threshold,
                      IN fixflip_upc_t *ff_upc,
                      IN uint32_t       n_flips) {

    uint32_t base = 0;

    ff_threshold->threshold         = 0;
    ff_threshold->n_equal_threshold = 0;

    // This variable counts the number of elements in buckets that are greater than
    // the current threshold_bucket
    uint32_t n_gt_threshold = 0;

    // As described in the paper, the search for the threshold is done in COUNTING_LEVELS =
    // iterations. In each iteration, the algorithm expands the bucket of reduced counters where
    // the threshold should be in.
    for (int i = 0; i < COUNTING_LEVELS; i++) {

        uint8_t counts[COUNTING_SORT_BUCKETS] = {0};

        // The step size resolution is increased in each iteration, which narrows down the value
        // of the fixflip threshold.
        //
        // In particular, step = 8 ^ (COUNTING_LEVELS - 1 - i)
        //
        // That is:
        //      - when i = 0: step = 64
        //      - when i = 1: step = 8
        //      - when i = 2: step = 1

        uint32_t step = 1 << (3 * (COUNTING_LEVELS - 1 - i));

        // Get the reduced counters counted into the following 8 UPC buckets
        // Bucket 0: [base, base + step[
        // Bucket 1: [base + step, base + 2*step[
        //  ...,
        // Bucket 7: [base + 7*step, base + 8*step[
        reduce_upcs_then_count(counts, ff_upc, base, step);

        // Find out which of the 8 buckets above contains the threshold tau
        uint8_t threshold_bucket = 0;
        find_threshold_bucket(&threshold_bucket, &n_gt_threshold, counts, n_flips);

        // Move base to the start of the bucket where the threshold lives
        base += threshold_bucket * step;

        #if defined(USE_RANDOMIZED_SELECTION_OF_EQ_THRESHOLD_BITS) && (N_FLIP_FLAGS_BLOCKS <= 4)
        // For levels 1 and 3, we can extract Ntau from the last buckets
            if (i == COUNTING_LEVELS - 1) {
                for (uint32_t k = 0; k < COUNTING_SORT_BUCKETS; k++) {
                    uint32_t count = counts[k];
                    uint32_t right_bucket = -secure_cmp32(k, threshold_bucket);
                    ff_threshold->total_equal_threshold = (count & right_bucket) |
                        (ff_threshold->total_equal_threshold & ~right_bucket);
                }
            }
        #endif

    }
    ff_threshold->threshold         = base;

#if defined(USE_RANDOMIZED_SELECTION_OF_EQ_THRESHOLD_BITS)

    #if (N_FLIP_FLAGS_BLOCKS > 4)
        ff_threshold->total_equal_threshold = compute_total_equal_threshold(ff_upc, ff_threshold->threshold);
    #endif

    uint32_t lower_than_2kappa_mask = secure_l32_mask(N_FLIP_FLAGS_BLOCKS*64 - 1,
                                                      ff_threshold->total_equal_threshold);

    ff_threshold->n_equal_threshold = (n_flips - n_gt_threshold) & lower_than_2kappa_mask;
#else

    ff_threshold->n_equal_threshold = n_flips - n_gt_threshold;

#endif



}


#ifdef USE_RANDOMIZED_SELECTION_OF_EQ_THRESHOLD_BITS


uint32_t
update_next32_flags(uint64_t eq_flip_flags[N_FLIP_FLAGS_BLOCKS],
                    uint32_t current_eq_weight) {

    uint32_t flip_block = current_eq_weight >> 6; // Division by 64.
    uint32_t flip_offset = current_eq_weight - flip_block*64;
    uint32_t next_32_flags = 0;
    for (uint32_t k = 0; k < N_FLIP_FLAGS_BLOCKS; k++) {

        uint64_t tmp_next_64_flags = eq_flip_flags[k] >> flip_offset;

        // We don't need to hide k!
        if (k < N_FLIP_FLAGS_BLOCKS - 1) {
            tmp_next_64_flags |= eq_flip_flags[k + 1] << (64 - flip_offset);
        }

        // Use condition mask to update next_16_flags if we are in the right block.
        uint32_t right_block_mask = -secure_cmp32(flip_block, k);
        next_32_flags = (tmp_next_64_flags & right_block_mask) | (next_32_flags & ~right_block_mask);
    }

    return next_32_flags;
}


uint32_t
get_randomized_eq_flip_mask(uint32_t next_32_flags,
                            uint32_t *base,
                            uint32_t *current_eq_weight,
                            uint64_t eq_threshold_mask) {

    uint32_t out = (next_32_flags >> *base) & 1 & eq_threshold_mask;

    *current_eq_weight += eq_threshold_mask;
    *base += eq_threshold_mask;

    return out;
}

uint32_t
flip_worst_fit_indexes(OUT e_t *e, IN fixflip_upc_t *ff_upc, IN uint32_t n_flips) {
    DEFER_CLEANUP(uint32_t vals[D + 1] = {0}, vals_cleanup);

    fixflip_threshold_t ff_threshold = {0};
    get_fixflip_threshold(&ff_threshold, ff_upc, n_flips);

    uint8_t e_decomp[2 * R_BITS] = {0};
    decompress_e(e_decomp, e);

    uint32_t total_upc_counters_eq_threshold = ff_threshold.total_equal_threshold;
    uint64_t eq_flip_flags[N_FLIP_FLAGS_BLOCKS] = {0};
    init_eq_flip_flags(eq_flip_flags, &ff_threshold);
    secure_shuffle_eq_flip_flags(eq_flip_flags, &ff_threshold, total_upc_counters_eq_threshold);
    uint32_t current_eq_weight = 0;

    // The two variables bellow count the number of UPC counters that are found to be
    // equal and greater than the FixFlip threshold computed by get_fixflip_threshold.
    uint32_t n_found_eq_thresh = 0;
    uint32_t n_found_gt_thresh = 0;
    // By the end of the loop, it is expected that:
    //      n_found_eq_thresh = ff_threshold.n_equal_threshold
    //      n_found_gt_thresh + n_found_eq_thresh = n_flips

    uint32_t next_32_flags = 0;
    uint32_t base = 0;

    // Runs through all the 2*R_BITS UPC counters
    for (uint32_t i = 0; i < 2 * R_BITS; i++) {
        uint8_t counter = upc_for_index(ff_upc, i);

        if (i % 32 == 0) {
            next_32_flags = update_next32_flags(eq_flip_flags, current_eq_weight);
            base = 0;
        }
        // mask_gt assumes the following values:
        //      0 if the current counter is <= ff_threshold.threshold
        //      1 otherwise.
        uint32_t mask_gt = 1 + secure_l32_mask(ff_threshold.threshold, counter);
        n_found_gt_thresh += mask_gt;

        // mask_eq assumes the following values:
        //      0 if current counter is == ff_threshold.threshold AND if
        //           n_found_eq_thresh < ff_threshold.n_equal_threshold
        //      1 otherwise.
        // Therefore, it controls if the corresponding index `i` will be chosen to
        // flipped, when its counter is equal to the FixFlip threshold.
        //
        // Remember that this is done because we cannot flip all bits whose counter is equal
        // to the threshold, because we risk flipping more than n_flips bits.
        uint32_t mask_eq = secure_cmp32(counter, ff_threshold.threshold);


        uint64_t eq_flip_mask = get_randomized_eq_flip_mask(next_32_flags,
                                                            &base,
                                                            &current_eq_weight,
                                                            mask_eq);

        n_found_eq_thresh += eq_flip_mask;
        e_decomp[i] ^= (mask_gt | eq_flip_mask);
    }
   //  assert(n_found_eq_thresh == ff_threshold.n_equal_threshold);
   //  assert(n_found_gt_thresh == n_flips - ff_threshold.n_equal_threshold);

    compress_e(e, e_decomp);

    return ff_threshold.threshold;
}


#if (N_FLIP_FLAGS_BLOCKS > 4)
uint32_t compute_total_equal_threshold(fixflip_upc_t *ff_upc, uint8_t threshold) {
    uint32_t total = 0;
    for (uint32_t index = 0; index < 2 * R_BITS; index++) {
        uint32_t upc = upc_for_index(ff_upc, index);
        total += secure_cmp32(upc, threshold);
    }
    return total;
}
#endif

#else


uint32_t
flip_worst_fit_indexes(OUT e_t *e, IN fixflip_upc_t *ff_upc, IN uint32_t n_flips) {
   //  uint32_t vals[D + 1] = {0};

    fixflip_threshold_t ff_threshold = {0};
    get_fixflip_threshold(&ff_threshold, ff_upc, n_flips);

    uint8_t e_decomp[2 * R_BITS] = {0};
    decompress_e(e_decomp, e);

    // The two variables bellow count the number of UPC counters that are found to be
    // equal and greater than the FixFlip threshold computed by get_fixflip_threshold.
    uint32_t n_found_eq_thresh = 0;
    uint32_t n_found_gt_thresh = 0;
    // By the end of the loop, it is expected that:
    //      n_found_eq_thresh = ff_threshold.n_equal_threshold
    //      n_found_gt_thresh + n_found_eq_thresh = n_flips

    // Runs through all the 2*R_BITS UPC counters, block by block (no division
    // and modulo per counter)
    uint32_t i = 0;
    for (uint32_t blk = 0; blk < N0; blk++) {
    for (uint32_t j = 0; j < R_BITS; j++, i++) {
        uint8_t counter = ff_upc->blocks[blk][j];

        // mask_gt assumes the following values:
        //      0 if the current counter is <= ff_threshold.threshold
        //      1 otherwise.
        uint32_t mask_gt = 1 + secure_l32_mask(ff_threshold.threshold, counter);
        n_found_gt_thresh += mask_gt;

        // mask_eq assumes the following values:
        //      0 if current counter is == ff_threshold.threshold AND if
        //           n_found_eq_thresh < ff_threshold.n_equal_threshold
        //      1 otherwise.
        // Therefore, it controls if the corresponding index `i` will be chosen to
        // flipped, when its counter is equal to the FixFlip threshold.
        //
        // Remember that this is done because we cannot flip all bits whose counter is equal
        // to the threshold, because we risk flipping more than n_flips bits.
        uint32_t mask_eq = secure_cmp32(counter, ff_threshold.threshold);
        mask_eq &= 1 + secure_l32_mask(n_found_eq_thresh, ff_threshold.n_equal_threshold);

        n_found_eq_thresh += mask_eq;
        e_decomp[i] ^= (mask_gt | mask_eq);
    }
    }
   //  assert(n_found_eq_thresh == ff_threshold.n_equal_threshold);
   //  assert(n_found_gt_thresh == n_flips - ff_threshold.n_equal_threshold);
    (void)n_found_gt_thresh; // only used by the assert above

    compress_e(e, e_decomp);

    return ff_threshold.threshold;
}

#endif

// Function: fixflip_iter
// ----------------------
//
//  Flips `n_flips` bits of a partial error vector `e` inplace. Additionally, the syndrome is
//  recomputed for the new value of `e` and `syndrome` is updated.
//
// Input arguments:
//  - split e_t *e: The partial error vector up to this point.
//  - syndrome_t *syndrome: The syndrome
//  - uint32_t n_flips: The number of bits to be flipped
//  - ct_t *ct: The ciphertext (used to recomputed the syndrome after flipping bits of e)
//  - sk_t *sk: The secret key (used to recomputed the syndrome after flipping bits of e)
//
// Output arguments:
//  - e_t *e: The partial error vectors after the nflips bits were flipped
//  - syndrome_t *syndrome: The recomputed syndrome for the new error vector `e`
//
ret_t
fixflip_iter(OUT e_t *e,
             OUT syndrome_t *  syndrome,
             IN const uint32_t n_flips,
             IN const ct_t *ct,
             IN const sk_t *sk,
             IN const pad_r_t  *c0,
             IN const pad_r_t *h0,
             IN const pad_r_t *pk,
             IN const decode_ctx * ctx) {

    (void)ct;

    fixflip_upc_t ff_upc;
    memset(&ff_upc, 0, sizeof(ff_upc));

    get_upc(&ff_upc, syndrome, sk->wlist, ctx);
    flip_worst_fit_indexes(e, &ff_upc, n_flips);

    recompute_syndrome(syndrome, c0, h0, pk, e, ctx);
    return SUCCESS;
}

// #    define THRESHOLD_COEFF0      13.530
// #    define THRESHOLD_COEFF1      0.0069722
#    define THRESHOLD_LOWER_LIMIT 36
_INLINE_ uint8_t
get_threshold(IN const syndrome_t *s) {
    bike_static_assert(sizeof(*s) >= sizeof(r_t), syndrome_is_large_enough);

    const uint32_t syndrome_weight = r_bits_vector_weight((const r_t *)s->qw);

    // The equations below are defined in BIKE's specification:
    // https://bikesuite.org/files/round2/spec/BIKE-Spec-Round2.2019.03.30.pdf
    // Page 20 Section 2.4.2
    uint8_t threshold = (THRESHOLD_COEFF0 + (THRESHOLD_COEFF1 * syndrome_weight)) / 100000000;
    threshold = threshold<THRESHOLD_LOWER_LIMIT ? THRESHOLD_LOWER_LIMIT : threshold;

    DMSG("    Thresold: %d\n", threshold);
    return threshold;
}

// Function: pickyflip_iter
// ----------------------
//
//  IMPORTANT NOTICE:
//  ================
//  TO IMPLEMENT pickyflip_iter, WE REUSED FUNCTION find_err1, ORIGINALLY IMPLEMENTED BY
//  Nir Drucker, Shay Gueron, and Dusan Kostic, AWS Cryptographic Algorithms Group.
//  (ndrucker@amazon.com, gueron@amazon.com, dkostic@amazon.com)
//  ===========================================================================
//
//
//  Flips `n_flips` bits of a partial error vector `e` inplace. Additionally, the syndrome is
//  recomputed for the new value of `e` and `syndrome` is updated.
//
// Input arguments:
//  - split e_t *e: The partial error vector up to this point.
//  - syndrome_t *syndrome: The syndrome
//  - uint8_t threshold_in: The UPC threshold for flipping a bit from 0 to 1
//  - uint8_t threshold_out: The UPC threshold for flipping a bit from 1 to 0
//  - ct_t *ct: The ciphertext (used to recomputed the syndrome after flipping bits of e)
//  - sk_t *sk: The secret key (used to recomputed the syndrome after flipping bits of e)
//
// Output arguments:
//  - e_t *e: The partial error vectors after the nflips bits were flipped
//  - syndrome_t *syndrome: The recomputed syndrome for the new error vector `e`
//
ret_t
pickyflip_iter(OUT e_t *e,
               IN syndrome_t *  syndrome,
               IN const uint8_t threshold_in,
               IN const uint8_t threshold_out,
               IN const ct_t *ct,
               IN const sk_t *sk,
               IN const pad_r_t  *c0,
               IN const pad_r_t *h0,
               IN const pad_r_t *pk,
               IN const decode_ctx * ctx) {
    DEFER_CLEANUP(syndrome_t rotated_syndrome = {0}, syndrome_cleanup);
    DEFER_CLEANUP(upc_t upc, upc_cleanup);

    (void)ct;

    e_t e_copy;
    memcpy(&e_copy, e, sizeof(*e));

   //  assert(threshold_in >= threshold_out);

    for (uint32_t i = 0; i < N0; i++) {
        // UPC must start from zero at every iteration
        memset(&upc, 0, sizeof(upc));

        // 1) Right-rotate the syndrome for every secret key set bit index
        //    Then slice-add it to the UPC array.
        for (size_t j = 0; j < D; j++) {
            ctx->rotate_right(&rotated_syndrome, syndrome, sk->wlist[i].val[j]);
            ctx->bit_sliced_adder(&upc, &rotated_syndrome, LOG2_MSB(j + 1));
        }

        // 2) Subtract the threshold from the UPC counters
        ctx->bit_slice_full_subtract(&upc, threshold_out); // threshold_in > threshold_out

        // 3) Update the errors vector.
        //    The last slice of the UPC array holds the MSB of the accumulated
        //    values minus the threshold. Every zero bit indicates a potential
        //    error bit.
        const r_t *last_slice_out = &(upc.slice[SLICES - 1].u.r.val);
        for (size_t j = 0; j < R_BYTES; j++) {
            const uint8_t sum_msb = (~last_slice_out->raw[j]);
            e->val[i].raw[j] ^= ((e_copy.val[i].raw[j]) & sum_msb);
        }
        e->val[i].raw[R_BYTES - 1] &= LAST_R_BYTE_MASK;

        // Now we have to consider the bits that are 0 to be flipped to 1.
        // This is controlled by theshold_in. Since upc was already
        // subtracted by threshold_out, we just need to subtract it by
        // (threshold_in - threshold_out)
        ctx->bit_slice_full_subtract(&upc, threshold_in - threshold_out);
        const r_t *last_slice_in = &(upc.slice[SLICES - 1].u.r.val);
        for (size_t j = 0; j < R_BYTES; j++) {
            const uint8_t sum_msb = (~last_slice_in->raw[j]);
            e->val[i].raw[j] ^= (~(e_copy.val[i].raw[j]) & sum_msb);
        }

        // Ensure that the padding bits (upper bits of the last byte) are zero so
        // they will not be included in the multiplication and in the hash
        // function.
        e->val[i].raw[R_BYTES - 1] &= LAST_R_BYTE_MASK;
    }

    recompute_syndrome(syndrome, c0, h0, pk, e, ctx);
    return SUCCESS;
}

// Function: decode_pickyfix
// ------------------------
//
//  The full decoding of an error vector, given a ciphertext. This is the entry
//  point of the contribution of our paper.
//
//  We propose this algorithm as a replacement for BGF. The reader is invited
//  to inspect the code for decode_bgf in decode/decode.c to see the similarities
//  (and differences) between the two.
//
//  Notice that: for each security level, a different number of flips is made
//  in the first iteration. This is defined by the constant FIXFLIP_HEAD_N_FLIPS.
//  Furthermore, notice that the threshold used by bitflip_iter is the same
//  as the one used in BGF, but in FixFlip, they are used at different times.
//
// Input arguments:
//  - syndrome_t *original_s: The target syndrome
//  - ct_t *ct: The ciphertext
//  - sk_t *sk: The secret key
//
// Output arguments:
//  - e_t *e: The error vector that will be recovered from the ciphertext
//
int
decode_pickyfix_inner(OUT e_t *e,
                IN const syndrome_t *original_s,
                IN const ct_t *ct,
                IN const sk_t *sk,
                IN const pad_r_t  *c0,
                IN const pad_r_t *h0,
                IN const pad_r_t *pk,
                IN const decode_ctx * ctx) {
    syndrome_t s;

    memset(e, 0, sizeof(*e));
    s = *original_s;

    for (int i = 0; i < MAX_IT_PICKYFIX; i++) {
        if (i == 0) {
            GUARD(fixflip_iter(e, &s, FIXFLIP_HEAD_N_FLIPS, ct, sk, c0, h0, pk, ctx));
            GUARD(pickyflip_iter(e, &s, get_threshold(&s), (D + 1) / 2, ct, sk, c0, h0, pk, ctx));
            GUARD(pickyflip_iter(e, &s, get_threshold(&s), (D + 1) / 2, ct, sk, c0, h0, pk, ctx));
        } else {
            GUARD(pickyflip_iter(e, &s, get_threshold(&s), (D + 1) / 2, ct, sk, c0, h0, pk, ctx));
        }
    }
    if (r_bits_vector_weight((r_t *)s.qw) > 0) {
        DMSG("    Weight of e: %lu\n",
             r_bits_vector_weight(&e->val[0]) + r_bits_vector_weight(&e->val[1]));
        DMSG("    Weight of syndrome: %lu\n", r_bits_vector_weight((r_t *)s.qw));
        BIKE_ERROR(E_DECODING_FAILURE);
    }

    return SUCCESS;
}


#ifdef USE_RANDOMIZED_SELECTION_OF_EQ_THRESHOLD_BITS

// Simple constant-time modulo computation. Hides both the numerator parts `ns` and `d`.
// See https://soatok.blog/2020/08/27/soatoks-guide-to-side-channel-attacks/
// for reference.
_INLINE_ uint32_t
secure_modulo_big_n(uint32_t ns[N_32_BIT_BLOCKS_FOR_RANDOM_BITS_FOR_FISHER_YATES], uint32_t d) {
    uint32_t valid_mask = ~secure_l32_mask(0, d);

    uint32_t r = 0;

    for (uint32_t b = 0; b < N_32_BIT_BLOCKS_FOR_RANDOM_BITS_FOR_FISHER_YATES; b++) {

        for (uint32_t _i = 0; _i < 32; _i++) {
            uint32_t i = 31 - _i;
            r = r << 1;
            uint32_t n_i = (ns[b] >> i) & 1;
            r &= ~1;
            r |= n_i;

            uint32_t swap = secure_l32_mask(r, d);
            uint32_t r_prime = r - d;

            r = (swap & r_prime) | (~swap & r);
        }
    }

    return (r & valid_mask) | (-1 & ~valid_mask);
}

void
init_eq_flip_flags(OUT uint64_t eq_flip_flags[N_FLIP_FLAGS_BLOCKS],
                       IN fixflip_threshold_t *ff_threshold) {

    uint32_t weight = ff_threshold->n_equal_threshold;

    for (uint32_t i = 0; i < N_FLIP_FLAGS_BLOCKS; i++) {
        eq_flip_flags[i] = 0;

        uint64_t mask_gt_64 = (1 + secure_l32_mask(weight, 64)) - 1ULL;
        uint64_t mask_gt_0 = (1 + secure_l32_mask(weight, 1)) - 1ULL;
        uint64_t mask_between_0_and_64 = mask_gt_0 & ~mask_gt_64;

        uint64_t final_block_value = (0xffffffffffffffff) >> (64 - weight);

        eq_flip_flags[i] = (mask_gt_64) | (final_block_value & mask_between_0_and_64);

        weight -= (64 & mask_gt_64) | (0 & ~mask_gt_64);
        weight = (0 & mask_between_0_and_64) | (weight & ~mask_between_0_and_64);
    }
}

// Max is not included
_INLINE_ uint32_t
secure_get_random_index(uint32_t min, uint32_t max) {

    uint32_t valid_mask = ~secure_l32_mask(min, max);

    uint32_t random_blocks[N_32_BIT_BLOCKS_FOR_RANDOM_BITS_FOR_FISHER_YATES] = {0};
    for (uint32_t b = 0; b < N_32_BIT_BLOCKS_FOR_RANDOM_BITS_FOR_FISHER_YATES; b++) {
        random_blocks[b] = rand();
    }
    uint32_t ret = min + secure_modulo_big_n(random_blocks, max - min);

    return (ret & valid_mask) | (min & ~valid_mask);
}

_INLINE_  void
secure_swap_hiding_index2(uint64_t eq_flip_flags[N_FLIP_FLAGS_BLOCKS],
                 uint32_t index1,
                 uint32_t index2,
                 uint64_t swap_flag) {

    // Remember that index1 does not need to be blinded
    uint64_t b1 = index1 / 64;
    uint64_t o1 = index1 % 64;
    uint64_t bit1 = (eq_flip_flags[b1] >> o1) & 1;
    eq_flip_flags[b1] &= ~((1ULL & swap_flag) << o1);

    // Now, we have to hide index2
    uint64_t b2 = index2 >> 6; // b2 = index2 % 64
    uint64_t o2 = index2 - (b2 * 64); // index2 % 64

    uint64_t bit2 = 0;
    for (uint32_t i = 0; i < N_FLIP_FLAGS_BLOCKS; i++) {
        uint64_t right_block_mask = (1ULL - secure_cmp32(i, b2)) - 1ULL;
        right_block_mask &= swap_flag;

        uint32_t bit = (eq_flip_flags[b2] >> o2) & 1;
        bit2 = (bit  & right_block_mask) | (bit2 & ~right_block_mask);

        eq_flip_flags[b2] &= (~(1ULL << o2) & right_block_mask) |
                                 (~right_block_mask);

        eq_flip_flags[b2] |= ((bit1 << o2) & right_block_mask);

    }
    eq_flip_flags[b1] |= (bit2 & swap_flag) << o1;
}

void
secure_shuffle_eq_flip_flags(OUT uint64_t eq_flip_flags[N_FLIP_FLAGS_BLOCKS],
                             IN fixflip_threshold_t *ff_threshold,
                             IN uint32_t total_upc_counters_eq_threshold) {

    for (uint32_t i = 0; i < FIXFLIP_HEAD_N_FLIPS; i++) {
        uint32_t random = secure_get_random_index(i, total_upc_counters_eq_threshold);
        uint64_t swap_flag = (1 + secure_l32_mask(ff_threshold->n_equal_threshold, i)) - 1UL;
        secure_swap_hiding_index2(eq_flip_flags, i, random, swap_flag);
    }
}

#endif

void decode_pickyfix_internal(OUT e_t *e, IN const ct_t *ct, IN const sk_t *sk)
{
   decode_ctx ctx;
   decode_ctx_init(&ctx);

   DEFER_CLEANUP(pad_r_t c0 = {0}, pad_r_cleanup);
   DEFER_CLEANUP(pad_r_t h0 = {0}, pad_r_cleanup);
   pad_r_t pk = {0};
 
   // Pad ciphertext (c0), secret key (h0), and public key (h)
   c0.val = ct->c0;
   h0.val = sk->bin[0];
   pk.val = sk->pk;
   
   DEFER_CLEANUP(syndrome_t s = {0}, syndrome_cleanup);
   DMSG("  Computing s.\n");
   compute_syndrome(&s, &c0, &h0, &ctx);

   ctx.dup(&s);
   
   bike_memset(e, 0, sizeof(*e));

   decode_pickyfix_inner(e,&s,ct,sk,&c0,&h0,&pk,&ctx);

}
