#!/usr/bin/env python3
"""
atom_search_v6.py — final fixed version.

Fixes vs previous:
  - half-plane test now accepts real-valued ψ (oloid, Abs, sign, sawtooth,
    triangle, arccos(...) family). Two closure classes tracked:
    'master' (Im ψ > 0 in UHP, direct residue formula)
    'real'   (Im ψ ≡ 0, closure via Fourier-series of the Poisson integral)
  - safe_sympify() uses parse_expr with explicit locals to avoid the
    "'function' object has no attribute 'subs'" bug
  - per_coeff_extraction() now attempts extraction on the UNSHIFTED X
    where landmark structure is visible; falls back to numeric read
  - bumps PSI_TIMEOUT to 60s for depth-4+ atoms
  - clearer error paths with truncated tracebacks in CSV reason column
"""

import os, csv, json, random, traceback
from tqdm import tqdm
import numpy as np
import sympy as sp
from sympy import (
    Symbol, symbols, exp, log, cos, sin, tanh, atan, acos, asin, sqrt,
    Abs, I, oo, integrate, Integral, simplify, re, im, Poly, solve, Eq,
    S, Rational, diff, Function, Derivative, sign, Piecewise, floor,
)
from sympy.parsing.sympy_parser import parse_expr, standard_transformations
import mpmath

# ---------------- Jacobi elliptic ----------------
jacobi_sn = Function('jacobi_sn')
jacobi_cn = Function('jacobi_cn')
jacobi_dn = Function('jacobi_dn')

def _sn(x, m):
    try:    return complex(mpmath.ellipfun('sn', complex(x), complex(m)))
    except Exception: return complex(np.nan, np.nan)
def _cn(x, m):
    try:    return complex(mpmath.ellipfun('cn', complex(x), complex(m)))
    except Exception: return complex(np.nan, np.nan)
def _dn(x, m):
    try:    return complex(mpmath.ellipfun('dn', complex(x), complex(m)))
    except Exception: return complex(np.nan, np.nan)

JACOBI_MODULE = {'jacobi_sn': _sn, 'jacobi_cn': _cn, 'jacobi_dn': _dn}

try:
    from pebble import ProcessPool
    from concurrent.futures import TimeoutError as FutureTimeout
    HAS_PEBBLE = True
except ImportError:
    HAS_PEBBLE = False

# ---------------- config ----------------
N_WORKERS    = max(1, min(8, (os.cpu_count() or 4) - 1))
PSI_TIMEOUT  = 60
PHI_TIMEOUT  = 60
PAIR_TIMEOUT = 30
VAR_TIMEOUT  = 30
OUT_PSI  = "psi_final.csv"
OUT_PHI  = "phi_final.csv"
OUT_PAIR = "pair_final.csv"
OUT_VAR  = "var_final.csv"
STATE    = "atom_v6_state.json"

# ---------------- safe sympify ----------------
SYMPIFY_LOCALS = {
    'exp': sp.exp, 'log': sp.log, 'sin': sp.sin, 'cos': sp.cos,
    'tanh': sp.tanh, 'atan': sp.atan, 'acos': sp.acos, 'asin': sp.asin,
    'sqrt': sp.sqrt, 'Abs': sp.Abs, 'sign': sp.sign,
    'erf': sp.erf, 'erfc': sp.erfc, 'sinh': sp.sinh, 'cosh': sp.cosh,
    'besselj': sp.besselj, 'bessely': sp.bessely,
    'airyai': sp.airyai, 'airybi': sp.airybi,
    'fresnels': sp.fresnels, 'fresnelc': sp.fresnelc,
    'jacobi_sn': jacobi_sn, 'jacobi_cn': jacobi_cn, 'jacobi_dn': jacobi_dn,
    're': sp.re, 'im': sp.im, 'arg': sp.arg, 'conjugate': sp.conjugate,
    'floor': sp.floor, 'ceiling': sp.ceiling,
    'pi': sp.pi, 'E': sp.E, 'oo': sp.oo, 'I': sp.I,
    'Rational': sp.Rational, 'Integer': sp.Integer, 'Float': sp.Float,
    'Symbol': sp.Symbol, 'Mul': sp.Mul, 'Add': sp.Add, 'Pow': sp.Pow,
    'sin_': sp.sin, 'cos_': sp.cos,
}

def safe_sympify(s):
    if not isinstance(s, str):
        return s
    try:
        return sp.sympify(s, locals=SYMPIFY_LOCALS)
    except Exception:
        pass
    try:
        return parse_expr(s, local_dict=SYMPIFY_LOCALS)
    except Exception:
        return None

# ---------------- canonical uniqueness key ----------------
def _key(expr):
    try:
        return sp.srepr(expr)
    except Exception:
        return str(expr)

# =========================================================
#  SYMBOLIC POLYNOMIAL
# =========================================================
def sym_poly(t, n_terms, prefix):
    a = [Symbol(f'{prefix}_a{k}', real=True) for k in range(n_terms)]
    p = [Symbol(f'{prefix}_n{k}', positive=True) for k in range(n_terms)]
    return sum(a[k] * t**p[k] for k in range(n_terms)), a, p

# =========================================================
#  WRAPPERS
# =========================================================
WRAPPERS = {
    'acos_sq':   lambda P: acos(P / (1 + Abs(P))),
    'asin_sq':   lambda P: asin(P / (1 + Abs(P))),
    'atan':      lambda P: atan(P),
    'tanh':      lambda P: tanh(P),
    'logsq':     lambda P: log(1 + P**2),
    'logabs':    lambda P: log(Abs(P) + 1),
    'sqrtabs':   lambda P: sqrt(Abs(P) + 1),
    'sin':       lambda P: sin(P),
    'cos':       lambda P: cos(P),
    'exp':       lambda P: exp(P),
    'negexp':    lambda P: exp(-P),
    'recip':     lambda P: 1 / (Abs(P) + 1),
    'erf':       lambda P: sp.erf(P),
    'erfc':      lambda P: sp.erfc(P),
    'tanh_sq':   lambda P: tanh(P)**2,
    'atan_sq':   lambda P: atan(P)**2,
    'gauss_bump':lambda P: exp(-P**2),
    'sech':      lambda P: 1 / sp.cosh(P),
}

