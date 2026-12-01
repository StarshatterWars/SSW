"""Build the editable standard Orion officer apartment at a placement origin."""
import unreal

PACK_ASSETS = {
    'floor': 'FloorCeilMeshes/SM_FloorBedRoom4x4',
    'ceiling': 'FloorCeilMeshes/SM_BedroomCeiling-3-V02',
    'wall': 'BedroomMeshes/SM_BedroomWallPanel',
    'bed': 'BedroomMeshes/SM_BedFrameV001',
    'mattress': 'BedroomMeshes/SM_Mattress',
    'pillow': 'BedroomMeshes/SM_BedroomPillow',
    'closet': 'BedroomMeshes/SM_BedroomCloset',
    'closet_leaf': 'BedroomMeshes/SM_BedroomClosetDoor_V02',
    'desk': 'BedroomMeshes/SM_BedroomDeskV03',
    'sink': 'BedroomMeshes/SM_BathShowerSink',
    'toilet': 'BedroomMeshes/SM_BedroomToliet',
    'faucet': 'BedroomMeshes/SM_ShowerHeadFaucet',
    'sofa': 'FurnitureMeshes/SM_Sofa_LoveSeat_V008',
    'chair': 'FurnitureMeshes/SM_Chair_Dinning',
    'table': 'FurnitureMeshes/SM_Table_B_Small',
    'frame': 'IntrWallsMeshes/SM_Interior_Wall_A_Door_frame',
}

LOUNGE_ASSETS = (
    'StackKitchMeshes/SM_BarTopStraight', 'FurnitureMeshes/SM_BarStole',
    'FurnitureMeshes/SM_Sofa_Curve_V009', 'FurnitureMeshes/SM_Sofa_Chair_V008',
    'FurnitureMeshes/SM_CoffeeTable_A', 'FurnitureMeshes/SM_CoffeeTable_C',
    'FurnitureMeshes/SM_CoffeeSideTable_C', 'FurnitureMeshes/SM_ReadingLamp',
    'FurnitureMeshes/SM_Decrative_Wall_V02', 'FurnitureMeshes/SM_Decrative_Wall_V032meter',
    'FurnitureMeshes/SM_plant_B',
    'StackKitchMeshes/SM_StackingBox_D_DrinkMachine',
    'StackKitchMeshes/SM_StackingBox_B_Shelves', 'StackKitchMeshes/SM_StackingBox_A_Oven',
    'StackKitchMeshes/SM_StackingBox_StoveTop', 'StackKitchMeshes/SM_StackingBoxSink',
    'WallDetailsMeshes/SM_Wall_Detail', 'WallDetailsMeshes/SM_Wall_Detail_Corner',
)

MAP = '/Game/ThirdPerson/Maps/OrionOfficerApartment'
PACK = '/Game/SciFiOrionMarsLivingQuarters/Meshes/'
FOLDER = 'Officer apartment'
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)


def require(path):
    asset = assets.load_asset(path)
    assert asset, path
    return asset


models = {key: require(PACK+path) for key,path in PACK_ASSETS.items()}
cube = require('/Engine/BasicShapes/Cube')
steel = require('/Game/ThirdPerson/OrionLaunchBayMakeover/M_OrionMezzanineSlate')
if assets.does_asset_exist(MAP):
    assert levels.load_level(MAP)
    for actor in actors.get_all_level_actors():
        if str(actor.get_folder_path()) == FOLDER:
            assert actors.destroy_actor(actor)
else:
    assert levels.new_level(MAP)


def spawn(cls, name, x, y, z, yaw=0):
    actor = actors.spawn_actor_from_class(cls, unreal.Vector(x*100,y*100,z*100), unreal.Rotator(yaw=yaw))
    actor.set_actor_label(name)
    actor.set_folder_path(unreal.Name(FOLDER))
    return actor


