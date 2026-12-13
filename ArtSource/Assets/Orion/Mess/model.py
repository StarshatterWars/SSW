"""Orion mess equipment, metres in Blender. Chair and equipment face local -X."""
from pathlib import Path
import bpy,sys,math
from mathutils import Vector
sys.path.insert(0,'C:/Users/Carlo/.codex/skills/blender-modeler/scripts')
import modelkit as mk
out=Path(__file__).parent
bpy.ops.wm.read_factory_settings(use_empty=True)
navy=mk.material('OrionIndustrialBlue',(.07,.14,.22),metallic=.57,roughness=.46)
steel=mk.material('OrionIndustrialTitanium',(.37,.43,.48),metallic=.62,roughness=.4)
dark=mk.material('OrionIndustrialGraphite',(.025,.035,.05),metallic=.36,roughness=.52)
gold=mk.material('OrionIndustrialMarker',(.9,.42,.05),metallic=.16,roughness=.45)
models=[]
def box(label,x,y,z,a,b,c,mat,r=.01):
    ob=mk.box(label,(a,b,c),location=(x,y,z))
    mk.finish(ob,bevel=min(r,a*.38,b*.38,c*.38))
    ob.data.materials.append(mat)
    parts.append(ob)
    return ob
def label(text,x,y,z,size):
    bpy.ops.object.text_add(location=(x,y,z),rotation=(math.pi/2,0,-math.pi/2))
    ob=bpy.context.object
    ob.data.body=text
    ob.data.align_x=ob.data.align_y='CENTER'
    ob.data.size=size
    ob.data.extrude=.002
    ob.data.materials.append(steel)
    bpy.ops.object.convert(target='MESH')
    parts.append(bpy.context.object)
