import unreal as u,json
from pathlib import Path
root=Path(u.Paths.project_dir())
get=lambda a,k:a.get_editor_property(k)
V=u.Vector
l=u.load_asset('/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay')
out=[]
panes=json.loads((root/'ArtSource/Assets/Orion/Windows/command_windows.json').read_text())
bridge_floor=16563
min_check_z=min(bridge_floor,min(r["low"]*100-1 for r in panes))
welds=[]

def intersects(triangle,limits):
    # Clip the triangle to the six faces of the test volume.
    polygon=triangle
    for axis,(lo,hi) in enumerate(limits):
        for boundary,sign in ((lo,1),(hi,-1)):
            if not polygon:return False
            clipped=[]
            a=polygon[-1]
            for b in polygon:
                da=sign*(a[axis]-boundary)
                db=sign*(b[axis]-boundary)
                if (da>0)!=(db>0):
                    ratio=da/(da-db)
                    clipped.append(tuple(x+ratio*(y-x) for x,y in zip(a,b)))
                if db>0:clipped.append(b)
                a=b
            polygon=clipped
    return bool(polygon)

def inspect(m,t,parent=None):
 if not m:return
 if m.get_name()=='SM_OrionDeckEdgeWelds':
    # A single asset joins all decks. Its aggregate box spans the entire bridge.
    count=0
    for section in range(m.get_num_sections(0)):
        vertices,indices,*_=u.ProceduralMeshLibrary.get_section_from_static_mesh(m,0,section)
        assert len(indices)%3==0
        world=[t.transform_location(v) for v in vertices]
        if parent:world=[parent.transform_location(v) for v in world]
        pts=[v.to_tuple() for v in world]
        for i in range(0,len(indices),3):
            tri=[pts[indices[j]] for j in range(i,i+3)]
            count+=1
            ranges=[(min(a),max(a)) for a in zip(*tri)]
            if ranges[2][1]>=min_check_z:
                welds.append((ranges,tri))
    assert count>0,'No weld triangles available'
    u.log(f'HEAD_CHECK weld faces {count} upper {len(welds)}')
    return
 b=m.get_bounds()
 c=t.transform_location(b.origin)
 if parent:c=parent.transform_location(c)
 if abs(c.y)>24000:return
 h=b.box_extent
 if h.z*abs(t.scale3d.z)<2:return
 axes=[t.transform_location(b.origin+v) for v in (V(h.x,0,0),V(0,h.y,0),V(0,0,h.z))]
 if parent:axes=[parent.transform_location(v) for v in axes]
 e=[sum(abs(getattr(v-c,k)) for v in axes) for k in 'xyz']
 out.append([m.get_name(),*[round(v,2) for v in (*c.to_tuple(),*e)]])
for g in get(l,'mesh_groups'):
 if get(g,'hidden'):continue
 for t in get(g,'transforms'):inspect(get(g,'mesh'),t)
for group in [get(l,'officer_quarters')]+[get(get(ref,'asset'),'rooms') for ref in get(l,'interior_sections')]:
 for r in group:
  t=get(r,'transform')
  for f in get(r,'furnishings') or get(u.get_default_object(get(r,'room_class')),'furnishings'):
   inspect(get(f,'mesh'),get(f,'transform'),t)
for t in get(l,'crew_bulkhead_doors'):
 out.append(['door',*t.translation.to_tuple(),230,230,120])

# All dimensions in carrier-local centimetres. Hull cuts are separately ray-tested.
def hits(x0,x1,y0,y1,z0,z1):
    limits=((x0,x1),(y0,y1),(z0,z1))
    for ranges,tri in welds:
        if all(b>lo and a<hi for (a,b),(lo,hi) in zip(ranges,limits)) and intersects(tri,limits):
            yield ('SM_OrionDeckEdgeWelds',*tri[0],0,0,0)
    for n,x,y,z,w,d,h in out:
        if 'HullSpanReview' in n or 'DorsalWindows' in n or n=='OrionHullCommandWindows':continue
        if x+w>x0 and x-w<x1 and y+d>y0 and y-d<y1 and z+h>z0 and z-h<z1:
            yield (n,x,y,z,w,d,h)
aisle=[]
for side in (-1,1):
    aisle.extend(hits(1600,8120,3200*side-150,3200*side+150,bridge_floor,16800))
for x in (1750,7970):
    aisle.extend(hits(x-150,x+150,-3050,3050,bridge_floor,16800))
u.log('HEAD_CHECK bridge lane '+str(aisle[:6]))
blocked=[]
for r in panes:
    x,y,z=r['x']*100,r['interiorY']*100,50*(r['low']+r['high'])
    # Inspect the interior at 25 elevations through each angled window.
    for j in range(25):
        h=100*(r['low']+(.5+j)*(r['high']-r['low'])/25)
        plane=y+(h-z)*r['slopeYPerZ']
        y0,y1=sorted((plane,plane-r['side']*(300 if x<0 or r['deck']==1 else 800)))
        for obj in hits(x-r['width']*49,x+r['width']*49,y0,y1,h-1,h+1):
            n,a,b,c,w,d,t=obj
            if n=='Cube' and abs(x-a)<1 and abs(y-b)<1 and abs(z-c)<1:continue
            if obj not in blocked:blocked.append(obj)
u.log('HEAD_CHECK obstruction candidates '+str(len(blocked))+' '+str(blocked[:10]))
assert not aisle and not blocked