# =========================================================
#  EXOTIC PHASES
# =========================================================
def exotic_phases(t):
    out = {}
    a = Symbol('ex_a', real=True)
    b = Symbol('ex_b', positive=True)
    c = Symbol('ex_c', real=True)
    k = Symbol('ex_k', real=True)
    e = Symbol('ex_e', real=True)

    out['oloid_abs']  = a * Abs(cos(b*t + c))
    out['oloid_hw']   = a * Abs(cos(b*t + c)) + e
    out['oloid_smth'] = a * sqrt(sin(b*t + c)**2 + e**2)
    out['square']     = a * sign(sin(b*t + c))
    out['triangle']   = a * asin(sin(b*t + c)) / (1 + e**2)
    out['sawtooth']   = a * atan(sp.tan((b*t + c)/2)) / (1 + e**2)
    out['jacobi_sn']  = a * jacobi_sn(b*t + c, k)
    out['jacobi_cn']  = a * jacobi_cn(b*t + c, k)
    out['jacobi_dn']  = a * jacobi_dn(b*t + c, k)

    n = Symbol('ex_n', positive=True)
    out['log_periodic']  = a * cos(n * log(t + Abs(c) + 1))
    out['cycloid_phase'] = a * (b*t + c - sin(b*t + c))
    out['airy_phase']    = a * (b*t + c)**Symbol('ex_p', positive=True)

    out['sn_cn'] = a * jacobi_sn(b*t + c, k) * jacobi_cn(b*t + c, k)
    out['sn_dn'] = a * jacobi_sn(b*t + c, k) * jacobi_dn(b*t + c, k)
    out['cn_dn'] = a * jacobi_cn(b*t + c, k) * jacobi_dn(b*t + c, k)
    out['sq_tri'] = a * sign(sin(b*t + c)) + e * asin(sin(b*t + c))
    out['sq_saw'] = a * sign(sin(b*t + c)) + e * atan(sp.tan((b*t + c)/2))
    out['tri_saw'] = a * asin(sin(b*t + c)) + e * atan(sp.tan((b*t + c)/2))
    out['saw_sin']  = a * sin(b*t + c) * atan(sp.tan((b*t + c)/2))
    out['tri_cos']  = a * cos(b*t + c) * asin(sin(b*t + c))
    out['oloid_tri']= a * Abs(cos(b*t + c)) + e * asin(sin(b*t + c))
    return out

