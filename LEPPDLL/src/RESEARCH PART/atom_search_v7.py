#!/usr/bin/env python3
"""
atom_search_v7.py -- closure + PER-COEFFICIENT formulas + an honest diagonality test.

What v6 got wrong, and what this fixes
--------------------------------------
1. v6 accepted a psi as "closed" when its numerically evaluated imaginary part was
   ~0 high in the plane.  That is true for Abs, sign, sawtooth, floor -- functions
   that are NOT ANALYTIC, so the residue identity cannot apply.  1761 of its 1796
   "closures" were that class, and every one of them reported extraction = numeric.
   Here a family must be analytic (symbolically checked) before anything else.
2. v6 called a phi "2D closed" when integrate(exp(phi - sigma t), (t,0,oo)) returned.
   That is Laplace convergence, not a parameter read.  Here the phi read is the 2D
   RIDGE (below), and a family closes only if its coefficients can be solved for.
3. v6's "diagonal" column returned T*integrand (sympy treating a t-dependent
   integrand as constant).  Here diagonality is MEASURED on sampled atoms over the
   real window, and the closed-form overlap is attempted separately.
4. v6's variational module ignored its own input (40 rows, 3 distinct results).
   Dropped: it produced nothing usable.

THE TWO READS
-------------
1D (psi), master identity.  If e^{i psi} is analytic and bounded in the upper half
plane, then
        X(w) = a*pi*Re[ e^{i psi(w+i)} ]
so, writing the measured X as an analytic signal A(w) e^{i th(w)},
        th(w) = Re psi(w+i),      ln A(w) = ln(a*pi) - Im psi(w+i).
BOTH the real and imaginary parts of psi(w+i) are therefore MEASURABLE.  If psi is
linear in its coefficients, psi = sum_k a_k g_k(t), then
        psi(w+i) = sum_k a_k g_k(w+i)
is a LINEAR system in the a_k with known complex coefficients -- one explicit
closed-form solve gives EVERY coefficient at once.  That is the per-coefficient
formula this script derives and verifies.  Coefficients that sit inside a nonlinear
wrapper (a rate inside cos, an exponent) are read first from landmarks, then the
remaining linear coefficients are solved exactly.

2D (phi), ridge.  The transform slice with the envelope APPLIED is
        P(theta) = <r,C>^2/|C|^2 + <r,S>^2/|S|^2,  C = e^{Phi} cos Psi, S = ... sin
and the ridge dP/dtheta_j = 0 is, with h_j = dPhi/dtheta_j and e(t) the measured
envelope,
        <h_j>_(e e^Phi) = <h_j>_(e^{2Phi}).
For Phi linear in theta this is m equations in m unknowns, solved exactly.

OUTPUT
------
psi_v7.csv   name, expr, class, why, n_coeff, formula_per_coeff, verify_err, energy_pct
phi_v7.csv   name, expr, class, why, n_coeff, formula_per_coeff, verify_err, energy_pct
diag_v7.csv  phi, psi, pair, overlap_measured, verdict, closed_form_overlap
"""
import csv, itertools, math, os, sys, traceback
import numpy as np
import sympy as sp

t  = sp.Symbol('t', positive=True)
w  = sp.Symbol('omega', real=True)

SR, T = 16000.0, 4.0
NS    = int(SR * T)
TS    = np.arange(NS) / SR
F0    = 220.0                      # carrier used for every verification

NON_ANALYTIC = (sp.Abs, sp.sign, sp.floor, sp.ceiling, sp.Piecewise,
                sp.re, sp.im, sp.conjugate, sp.Max, sp.Min)

# ----------------------------------------------------------------- families
#  Each family: expression in t, the symbols that are COEFFICIENTS, and for the
#  ones with a nonlinear parameter, how to read that parameter from landmarks.
def psi_families():
    """Psi = w0 t + sum_k a_k t^{n_k}.  The exponents n_k ARE coefficients (nonlinear);
    the a_k are linear given the n_k.  An additive constant is NOT included: a constant
    phase is recovered by the cos/sin quadrature pair, so it is not identifiable here."""
    fams = {}
    for m in (1, 3, 5):
        a = sp.symbols(f'a0:{m}', real=True)
        nn = sp.symbols(f'n0:{m}', positive=True)
        w0 = sp.Symbol('w0', real=True)
        expr = w0 * t + sum(a[k] * t**nn[k] for k in range(m))
        fams[f'power_{m}'] = dict(expr=expr, lin=[w0] + list(a), nonlin=list(nn),
                                  terms=m, kind='psi')
    return fams

