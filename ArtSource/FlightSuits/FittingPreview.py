"""Render SSW fitting samples with CPU Cycles. Visor shown on an unoccupied helmet."""
import bpy as b,sys
from pathlib import Path
from mathutils import Vector as V
base=Path.cwd()/'ArtSource/FlightSuits'
qa=Path.cwd()/'Saved/OrionQA'
def look(o,p):o.rotation_euler=(V(p)-o.location).to_track_quat('-Z','Y').to_euler()
def preview(size,faction,role):
    b.ops.wm.open_mainfile(filepath=str(base/'Rig'/(size+'_Rig.blend')))
    scene=b.context.scene
    scene.render.engine='CYCLES'
    scene.cycles.device='CPU'
    scene.cycles.samples=5
    scene.cycles.use_denoising=True
    scene.render.resolution_x=600;scene.render.resolution_y=900;scene.render.resolution_percentage=100
    scene.world=b.data.worlds.new('Soft studio')
    scene.world.color=(.12,.145,.18)
    scene.view_settings.view_transform='AgX'
    scene.view_settings.look='AgX - Medium High Contrast'
    for loc,power,color in [((135,-160,240),950000,(1,.92,.83)),((-135,-95,125),420000,(.75,.85,1)),((25,120,180),1250000,(.74,.85,1))]:
        b.ops.object.light_add(type='AREA',location=loc)
        light=b.context.object;light.data.energy=power;light.data.shape='DISK';light.data.size=115;light.data.color=color;look(light,(0,0,107))
    b.ops.object.camera_add(location=(174,-365,137))
    cam=b.context.object;scene.camera=cam;cam.data.type='ORTHO';cam.data.ortho_scale=211;look(cam,(0,0,94))
    for m in scene.objects:
        if m.type=='MESH':m.hide_render=True
    b.data.objects["root"].hide_render=False
    def garment(name,texture,key):
        obj=b.data.objects['SKM_'+name]
        obj.hide_set(False);obj.hide_render=False
        m=b.data.materials.new(texture)
        obj.data.materials.clear();obj.data.materials.append(m)
        m.use_nodes=True;nt=m.node_tree;shader=nt.nodes.get('Principled BSDF')
        def tex(k,lin=True):
            node=nt.nodes.new('ShaderNodeTexImage');node.image=b.data.images.load(str(base/'PBR'/(k+'.png')))
            if lin:node.image.colorspace_settings.name='Non-Color'
            return node.outputs[0]
        nt.links.new(tex(texture,False),shader.inputs['Base Color'])
        rgb=nt.nodes.new('ShaderNodeSeparateXYZ');nt.links.new(tex(key+'_ORM'),rgb.inputs[0])
        nt.links.new(rgb.outputs[1],shader.inputs['Roughness']);nt.links.new(rgb.outputs[2],shader.inputs['Metallic'])
        rev=nt.nodes.new('ShaderNodeVectorMath');rev.operation='MULTIPLY_ADD';rev.inputs[1].default_value=(1,-1,1);rev.inputs[2].default_value=(0,1,0)
        nt.links.new(tex(key+'_N'),rev.inputs[0])
        n=nt.nodes.new('ShaderNodeNormalMap');nt.links.new(rev.outputs[0],n.inputs['Color']);nt.links.new(n.outputs[0],shader.inputs['Normal'])
    pilot=role=='Flight'
    prefix=faction+'_'+size+'_'
    garment(prefix+'Flight' if pilot else size+'_Duty',prefix+role,prefix+('Flight' if pilot else 'Dress' if role=='Command' else 'Work'))
    for k in (['Gloves','Boots'] if pilot else ['DutyBoots']):garment(size+'_'+k,'Gear'+k,'Gear'+k)
    if pilot:
        scene.unit_settings.scale_length=1
        b.ops.import_scene.fbx(filepath=str(base/'Rig'/('SM_'+size+'_PressureHelmet.fbx')))
        m=next(o for o in b.context.selected_objects if o.type=='MESH')
        m.scale*=100
        red=faction=='Marakan'
        for slot in m.material_slots:
            mat=slot.material;mat.use_nodes=True
            shader=mat.node_tree.nodes.get('Principled BSDF')
            c={'Seal':(.009,.012,.015),'Titanium':(.26,.28,.295),'Branch':(.325,.057,.024) if red else (.075,.153,.246),'Indicator':(.53,.235,.063) if red else (.19,.46,.6),'Faceplate':(.016,.035,.048)}.get(mat.name,(.033,.044,.053))
            shader.inputs['Base Color'].default_value=(*c,1)
            shader.inputs['Metallic'].default_value=.38
            shader.inputs['Roughness'].default_value=.135 if mat.name=='Faceplate' else .44
    for obj in list(scene.objects):
        if obj.type=='MESH' and not obj.hide_render and obj.parent:
            obj.parent=None;obj.modifiers.clear()
            print('DATA',obj.name,obj.dimensions[:])
    scene.render.filepath=str(qa/(prefix+role+'_Studio.png'))
    b.ops.render.render(write_still=True)
    print('DATA rendered',scene.render.filepath,flush=True)
for arg in sys.argv[sys.argv.index('--')+1:]:preview(*arg.split('-'))