font=bpy.data.fonts.load(str(out.parents[3]/'Content/Font/SERPNTB.TTF'))
mottos={'Watch':'STAND THE WATCH','Crew':'ONE SHIP. ONE CREW.','Duty':'READY FOR DUTY'}
mottos.update({name:'HOME OF THE '+name.upper() for name in ('Stallions','Avengers','Warbirds','Starlifters')})
for kind in ('MessSeat','EnlistedTable','WasteBin','TrayReturn','TableMount','CoffeeStation','HotSign','ColdSign',*mottos):
    parts=[]
    if kind in mottos:
        label(mottos[kind],0,0,0,1)
        ob=parts[0]
        # Flat Serpentine letters in carrier blue-grey.
        ob.data.materials[0]=navy
        low=min((ob.matrix_world@v.co).z for v in ob.data.vertices)
        ob.location.z-=low
    elif kind in ('HotSign','ColdSign'):
        box('Enamel',0,0,.19,.036,.92,.38,navy,.015)
        box('Mount',.011,0,-.095,.035,.05,.19,steel)
        hot=kind=='HotSign'
        label('COFFEE' if hot else 'DRINKS',-.021,-.145,.186,.137)
        def line(y,z,w,h,angle=0):
            bar=box('Pictogram',-.022,.305+y,.19+z,.009,w,h,steel,.002)
            bar.rotation_euler.x=angle
        if hot:
            line(.015,-.029,.145,.1)
            line(.005,-.101,.20,.014)
            for z in (-.047,.018):line(-.077,z,.056,.014)
            line(-.104,-.014,.015,.071)
            for y in (-.035,.015,.065):
                line(y,.062,.014,.044,-.32)
                line(y,.1,.014,.04,.32)
        else:
            for n in range(6):line(0,-.107+.026*n,.107+.009*n,.027)
            line(0,.051,.176,.017)
            line(-.026,.084,.018,.077,.32)
            line(-.057,.119,.053,.015)
        for ob in parts:ob.location.z+=.19
    elif kind=='MessSeat':
        for sign in (-1,1):
            y=.201*sign
            box('Sled',0,y,.018,.48,.041,.036,dark)
            for x in (-.175,.175):box('Seat support',x,y,.222,.036,.035,.388,steel)
            box('Back post',.196,y,.642,.037,.036,.48,steel)
        box('Seat shell',0,0,.419,.485,.485,.058,dark,.026)
        box('Seat pad',-.018,0,.465,.448,.465,.068,navy,.029)
        box('Back shell',.207,0,.702,.059,.473,.299,navy,.027)
        box('Lumbar',.163,0,.687,.064,.39,.22,navy,.027)
        box('Lift grip',.201,0,.888,.064,.463,.054,dark,.02)
        box('Service stripe',.239,0,.799,.008,.417,.019,gold)
    elif kind=='EnlistedTable':
        box('Rail',0,0,.694,4.36,.52,.068,dark)
        box('Steel edge',0,0,.734,4.52,.86,.043,steel,.02)
        for x in (-1.5,0,1.5):
            box('Deck pad',x,0,.033,.36,.64,.066,dark,.027)
            for dx in (-.127,.127):
                for dy in (-.255,.255):
                    for sides,z,r,dep,mat in [(14,.069,.031,.007,steel),(6,.078,.019,.014,dark)]:
                        bpy.ops.mesh.primitive_cylinder_add(vertices=sides,radius=r,depth=dep,location=(x+dx,dy,z))
                        stud=bpy.context.object
                        stud.name='Deck fastener'
                        stud.data.materials.append(mat)
                        parts.append(stud)
            box('Pedestal',x,0,.36,.183,.32,.61,navy,.03)
            box('Foot trim',x,0,.092,.231,.352,.055,steel)
            box('Inset top',x,0,.76,1.493,.834,.021,steel)
        for sign in (-1,1):
            box('Edge band',0,.431*sign,.733,4.26,.008,.021,navy)
            for x in (-2.07,2.07):box('ID',x,.437*sign,.734,.098,.006,.022,gold)
    elif kind=='TableMount':
        box('Flange',0,0,.012,.42,.57,.024,steel)
        for dx in (-.165,.165):
            for dy in (-.232,.232):
                bpy.ops.mesh.primitive_cylinder_add(vertices=6,radius=.022,depth=.019,location=(dx,dy,.033))
                stud=bpy.context.object
                stud.data.materials.append(dark)
                parts.append(stud)
    elif kind=='CoffeeStation':
        box('Deck socket',0,0,.041,.61,.91,.082,dark)
        box('Locker',0,0,.47,.64,.945,.80,navy,.024)
        box('Counter',0,0,.887,.671,.98,.044,steel)
        box('Backboard',.287,0,1.3,.072,.94,.8,dark)
        box('Name board',.221,0,1.681,.21,.978,.154,navy)
        label('CV-6    /    COFFEE',.112,0,1.679,.078)
        for y in (-.232,.232):
            box('Locker door',-.324,y,.47,.02,.423,.747,steel)
            box('Latch',-.339,y,.725,.029,.145,.035,dark)
            box('Drip pan',-.209,y,.923,.246,.391,.035,dark)
            for k in range(-4,5):box('Drain slat',-.21,y+k*.038,.944,.205,.014,.011,steel)
            for z,r,h,mat in [(1.024,.151,.235,dark),(1.312,.168,.424,steel),
                              (1.124,.178,.053,dark),(1.52,.182,.048,dark),(1.556,.151,.042,steel)]:
                bpy.ops.mesh.primitive_cylinder_add(vertices=32,radius=r,depth=h,location=(.055,y,z))
                ob=bpy.context.object
                ob.data.materials.append(mat)
                parts.append(ob)
            for side in (-1,1):
                box('Guard',-.162,y+side*.081,1.21,.162,.019,.202,steel)
            box('Valve',-.171,y,1.196,.159,.056,.053,dark)
            box('Nozzle',-.23,y,1.148,.04,.039,.084,steel)
            box('Lever',-.214,y,1.259,.054,.043,.093,gold)
            box('Urn tag',-.119,y,1.403,.021,.228,.089,navy)
            label('REG' if y>0 else 'DECAF',-.133,y,1.401,.048)
    elif kind=='WasteBin':
        box('Base',0,0,.041,.49,.49,.082,dark)
        for s in (-1,1):
            box('Side',0,.23*s,.422,.484,.028,.716,navy)
            box('Body',.228*s,0,.422,.028,.44,.716,navy)
            box('Rim',0,.235*s,.787,.52,.05,.064,steel)
            box('Lip',.235*s,0,.787,.05,.42,.064,steel)
        box('Liner',0,0,.53,.44,.44,.025,dark)
        box('Placard',-.246,0,.593,.014,.398,.148,dark)
        box('Amber',-.253,0,.487,.011,.395,.023,gold)
        label('WASTE',-.256,0,.592,.079)
    else:
        box('Kick plate',0,0,.051,.53,1.02,.102,dark)
        box('Cabinet',0,0,.448,.557,1.066,.719,navy,.029)
        for s in (-1,1):
            box('Panel',-.283,.255*s,.444,.019,.49,.606,steel)
            box('Slot',-.296,.255*s,.67,.014,.219,.035,dark)
            box('Side rail',0,.528*s,1.026,.593,.041,.452,steel)
        box('Receiving counter',0,0,.829,.62,1.1,.07,steel,.017)
        for n in range(10):box('Roller',-.26+.058*n,0,.87,.038,.935,.026,dark)
        box('Header',0,0,1.288,.607,1.1,.168,navy)
        box('Line',-.304,0,1.208,.009,1.067,.015,gold)
        label('TRAY RETURN',-.31,0,1.289,.093)
        for n in range(3):
            z=.895+.024*n
            box('Tray',-.014,.213,z,.352,.47,.023,steel)
            box('Tray inset',-.014,.213,z+.011,.316,.435,.007,navy)
    bpy.ops.object.select_all(action='DESELECT')
    for ob in parts:
        ob.select_set(True)
        bpy.context.view_layer.objects.active=ob
        for mod in list(ob.modifiers):bpy.ops.object.modifier_apply(modifier=mod.name)
    bpy.context.view_layer.objects.active=parts[0]
    if len(parts)>1:bpy.ops.object.join()
    ob=bpy.context.object
    ob.name='SM_Orion'+kind
    bpy.ops.object.transform_apply(location=True,rotation=True,scale=True)
    assert abs(min(v.co.z for v in ob.data.vertices))<.001
    bpy.ops.object.mode_set(mode='EDIT')
    bpy.ops.mesh.select_all(action='SELECT')
    bpy.ops.uv.smart_project(island_margin=.01)
    bpy.ops.object.mode_set(mode='OBJECT')
    print(ob.name,tuple(round(x,3) for x in ob.dimensions),len(ob.data.loop_triangles))
    bpy.ops.export_scene.fbx(filepath=str(out/(ob.name+'.fbx')),use_selection=True,mesh_smooth_type='FACE')
    models.append(ob)
for i,ob in enumerate(models[6:]):ob.location=(10+i*3,0,0)
for ob,pos in zip(models,[(-.1,-.45,0),(0,1.4,0),(1,-1.25,0),(1,-.32,0),(-.72,-.18,0),(-1.3,-1.22,0)]):ob.location=pos
bpy.context.preferences.filepaths.save_version=0
bpy.ops.wm.save_as_mainfile(filepath=str(out/'OrionMess.blend'))
scene=bpy.context.scene
scene.render.engine='BLENDER_WORKBENCH'
scene.display.shading.color_type='MATERIAL'
scene.display.shading.show_cavity=True
scene.render.resolution_x=720
scene.render.resolution_y=450
scene.render.resolution_percentage=100
bpy.ops.object.camera_add()
scene.camera=bpy.context.object
scene.camera.data.type='ORTHO'
scene.camera.data.ortho_scale=6.2
for i,pos in enumerate([(-4,-6,4),(5,-6,4)]):
    scene.camera.location=pos
    scene.camera.rotation_euler=(Vector((0,0,.56))-Vector(pos)).to_track_quat('-Z','Y').to_euler()
    scene.render.filepath='D:/SSW/Saved/Song/messmodel%d.png'%i
    bpy.ops.render.render(write_still=True)
