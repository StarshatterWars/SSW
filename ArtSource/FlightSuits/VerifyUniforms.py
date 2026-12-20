import unreal as u
from pathlib import Path
base=Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir()))/'ArtSource/FlightSuits'
dest='/Game/OrionWardrobe/FlightSuits'
tools=u.AssetToolsHelpers.get_asset_tools()
assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
world=u.get_editor_subsystem(u.UnrealEditorSubsystem).get_editor_world()
u.SystemLibrary.execute_console_command(world,'Interchange.FeatureFlags.Import.FBX 0')
pilot=u.load_asset('/Game/OrionWardrobe/Assembled/MH_OrionPilot/Body/SKM_MH_OrionPilot_BodyMesh')
sk=pilot.get_editor_property('skeleton')
import math,json
def fetch(name):
    o=u.load_asset(dest+'/'+name)
    assert o,name
    return o
def ref(o):
    m=u.SkeletonModifier()
    assert m.set_skeletal_mesh(o)
    return {str(n):m.get_bone_transform(n,True) for n in m.get_all_bone_names()}
def components(v):
    return [v.x,v.y,v.z]
def verify():
    totals=0
    worst=0
    for size in ['Pilot','Zuri']:
        n='MH_OrionPilot'+('_Zuri' if size=='Zuri' else '')
        source=u.load_asset('/Game/OrionWardrobe/Assembled/'+n+'/Body/SKM_'+n+'_BodyMesh')
        reference=ref(source)
        for faction in ('','Marakan'):
            prefix='SKM_'+(faction+'_' if faction else '')+size+'_'
            metal=fetch('MI_'+faction+'RankMetal')
            for part in ['NamePlate']+[f'Rank{i:X}' for i in range(11)]:
                name=prefix+part
                assert (base/'Rig'/(name+'.fbx')).is_file(),name
                pin=fetch(name)
                assert pin.get_editor_property('materials')[0].get_editor_property('material_interface')==metal,name
                bounds=pin.get_bounds()
                if part!='NamePlate':
                    assert abs(bounds.origin.x)<1 and 14<bounds.box_extent.x<21,(name,bounds)
                else:
                    assert 5<bounds.origin.x<12 and 3<bounds.box_extent.x<6,(name,bounds)
                    scale=1.033 if size=='Zuri' else 1
                    assert (bounds.origin.z-bounds.box_extent.z)*scale>(145 if faction else 142),(name,bounds)
        helmet=fetch('SM_'+size+'_FlightHelmet')
        assert all(helmet.get_material(i) for i in range(2))
        assert 167<helmet.get_bounds().origin.z<178
        for f in sorted((base/'Rig').glob('SKM_*'+size+'*.fbx')):
            mesh=fetch(f.stem)
            assert mesh.get_editor_property('skeleton')==sk
            assert mesh.get_editor_property('materials')[0].get_editor_property('material_interface')
            pose=ref(mesh)
            assert set(pose)==set(reference),(len(pose),len(reference))
            for bone,t in pose.items():
                r=reference[bone]
                error=math.dist(components(t.translation),components(r.translation))
                worst=max(error,worst)
                assert error<.01,(f,bone,error)
                assert abs(sum(a*b for a,b in zip(components(r.rotation)+[r.rotation.w],components(t.rotation)+[t.rotation.w])))>.99999,bone
                assert math.dist(components(r.scale3d),components(t.scale3d))<.001
            w=u.SkinWeightModifier()
            assert w.set_skeletal_mesh(mesh)
            count=w.get_num_vertices()
            assert count>0
            for i in range(count):
                v=list(w.get_vertex_weights(i).values())
                assert v and len(v)<=8 and min(v)>=0 and abs(sum(v)-1)<.00002,(i,v)
            totals+=count
            u.log('RIG_IMPORT checked '+f.stem+' '+str(count))
    for size in ['Pilot','Zuri']:
        for prefix in ['','Marakan_']:
            helmet=fetch('SM_'+prefix+size+'_PressureHelmet')
            assert all(helmet.get_material(i) for i in range(6))
            assert 'M_ClearVisor' in [helmet.get_material(i).get_name() for i in range(6)]
    for p in (base/'Rig').glob('A_*.fbx'):
        clip=fetch(p.stem)
        assert clip.get_editor_property('skeleton')==sk and clip.get_play_length()>.9
    master=fetch('M_SSWUniform')
    for p in sorted((base/'PBR').glob('*.png')):
        t=fetch('T_'+p.stem)
        assert Path(t.get_editor_property('asset_import_data').get_first_filename()).resolve()==p.resolve(),p
        assert t.get_editor_property('srgb')==(not p.stem.endswith(('_N','_ORM')))
        if p.stem.endswith('_N'):
            assert t.get_editor_property('compression_settings')==u.TextureCompressionSettings.TC_NORMALMAP
            continue
        if p.stem.endswith('_ORM'):
            assert t.get_editor_property('compression_settings')==u.TextureCompressionSettings.TC_MASKS
            continue
        mi=fetch('MI_'+p.stem)
        assert mi.get_editor_property('parent')==master
        params=mi.get_editor_property('texture_parameter_values')
        assert len(params)==3 and all(p.get_editor_property('parameter_value') for p in params)
        assert params[1].get_editor_property('parameter_value').get_name().endswith('_N')
        assert params[2].get_editor_property('parameter_value').get_name().endswith('_ORM')
        assert mi.get_editor_property('texture_parameter_values')[0].get_editor_property('parameter_value')==fetch('T_'+p.stem)
    for row in json.loads((base/'Uniforms/Wardrobe.json').read_text()):
        assert fetch(row['mesh']) and fetch(row['boots']) and fetch('MI_'+row['name'])
        if row['gloves']:assert fetch(row['gloves'])
    a=fetch('A_OrionCockpitSeated')
    assert a.get_editor_property('skeleton')==sk and abs(a.get_play_length()-4)<.01
    catalog=json.loads((base/'Wardrobe.json').read_text())
    assert len(catalog)==64
    for row in catalog:
        assert row['bridgeOnly']==(row['role']=='Command')
        for key in ('mesh','material','boots','gloves','helmet'):
            if row[key]:assert u.load_asset(row[key]),row
    u.log('RIG_IMPORT PASS vertices='+str(totals)+' worst_cm='+str(worst))
verify()