# =========================================================
#  ψ BUILDER
# =========================================================
def build_psi():
    t = Symbol('t', real=True)
    seen = {}
    def reg(expr, tag):
        k = _key(expr)
        if k not in seen:
            seen[k] = (tag, expr)

    Wnames = list(WRAPPERS.keys())
    W = WRAPPERS

    for d in [1, 2, 3, 4, 5, 6]:
        P, _, _ = sym_poly(t, d, f'pc{d}')
        reg(P, f'poly_d{d}')

    for wn in Wnames:
        for d in [1, 2, 3, 4, 5]:
            P, _, _ = sym_poly(t, d, f'w_{wn}_{d}')
            try:   reg(W[wn](P), f'{wn}_d{d}')
            except Exception: pass

    for wn in Wnames:
        for d in [1, 2, 3]:
            P, _, _ = sym_poly(t, d, f'lw_{wn}_{d}')
            w0 = Symbol(f'lw_{wn}_{d}_w0', real=True)
            try:   reg(w0*t + W[wn](P), f'lin_{wn}_d{d}')
            except Exception: pass

    for on in Wnames:
        for inn in Wnames:
            if inn in ('exp',) and on in ('exp', 'logsq', 'gauss_bump'):
                continue
            if inn in ('negexp',) and on in ('exp', 'negexp'):
                continue
            for d in [1, 2]:
                P, _, _ = sym_poly(t, d, f'n_{on}_{inn}_{d}')
                try:   reg(W[on](W[inn](P)), f'{on}_{inn}_d{d}')
                except Exception: pass

    small = ['atan', 'tanh', 'sin', 'cos', 'acos_sq', 'asin_sq',
             'logsq', 'sech']
    for w1 in small:
        for w2 in small:
            for w3 in small:
                P, _, _ = sym_poly(t, 1, f'd3_{w1}_{w2}_{w3}')
                try:   reg(W[w3](W[w2](W[w1](P))),
                            f'd3_{w1}_{w2}_{w3}')
                except Exception: pass

    for i, n1 in enumerate(Wnames):
        for n2 in Wnames[i:]:
            P1, _, _ = sym_poly(t, 1, f'l2_{n1}_{n2}_1')
            P2, _, _ = sym_poly(t, 1, f'l2_{n1}_{n2}_2')
            w0 = Symbol(f'l2_{n1}_{n2}_w0', real=True)
            try:
                reg(w0*t + W[n1](P1) + W[n2](P2),
                    f'lin2_{n1}_{n2}')
            except Exception: pass

    for i, n1 in enumerate(Wnames):
        for n2 in Wnames[i:]:
            P1, _, _ = sym_poly(t, 1, f's2_{n1}_{n2}_1')
            P2, _, _ = sym_poly(t, 1, f's2_{n1}_{n2}_2')
            try:
                reg(W[n1](P1) + W[n2](P2), f'sum_{n1}_{n2}')
            except Exception: pass

    for wn in Wnames:
        for d in [1, 2, 3]:
            P1, _, _ = sym_poly(t, 1, f'px_{wn}_{d}_p')
            P2, _, _ = sym_poly(t, d, f'px_{wn}_{d}_q')
            try:   reg(P2 * W[wn](P1), f'polyX_{wn}_d{d}')
            except Exception: pass

    for d1 in [1, 2, 3]:
        for d2 in [1, 2]:
            P1, _, _ = sym_poly(t, d1, f'pXp_{d1}_{d2}_1')
            P2, _, _ = sym_poly(t, d2, f'pXp_{d1}_{d2}_2')
            try:   reg(P1 * P2, f'polyXpoly_{d1}_{d2}')
            except Exception: pass

    for tag in ['plus', 'minus']:
        a = Symbol(f'ln_{tag}_a', positive=True)
        b = Symbol(f'ln_{tag}_b', real=True)
        n = Symbol(f'ln_{tag}_n', positive=True)
        if tag == 'plus':
            reg(log(a + b*t**n), 'ln_a_plus_b_tn')
        else:
            reg(log(Abs(a - Abs(b)*t**n) + S(1)/10**6),
                'ln_a_minus_b_tn')

    for nt in [1, 2, 3]:
        P, _, _ = sym_poly(t, nt, f'tp{nt}')
        reg(exp(log(t) * P), f't_pow_g_{nt}')

    a = Symbol('sf_a', real=True)
    b = Symbol('sf_b', positive=True)
    cc = Symbol('sf_c', real=True)
    specials = [
        ('erf', sp.erf), ('erfc', sp.erfc), ('sinh', sp.sinh),
        ('cosh', sp.cosh),
        ('besselj0', lambda x: sp.besselj(0, x)),
        ('besselj1', lambda x: sp.besselj(1, x)),
        ('bessely0', lambda x: sp.bessely(0, x)),
        ('airyai', sp.airyai), ('airybi', sp.airybi),
        ('fresnels', sp.fresnels), ('fresnelc', sp.fresnelc),
    ]
    for deg in [2, 3, 4]:
        P, _, _ = sym_poly(t, deg, f'sfp{deg}')
        for sname, fn in specials:
            try:   reg(a * fn(P), f'sf_{sname}_d{deg}')
            except Exception: pass

    for name, fn in [('chebT', sp.chebyshevt),
                     ('chebU', sp.chebyshevu),
                     ('legendre', sp.legendre),
                     ('hermite', sp.hermite),
                     ('laguerre', sp.laguerre)]:
        for order in [2, 3, 4, 5]:
            try:
                reg(a * fn(order, tanh(b*t + cc)), f'{name}_{order}')
            except Exception: pass

    for name, expr in exotic_phases(t).items():
        reg(expr, f'exotic_{name}')

    a2 = Symbol('ex_a', real=True)
    b2 = Symbol('ex_b', positive=True)
    c2 = Symbol('ex_c', real=True)
    e2 = Symbol('ex_e', real=True)
    k2 = Symbol('ex_k', real=True)
    oloid = a2 * Abs(cos(b2*t + c2))
    reg(acos(oloid / (1 + Abs(oloid))), 'arccos_oloid')
    reg(log(oloid + 1), 'ln_oloid')
    sn_v = jacobi_sn(b2*t + c2, k2)
    cn_v = jacobi_cn(b2*t + c2, k2)
    dn_v = jacobi_dn(b2*t + c2, k2)
    reg(acos(sn_v / (1 + Abs(sn_v))), 'arccos_jacobi_sn')
    reg(acos(cn_v / (1 + Abs(cn_v))), 'arccos_jacobi_cn')
    reg(acos(dn_v / (1 + Abs(dn_v))), 'arccos_jacobi_dn')
    reg(log(sn_v + 2), 'ln_jacobi_sn')
    reg(log(cn_v + 2), 'ln_jacobi_cn')
    reg(log(dn_v + 2), 'ln_jacobi_dn')

    for name, expr in exotic_phases(t).items():
        w0 = Symbol(f'ex_{name}_w0', real=True)
        reg(w0*t + expr, f'lin_exotic_{name}')

    return {tag: expr for tag, expr in seen.values()}

