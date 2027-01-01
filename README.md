QC-MDPC Decoders
------------------------------------------------------------------

This repo ia s fork of [aws/bike-kem](https://github.com/awslabs/bike-kem/tree/master) the main differences are the following directories:

- `_docs`: contains descriptions of all the modifications done.
- `_scripts`: contains helper scripts for build BIKE with different decoder and to run benchmark


## Results

Sizes and clock cycles (kCC, thousands of cycles) at the smallest `r` that
reaches the target DFR, measured on <CPU> with <compiler and flags>.

| DFR | Decoder | r (bits) | \|pk\| = \|ct\| (B) | Keygen (kCC) | Enc (kCC) | Dec (kCC) | KEM (kCC) |
|:---:|:---|---:|---:|---:|---:|---:|---:|
| 10⁻⁵ | BGF | 10 427 | 1 304 | 386 | 86 | 428 | 900 |
| | OoP | 11 171 | 1 397 | 402 | 88 | 281 | 771 |
| | BF-Max | 9 883 | 1 236 | 378 | 86 | 622 | 1 086 |
| | BFH-R | 9 677 | 1 210 | 391 | 85 | 464 | 940 |
| 10⁻⁶ | BGF | 10 589 | 1 324 | 396 | 87 | 432 | 915 |
| | OoP | 11 261 | 1 408 | 476 | 88 | 278 | 842 |
| | BF-Max | 10 037 | 1 255 | 399 | 86 | 626 | 1 111 |
| | BFH-R | 9 851 | 1 232 | 402 | 86 | 480 | 968 |
| 10⁻⁷ | BGF | 10 837 | 1 355 | 383 | 87 | 439 | 909 |
| | OoP | 11 437 | 1 430 | 409 | 88 | 284 | 781 |
| | BF-Max | 10 133 | 1 267 | 397 | 86 | 625 | 1 108 |
| | BFH-R | 9 941 | 1 243 | 395 | 86 | 473 | 954 |





## BF-max 

### Implementation

Three version of the decoder:

1. `naive`: all the optimization are delegated to the compiler;
2. `portable`: update with correlation matrix, but whithout any explicit intrisics;
3. `avx2`: update with the correlation matrix and explicit intrisics.

```
1. ./_scripts/build.sh BFMAX --naive --march native
2. ./_scripts/build.sh BFMAX --portable --march native
3. ./_scripts/build.sh BFMAX 
```

### Code layout

Same structure as the BGF decoder of the reference implementation:

- `include/internal/decode_bfmax_internal.h`: decoder state and the `bfmax_decode_ctx` method table (`compute_upc`, `max`, `find`, `update`), filled at run time by `bfmax_decode_ctx_init()`.
- `src/decode/decode_bfmax.c`: the algorithm (architecture agnostic).
- `src/decode/decode_bfmax_portable.c`: plain C kernels, plus `bfmax_update_port_naive()`.
- `src/decode/decode_bfmax_avx2.c`: AVX2 kernels.


