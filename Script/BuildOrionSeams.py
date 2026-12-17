import json,shapely as s,numpy as np
from pathlib import Path
root=Path(__file__).resolve().parents[1]
data=json.loads((root/'Saved/Automation/OrionShellTriangles.json').read_text())
h=np.array(data.pop('OrionHullCommandWindows'))
floors={}
for n,ts in data.items():
 for t in ts:
    z=t[0][2]
    if all(abs(v[2]-z)<.05 for v in t) and (t[1][0]-t[0][0])*(t[2][1]-t[0][1])<(t[1][1]-t[0][1])*(t[2][0]-t[0][0]):
        floors.setdefault((int(n[7:9]),round(z,1)),[]).append(s.Polygon([v[:2] for v in t]))
out=[]
assert set(d for d,z in floors)==set(range(1,15))
for (d,z),polys in sorted(floors.items()):
 f=s.union_all(polys,grid_size=.01)
 lines=[]
 for tri in h[(h[:,:,2].min(axis=1)<z-.1)&(h[:,:,2].max(axis=1)>z-.1)]:
    pts=[a[:2]+(b[:2]-a[:2])*(z-.1-a[2])/(b[2]-a[2]) for a,b in zip(tri,np.roll(tri,1,axis=0)) if (a[2]<z-.1)!=(b[2]<z-.1)]
    if len(pts)==2:lines.append(s.LineString(pts))
 shell=s.union_all(lines,grid_size=.01)
 edges=s.union_all([p.exterior for p in s.get_parts(f) if p.area>10000])
 # Match only near-shell edges. Interior cutouts and mezzanines remain open.
 strips=[]
 for line in s.get_parts(edges):
    a=s.get_coordinates(s.segmentize(line,100))
    if len(a)<2:continue
    b=s.get_coordinates(s.shortest_line(s.points(a),shell))[1::2]
    dist=np.linalg.norm(a-b,axis=1)
    for j in np.where(np.maximum(dist[1:],dist[:-1])<=200)[0]:
        if max(dist[j:j+2])<.05:continue
        if np.linalg.norm(b[j+1]-b[j])>300:continue
        patch=s.Polygon([a[j],a[j+1],b[j+1],b[j]]).buffer(0)
        if patch.area>.005:strips.append(patch)
 if not strips:
    print(d,z,'internal')
    continue
 # Never extend across shaft or ladder openings.
 occupied=s.union_all([s.Polygon(p.exterior) for p in s.get_parts(f)])
 trim=s.union_all(strips,grid_size=.01).difference(occupied).simplify(.12)
 area=0
 for part in s.get_parts(trim):
    if part.geom_type!='Polygon' or part.area<1:continue
    tris=s.get_parts(s.constrained_delaunay_triangles(part))
    assert abs(sum(t.area for t in tris)-part.area)<.1
    area+=part.area
    for t in tris:
        out.append([(x,y,z) for x,y in list(s.orient_polygons(t).exterior.coords)[:-1]])
 print(d,z,round(area/10000,2),len(out))
(root/'Saved/Automation/OrionSeamFaces.json').write_text(json.dumps(out))
