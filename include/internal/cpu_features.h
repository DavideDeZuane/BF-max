/* Copyright Amazon.com, Inc. or its affiliates. All Rights Reserved.
 * SPDX-License-Identifier: Apache-2.0"
 *
 * Written by Nir Drucker, Shay Gueron and Dusan Kostic,
 * AWS Cryptographic Algorithms Group.
 */

#pragma once

#include <stdint.h>

// Set to 1 by CMake when configured with -DPORTABLE=ON. In that case
// cpu_features_init() reports no x86 extension (AVX2, AVX512, PCLMUL,
// VPCLMUL), so every run-time dispatcher of the library (gf2x, sampling,
// BGF and BFmax decoders) selects its portable C implementation.
#if !defined(FORCE_PORTABLE)
#  define FORCE_PORTABLE 0
#endif

void cpu_features_init(void);

uint32_t is_avx2_enabled(void);
uint32_t is_avx512_enabled(void);
uint32_t is_pclmul_enabled(void);
uint32_t is_vpclmul_enabled(void);