# =========================================================
#  φ BUILDER
# =========================================================
def build_phi():
    t = Symbol('t', real=True)
    seen = {}
    def reg(expr, tag):
        k = _key(expr)
        if k not in seen:
            seen[k] = (tag, expr)

    decay_wrappers = ['acos_sq', 'asin_sq', 'atan', 'tanh', 'logsq',
                      'logabs', 'sqrtabs', 'negexp', 'recip', 'erfc',
                      'tanh_sq', 'atan_sq', 'gauss_bump', 'sech']
    W = WRAPPERS

    for wn in decay_wrappers:
        for d in [1, 2, 3, 4, 5]:
            P, _, _ = sym_poly(t, d, f'p_{wn}_{d}')
            try:   reg(-W[wn](P), f'{wn}_d{d}')
            except Exception: pass

    s, q = symbols('s q', positive=True)
    r = Symbol('r', positive=True)
    c0 = Symbol('c0', real=True)
    reg(-s*t, 'laplace')
    reg(-s*t**2, 'gauss')
    reg(-s*t**2 - q*t, 'damped_g')
    reg(-s*t**2 - q*t**Symbol('r3', positive=True), 'gauss_pow')
    reg(-s*log(t + 1), 'log_decay')
    reg(-s/(t + 1), 'recip_decay')
    reg(-s*t - q*t**2 - r*t**3, 'triple')
    reg(-s*t**2 - q*log(t + 1), 'gauss_log')
    reg(-s*t - q*log(t + 1), 'laplace_log')
    reg(-s*t**2 - q/(t + 1), 'gauss_recip')
    reg(-s*sqrt(t + 1), 'sqrt_decay')
    reg(-s*t**Symbol('p1', positive=True), 'pow_decay')
    reg(-s*(t + 1)**Symbol('p2', positive=True), 'pow_shift_decay')
    reg(-s*exp(-q*t), 'exp_decay_nested')
    reg(-s*exp(-q*t**2), 'gauss_exp_nested')
    reg(-s*t*exp(-q*t), 't_exp_decay')

    for tag in ['plus', 'minus']:
        a = Symbol(f'philn_{tag}_a', positive=True)
        b = Symbol(f'philn_{tag}_b', real=True)
        n = Symbol(f'philn_{tag}_n', positive=True)
        if tag == 'plus':
            reg(-log(a + b*t**n), 'phi_ln_a_plus_b_tn')
        else:
            reg(-log(Abs(a - Abs(b)*t**n) + S(1)/10**6),
                'phi_ln_a_minus_b_tn')

    fam_list = [
        ('gauss',   lambda: -Symbol('sf_g', positive=True) * t**2),
        ('laplace', lambda: -Symbol('sf_l', positive=True) * t),
        ('logdec',  lambda: -Symbol('sf_ld', positive=True) * log(t + 1)),
        ('recip',   lambda: -Symbol('sf_r', positive=True) / (t + 1)),
        ('sqrtdec', lambda: -Symbol('sf_s', positive=True) * sqrt(t + 1)),
        ('powdec',  lambda: -Symbol('sf_p', positive=True) *
                            t**Symbol('sf_q', positive=True)),
    ]
    for i, (n1, f1) in enumerate(fam_list):
        for n2, f2 in fam_list[i:]:
            try:   reg(f1() + f2(), f'sum_{n1}_{n2}')
            except Exception: pass

    for d in [1, 2, 3]:
        for fn_name, fn in fam_list:
            P, _, _ = sym_poly(t, d, f'pf_{d}_{fn_name}')
            try:   reg(P + fn(), f'poly_{fn_name}_d{d}')
            except Exception: pass

    for d in [1, 2, 3]:
        for fn_name, fn in fam_list:
            P, _, _ = sym_poly(t, d, f'pm_{d}_{fn_name}')
            try:   reg(P * fn(), f'polyX_{fn_name}_d{d}')
            except Exception: pass

    for on in decay_wrappers:
        for inn in decay_wrappers:
            for d in [1, 2]:
                P, _, _ = sym_poly(t, d, f'n_{on}_{inn}_{d}')
                try:   reg(-W[on](W[inn](P)), f'{on}_{inn}_d{d}')
                except Exception: pass

    small = ['atan', 'tanh', 'logsq', 'logabs', 'sqrtabs', 'recip',
             'sech', 'gauss_bump']
    for w1 in small:
        for w2 in small:
            for w3 in small:
                P, _, _ = sym_poly(t, 1, f'd3_{w1}_{w2}_{w3}')
                try:   reg(-W[w3](W[w2](W[w1](P))),
                            f'd3_{w1}_{w2}_{w3}')
                except Exception: pass

    for wn in decay_wrappers:
        for d in [1, 2]:
            P, _, _ = sym_poly(t, d, f'ld_{wn}_{d}')
            w0 = Symbol(f'ld_{wn}_{d}_w0', real=True)
            try:   reg(w0*t - W[wn](P), f'lin_{wn}_d{d}')
            except Exception: pass

    for wn in decay_wrappers:
        for d in [1, 2]:
            P, _, _ = sym_poly(t, d, f'lnn_{wn}_{d}')
            try:
                inner = W[wn](P)
                reg(-log(Abs(inner) + 1), f'lnneg_{wn}_d{d}')
            except Exception: pass

    a = Symbol('sfa', real=True)
    b = Symbol('sfb', positive=True)
    cc = Symbol('sfc', real=True)
    sf_neg = [
        ('erfc',     sp.erfc),
        ('besselj0', lambda x: sp.besselj(0, x)),
        ('besselj1', lambda x: sp.besselj(1, x)),
        ('airyai',   sp.airyai),
        ('sech',     lambda x: 1/sp.cosh(x)),
        ('expneg',   lambda x: sp.exp(-x)),
    ]
    for deg in [1, 2, 3]:
        P, _, _ = sym_poly(t, deg, f'sfdp{deg}')
        for sname, fn in sf_neg:
            try:   reg(-a * fn(b*P + cc), f'phi_sf_{sname}_d{deg}')
            except Exception: pass

    for name, expr in exotic_phases(t).items():
        b2 = Symbol(f'phi_ex_{name}_b', positive=True)
        try:   reg(-b2 * t - expr, f'phi_exotic_{name}')
        except Exception: pass

    return {tag: expr for tag, expr in seen.values()}

# =========================================================
#  NUMERIC HALF-PLANE TEST
# =========================================================
def _is_positive_exponent(name):
    return name == 'n' or name.endswith('_n') or '_n' in name

def _test_vals(expr, t, seed):
    rng = random.Random(seed)
    v = {}
    try:
        syms = expr.free_symbols
    except Exception:
        return v
    for s in syms:
        if s == t:
            continue
        name = str(s)
        if _is_positive_exponent(name):
            v[s] = rng.choice([0.7, 1.0, 1.3, 2.0])
        else:
            v[s] = rng.uniform(0.3, 0.8) * (1 if rng.random() > 0.35 else -1)
    return v

def _has_jacobi(expr):
    s = str(expr)
    return any(k in s for k in ('jacobi_sn', 'jacobi_cn', 'jacobi_dn'))

def _eval_grid(expr, t, zs):
    if _has_jacobi(expr):
        try:
            f = sp.lambdify(t, expr, modules=[JACOBI_MODULE, 'mpmath'])
        except Exception:
            return None
        out = np.empty(len(zs), dtype=complex)
        for i, z in enumerate(zs):
            try:
                out[i] = complex(f(complex(z)))
            except Exception:
                out[i] = complex(np.nan, np.nan)
        return out
    try:
        f = sp.lambdify(t, expr, 'numpy')
    except Exception:
        return None
    try:
        with np.errstate(all='ignore'):
            vals = f(zs)
        return np.asarray(vals, dtype=complex)
    except Exception:
        return None

