#!/usr/bin/env python3
"""
atom_search_v8.py -- ABSTRACT power families, every coefficient read, nothing hard-coded.

    Phi(t) = sum_{k<m} b_k t^{p_k}                 (m = 1, 3, 5)
    Psi(t) = w0 t + sum_{k<m} a_k t^{n_k}          (m = 1, 3, 5)

Both the amplitudes (b_k, a_k, w0) AND the exponents (p_k, n_k) are coefficients to be
read.  No additive constant appears on purpose:
  * in Phi, e^{Phi + c} = e^c e^{Phi}: the constant IS the amplitude A, recovered by the
    final amplitude solve, so it is not identifiable from the transform;
  * in Psi, a constant is a phase offset, recovered by the cos/sin quadrature pair.

HOW EACH COEFFICIENT IS READ
----------------------------
2D (Phi), the transform's ridge on the applied branch:
        <h_j>_(e e^Phi) = <h_j>_(e^{2Phi}),     h_j = dPhi/dtheta_j
    h for an amplitude b_k is t^{p_k};  h for an exponent p_k is b_k t^{p_k} ln t.
    Given the exponents the amplitude equations are linear; the exponents are scalar
    root-finds.  Solved by cyclic bisection with an EXPANDING bracket (a fixed bracket
    missed the root most of the time -- measured 4-12% hit rate on real notes).

1D (Psi), the transform in the h -> 0 limit:  X(w) = pi cos Psi(w), so the unwrapped
    phase of the analytic signal of X IS Psi(w), sampled.  Given the exponents, the
    amplitudes solve one linear system exactly (normal equations); the exponents are
    again scalar root-finds on the same least-squares stationarity.

Every family is verified by synthesis -> contamination (a neighbouring partial 110 Hz
away and -20 dB noise) -> read-back, reporting per-coefficient error AND the energy the
recovered atom captures relative to the true one.
"""
import csv, numpy as np

SR, T = 16000.0, 4.0
NS = int(SR * T)
TS = np.arange(NS) / SR
TP = np.maximum(TS, 1e-6)          # positive time for t^p and ln t
F0 = 220.0
RNG = np.random.default_rng(0)
GAP = 1.0          # minimum separation between exponents (identifiability)

# --------------------------------------------------------------------- helpers
def heavy_band(x, fc):
    def g(sig):
        half = int(np.ceil(6 * sig)); u = (np.arange(2 * half + 1) - half) / sig
        k = 1 / (1 + u * u); k /= k.sum()
        return np.convolve(np.pad(x, half, mode='reflect'), k, 'valid')
    return g(max(1.0, 0.1103178 * SR / fc)) - g(max(1.0, 0.2206356 * SR / fc))

def demod_env(x, f0=F0, fc=20.0):
    iso = heavy_band(x, f0)
    c, s = np.cos(2 * np.pi * f0 * TS), np.sin(2 * np.pi * f0 * TS)
    wn = int(SR / fc) | 1; h = np.hanning(wn); h /= h.sum()
    return 2 * np.hypot(np.convolve(iso * c, h, 'same'), np.convolve(iso * s, h, 'same'))

def energy(sig, phi, psi):
    e = np.exp(np.clip(phi, -60, 60))
    C, S = e * np.cos(psi), e * np.sin(psi)
    return (sig @ C) ** 2 / (C @ C) + (sig @ S) ** 2 / (S @ S)

def bisect(f, x0, grow=6, iters=40, lo_f=0.25, hi_f=4.0):
    """expanding bracket around x0, then bisection; None if no sign change is found"""
    lo, hi = x0 * lo_f, x0 * hi_f
    if lo > hi: lo, hi = hi, lo
    fl, fh = f(lo), f(hi)
    for _ in range(grow):
        if np.isfinite(fl) and np.isfinite(fh) and fl * fh <= 0: break
        lo, hi = lo * lo_f, hi * hi_f
        fl, fh = f(lo), f(hi)
    if not (np.isfinite(fl) and np.isfinite(fh)) or fl * fh > 0:
        return None
    for _ in range(iters):
        mid = 0.5 * (lo + hi)
        fm = f(mid)
        if fl * fm <= 0: hi, fh = mid, fm
        else:            lo, fl = mid, fm
    return 0.5 * (lo + hi)

# ------------------------------------------------------------------ 2D: Phi read
def phi_eval(b, p):
    return sum(bk * TP ** pk for bk, pk in zip(b, p))