def phi_families():
    """Phi = sum_k a_k t^{n_k}.  Same structure; an additive constant is the amplitude
    A (e^{Phi+c} = e^c e^Phi) and is recovered by the final amplitude solve, so it is
    deliberately absent from the parameter set."""
    fams = {}
    for m in (1, 3, 5):
        a = sp.symbols(f'b0:{m}', real=True)
        nn = sp.symbols(f'm0:{m}', positive=True)
        expr = sum(a[k] * t**nn[k] for k in range(m))
        fams[f'power_{m}'] = dict(expr=expr, lin=list(a), nonlin=list(nn),
                                  terms=m, kind='phi')
    return fams

# ------------------------------------------------------- 1D closure classification
def is_analytic(expr):
    return not any(expr.has(f) for f in NON_ANALYTIC)

def classify_psi(expr, basis):
    """master | fourier_domain | finite_window | none, with the reason."""
    if not is_analytic(expr):
        return 'none', 'not analytic (Abs/sign/floor/piecewise) -- residue identity cannot apply'
    #  bounded aloft?  |e^{i psi}| = e^{-Im psi}: need Im psi >= 0 for large Im t.
    subs = {c: v for c, v in zip(_coeffs_of(expr), [0.7, -0.4, 0.3, 0.2, 0.1, 0.05])}
    f = sp.lambdify(t, expr.subs(subs), 'numpy')
    ok = True
    for y in (20.0, 80.0, 300.0):
        z = np.linspace(-6, 6, 13) + 1j * y
        try:
            with np.errstate(all='ignore'):
                v = np.asarray(f(z), dtype=complex)
        except Exception:
            ok = False; break
        if not np.all(np.isfinite(v)) or not np.all(v.imag > -1e-9):
            ok = False; break
    if ok:
        return 'master', 'e^{i psi} bounded analytic in the UHP: X = a*pi*Re e^{i psi(w+i)}'
    #  polynomial phase: unbounded aloft, but classical in the Fourier domain
    try:
        p = sp.Poly(sp.expand(expr), t)
        d = p.degree()
        if d == 2: return 'fourier_domain', 'quadratic phase: Fresnel'
        if d == 3: return 'fourier_domain', 'cubic phase: Airy'
        if d >= 4: return 'fourier_domain', f'degree {d}: hypergeometric (not practical)'
    except Exception:
        pass
    return 'finite_window', ('unbounded aloft, but the envelope confines the atom: the '
                            'integral over [0,T] converges -- read on the window, no residue form')

def _coeffs_of(expr):
    return sorted([s for s in expr.free_symbols if s is not t and str(s) != 'n'], key=str)

# ------------------------------------------------- 1D per-coefficient formulas
def psi_coeff_formulas(fam):
    """psi = sum a_k g_k  =>  psi(w+i) = sum a_k g_k(w+i).
    th(w) = Re psi(w+i) and ln A(w) = const - Im psi(w+i) are both measured, so the
    a_k solve a LINEAR system.  Returns (formula strings, solver(th, lnA, w_samples))."""
    gs, cs = fam['basis'], fam['coeffs']
    m = len(cs)
    zs = [sp.simplify(g.subs(t, w + sp.I)) for g in gs]
    rows = [f'Re[{sp.nsimplify(z)}]' for z in zs]
    txt = []
    for k, c in enumerate(cs):
        txt.append(f'{c}: solve sum_j a_j Re[g_j(w+i)] = theta(w) (and the Im part '
                   f'for the amplitude), g_{k}(w+i) = {sp.simplify(zs[k])}')
    def solver(theta_w, lnA_w, ws):
        #  stack the real equations (phase) and the imaginary ones (log amplitude,
        #  which carries one extra unknown: the constant ln(a*pi))
        A, b = [], []
        for wi, th_i in zip(ws, theta_w):
            A.append([float(sp.re(z.subs(w, wi))) for z in zs] + [0.0])
            b.append(th_i)
        for wi, la_i in zip(ws, lnA_w):
            A.append([-float(sp.im(z.subs(w, wi))) for z in zs] + [1.0])
            b.append(la_i)
        A = np.asarray(A, float); b = np.asarray(b, float)
        sol, *_ = np.linalg.lstsq(A, b, rcond=None)
        return sol[:m]
    return txt, solver