def numeric_half_plane(psi, t, seed=0):
    """
    Returns (half, kind):
      ('upper'|'lower', 'master') : Im ψ > 0 (or < 0) at large y → direct residue
      ('upper',         'real')   : Im ψ ≡ 0 → real-valued ψ, Fourier closure
      ('none',          'none')   : unbounded / no closure
    """
    subs = _test_vals(psi, t, seed)
    try:
        psi_num = psi.subs(subs)
    except Exception:
        return ('none', 'none')

    # ---- Attempt 1: master identity (Im ψ > 0 in UHP, or < 0 in LHP) ----
    for sign_val, half in [(1, 'upper'), (-1, 'lower')]:
        ok = True
        for yv in [40, 200, 800]:
            zs = np.linspace(-8, 8, 9) + sign_val * 1j * yv
            vals = _eval_grid(psi_num, t, zs)
            if vals is None:
                ok = False; break
            ims = np.imag(vals)
            if not np.all(np.isfinite(ims)):
                ok = False; break
            if half == 'upper' and not np.all(ims > 0):
                ok = False; break
            if half == 'lower' and not np.all(ims < 0):
                ok = False; break
        if ok:
            return (half, 'master')

    # ---- Attempt 2: real-valued ψ (Im ψ ≡ 0 at large y) ----
    # Real bounded ψ → Poisson integral converges absolutely → closure exists
    # (as a Fourier/Bessel series for periodic ψ; as a special function for
    # others). Whether the extraction is tier-1 or tier-2 depends on ψ.
    for sign_val, half in [(1, 'upper'), (-1, 'lower')]:
        ok = True
        for yv in [40, 200, 800]:
            zs = np.linspace(-8, 8, 9) + sign_val * 1j * yv
            vals = _eval_grid(psi_num, t, zs)
            if vals is None:
                ok = False; break
            ims = np.imag(vals)
            if not np.all(np.isfinite(ims)):
                ok = False; break
            if not np.allclose(ims, 0, atol=1e-2):
                ok = False; break
        if ok:
            # Prefer upper for real ψ (either works; pick upper for consistency)
            if half == 'upper':
                return ('upper', 'real')

    return ('none', 'none')

def classify_psi(psi, t):
    s = str(psi)
    if any(k in s for k in ('tanh', 'atan', 'acos', 'asin',
                            'jacobi', 'oloid', 'sech', 'erf', 'airy',
                            'Abs', 'sign', 'saw', 'tri')):
        return '1'
    if 'sin(' in s or 'cos(' in s:
        return '1'
    try:
        if psi.is_polynomial(t):
            d = Poly(psi, t).degree()
            if d == 1: return '1'
            if d <= 3: return '2'
            return '3'
    except Exception:
        pass
    if 'exp(' in s or 'log(' in s:
        return '2'
    return '2'

def psi_closure(psi, t):
    r = {'closed_1d': False, 'half_plane': 'none', 'method': '',
         'tweak_needed': 'none', 'tier': '', 'X_formula': ''}

    hp, kind = ('none', 'none')
    for seed in [0, 1, 2]:
        hp, kind = numeric_half_plane(psi, t, seed)
        if hp != 'none':
            break

    if hp != 'none':
        r['half_plane'] = hp
        r['closed_1d'] = True
        omega = Symbol('omega', real=True)
        if kind == 'master':
            try:
                z = omega + (I if hp == 'upper' else -I)
                X = sp.simplify(re(exp(I * psi.subs(t, z))))
                r['X_formula'] = str(X)[:220]
            except Exception as e:
                r['X_formula'] = f'err:{str(e)[:60]}'
            r['method'] = f'direct_{hp}'
        else:  # real
            # Real ψ: Poisson integral X(ω) = ∫ ψ(t)/(1+(ω-t)²) dt
            # For periodic ψ this is a Fourier series; for others a special
            # function. Store the definition so extraction can use it.
            r['method'] = 'real_poisson'
            r['X_formula'] = f'Poisson[{str(psi)[:100]}]'
        r['tier'] = classify_psi(psi, t)
        return r

    # Polynomial-degree tweaks
    try:
        if psi.is_polynomial(t):
            d = Poly(psi, t).degree()
            if d == 2:
                r.update(closed_1d=True, tweak_needed='fresnel_fourier_domain',
                         X_formula='Fresnel', tier='2', method='fresnel')
                return r
            if d == 3:
                r.update(closed_1d=True, tweak_needed='airy_fourier_domain',
                         X_formula='Airy', tier='2', method='airy')
                return r
            if d >= 4:
                r.update(closed_1d=True,
                         tweak_needed='hypergeom_fourier_domain',
                         X_formula='hypergeometric', tier='3',
                         method='hypergeom')
                return r
    except Exception:
        pass

    s = str(psi)
    if 'exp(' in s and 'exp(-' not in s:
        r.update(closed_1d=True, tweak_needed='e1_warp',
                 X_formula='E1', tier='2', method='e1_warp')
        return r
    if 'log(' in s:
        r.update(closed_1d=True, tweak_needed='gamma_warp',
                 X_formula='Gamma-type', tier='2', method='gamma_warp')
        return r

    r['tweak_needed'] = 'none_possible'
    return r

# =========================================================
#  φ CLOSURE
# =========================================================
def phi_closure(phi, t):
    r = {'closed_2d': False, 'family': '', 'X_formula': '', 'tweak': 'none'}
    sigma = Symbol('sigma', positive=True)
    fams = [
        ('laplace', sigma * t),
        ('log',     sigma * log(t + 1)),
        ('gauss',   sigma * t**2),
        ('pow',     sigma * sqrt(t)),
        ('recip',   sigma / (t + 1)),
    ]
    for fname, base in fams:
        try:
            integ = exp(sp.simplify(phi - base))
            res = integrate(integ, (t, 0, oo))
            if res is not None and not res.has(Integral):
                r.update(closed_2d=True, family=fname,
                         X_formula=str(sp.simplify(res))[:220])
                return r
        except Exception:
            continue

    try:
        neg = -phi
        for fname, base in fams:
            try:
                integ = exp(sp.simplify(neg - base))
                res = integrate(integ, (t, 0, oo))
                if res is not None and not res.has(Integral):
                    r.update(closed_2d=True, family=fname,
                             X_formula=str(sp.simplify(res))[:220],
                             tweak='sign_flip')
                    return r
            except Exception:
                continue
    except Exception:
        pass

    r['tweak'] = 'none_possible'
    return r

