QC-MDPC Decoders
------------------------------------------------------------------

This repo ia s fork of [aws/bike-kem](https://github.com/awslabs/bike-kem/tree/master) the main differences are the following directories:

- `_docs`: contains descriptions of all the modifications done.
- `_scripts`: contains helper scripts for build BIKE with different decoder and to run benchmark


## Results

<table>
  <thead>
    <tr>
      <th align="center">DFR</th>
      <th align="left">Decoder</th>
      <th align="right">r (bits)</th>
      <th align="right">Keygen (kCC)</th>
      <th align="right">Enc (kCC)</th>
      <th align="right">Dec (kCC)</th>
    </tr>
  </thead>
  <tbody>
    <tr><td rowspan="4" align="center" valign="middle">10<sup>−5</sup></td>
        <td>BGF</td><td align="right">10 427</td><td align="right">386</td><td align="right">86</td><td align="right">428</td></tr>
    <tr><td>OoP</td><td align="right">11 171</td><td align="right">402</td><td align="right">88</td><td align="right">281</td></tr>
    <tr><td>BF-Max</td><td align="right">9 883</td><td align="right">378</td><td align="right">86</td><td align="right">622</td></tr>
    <tr><td>BFH-R</td><td align="right">9 677</td><td align="right">391</td><td align="right">85</td><td align="right">464</td></tr>
    <tr><td rowspan="4" align="center" valign="middle">10<sup>−6</sup></td>
        <td>BGF</td><td align="right">10 589</td><td align="right">396</td><td align="right">87</td><td align="right">432</td></tr>
    <tr><td>OoP</td><td align="right">11 261</td><td align="right">476</td><td align="right">88</td><td align="right">278</td></tr>
    <tr><td>BF-Max</td><td align="right">10 037</td><td align="right">399</td><td align="right">86</td><td align="right">626</td></tr>
    <tr><td>BFH-R</td><td align="right">9 851</td><td align="right">402</td><td align="right">86</td><td align="right">480</td></tr>
    <tr><td rowspan="4" align="center" valign="middle">10<sup>−7</sup></td>
        <td>BGF</td><td align="right">10 837</td><td align="right">383</td><td align="right">87</td><td align="right">439</td></tr>
    <tr><td>OoP</td><td align="right">11 437</td><td align="right">409</td><td align="right">88</td><td align="right">284</td></tr>
    <tr><td>BF-Max</td><td align="right">10 133</td><td align="right">397</td><td align="right">86</td><td align="right">625</td></tr>
    <tr><td>BFH-R</td><td align="right">9 941</td><td align="right">395</td><td align="right">86</td><td align="right">473</td></tr>
  </tbody>
</table>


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


