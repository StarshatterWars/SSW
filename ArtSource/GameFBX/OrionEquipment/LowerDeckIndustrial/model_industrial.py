"""Build Orion shipboard spare-parts cases, cargo crates and service machinery."""
from pathlib import Path
import sys

import bpy
sys.path.insert(0,r"C:/Users/Carlo/.codex/skills/blender-modeler/scripts")
import modelkit as mk

out=Path(__file__).resolve().parent
for kind in ("PartsCase","CargoCrate","ServicePump"):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    navy = mk.material("OrionIndustrialBlue",(.07,.14,.22),metallic=.57,roughness=.48)
    titanium = mk.material("OrionIndustrialTitanium",(.31,.36,.39),metallic=.66,roughness=.40)
    graphite = mk.material("OrionIndustrialGraphite",(.045,.058,.07),metallic=.39,roughness=.57)
    amber = mk.material("OrionIndustrialMarker",(.76,.34,.042),metallic=.19,roughness=.47)
    parts=[]

    def box(name,pos,size,mat,bevel=.015):
        part=mk.box(name,size,location=pos)
        mk.finish(part,bevel=bevel)
        part.data.materials.append(mat)
        parts.append(part)

    if kind in ("PartsCase","CargoCrate"):
        factor=1 if kind=="CargoCrate" else .61
        def crate(name,pos,size,mat,bevel=.018):
            box(name,tuple(v*factor for v in pos),tuple(v*factor for v in size),mat,bevel*factor)
        crate("Deck skids",(0,0,.069),(1.34,.90,.138),graphite)
        crate("Reinforced shell",(0,0,.50),(1.23,.83,.76),navy,.056)
        crate("Interlocking lid",(0,0,.91),(1.30,.89,.105),titanium,.027)
        for x in (-.487,.487):
            crate("Vertical corner strap",(x,0,.509),(.081,.861,.771),titanium)
            for side in (-1,1):
                crate("Recessed latch",(x,side*.439,.824),(.126,.057,.138),graphite)
                crate("Catch lever",(x,side*.468,.826),(.058,.018,.094),titanium,.007)
        for side in (-1,1):
            crate("Recessed handgrip",(0,side*.417,.58),(.38,.036,.127),graphite,.013)
            crate("Grab edge",(0,side*.438,.622),(.24,.049,.034),titanium,.013)
            for x in (-.32,.32):
                crate("Parts category marker",(x,side*.421,.39),(.14,.025,.042),amber,.006)
    else:
        box("Bolted foundation",(0,0,.071),(1.92,1.09,.142),graphite,.025)
        box("Motor housing",(-.28,0,.595),(1.14,.75,.91),navy,.09)
        box("Pump junction",(.51,0,.61),(.58,.81,.94),titanium,.07)
        for y in (-.42,.42):
            box("Flanged service port",(.49,y,.70),(.29,.16,.31),graphite,.04)
            box("Connector cap",(.49,y*1.26,.70),(.22,.09,.25),navy,.028)
        for x in (-.76,-.57,-.38,-.19):
            box("Heat sink rib",(x,0,.596),(.055,.79,.93),graphite,.012)
        box("Service housing",(-.36,-.30,1.103),(.53,.34,.18),graphite,.021)
        box("Status face",(-.36,-.485,1.105),(.39,.026,.095),navy,.009)
        for x in (-.48,-.36,-.24):
            box("Status indicator",(x,-.502,1.106),(.039,.022,.031),amber,.004)
        for x in (-.72,.72):
            for y in (-.47,.47):
                box("Deck anchor",(x,y,.155),(.17,.14,.055),titanium,.011)
    bpy.ops.object.select_all(action="DESELECT")
    for obj in parts:
        obj.select_set(True)
        bpy.context.view_layer.objects.active=obj
        for mod in list(obj.modifiers):
            bpy.ops.object.modifier_apply(modifier=mod.name)
    bpy.context.view_layer.objects.active=parts[0]
    bpy.ops.object.join()
    mesh=bpy.context.object
    mesh.name="SM_Orion"+kind
    bpy.ops.object.transform_apply(location=True,rotation=True,scale=True)
    assert abs(min(v.co.z for v in mesh.data.vertices))<.001,kind
    bpy.ops.export_scene.fbx(filepath=str(out/(mesh.name+".fbx")),use_selection=True,mesh_smooth_type="FACE")
