#!/usr/bin/env python3
"""
Prepares DFR results for plotting (pgfplots or anything else).

Input : a dfr.csv of bench_dfr.sh ("dfr, R, trials, failures, dfr" per line;
        repeated R are merged by summing trials and failures).
Output: PREFIX_points.txt  r,trials,failures,dfr,lo,hi,err_minus,err_plus,upper
            one row per R. lo/hi: 95% Wilson interval (err_minus = dfr - lo,
            err_plus = hi - dfr, ready for pgfplots error bars); dfr is nan
            when there are no failures, and upper is then the 95% upper bound
            3/trials (nan otherwise), to be drawn as an upper-limit marker.
        PREFIX_smooth.txt  r,dfr
            smooth curve: local quadratic regression (LOESS) of log10(DFR)
            in r, weighted with the statistical variance of every point plus
            a key-to-key variance (--sigma-key). Only points with at least
            --min-failures failures are used; the curve is not drawn (nan)
            outside the runs of data (a gap in the R list wider than the
            bandwidth breaks the curve instead of bridging it).

Why: neighbouring R differ much more than the binomial noise allows when the
failures are many (single key per R: the DFR depends on the key), and they
are dominated by the binomial noise when the failures are few. Connecting the
raw points with straight lines shows both as a jagged curve.

Usage:
  ./_scripts/dfr_smooth.py results/dfr-bfmax/dfr.csv plots/bfmax
  ./_scripts/dfr_smooth.py dfr.csv plots/bfmax --bandwidth 200 --min-failures 20
"""

import argparse
import math
import sys

import numpy as np

Z95 = 1.959963984540054


def read_dfr_csv(path):
    data = {}
    with open(path) as f:
        for line in f:
            parts = [p.strip() for p in line.split(",")]
            if len(parts) < 4 or not parts[1].isdigit():
                continue
            r, n, k = int(parts[1]), int(parts[2]), int(parts[3])
            tn, tk = data.get(r, (0, 0))
            if (n, k) == (tn, tk):  # identical duplicate line
                continue
            data[r] = (tn + n, tk + k)
    rs = np.array(sorted(data), dtype=float)
    n = np.array([data[int(r)][0] for r in rs], dtype=float)
    k = np.array([data[int(r)][1] for r in rs], dtype=float)
    return rs, n, k


def wilson(k, n):
    p = k / n
    den = 1 + Z95**2 / n
    c = (p + Z95**2 / (2 * n)) / den
    h = Z95 * np.sqrt(p * (1 - p) / n + Z95**2 / (4 * n * n)) / den
    return np.clip(c - h, 0, 1), np.clip(c + h, 0, 1)


def loess(x, y, w, grid, bandwidth, min_points=4):
    """Local quadratic regression with tricube kernel. Grid points farther
    than `bandwidth` from every data point are nan."""
    out = np.full(len(grid), np.nan)
    for i, x0 in enumerate(grid):
        d = np.abs(x - x0)
        if d.min() > bandwidth:
            continue
        h = max(bandwidth, np.sort(d)[min(min_points, len(d)) - 1] * 1.0001)
        u = d / h
        kw = np.where(u < 1, (1 - u**3) ** 3, 0.0) * w
        sel = kw > 0
        if sel.sum() < 3:
            continue
        t = (x[sel] - x0) / bandwidth
        deg = 2 if sel.sum() >= 4 else 1
        A = np.vander(t, deg + 1)
        sw = np.sqrt(kw[sel])
        coef, *_ = np.linalg.lstsq(A * sw[:, None], y[sel] * sw, rcond=None)
        out[i] = coef[-1]  # value at t = 0
    return out


def fmt(v):
    return "nan" if (v is None or not np.isfinite(v)) else f"{v:.6e}"


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("input")
    ap.add_argument("prefix")
    ap.add_argument("--bandwidth", type=float, default=150.0,
                    help="LOESS half window in units of r (default 150)")
    ap.add_argument("--min-failures", type=int, default=10,
                    help="points with fewer failures are not used by the "
                         "smooth curve (default 10)")
    ap.add_argument("--sigma-key", type=float, default=0.05,
                    help="key-to-key spread of log10(DFR) used in the weights "
                         "(default 0.05, i.e. about 12%%)")
    ap.add_argument("--step", type=float, default=5.0,
                    help="step in r of the smooth curve (default 5)")
    a = ap.parse_args()

    r, n, k = read_dfr_csv(a.input)
    if len(r) == 0:
        sys.exit(f"{a.input}: nessuna riga 'dfr, R, trials, failures, dfr'")
    p = k / n
    lo, hi = wilson(k, n)

    with open(a.prefix + "_points.txt", "w") as f:
        f.write("r,trials,failures,dfr,lo,hi,err_minus,err_plus,upper\n")
        for i in range(len(r)):
            zero = k[i] == 0
            d = np.nan if zero else p[i]
            f.write(f"{int(r[i])},{int(n[i])},{int(k[i])},{fmt(d)},"
                    f"{fmt(lo[i])},{fmt(hi[i])},{fmt(d - lo[i])},{fmt(hi[i] - d)},"
                    f"{fmt(3.0 / n[i] if zero else np.nan)}\n")

    use = k >= a.min_failures
    if use.sum() < 3:
        sys.exit("troppo pochi punti con abbastanza fallimenti per la curva")
    x = r[use]
    y = np.log10(p[use])
    # variance of log10(p_hat) ~ (1 - p) / (k ln(10)^2), plus the key spread
    var = (1 - p[use]) / (k[use] * math.log(10) ** 2) + a.sigma_key**2
    grid = np.arange(x.min(), x.max() + a.step / 2, a.step)
    ys = loess(x, y, 1 / var, grid, a.bandwidth)
    # Interpolate only: no curve outside a run of data (a gap wider than the
    # bandwidth in the R list splits the runs), so it never bends into a gap
    breaks = np.where(np.diff(x) > a.bandwidth)[0]
    starts = np.concatenate(([x[0]], x[breaks + 1]))
    ends = np.concatenate((x[breaks], [x[-1]]))
    inside = np.zeros(len(grid), dtype=bool)
    for s0, e0 in zip(starts, ends):
        inside |= (grid >= s0 - 1e-9) & (grid <= e0 + 1e-9)
    ys[~inside] = np.nan

    with open(a.prefix + "_smooth.txt", "w") as f:
        f.write("r,dfr\n")
        for gx, gy in zip(grid, ys):
            f.write(f"{gx:.1f},{fmt(min(10**gy, 1.0) if np.isfinite(gy) else np.nan)}\n")

    print(f"{a.prefix}_points.txt: {len(r)} R ({int((k == 0).sum())} senza fallimenti)")
    print(f"{a.prefix}_smooth.txt: curva su r = {int(x.min())}..{int(x.max())} "
          f"da {int(use.sum())} punti con >= {a.min_failures} fallimenti")


if __name__ == "__main__":
    main()