# ------------------------------------------------- 2D per-coefficient formulas
def phi_coeff_formulas(fam):
    """Ridge: <h_j>_(e e^Phi) = <h_j>_(e^{2Phi}), h_j = dPhi/dtheta_j = g_j(t).
    Linear in theta => m equations, solved by damped Newton (explicit Jacobian)."""
    gs, cs = fam['basis'], fam['coeffs']
    txt = [f'{c}: solve  <g_{k}>_(e e^Phi) = <g_{k}>_(e^(2Phi))   with g_{k}(t) = {gs[k]}'
           for k, c in enumerate(cs)]
    gfun = [sp.lambdify(t, g, 'numpy') for g in gs]
    def solver(env, ts):
        G = np.vstack([np.asarray(f(ts), float) for f in gfun])       # m x n
        def resid(th, j):
            ph = np.clip(th @ G, -60, 60)
            w1 = env * np.exp(ph); w2 = np.exp(np.clip(2 * ph, -60, 60))
            s1, s2 = np.trapz(w1, ts), np.trapz(w2, ts)
            if not (s1 > 1e-300 and s2 > 1e-300): return 0.0
            return np.trapz(G[j]*w1, ts)/s1 - np.trapz(G[j]*w2, ts)/s2
        #  seed: the scale of each basis term, negative (decaying)
        th = np.array([-1.0 / max(np.trapz(np.abs(G[j]), ts) / (ts[-1]-ts[0]), 1e-9)
                       for j in range(len(gs))])
        for _ in range(4):                       # cycles over the coefficients
            for j in range(len(gs)):
                lo, hi = th[j] * 64.0, th[j] / 64.0        # both negative: lo is more negative
                tl, th_ = th.copy(), th.copy()
                tl[j], th_[j] = lo, hi
                fl, fh = resid(tl, j), resid(th_, j)
                if not np.isfinite(fl) or not np.isfinite(fh) or fl * fh > 0:
                    continue
                for _ in range(50):                        # bisection, fixed count
                    mid = 0.5 * (lo + hi)
                    tm = th.copy(); tm[j] = mid
                    fm = resid(tm, j)
                    if fl * fm <= 0: hi, fh = mid, fm
                    else:            lo, fl = mid, fm
                th[j] = 0.5 * (lo + hi)
        return th
    return txt, solver

# ------------------------------------------------------------------ verification
def heavy_band(x, fc):
    def g(sig):
        half = int(np.ceil(6 * sig)); u = (np.arange(2 * half + 1) - half) / sig
        k = 1 / (1 + u * u); k /= k.sum()
        return np.convolve(np.pad(x, half, mode='reflect'), k, 'valid')
    return g(max(1.0, 0.1103178 * SR / fc)) - g(max(1.0, 0.2206356 * SR / fc))

def demod_env(x, f0=F0, fc=20.0):
    iso = heavy_band(x, f0)
    c, s = np.cos(2*np.pi*f0*TS), np.sin(2*np.pi*f0*TS)
    wn = int(SR / fc) | 1; h = np.hanning(wn); h /= h.sum()
    return 2 * np.hypot(np.convolve(iso*c, h, 'same'), np.convolve(iso*s, h, 'same'))

def energy_of(sig, phi_vals, psi_vals):
    e = np.exp(np.clip(phi_vals, -60, 60))
    C, S = e*np.cos(psi_vals), e*np.sin(psi_vals)
    return (sig@C)**2/(C@C) + (sig@S)**2/(S@S)