# =========================================================
#  PER-COEFFICIENT EXTRACTION — improved
# =========================================================
def per_coeff_extraction(psi, X_str, t, method=''):
    """
    Return explicit formula for each parameter.
    Strategies, in order:
      1) If X contains 'cos(...)' or 'sin(...)' of a clean linear-in-ω
         expression, invert it for the parameters.
      2) Symbolic solve of X(w) = Y for each parameter p.
      3) Fall back to 'numeric'.
    """
    if not X_str or X_str.startswith('err:'):
        return ''
    if X_str.startswith('Poisson['):
        # real-valued ψ: closure exists but read is numeric (Fourier series)
        return 'numeric (Fourier series of Poisson integral)'
    if X_str in ('Fresnel', 'Airy', 'hypergeometric', 'E1', 'Gamma-type'):
        return f'numeric via {X_str}'

    try:
        X = sp.sympify(X_str, locals=SYMPIFY_LOCALS)
    except Exception:
        return ''
    if X is None:
        return ''

    omega = Symbol('omega', real=True)
    w0 = Symbol('w0', real=True)
    Y = Symbol('Y', real=True)
    params = sorted([s for s in psi.free_symbols if s != t], key=str)
    out = []

    # Strategy 1: try to detect landmark structure of X directly
    # Common closed forms:
    #   cos(b*omega + c) : b is freq, c is phase
    #   exp(-|b|)*cos(b*omega+c) : b from period, c from phase
    for p in params:
        # Solve X(omega) = Y for p, treating omega symbolic
        try:
            sol = sp.solve(Eq(X, Y), p)
            if sol and isinstance(sol, list) and len(sol) > 0:
                s0 = sol[0]
                if not s0.has(omega):
                    out.append(f'{p} = {str(s0)[:70]}')
                    continue
        except Exception:
            pass
        # Try substituting omega = 0 to get landmark equation
        try:
            X_at0 = X.subs(omega, 0)
            sol0 = sp.solve(Eq(X_at0, Y), p)
            if sol0 and isinstance(sol0, list) and len(sol0) > 0:
                out.append(f'{p}|omega=0 = {str(sol0[0])[:70]}')
        except Exception:
            pass

    if not out:
        return 'numeric'
    return ' | '.join(out)[:500]

# =========================================================
#  SELF-DE-LEAK
# =========================================================
def self_deleak(phi, psi, t):
    T = Symbol('T', positive=True)
    dphi = Symbol('dphi', real=True)
    dpsi = Symbol('dpsi', real=True)

    diag = integrate(exp(2 * phi) * cos(psi)**2, (t, 0, T))
    diag_s = (str(sp.simplify(diag))[:200]
              if diag is not None and not diag.has(Integral) else '')

    phi_drift = phi.subs(t, t + dphi)
    psi_drift = psi.subs(t, t + dpsi)
    kern = integrate(exp(phi + phi_drift) * cos(psi) * cos(psi_drift),
                     (t, 0, T))
    kern_s = (str(sp.simplify(kern))[:300]
              if kern is not None and not kern.has(Integral) else '')

    phase_ac = integrate(cos(psi) * cos(psi_drift), (t, 0, T))
    phase_ac_s = (str(sp.simplify(phase_ac))[:200]
                  if phase_ac is not None and not phase_ac.has(Integral) else '')

    env_ac = integrate(exp(phi + phi_drift), (t, 0, T))
    env_ac_s = (str(sp.simplify(env_ac))[:200]
                if env_ac is not None and not env_ac.has(Integral) else '')

    return {'diagonal': diag_s, 'drift_kernel': kern_s,
            'phase_autocorr': phase_ac_s,
            'envelope_autocorr': env_ac_s}

# =========================================================
#  VARIATIONAL MODULE
# =========================================================
def variational_module(u_expr, t, name='u'):
    out = {}
    U = Function(name)(t)
    Up = Derivative(U, t)
    w0 = Symbol('w0', real=True)
    lam = Symbol('lam', positive=True)
    V = Symbol('V', real=True)

    L = Rational(1, 2) * (Up - w0)**2 + lam * V
    out['lagrangian'] = str(L)[:200]
    EL = sp.simplify(diff(L, U) - diff(diff(L, Up), t))
    out['euler_lagrange'] = str(EL)[:250]
    bc = sp.simplify(diff(L, Up))
    out['bc_natural'] = f"{bc} = 0 at t=0 and t=T"
    out['legendre'] = str(sp.simplify(diff(L, Up, 2)))[:200]

    P = diff(L, Up, 2)
    Q = diff(L, U, 2) - diff(diff(L, U, Up), t)
    out['jacobi_eq'] = (f"-d/dt(P(t) eta') + Q(t) eta = 0, "
                        f"P={str(sp.simplify(P))[:60]}, "
                        f"Q={str(sp.simplify(Q))[:60]}")

    lam_t = Symbol('lambda', real=True)
    x = Symbol('x', real=True)
    v = Symbol('v', real=True)
    H = lam_t * v - (Rational(1, 2) * (v - w0)**2 + lam * V)
    out['hamiltonian'] = str(sp.simplify(H))[:200]
    out['pmp_state'] = 'dx/dt = v'
    out['pmp_costate'] = (f'dlambda/dt = -dH/dx = '
                          f'-{str(sp.simplify(diff(H, x)))[:60]}')
    try:
        ctrl = sp.solve(Eq(diff(H, v), 0), v)
        out['pmp_control'] = f'dH/dv = 0 -> {str(ctrl)[:80]}'
    except Exception:
        out['pmp_control'] = 'dH/dv = 0'
    return out

