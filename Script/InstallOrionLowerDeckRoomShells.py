"""Install missing lower-deck room shells without rebaking the rest of Orion."""
import unreal as u


def add_missing_lower_rooms(layout, scene, data, floors):
    editor=u.get_editor_subsystem(u.EditorActorSubsystem)
    assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
    labels={a.get_actor_label() for a in scene}
    wall=assets.load_asset("/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel")
    trim=assets.load_asset("/Game/ThirdPerson/OrionWayfinding/M_OrionCorridorCeilingCharcoal")
    cube=assets.load_asset("/Engine/BasicShapes/Cube")
    assert wall and trim and cube
    matches={"Aviation equipment store":"ServiceStores","Aircrew equipment workshop":"Maintenance",
             "Environmental service stores":"ServiceStores","Deck crew support":"CrewSupportCompact",
             "Engineering spares":"ServiceStores","Cargo inspection":"ServiceStores"}
    baked_walls=[]
    baked_plates=[]
    rooms=[]
    doors=list(layout.get_editor_property("crew_bulkhead_doors"))
    signs=list(layout.get_editor_property("interior_signs"))
    lights=list(layout.get_editor_property("lights"))

    def cube_at(label,folder,transform,material,solid):
        actor=editor.spawn_actor_from_class(u.StaticMeshActor,transform.translation,
                u.MathLibrary.quat_rotator(transform.rotation))
        assert actor,label
        actor.set_actor_label(label)
        actor.set_folder_path(u.Name(folder))
        actor.set_actor_scale3d(transform.scale3d)
        actor.static_mesh_component.set_static_mesh(cube)
        actor.static_mesh_component.set_material(0,material)
        actor.static_mesh_component.set_collision_profile_name("BlockAll" if solid else "NoCollision")

    def trs(x,y,z,width,depth,height):
        return u.Transform(location=u.Vector(x,y,z),scale=u.Vector(width/100,depth/100,height/100))

    for deck,z in floors.items():
        for room in data[deck]["rooms"]:
            label=room["code"]+" furnishings"
            if label in labels:
                continue
            assert room["name"] in matches,(label,"unknown planned room")
            assert room["code"]+" sliding door" not in labels,(label,"partial room already installed")
            area=f"Orion lower deck infill/Deck {deck}/{room['code']}"
            x0,y0,x1,y1=(v*100 for v in room["bounds"])
            x,y=(v*100 for v in room["door"])
            side=room["side"]
            rear=y1 if side>0 else y0
            height=315.0
            lintel=210.0
            half_door=87.0
            shell=(
                trs((x0+x1)/2,rear,z+height/2,x1-x0,16,height),
                trs(x0,(y0+y1)/2,z+height/2,16,y1-y0-16,height),
                trs(x1,(y0+y1)/2,z+height/2,16,y1-y0-16,height),
                trs((x0+x-half_door)/2,y,z+height/2,x-half_door-x0,16,height),
                trs((x1+x+half_door)/2,y,z+height/2,x1-x-half_door,16,height),
                trs(x,y,z+(height+lintel)/2,half_door*2,16,height-lintel),
            )
            for i,transform in enumerate(shell,1):
                cube_at(room["code"]+f" wall {i}",area,transform,wall,True)
            baked_walls.extend(shell)
            plate=trs(x,y-side*10,z+245,225,4,40)
            cube_at(room["code"]+" sign housing",area,plate,trim,False)
            baked_plates.append(plate)
            door_mount=u.Transform(location=u.Vector(x,y,z+105),rotation=u.Rotator(yaw=0 if side>0 else 180))
            doors.append(door_mount)
            door=editor.spawn_actor_from_class(u.PersonnelSlidingDoor,door_mount.translation,
                  u.MathLibrary.quat_rotator(door_mount.rotation))
            assert door,area
            door.set_actor_label(room["code"]+" sliding door")
            door.set_folder_path(u.Name(area))
            leaf=assets.load_asset("/Game/VattalusAssets/FenrisFrigate/Models/StaticVariant/Rooms/Brig/Fenris_Brig_Door150cm_01_")
            assert leaf
            extent,pivot=leaf.get_bounds().box_extent,leaf.get_bounds().origin
            component=door.get_editor_property("leaf_mesh")
            scale=u.Vector(87/max(extent.x,1),10/max(extent.y,1),105/max(extent.z,1))
            component.set_static_mesh(leaf)
            component.set_relative_scale3d(scale)
            component.set_relative_location(u.Vector(-pivot.x*scale.x,-pivot.y*scale.y,-pivot.z*scale.z),False,True)

            sign_mount=u.Transform(location=u.Vector(x,y-side*13,z+245),rotation=u.Rotator(yaw=-side*90))
            text=room["code"]+"\n"+room["name"].upper()
            sign=u.OrionInteriorSign()
            sign.set_editor_property("transform",sign_mount)
            sign.set_editor_property("text",text)
            sign.set_editor_property("size",9.5)
            signs.append(sign)
            preview=editor.spawn_actor_from_class(u.TextRenderActor,sign_mount.translation,
                   u.MathLibrary.quat_rotator(sign_mount.rotation))
            preview.set_actor_label(room["code"]+" room identifier")
            preview.set_folder_path(u.Name(area))
            preview.text_render.set_text(text)
            preview.text_render.set_world_size(9.5)
            preview.text_render.set_horizontal_alignment(u.HorizTextAligment.EHTA_CENTER)
            preview.text_render.set_vertical_alignment(u.VerticalTextAligment.EVRTA_TEXT_CENTER)

            position=u.Vector((x0+x1)/2,(y0+y1)/2,z+302)
            light=u.OrionLaunchLight()
            light.set_editor_property("position",position)
            light.set_editor_property("intensity",1450)
            light.set_editor_property("radius",940)
            lights.append(light)
            guide=editor.spawn_actor_from_class(u.PointLight,position)
            guide.set_actor_label(room["code"]+" ceiling light")
            guide.set_folder_path(u.Name(area))
            guide.get_component_by_class(u.PointLightComponent).set_intensity(1450)
            guide.get_component_by_class(u.PointLightComponent).set_attenuation_radius(940)

            bp=f"BP_OrionDeck11{matches[room['name']]}"
            cls=u.load_class(None,f"/Game/Models/Orion/Quarters/{bp}.{bp}_C")
            assert cls,bp
            actor=editor.spawn_actor_from_class(cls,u.Vector((x0+x1)/2,(y0+y1)/2-side*500,z),
                                               u.Rotator(yaw=0 if side>0 else 180))
            assert actor,label
            actor.set_actor_label(label)
            actor.set_folder_path(u.Name(area))
            placement=u.OrionQuartersPlacement()
            placement.set_editor_property("room_class",cls)
            placement.set_editor_property("transform",actor.get_actor_transform())
            rooms.append(placement)
            u.log(f"ORION_LOWER_ROOM_ADDED {label}")
    if rooms:
        groups=list(layout.get_editor_property("mesh_groups"))
        for transforms,material,collide in ((baked_walls,wall,True),(baked_plates,trim,False)):
            group=u.OrionLaunchMeshGroup()
            group.set_editor_property("mesh",cube)
            group.set_editor_property("materials",[material])
            group.set_editor_property("transforms",transforms)
            group.set_editor_property("chase_row",-1)
            group.set_editor_property("walk_collision",collide)
            groups.append(group)
        for field,value in (("mesh_groups",groups),("crew_bulkhead_doors",doors),
                            ("interior_signs",signs),("lights",lights)):
            layout.set_editor_property(field,value)
    return rooms