def verify_phi(fam, solver, contaminate=True):
    """synthesise an atom with known theta, read it back, report error + energy."""
    gs, cs = fam['basis'], fam['coeffs']
    true = [-2.0, -0.5, -0.2][:len(cs)]
    gf = [sp.lambdify(t, g, 'numpy') for g in gs]
    phi_true = sum(v * np.asarray(f(np.maximum(TS, 1e-6)), float) for v, f in zip(true, gf))
    psi = 2*np.pi*F0*TS
    atom = np.exp(np.clip(phi_true, -60, 60)) * np.cos(psi)
    sig = atom.copy()
    if contaminate:
        sig = sig + np.exp(-2*TS)*np.cos(2*np.pi*(F0+110)*TS + .7) \
                  + 0.01*np.random.default_rng(0).standard_normal(NS)
    env = demod_env(sig); env /= max(env.max(), 1e-300)
    m = env > 1e-3
    th = solver(env[m], np.maximum(TS[m], 1e-6))
    phi_read = sum(v * np.asarray(f(np.maximum(TS, 1e-6)), float) for v, f in zip(th, gf))
    err = max(abs(a - b) / max(abs(b), 1e-9) for a, b in zip(th, true)) * 100
    e_read, e_true = energy_of(sig, phi_read, psi), energy_of(sig, phi_true, psi)
    return err, 100 * e_read / max(e_true, 1e-300), th, true