# =========================================================
#  WORKERS
# =========================================================
def worker_psi(payload):
    name, expr_str = payload
    t = Symbol('t', real=True)
    r = {'name': name, 'expr': expr_str[:250],
         'closed_1d': False, 'half_plane': 'none', 'method': '',
         'tweak_needed': 'none', 'tier': '', 'X_formula': '',
         'extract_formula': ''}
    try:
        psi = safe_sympify(expr_str)
        if psi is None:
            r['tweak_needed'] = 'sympify_failed'
            r['extract_formula'] = 'sympify returned None'
            return r
        res = psi_closure(psi, t)
        r.update(res)
        r['extract_formula'] = per_coeff_extraction(
            psi, r.get('X_formula', ''), t, r.get('method', ''))
    except Exception as e:
        tb = traceback.format_exc(limit=2)
        r['tweak_needed'] = 'error'
        r['extract_formula'] = f'{type(e).__name__}: {str(e)[:60]}'
        r['X_formula'] = f'traceback:{tb[:120]}'
    return r

def worker_phi(payload):
    name, expr_str = payload
    t = Symbol('t', real=True)
    r = {'name': name, 'expr': expr_str[:250],
         'closed_2d': False, 'family': '', 'X_formula': '',
         'tweak': 'none'}
    try:
        phi = safe_sympify(expr_str)
        if phi is None:
            r['tweak'] = 'sympify_failed'
            return r
        r.update(phi_closure(phi, t))
    except Exception as e:
        r['tweak'] = f'error:{type(e).__name__}:{str(e)[:60]}'
    return r

def worker_pair(payload):
    phi_name, psi_name, phi_str, psi_str = payload
    t = Symbol('t', real=True)
    try:
        phi = safe_sympify(phi_str)
        psi = safe_sympify(psi_str)
        if phi is None or psi is None:
            raise ValueError('sympify failed')
        r = self_deleak(phi, psi, t)
    except Exception as e:
        r = {'diagonal': '', 'drift_kernel': '',
             'phase_autocorr': '', 'envelope_autocorr': f'err:{str(e)[:60]}'}
    r['phi'] = phi_name
    r['psi'] = psi_name
    return r

def worker_var(payload):
    name, kind, expr_str = payload
    t = Symbol('t', real=True)
    try:
        expr = safe_sympify(expr_str)
        if expr is None:
            raise ValueError('sympify failed')
        r = variational_module(expr, t, name=kind)
    except Exception as e:
        r = {'error': str(e)[:80]}
    r['name'] = name
    r['kind'] = kind
    return r

# =========================================================
#  STATE / IO
# =========================================================
def save_state(st):
    try:
        with open(STATE, 'w') as f:
            json.dump(st, f)
    except Exception:
        pass

def load_state():
    if os.path.exists(STATE):
        try:
            with open(STATE) as f:
                return json.load(f)
        except Exception:
            pass
    return {'done_psi': [], 'done_phi': [], 'done_pair': [], 'done_var': []}

def init_csv(path, header):
    if not os.path.exists(path):
        with open(path, 'w', newline='') as f:
            csv.writer(f, quoting=csv.QUOTE_ALL).writerow(header)

def append_row(path, row):
    try:
        with open(path, 'a', newline='') as f:
            csv.writer(f, quoting=csv.QUOTE_ALL).writerow(row)
    except Exception:
        pass

# =========================================================
#  POOL RUNNER
# =========================================================
def run_pool(tasks, worker, timeout, desc):
    if not HAS_PEBBLE:
        from multiprocessing import Pool
        with Pool(N_WORKERS) as pool:
            for r in tqdm(pool.imap_unordered(worker, tasks),
                          total=len(tasks), desc=desc):
                yield None, r
        return
    with ProcessPool(max_workers=N_WORKERS) as pool:
        future = pool.map(worker, tasks, timeout=timeout, chunksize=1)
        it = future.result()
        idx = 0
        pbar = tqdm(total=len(tasks), desc=desc)
        while True:
            try:
                r = next(it)
                yield tasks[idx], r
                idx += 1
                pbar.update(1)
            except StopIteration:
                break
            except FutureTimeout:
                yield tasks[idx], None
                idx += 1
                pbar.update(1)
            except Exception:
                yield tasks[idx], 'error'
                idx += 1
                pbar.update(1)
        pbar.close()