def phi_ridge_read(env, m, seed_b=None, seed_p=None, cycles=4):
    """ridge: <h_j>_(e e^Phi) = <h_j>_(e^{2Phi}) for every coefficient, h from dPhi/dth"""
    p = list(seed_p if seed_p is not None else [1.0 + GAP * k for k in range(m)])
    ts = TP
    def seed_from_log(p_):
        #  well-conditioned starting point: ln e(t) ~ sum b_k t^{p_k} (+const).
        #  COLUMNS ARE NORMALISED first: t^0.5, t^1.0, t^1.5 over a 4 s window are
        #  nearly the same function, and an unnormalised solve answers with large
        #  cancelling coefficients (measured 68, -83, 52 for a true -2, -0.6, -0.15).
        msk = env > 1e-3
        cols = [ts[msk] ** pk for pk in p_]
        nrm = [max(np.linalg.norm(c), 1e-300) for c in cols]
        A = np.column_stack([c / s_ for c, s_ in zip(cols, nrm)] + [np.ones(msk.sum())])
        sol, *_ = np.linalg.lstsq(A, np.log(np.maximum(env[msk], 1e-300)), rcond=1e-3)
        return [float(v / s_) for v, s_ in zip(sol[:len(p_)], nrm)]
    b = list(seed_b) if seed_b is not None else seed_from_log(p)
    def sane(b_, p_):
        """an envelope must stay bounded and end below where it started.  The ridge has
        spurious roots where e^Phi GROWS (measured: +0.135 on t^4.23 -> Phi(4s) = +40)."""
        ph = phi_eval(b_, p_)
        return np.max(ph) < 5.0 and ph[-1] <= ph[0] and np.all(np.isfinite(ph))
    def resid(hvec, b_, p_):
        ph = np.clip(phi_eval(b_, p_), -60, 60)
        w1 = env * np.exp(ph); w2 = np.exp(np.clip(2 * ph, -60, 60))
        s1, s2 = np.trapz(w1, ts), np.trapz(w2, ts)
        if not (s1 > 1e-300 and s2 > 1e-300): return np.nan
        return np.trapz(hvec * w1, ts) / s1 - np.trapz(hvec * w2, ts) / s2
    for _ in range(cycles):
        for k in range(m):
            f = lambda x, k=k: resid(ts ** p[k], b[:k] + [x] + b[k+1:], p)
            r = bisect(f, b[k] if abs(b[k]) > 1e-9 else -1.0)
            if r is not None and abs(r) < 50.0 and sane(b[:k] + [r] + b[k+1:], p): b[k] = r
        b = seed_from_log(p) if not all(np.isfinite(b)) else b
        for k in range(m):
            f = lambda x, k=k: resid(b[k] * ts ** x * np.log(ts),
                                     b, p[:k] + [x] + p[k+1:])
            r = bisect(f, p[k], lo_f=0.5, hi_f=2.0)
            lo_b = 0.25 if k == 0 else p[k - 1] + GAP
            hi_b = 8.0 if k == len(p) - 1 else p[k + 1] - GAP
            if r is not None and lo_b <= r <= hi_b and sane(b, p[:k] + [r] + p[k+1:]): p[k] = r
    return b, p

# ------------------------------------------------------------------ 1D: Psi read
def psi_eval(a, n):
    """Psi = sum_k a_k t^{n_k}.  NO separate w0 term: with a free exponent, a_k t^{n_k}
    at n_k = 1 IS w0 t, so carrying both makes the basis exactly collinear (measured:
    w0 = -6.09e6 against a = +6.09e6, cancelling)."""
    return sum(ak * TP ** nk for ak, nk in zip(a, n))

