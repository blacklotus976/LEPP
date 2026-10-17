"""Inspect the CGTrader inner-mouth OBJ: per-part bounds and counts."""
import sys
import numpy as np
import trimesh

path = sys.argv[1]
scene = trimesh.load(path, split_object=True, group_material=False, process=False, maintain_order=True)
geoms = scene.geometry if isinstance(scene, trimesh.Scene) else {"mesh": scene}
for name, g in geoms.items():
    b = g.bounds
    print(f"{name:28s} v={len(g.vertices):8d} f={len(g.faces):8d}  min={np.round(b[0],3)} max={np.round(b[1],3)} size={np.round(b[1]-b[0],3)}")
