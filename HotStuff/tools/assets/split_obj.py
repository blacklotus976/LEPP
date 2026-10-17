"""Split a multi-object OBJ into per-object meshes (positions + triangles + uvs).

usage: split_obj.py <in.obj> <out_dir>
Writes <out_dir>/<object>.npz with V (n,3) float32, F (m,3) int32, UV (n,2) or empty.
Quads/ngons are fan-triangulated. Vertices are re-indexed per object.
"""
import os
import sys
import numpy as np


def main(path, out_dir):
    os.makedirs(out_dir, exist_ok=True)
    V, VT = [], []
    objects = {}          # name -> list of face tuples (vi, ti)
    cur = None
    with open(path, "r", errors="ignore") as f:
        for line in f:
            if line.startswith("v "):
                p = line.split()
                V.append((float(p[1]), float(p[2]), float(p[3])))
            elif line.startswith("vt "):
                p = line.split()
                VT.append((float(p[1]), float(p[2])))
            elif line.startswith("f "):
                idx = []
                for tok in line.split()[1:]:
                    parts = tok.split("/")
                    vi = int(parts[0])
                    ti = int(parts[1]) if len(parts) > 1 and parts[1] else 0
                    idx.append((vi, ti))
                for k in range(1, len(idx) - 1):
                    objects[cur].append((idx[0], idx[k], idx[k + 1]))
            elif line.startswith("o ") or line.startswith("g "):
                cur = line.split(maxsplit=1)[1].strip()
                objects.setdefault(cur, [])
    V = np.asarray(V, np.float32)
    VT = np.asarray(VT, np.float32) if VT else np.zeros((0, 2), np.float32)
    for name, tris in objects.items():
        if not tris:
            continue
        t = np.asarray(tris, np.int64)            # (m,3,2)
        vi = t[..., 0] - 1
        ti = t[..., 1] - 1
        uniq, inv = np.unique(vi.reshape(-1), return_inverse=True)
        Fo = inv.reshape(-1, 3).astype(np.int32)
        Vo = V[uniq]
        UVo = np.zeros((0, 2), np.float32)
        if len(VT):
            UVo = np.zeros((len(uniq), 2), np.float32)
            UVo[inv] = VT[ti.reshape(-1)]
        np.savez_compressed(os.path.join(out_dir, name + ".npz"), V=Vo, F=Fo, UV=UVo)
        b0, b1 = Vo.min(0), Vo.max(0)
        print(f"{name:26s} v={len(Vo):8d} f={len(Fo):8d} min={np.round(b0, 4)} max={np.round(b1, 4)}")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
