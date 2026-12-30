/* Decoder compile-time parameters and the CSV description used by the
 * benchmark executables (tests/test_cc*.c, tests/test_dfr.c).
 *
 * This header is plain C (no intrinsics), so it can be included by the
 * portable code and by the benchmarks on any architecture. Every value can be
 * overridden at configure time with -DCOMPILER_DEFINE_<NAME>=<VALUE>
 * (see cmake/compilation-flags.cmake).
 */

#pragma once

#include <stdio.h>
#include <stdlib.h>

#include "bike_defs.h"

////////////////////////////////////////////////////////////////////////////////
// Iteration limits
////////////////////////////////////////////////////////////////////////////////
#ifndef ITER_MAX_BFMAX
#  define ITER_MAX_BFMAX ((int)(1.5 * T))
#endif
//------------------------------------------------------------------------------
#ifndef ITER_MAX_BF
#  define ITER_MAX_BF (5)
#endif
//------------------------------------------------------------------------------
#ifndef ITER_MAX_BIKEFLIP
#  define ITER_MAX_BIKEFLIP (7)
#endif
//------------------------------------------------------------------------------
#ifndef ITER_MAX_PICKYFIX
#  define ITER_MAX_PICKYFIX (3)
#endif
//------------------------------------------------------------------------------
#ifndef ITER_MAX_HYBRID_BFMAX
#  define ITER_MAX_HYBRID_BFMAX ((int)(0.3 * T))
#endif
#ifndef ITER_MAX_HYBRID_BF
#  define ITER_MAX_HYBRID_BF (3)
#endif
//------------------------------------------------------------------------------
#ifndef ITER_MAX_EXOTIC_BFMAX
#  define ITER_MAX_EXOTIC_BFMAX ((int)(0.4 * T))
#endif
#ifndef ITER_MAX_EXOTIC_BF
#  define ITER_MAX_EXOTIC_BF (3)
#endif
#ifndef TH_RESET_EXOTIC_BF
#  define TH_RESET_EXOTIC_BF (42)
#endif
#ifndef MAX_RESETS_EXOTIC_BF
#  define MAX_RESETS_EXOTIC_BF (50)
#endif

////////////////////////////////////////////////////////////////////////////////
// Fatal error helper used by the benchmark executables
////////////////////////////////////////////////////////////////////////////////
#define ERROR(...)                   \
  do {                               \
    printf("\n[!] [%s] ", __func__); \
    printf(__VA_ARGS__);             \
    printf("\n");                    \
    exit(1);                         \
  } while(0)

////////////////////////////////////////////////////////////////////////////////
// CSV description of the decoder this binary was built with
////////////////////////////////////////////////////////////////////////////////
// Builds configured with -DPORTABLE=ON get a "-PORT" suffix in the decoder
// column, so results of the portable and of the AVX2 code paths can't be
// mixed up in the same CSV.
// -DBFMAX_NAIVE=ON (portable BFmax without autocorrelation table) gets
// "-PORT-NAIVE".
#if defined(BFMAX_NAIVE_UPDATE) && BFMAX_NAIVE_UPDATE
#  define CSV_IMPL_SUFFIX "-PORT-NAIVE"
#elif defined(FORCE_PORTABLE) && FORCE_PORTABLE
#  define CSV_IMPL_SUFFIX "-PORT"
#else
#  define CSV_IMPL_SUFFIX ""
#endif

#if defined(DECODER_BFMAX)
#  define CSV_DEC   "BFMAX" CSV_IMPL_SUFFIX
#  define CSV_PARAM ITER_MAX_BFMAX
#  define CSV_STR   "ITER_MAX_BFMAX"
#  define CSV_SPEC  "%d"
#elif defined(DECODER_BGF)
#  define CSV_DEC   "BGF" CSV_IMPL_SUFFIX
#  define CSV_PARAM DECODER_NUM_ITER
#  define CSV_STR   "DECODER_NUM_ITER"
#  define CSV_SPEC  "%d"
#elif defined(DECODER_HYBRID)
#  define CSV_DEC   "HYBRID"
#  define CSV_PARAM ITER_MAX_HYBRID_BFMAX, ITER_MAX_HYBRID_BF
#  define CSV_STR   "ITER_MAX_HYBRID_BFMAX,ITER_MAX_HYBRID_BF"
#  define CSV_SPEC  "%d,%d"
#elif defined(DECODER_OOP)
#  define CSV_DEC   "OOP"
#  define CSV_PARAM ITER_MAX_BF
#  define CSV_STR   "ITER_MAX_BF"
#  define CSV_SPEC  "%d"
#elif defined(DECODER_EXOTIC)
#  define CSV_DEC "EXOTIC"
#  define CSV_PARAM                                                \
    ITER_MAX_EXOTIC_BFMAX, ITER_MAX_EXOTIC_BF, TH_RESET_EXOTIC_BF, \
      MAX_RESETS_EXOTIC_BF
#  define CSV_STR                                                             \
    "ITER_MAX_EXOTIC_BFMAX,ITER_MAX_EXOTIC_BF,TH_RESET_EXOTIC_BF,MAX_RESETS_" \
    "EXOTIC_BF"
#  define CSV_SPEC "%d,%d,%d,%d"
#elif defined(DECODER_PICKYFIX)
#  define CSV_DEC   "PICKYFIX"
#  define CSV_PARAM 0
#  define CSV_STR   "DUMMY"
#  define CSV_SPEC  "%d"
#elif defined(DECODER_BIKEFLIP)
#  define CSV_DEC   "BIKEFLIP"
#  define CSV_PARAM ITER_MAX_BIKEFLIP
#  define CSV_STR   "ITER_MAX_BIKEFLIP"
#  define CSV_SPEC  "%d"
#else
#  error "No decoder defined"
#endif