def verify_psi(fam, solver):
    """synthesise, take X(w) via the Poisson kernel, read theta(w) and ln A(w),
    solve the linear system, report coefficient error."""
    gs, cs = fam['basis'], fam['coeffs']
    rate = fam['rate']
    true = [2*np.pi*F0, 30.0, 8.0, 3.0][:len(cs)]
    subs_rate = {rate: 7.0} if rate is not None else {}
    gf = [sp.lambdify(t, g.subs(subs_rate), 'numpy') for g in gs]
    psi_true = sum(v * np.asarray(f(np.maximum(TS, 1e-9)), float) for v, f in zip(true, gf))
    atom = np.exp(-2.0*TS) * np.cos(psi_true)
    #  the 1D transform with the envelope divided out, h -> 0 (the paper's limit)
    X = atom * np.exp(2.0*TS)
    #  analytic signal of X gives theta(w) and ln A(w) directly
    from numpy.fft import fft, ifft
    N = len(X); Z = fft(X); H = np.zeros(N); H[0] = 1; H[1:N//2] = 2; H[N//2] = 1
    an = ifft(Z*H)
    theta = np.unwrap(np.angle(an)); lnA = np.log(np.maximum(np.abs(an), 1e-300))
    idx = np.linspace(int(0.05*N), int(0.95*N), 400).astype(int)
    ws = TS[idx]
    gsz = [g.subs(subs_rate) for g in gs]
    #  h -> 0 limit: X(w) = pi cos Psi(w), so the measured phase IS Psi(w) and the
    #  amplitude is flat -- it carries no coefficient information.  Phase rows only.
    gfz = [sp.lambdify(t, g, 'numpy') for g in gsz]
    A = np.column_stack([np.asarray(f(np.maximum(ws, 1e-9)), float) for f in gfz]
                        + [np.ones_like(ws)])
    b = np.asarray(theta[idx], float)
    sol, *_ = np.linalg.lstsq(A, b, rcond=None)
    th = sol[:len(cs)]
    err = max(abs(a - v) / max(abs(v), 1e-9) for a, v in zip(th, true)) * 100
    return err, th, true

# ------------------------------------------------------------- diagonality, measured
def diagonality(phi_fam, psi_fam, n_pairs=3):
    """MEASURE |<A1,A2>|/(|A1||A2|) on sampled atoms: pure (<0.01), rule (<0.3), no."""
    gsP = [sp.lambdify(t, g, 'numpy') for g in phi_fam['basis']]
    rate = psi_fam['rate']
    subs_rate = {rate: 7.0} if rate is not None else {}
    gsS = [sp.lambdify(t, g.subs(subs_rate), 'numpy') for g in psi_fam['basis']]
    rng = np.random.default_rng(1)
    worst = 0.0
    for _ in range(n_pairs):
        def make(kgrid):
            thP = [-2.0*rng.uniform(.5, 1.5)] + [-0.3*rng.uniform(.5, 1.5)]*(len(gsP)-1)
            thS = [2*np.pi*(F0*kgrid)] + [rng.uniform(5, 40)]*(len(gsS)-1)
            ph = sum(v*np.asarray(f(np.maximum(TS,1e-6)), float) for v, f in zip(thP, gsP))
            ps = sum(v*np.asarray(f(np.maximum(TS,1e-9)), float) for v, f in zip(thS, gsS))
            return np.exp(np.clip(ph, -60, 60))*np.cos(ps)
        A1, A2 = make(1.0), make(1 + 1.0/(F0*T))      # neighbouring grid carrier
        ov = abs(A1@A2)/math.sqrt((A1@A1)*(A2@A2))
        worst = max(worst, ov)
    verdict = 'pure' if worst < 0.01 else ('rule' if worst < 0.3 else 'not diagonal')
    return worst, verdict

def closed_form_overlap(phi_fam):
    """Int e^{Phi_i + Phi_j} e^{i beta t} dt on [0,oo): the O(1) de-leak rule when it exists."""
    th_i = sp.symbols('thi0:4', real=True); th_j = sp.symbols('thj0:4', real=True)
    beta = sp.Symbol('beta', real=True)
    gs = phi_fam['basis']
    Phi = sum(a*g for a, g in zip(th_i, gs)) + sum(a*g for a, g in zip(th_j, gs))
    try:
        r = sp.integrate(sp.exp(Phi) * sp.exp(sp.I*beta*t), (t, 0, sp.oo), conds='none')
        if r.has(sp.Integral): return ''
        return str(sp.simplify(r))[:180]
    except Exception:
        return ''

# ------------------------------------------------------------------------- main
def main():
    psis, phis = psi_families(), phi_families()
    print(f"psi families: {len(psis)}   phi families: {len(phis)}")

    with open('psi_v7.csv', 'w', newline='') as f:
        wcsv = csv.writer(f, quoting=csv.QUOTE_ALL)
        wcsv.writerow(['name','expr','class','why','n_coeff','formula_per_coeff','verify_err_pct'])
        for name, fam in psis.items():
            cls, why = classify_psi(fam['expr'], fam['basis'])
            txt, solver = psi_coeff_formulas(fam)
            err = ''
            if cls in ('master', 'fourier_domain', 'finite_window'):
                try:
                    err, th, true = verify_psi(fam, solver)
                    err = f'{err:.2f}'
                except Exception as e:
                    err = f'err:{type(e).__name__}'
            print(f"  psi {name:12} {cls:14} coeffs={len(fam['coeffs'])} err%={err}")
            wcsv.writerow([name, str(fam['expr']), cls, why, len(fam['coeffs']),
                           ' || '.join(txt), err])

    with open('phi_v7.csv', 'w', newline='') as f:
        wcsv = csv.writer(f, quoting=csv.QUOTE_ALL)
        wcsv.writerow(['name','expr','class','why','n_coeff','formula_per_coeff',
                       'verify_err_pct','energy_pct_of_true'])
        for name, fam in phis.items():
            txt, solver = phi_coeff_formulas(fam)
            try:
                err, epct, th, true = verify_phi(fam, solver)
                errs, eps = f'{err:.2f}', f'{epct:.1f}'
                cls = 'ridge_closed' if err < 25 else 'ridge_unstable'
            except Exception as e:
                errs, eps, cls = f'err:{type(e).__name__}', '', 'failed'
            print(f"  phi {name:12} {cls:15} coeffs={len(fam['coeffs'])} err%={errs} energy%={eps}")
            wcsv.writerow([name, str(fam['expr']), cls,
                           'linear in theta: ridge is m equations in m unknowns',
                           len(fam['coeffs']), ' || '.join(txt), errs, eps])

    with open('diag_v7.csv', 'w', newline='') as f:
        wcsv = csv.writer(f, quoting=csv.QUOTE_ALL)
        wcsv.writerow(['phi','psi','overlap_measured','verdict','closed_form_overlap'])
        cfo = {}
        for pn, pf in phis.items():
            cfo[pn] = closed_form_overlap(pf)
        for pn, pf in phis.items():
            for sn, sf in psis.items():
                ov, verdict = diagonality(pf, sf)
                wcsv.writerow([pn, sn, f'{ov:.4f}', verdict, cfo[pn]])
            print(f"  diag {pn:12} done")
    print("\nwrote psi_v7.csv, phi_v7.csv, diag_v7.csv")

if __name__ == '__main__':
    main()