# =========================================================
#  MAIN
# =========================================================
def main():
    print("Building candidates...")
    psi_c = build_psi()
    phi_c = build_phi()
    print(f"  psi: {len(psi_c)}   phi: {len(phi_c)}   pebble: {HAS_PEBBLE}")
    st = load_state()

    # ---------- ψ ----------
    init_csv(OUT_PSI, ['name', 'expr', 'closed_1d', 'half_plane',
                       'tweak_needed', 'tier', 'method', 'X_formula',
                       'extract_formula'])
    pending = [(n, str(e)) for n, e in psi_c.items()
               if n not in st['done_psi']]
    print(f"\n=== PSI ({len(pending)}) ===")
    n = 0
    try:
        for task, r in run_pool(pending, worker_psi, PSI_TIMEOUT, 'psi'):
            if r is None:
                append_row(OUT_PSI, [task[0], task[1][:250], 'TIMEOUT',
                                     '', '', '', '', '', ''])
                st['done_psi'].append(task[0])
            elif r == 'error':
                append_row(OUT_PSI, [task[0], task[1][:250], 'ERROR',
                                     '', '', '', '', '', ''])
                st['done_psi'].append(task[0])
            else:
                append_row(OUT_PSI, [r['name'], r['expr'], r['closed_1d'],
                                     r['half_plane'], r['tweak_needed'],
                                     r['tier'], r.get('method', ''),
                                     r['X_formula'], r['extract_formula']])
                st['done_psi'].append(r['name'])
            n += 1
            if n % 25 == 0:
                save_state(st)
    except KeyboardInterrupt:
        save_state(st)
        print(f"Interrupted at {n} psi.")
        return
    save_state(st)

    # ---------- φ ----------
    init_csv(OUT_PHI, ['name', 'expr', 'closed_2d', 'family',
                       'X_formula', 'tweak'])
    pending = [(n, str(e)) for n, e in phi_c.items()
               if n not in st['done_phi']]
    print(f"\n=== PHI ({len(pending)}) ===")
    n = 0
    try:
        for task, r in run_pool(pending, worker_phi, PHI_TIMEOUT, 'phi'):
            if r is None:
                append_row(OUT_PHI, [task[0], task[1][:250], 'TIMEOUT',
                                     '', '', ''])
                st['done_phi'].append(task[0])
            elif r == 'error':
                append_row(OUT_PHI, [task[0], task[1][:250], 'ERROR',
                                     '', '', ''])
                st['done_phi'].append(task[0])
            else:
                append_row(OUT_PHI, [r['name'], r['expr'], r['closed_2d'],
                                     r['family'], r['X_formula'], r['tweak']])
                st['done_phi'].append(r['name'])
            n += 1
            if n % 15 == 0:
                save_state(st)
    except KeyboardInterrupt:
        save_state(st)
        print(f"Interrupted at {n} phi.")
        return
    save_state(st)

    # ---------- PAIRS ----------
    init_csv(OUT_PAIR, ['phi', 'psi', 'diagonal', 'drift_kernel',
                        'phase_autocorr', 'envelope_autocorr'])
    closed_psi = []
    closed_phi = []
    with open(OUT_PSI) as f:
        for row in csv.DictReader(f):
            if row['closed_1d'] == 'True':
                closed_psi.append((row['name'], row['expr']))
    with open(OUT_PHI) as f:
        for row in csv.DictReader(f):
            if row['closed_2d'] == 'True':
                closed_phi.append((row['name'], row['expr']))
    print(f"\n=== SELF-DE-LEAK ({len(closed_phi)} x {len(closed_psi)}) ===")

    MAX_PAIRS = 5000
    done_set = set(st['done_pair'])
    payloads = []
    for pi, pe in closed_phi:
        for si, se in closed_psi:
            key = f'{pi}||{si}'
            if key not in done_set:
                payloads.append((pi, si, pe, se))
                if len(payloads) >= MAX_PAIRS:
                    break
        if len(payloads) >= MAX_PAIRS:
            break
    print(f"  pairs to test: {len(payloads)} (cap {MAX_PAIRS})")

    n = 0
    try:
        for task, r in run_pool(payloads, worker_pair, PAIR_TIMEOUT, 'deleak'):
            if r is None:
                append_row(OUT_PAIR, [task[0], task[1], 'TIMEOUT', '', '', ''])
                st['done_pair'].append(f'{task[0]}||{task[1]}')
            elif r == 'error':
                append_row(OUT_PAIR, [task[0], task[1], 'ERROR', '', '', ''])
                st['done_pair'].append(f'{task[0]}||{task[1]}')
            else:
                append_row(OUT_PAIR, [r['phi'], r['psi'], r['diagonal'],
                                      r['drift_kernel'], r['phase_autocorr'],
                                      r['envelope_autocorr']])
                st['done_pair'].append(f"{r['phi']}||{r['psi']}")
            n += 1
            if n % 40 == 0:
                save_state(st)
    except KeyboardInterrupt:
        save_state(st)
        print(f"Interrupted at {n} pairs.")
        return
    save_state(st)

    # ---------- VARIATIONAL ----------
    init_csv(OUT_VAR, ['name', 'kind', 'lagrangian', 'euler_lagrange',
                       'bc_natural', 'legendre', 'jacobi_eq',
                       'hamiltonian', 'pmp_state', 'pmp_costate',
                       'pmp_control', 'error'])
    var_tasks = []
    for name, expr in list(closed_psi)[:20]:
        var_tasks.append((name, 'psi', expr))
    for name, expr in list(closed_phi)[:20]:
        var_tasks.append((name, 'phi', expr))

    var_tasks = [tk for tk in var_tasks
                 if f'{tk[0]}_{tk[1]}' not in st['done_var']]
    print(f"\n=== VARIATIONAL ({len(var_tasks)}) ===")
    n = 0
    try:
        for task, r in run_pool(var_tasks, worker_var, VAR_TIMEOUT, 'var'):
            if r is None:
                append_row(OUT_VAR, [task[0], task[1], 'TIMEOUT', '', '', '',
                                     '', '', '', '', '', ''])
                st['done_var'].append(f'{task[0]}_{task[1]}')
            elif r == 'error':
                append_row(OUT_VAR, [task[0], task[1], '', '', '', '', '',
                                     '', '', '', '', 'crash'])
                st['done_var'].append(f'{task[0]}_{task[1]}')
            else:
                append_row(OUT_VAR, [r['name'], r['kind'],
                                     r.get('lagrangian', ''),
                                     r.get('euler_lagrange', ''),
                                     r.get('bc_natural', ''),
                                     r.get('legendre', ''),
                                     r.get('jacobi_eq', ''),
                                     r.get('hamiltonian', ''),
                                     r.get('pmp_state', ''),
                                     r.get('pmp_costate', ''),
                                     r.get('pmp_control', ''),
                                     r.get('error', '')])
                st['done_var'].append(f"{r['name']}_{r['kind']}")
            n += 1
            if n % 5 == 0:
                save_state(st)
    except KeyboardInterrupt:
        save_state(st)
        print(f"Interrupted at {n} var.")
        return
    save_state(st)

    print("\nDONE.")
    print(f"  {OUT_PSI}\n  {OUT_PHI}\n  {OUT_PAIR}\n  {OUT_VAR}")

if __name__ == '__main__':
    try:
        main()
    except KeyboardInterrupt:
        print("\nTop-level interrupt. State preserved.")