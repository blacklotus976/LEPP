# startdiff.py -- does fit_gd_amp.py start exactly where the installed SUPER is? Prints every setting that differs.
import sys,json,ctypes,os;sys.path.insert(0,os.path.join(os.path.dirname(os.path.abspath(__file__)),'..'));import fit_super2 as F2,fit_gd_amp as G
specf=sys.argv[1];spec=json.load(open(specf));init=json.load(open(spec['init']))
fn=spec['train'][0];s=F2.settings_of(spec,fn);mk,_=F2.kv_maker(init,spec);kvA=mk(s)
d=ctypes.CDLL('build/Release/lepp_amp.dll');d.lepp_amp_create.restype=ctypes.c_void_p;d.lepp_amp_create.argtypes=[ctypes.c_char_p,ctypes.c_int];d.lepp_amp_settings.argtypes=[ctypes.c_void_p,ctypes.c_char_p,ctypes.c_int]
def live(kv):
    a=d.lepp_amp_create(";".join(f"{k}={v}" for k,v in kv.items()).encode(),48000);b=ctypes.create_string_buffer(1<<20);d.lepp_amp_settings(a,b,1<<20);return dict(p.split('=',1) for p in b.value.decode().split(';') if '=' in p)
cap={}
G.gd_core.descend=lambda f,u,**k:(0,u);G.gd_core.sweep=lambda f,c,cur,**k:(cur,0,False)
F2.targets=lambda spec,caps,cache:[[None]]*len(caps)
class P:
    def __init__(s,*a,**k):pass
    def __enter__(s):return s
    def __exit__(s,*a):pass
    def map(s,f,j):cap.setdefault('jobs',j);return [(0,0)]*len(j)
G.Pool=P;sys.argv=['x','data/super2/fitdll',specf,'nul','0','1'];G.main()
kvB=cap["jobs"][0][0];print("KVB",{k:v for k,v in kvB.items() if "pot" in k},"KVA",{k:v for k,v in kvA.items() if "pot" in k});A,B=live(kvA),live(kvB)
for k in sorted(set(A)|set(B)):
    if A.get(k)!=B.get(k): print("DIFF",k,A.get(k),B.get(k))
