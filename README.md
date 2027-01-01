QC-MDPC Decoders
------------------------------------------------------------------

This repo ia s fork of [aws/bike-kem](https://github.com/awslabs/bike-kem/tree/master) the main differences are the following directories:

- `_docs`: contains descriptions of all the modifications done.
- `_scripts`: contains helper scripts for build BIKE with different decoder and to run benchmark


## Results

<table width="100%">
  <thead>
    <tr>
      <th width="120" align="center">DFR</th>
      <th width="120" align="left">Decoder</th>
      <th width="100" align="right">r (bits)</th>
      <th width="140" align="center">Keygen (kCC)</th>
      <th width="120" align="center">Enc (kCC)</th>
      <th width="120" align="center">Dec (kCC)</th>
      <th width="120" align="center">KEM (kCC)</th>
    </tr>
  </thead>
  <tbody>
    <tr><td rowspan="4" align="center" valign="middle">10<sup>−5</sup></td>
        <td>BGF</td><td align="right">10 427</td><td align="center">386</td><td align="center">86</td><td align="center">428</td><td align="center">900</td></tr>
    <tr><td>OoP</td><td align="right">11 171</td><td align="center">402</td><td align="center">88</td><td align="center">281</td><td align="center">771</td></tr>
    <tr><td>BF-Max</td><td align="right">9 883</td><td align="center">378</td><td align="center">86</td><td align="center">622</td><td align="center">1 086</td></tr>
    <tr><td>BFH-R</td><td align="right">9 677</td><td align="center">391</td><td align="center">85</td><td align="center">464</td><td align="center">940</td></tr>
    <tr><td rowspan="4" align="center" valign="middle">10<sup>−6</sup></td>
        <td>BGF</td><td align="right">10 589</td><td align="center">396</td><td align="center">87</td><td align="center">432</td><td align="center">915</td></tr>
    <tr><td>OoP</td><td align="right">11 261</td><td align="center">476</td><td align="center">88</td><td align="center">278</td><td align="center">842</td></tr>
    <tr><td>BF-Max</td><td align="right">10 037</td><td align="center">399</td><td align="center">86</td><td align="center">626</td><td align="center">1 111</td></tr>
    <tr><td>BFH-R</td><td align="right">9 851</td><td align="center">402</td><td align="center">86</td><td align="center">480</td><td align="center">968</td></tr>
    <tr><td rowspan="4" align="center" valign="middle">10<sup>−7</sup></td>
        <td>BGF</td><td align="right">10 837</td><td align="center">383</td><td align="center">87</td><td align="center">439</td><td align="center">909</td></tr>
    <tr><td>OoP</td><td align="right">11 437</td><td align="center">409</td><td align="center">88</td><td align="center">284</td><td align="center">781</td></tr>
    <tr><td>BF-Max</td><td align="right">10 133</td><td align="center">397</td><td align="center">86</td><td align="center">625</td><td align="center">1 108</td></tr>
    <tr><td>BFH-R</td><td align="right">9 941</td><td align="center">395</td><td align="center">86</td><td align="center">473</td><td align="center">954</td></tr>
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


