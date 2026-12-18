"""Generate orbital emissive coverage from catalog site vectors."""
import json, math, random, struct, zlib
from pathlib import Path

root = Path(__file__).resolve().parents[1]
galaxy = json.loads((root/'Content/GameData/Galaxy/galaxy.json').read_text())
bodies = [body for s in galaxy['systems'] for t in s['stellar'] for p in t['planet']
          for body in [p,*p['moon']] if body['locations']]
for planet in bodies:
    name = 'janek_lights' if planet['name']=='Janek' else 'ssw_'+planet['name'].lower().replace(' ','_')+'_sites'
    if 'lights' in planet:
        assert planet['lights']==name
    w,h=(4096,2048) if planet['name']=='Janek' else (2048,1024)
    coverage=bytearray(w*h)
    rng=random.Random(7543 if planet['name']=='Janek' else name)
    for site in planet['locations']:
        x,y,z=(site['position'][a] for a in 'xyz')
        lon=math.atan2(y,x)
        lat=math.atan2(z,math.hypot(x,y))
        # Resolve the orbital glow at video scale. Stretch longitude at the pole.
        def lamp(dx,dy,power,sigma):
            scale = w/4096
            if site['type']=='City':
                scale *= max(.27,min(1.5,(site['population']/13e6)**.16))
            dx,dy,sigma=dx*scale,dy*scale,max(.55,sigma*scale)
            lon_scale=max(.02,math.cos(lat+dy*math.pi/h))
            u=w*(.5+lon/math.tau)+dx/lon_scale
            v=h*(.5-lat/math.pi)-dy
            for j in range(max(0,int(v-3*sigma)),min(h,int(v+3*sigma)+1)):
                for i in range(int(u-3*sigma/lon_scale),int(u+3*sigma/lon_scale)+1):
                    d2=((i+.5-u)*lon_scale)**2+(j+.5-v)**2
                    k=j*w+i%w
                    coverage[k]=max(coverage[k],int(power*math.exp(-d2/(2*sigma*sigma))))
        if site['type']=='City':
            lamp(0,0,84,21)
            for i in range(12):
                angle=rng.random()*math.tau
                length=rng.uniform(17,49)
                for j in range(int(length)):
                    a=angle+.17*math.sin(j*.14)
                    r=j+rng.uniform(-.7,.7)
                    lamp(r*math.cos(a),r*math.sin(a),rng.randrange(100,251),.85)
                    if j%4==0:
                        for k in range(11):
                            lamp(r*math.cos(a)+rng.gauss(0,4),r*math.sin(a)+rng.gauss(0,4),rng.randrange(85,235),.95)
            lamp(0,0,255,3.)
        elif site['type']=='Airbase':
            for j in range(-5,6,2):
                for i in (-1.6,1.6):
                    lamp(i,j,255,.87)
            lamp(0,0,176,3.5)
        elif site['type']=='Installation':
            for i in (-3,0,3):
                lamp(i,0,224,1.1)
            lamp(0,0,112,4)
        else:
            raise ValueError(site['type'])
        print(site['name'], round(math.degrees(lat),3),round(math.degrees(lon),3))
    def chunk(tag,data):
        return struct.pack('>I',len(data))+tag+data+struct.pack('>I',zlib.crc32(tag+data))
    rgb=bytearray(w*h*3)
    for c in range(3): rgb[c::3]=coverage
    raw=b''.join(b'\0'+rgb[j*w*3:(j+1)*w*3] for j in range(h))
    out=root/'ArtSource/Planets'/(name+'.png')
    out.parent.mkdir(parents=True,exist_ok=True)
    out.write_bytes(b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',struct.pack('>IIBBBBB',w,h,8,2,0,0,0))+chunk(b'IDAT',zlib.compress(raw,9))+chunk(b'IEND',b''))