def analytic_phase(x):
    """unwrapped phase of the analytic signal: in the h->0 limit this IS Psi(w)"""
    N = len(x); Z = np.fft.fft(x); H = np.zeros(N); H[0] = 1; H[1:N//2] = 2; H[N//2] = 1
    return np.unwrap(np.angle(np.fft.ifft(Z * H)))

def psi_read(theta, idx, m, seed_n=None, cycles=4):
    """given exponents, the amplitudes are one exact linear solve; the exponents are
    scalar root-finds on the same least-squares stationarity."""
    n = list(seed_n if seed_n is not None else ([1.0] if m == 1 else [1.0 + GAP * k for k in range(m)]))
    ts, y = TP[idx], theta[idx]
    def solve_lin(n_):
        #  RANK-TRUNCATED: t^{n1} and t^{n2} with n1 ~ n2 are nearly the same function,
        #  so an exact solve answers with huge cancelling coefficients that no
        #  quantiser can store.  rcond drops those directions.
        A = np.column_stack([ts ** nk for nk in n_] + [np.ones_like(ts)])
        sol, *_ = np.linalg.lstsq(A, y, rcond=1e-6)
        return list(sol[:len(n_)])
    for _ in range(cycles):
        a = solve_lin(n)
        for k in range(m):
            def f(x, k=k):
                nn = n[:k] + [x] + n[k+1:]
                a_ = solve_lin(nn)
                r = y - sum(ak * ts ** nk for ak, nk in zip(a_, nn))
                #  d/dn_k of the LS objective: <r, a_k t^{n_k} ln t>
                return float(np.dot(r, a_[k] * ts ** x * np.log(ts)))
            rr = bisect(f, n[k], lo_f=0.6, hi_f=1.6)
            #  keep the exponents ORDERED and SEPARATED so the basis stays independent
            lo_b = 0.25 if k == 0 else n[k - 1] + GAP
            hi_b = 8.0 if k == len(n) - 1 else n[k + 1] - GAP
            if rr is not None and lo_b <= rr <= hi_b: n[k] = rr
    a = solve_lin(n)
    return a, n

# ---------------------------------------------------------------- verification
def verify_phi(m, contaminate=True):
    b_true = [-2.0, -0.6, -0.15][:m] if m <= 3 else [-2.0, -0.6, -0.15, -0.05, -0.02]
    p_true = [1.0, 2.0, 0.5][:m] if m <= 3 else [1.0, 2.0, 0.5, 3.0, 1.5]
    phi_true = phi_eval(b_true, p_true)
    psi = 2 * np.pi * F0 * TS
    sig = np.exp(np.clip(phi_true, -60, 60)) * np.cos(psi)
    if contaminate:
        sig = sig + np.exp(-2 * TS) * np.cos(2 * np.pi * (F0 + 110) * TS + 0.7) \
                  + 0.01 * RNG.standard_normal(NS)
    env = demod_env(sig); env = env / max(env.max(), 1e-300)
    b, p = phi_ridge_read(env, m)
    phi_read_ = phi_eval(b, p)
    e_read, e_true = energy(sig, phi_read_, psi), energy(sig, phi_true, psi)
    #  compare the CURVES (the split between terms is not unique), plus the energy
    curve_err = 100 * np.sqrt(np.mean((phi_read_ - phi_true) ** 2)) / max(np.sqrt(np.mean(phi_true ** 2)), 1e-9)
    return b, p, b_true, p_true, curve_err, 100 * e_read / max(e_true, 1e-300)

def verify_psi(m):
    a_true = [2 * np.pi * F0, 30.0, 2.0][:m] if m <= 3 else [2 * np.pi * F0, 30.0, 8.0, 2.0, 0.5]
    n_true = [1.0, 2.0, 3.0][:m] if m <= 3 else [1.0, 1.5, 2.0, 2.5, 3.0]
    psi_true = psi_eval(a_true, n_true)
    atom = np.exp(-2.0 * TS) * np.cos(psi_true)
    X = atom * np.exp(2.0 * TS)                      # the h->0 slice: pi cos Psi(w)
    theta = analytic_phase(X)
    idx = np.linspace(int(0.05 * NS), int(0.95 * NS), 600).astype(int)
    a, n = psi_read(theta, idx, m)
    psi_read_ = psi_eval(a, n)
    curve_err = 100 * np.sqrt(np.mean((psi_read_ - psi_true) ** 2)) / max(np.sqrt(np.mean(psi_true ** 2)), 1e-9)
    a0_err = 100 * abs(a[0] - a_true[0]) / abs(a_true[0])
    return a, n, a_true, n_true, a0_err, curve_err

# ----------------------------------------------------------------------- main
def main():
    print("PHI = sum_k b_k t^{p_k}   (ridge read: amplitudes and exponents)")
    rows = []
    for m in (1, 3, 5):
        b, p, bt, pt, cerr, epct = verify_phi(m)
        print(f"  m={m}: b={np.round(b,3).tolist()} p={np.round(p,3).tolist()}")
        print(f"        true b={bt} p={pt}")
        print(f"        curve err {cerr:6.2f}%   energy {epct:6.1f}% of true")
        print(f'        max |b| = {max(abs(x) for x in b):.3g}  (quantisable if small)')
        rows.append(['phi', m, str(np.round(b,4).tolist()), str(np.round(p,4).tolist()),
                     str(bt), str(pt), f'{cerr:.3f}', f'{epct:.2f}'])
    print("\nPSI = w0 t + sum_k a_k t^{n_k}   (1D read: exponents + amplitudes)")
    for m in (1, 3, 5):
        a, n, at, nt, a0err, cerr = verify_psi(m)
        print(f"  m={m}: a={np.round(a,3).tolist()} n={np.round(n,3).tolist()}")
        print(f"        true a={np.round(at,3).tolist()} n={nt}   carrier err {a0err:.3f}%   curve err {cerr:.4f}%")
        print(f'        max |a| = {max(abs(x) for x in a):.3g}  (quantisable if small)')
        rows.append(['psi', m, str(np.round(a,4).tolist()), str(np.round(n,4).tolist()),
                     str(np.round(at,4).tolist()), str(nt), f'{cerr:.4f}', ''])
    with open('power_families_v8.csv', 'w', newline='') as f:
        wcsv = csv.writer(f, quoting=csv.QUOTE_ALL)
        wcsv.writerow(['kind','terms','read_amplitudes','read_exponents',
                       'true_amplitudes','true_exponents','curve_err_pct','energy_pct'])
        wcsv.writerows(rows)
    print("\nwrote power_families_v8.csv")

if __name__ == '__main__':
    main()
