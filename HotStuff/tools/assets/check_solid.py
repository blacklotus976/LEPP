"""Is the mouth a solid object or only a renderable surface? Per part:
closed (watertight) volume, holes (boundary edges), and tongue intersections."""
import struct, sys
import numpy as np, trimesh

def load(path):
    f = open(path, "rb"); assert f.read(4) == b"HSM1"
    nP, nA = struct.unpack("<ii", f.read(8)); acts = [f.read(16).rstrip(b"\0").decode() for _ in range(nA)]
    parts = []
    for _ in range(nP):
        name = f.read(32).rstrip(b"\0").decode(); mat, nv, nf = struct.unpack("<iii", f.read(12))
        V = np.frombuffer(f.read(nv * 12), np.float32).reshape(-1, 3); f.read(nv * 8); f.read(nv * 4)
        F = np.frombuffer(f.read(nf * 12), np.int32).reshape(-1, 3)
        mask, = struct.unpack("<i", f.read(4))
        for a in range(nA):
            if mask & (1 << a): f.read(nv * 12)
        parts.append((name, mat, V, F))
    return parts

parts = load(sys.argv[1])
meshes = {}
for name, mat, V, F in parts:
    m = trimesh.Trimesh(V, F, process=True)
    edges = trimesh.grouping.group_rows(m.edges_sorted, require_count=1)
    meshes[name] = m
    print(f"{name:13s} watertight={str(m.is_watertight):5s} open edges={len(edges):6d} pieces={len(m.split(only_watertight=False))}")
t = meshes["tongue"]
for other in ("teeth_top", "teeth_bottom", "lips"):
    o = meshes[other]
    if o.is_watertight:
        inside = o.contains(t.vertices).sum()
        print(f"tongue vertices inside {other}: {inside}")
    else:
        d = trimesh.proximity.signed_distance(o, t.vertices[::20]) if False else None
        print(f"tongue vs {other}: {other} is an open surface -> no inside/outside test possible")
