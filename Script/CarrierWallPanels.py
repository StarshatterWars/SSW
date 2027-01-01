"""Validate the runtime FleetRegister and export the ArtSource wall variant gallery."""
from pathlib import Path
import json,re,html
root=Path(__file__).resolve().parents[1]
art=root/'ArtSource'
inventory={}
for f in sorted((root/'Content/GameData/Campaigns/OOB').glob('*.json')):
    for group in json.loads(f.read_text(encoding='utf-8-sig')):
        for unit in group.get('Unit',[]):
            if unit['UnitClass']=='Carrier' and not unit['UnitDesign'].startswith('Hulk-'):
                assert unit['UnitName'] not in inventory
                inventory[unit['UnitName']]=(unit['UnitRegnum'],unit['UnitDesign'])
rows=[]
for line in (root/'Source/StarshatterWars/Display/FleetRegister.inl').read_text().splitlines():
    if not re.search(r'"(?:CVL?|FCL?)-',line): continue
    name,num,design,reg,texture=re.findall(r'TEXT\("([^"]+)"\)',line)
    assert inventory.pop(name)==(num,design),name
    assert (root/f'Content/OrionWardrobe/Insignia/Fleet/{texture}.uasset').is_file()
    crest='SquadronIcons/CV6-Orion-Patch.png' if name=='Orion' else f'FlightSuits/Insignia/Ships/{texture[2:]}.png'
    logo='SquadronIcons/Terellian-Alliance-Patch.png' if 'Terellian' in line else 'UI/Factions/T_'+('Marakan' if 'Marakan' in line else 'Dantari')+'Logo.png'
    assert (art/crest).is_file() and (art/logo).is_file()
    rows.append((name,reg,texture,crest,logo))
assert not inventory and rows
page="""<!doctype html><meta charset=utf-8><title>Carrier wall panels</title>
<style>body{background:#070e16;color:#cdeafa;font:18px system-ui;margin:3vw}
main{display:grid;grid-template-columns:repeat(auto-fit,minmax(min(100%,520px),1fr));gap:18px}
article{display:flex;align-items:center;gap:4%;padding:4%;background:#112535;border:2px solid #526777;border-top:5px solid #89cae4}
img{width:19%;object-fit:contain;aspect-ratio:1}div{flex:1}b{display:block;letter-spacing:.08em;margin:6px 0;font-size:1.22em}
small{color:#e4ca90;letter-spacing:.1em}span{color:#87b1c3;font-size:.72em}</style><main>"""
for name,reg,texture,crest,logo in rows:
    page+=f'<article><img src="../{crest}" alt="Ship crest"><div><small>{reg}</small><b>{html.escape(name.upper())}</b><span>DECK DIRECTORY</span></div><img src="../{logo}" alt="Fleet insignia"></article>\n'
(art/'SquadronIcons/CarrierWallPanels.html').write_text(page+'</main>\n',encoding='utf-8')
print('Named hulls with source and Unreal crest verified:',len(rows))