def fit(name, model, center, size, collision=True, material=None):
    bounds = model.get_bounds()
    extents = bounds.box_extent
    scale = unreal.Vector(*(desired*50/extent for desired,extent in zip(size,(extents.x,extents.y,extents.z))))
    p = tuple(center)
    actor = spawn(unreal.StaticMeshActor, name, p[0]-bounds.origin.x*scale.x/100,
                  p[1]-bounds.origin.y*scale.y/100, p[2]-bounds.origin.z*scale.z/100)
    actor.set_actor_scale3d(scale)
    component = actor.get_component_by_class(unreal.StaticMeshComponent)
    component.set_static_mesh(model)
    component.set_collision_profile_name('BlockAll' if collision else 'NoCollision')
    if material:
        component.set_material(0,material)
    return actor


def block(name, center, size):
    return fit(name,cube,center,size,material=steel)


def prop(key,name,x,y,z,width,depth,height,collision=True):
    return fit(name,models[key],(x,y,z+height/2),(width,depth,height),collision)


# 12 x 7.2 m footprint fits inside the existing review's 13 x 7.67 m officer bay.
# The entry is centered at X=0, with the finished deck at Z=0.
block('Continuous deck collision', (6,0,-.23),(12,7.2,.40))
for x in (2.,6.,10.):
    for y in (-1.8,1.8):
        prop('floor','Apartment deck panel',x,y,-.05,4,3.6,.05)
        prop('ceiling','Apartment ceiling panel',x,y,3.04,3.98,3.58,.20,False)
for side in (-1,1):
    block('Side bulkhead',(6,side*3.58,1.6),(12,.16,3.2))
    block('Entry wall',(0,side*2.3,1.6),(.18,2.64,3.2))
    for x in (1.,3.,5.,7.,9.,11.):
        prop('wall','Cabin lining',x,side*3.46,.04,1.98,.12,2.88,False)
block('Entry header',(0,0,2.78),(.18,1.98,.84))
block('Aft bulkhead',(12,0,1.6),(.18,7.2,3.2))
prop('frame','Entry frame',.08,0,0,.21,2.1,2.38,False)
block('Private head wall',(8.8,1.91,1.55),(.15,3.2,3.1))
block('Head partition left',(9.18,.31,1.55),(.64,.15,3.1))
block('Head partition right',(11.46,.31,1.55),(.96,.15,3.1))
block('Head doorway lintel',(10.28,.31,2.68),(1.55,.15,.84))

prop('sofa','Sitting area sofa',2.25,2.67,0,2.2,.91,.92)
prop('table','Sitting area table',2.4,1.35,0,1.14,.67,.55)
prop('desk','Workstation',4.3,-2.89,0,2.15,.77,.90)
prop('chair','Desk chair',4.28,-1.78,0,.54,.56,.93)
prop('closet','Wardrobe',6.74,3.09,0,1.72,.65,2.27)
prop('closet_leaf','Wardrobe door',6.74,2.74,0,1.69,.10,2.24,False)
prop('bed','Berth frame',10.05,-2.20,0,2.3,1.54,.64)
prop('mattress','Berth mattress',10.05,-2.20,.62,2.10,1.37,.22)
prop('pillow','Berth pillow',10.73,-2.20,.82,.49,.72,.13,False)
prop('sink','Private head basin',9.2,2.65,0,.62,.55,.89)
prop('toilet','Private head toilet',10.44,2.86,0,.60,.66,.79)
block('Shower tray',(11.32,1.15,.025),(1.12,1.12,.05))
prop('faucet','Shower fitting',11.77,1.15,1.67,.23,.23,.63,False)

for x,y in ((1.6,0),(4.6,0),(7.7,0),(10.5,-1.65),(10.5,1.96)):
    lamp=spawn(unreal.PointLight,'Apartment ceiling light',x,y,2.87)
    light=lamp.get_component_by_class(unreal.PointLightComponent)
    light.set_intensity(470)
    light.set_attenuation_radius(540)
    light.set_cast_shadows(False)

assert levels.save_current_level()
unreal.log(f'ORION_OFFICER_APARTMENT saved 12 by 7.2 m module with {len(models)} pack assets')
