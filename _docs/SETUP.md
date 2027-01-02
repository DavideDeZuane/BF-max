# Setup

## Hardware

All the benchmarks were run on:

- **OS**S: Debian 12
- **CPU**: AMD EPYC 9654 (2.40 GHz)
- **Compiler**: gcc 12.2 

## Dependencies

To build the project:

```
build-essential cmake git
```

To run the DFR simulations you also need GNU Parallel:

```
parallel
```

To measure the clock cycles with `bench_cc.sh` you also need
[libcpucycles](https://cpucycles.cr.yp.to/) (not packaged in Debian 12:
build it from source).
