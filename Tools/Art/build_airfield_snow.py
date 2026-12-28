"""Create the native ground variant. Vertex red is snow retention."""
import unreal as u

ed = u.MaterialEditingLibrary
assets = u.EditorAssetLibrary
src = '/Game/Maps/Ground/M_JanekGround'
dst = '/Game/Maps/Ground/M_AirfieldGround'
if assets.does_asset_exist(dst):
    raise RuntimeError('Ground variant already exists. Preserve manual changes.')
mat = assets.duplicate_asset(src, dst)
base = u.MaterialProperty.MP_BASE_COLOR
old = ed.get_material_property_input_node(mat, base)
assert old
pin = ed.get_material_property_input_node_output_name(mat, base)

def node(cls, x, y):
    return ed.create_material_expression(mat, cls, x, y)

def connect(a, out, b, target):
    if not ed.connect_material_expressions(a, out, b, target):
        raise RuntimeError(f'{a} {out} -> {b} {target}')

vertex = node(u.MaterialExpressionVertexColor,-1430,800)
pack = node(u.MaterialExpressionScalarParameter,-1430,1050)
pack.set_editor_property('parameter_name','SnowPack')
pack.set_editor_property('default_value',0.0)
amount = node(u.MaterialExpressionMultiply,-1050,850)
connect(vertex,'R',amount,'A')
connect(pack,'',amount,'B')
snow = node(u.MaterialExpressionConstant3Vector,-930,610)
snow.set_editor_property('constant',u.LinearColor(.71,.79,.86,1.))
blend = node(u.MaterialExpressionLinearInterpolate,-480,380)
connect(old,pin,blend,'A')
connect(snow,'',blend,'B')
line = node(u.MaterialExpressionScalarParameter,-1400,1320)
line.set_editor_property('parameter_name','SnowLine')
line.set_editor_property('default_value',.3)
above = node(u.MaterialExpressionSubtract,-1030,1260)
connect(vertex,'G',above,'A')
connect(line,'',above,'B')
gain = node(u.MaterialExpressionMultiply,-830,1250)
gain.set_editor_property('const_b',22.)
connect(above,'',gain,'A')
sat = node(u.MaterialExpressionSaturate,-630,1200)
connect(gain,'',sat,'')
mask = node(u.MaterialExpressionMultiply,-380,1030)
connect(sat,'',mask,'A')
connect(amount,'',mask,'B')
connect(mask,'',blend,'Alpha')
assert ed.connect_material_property(blend,'',base)
ed.recompile_material(mat)
assert assets.save_loaded_asset(mat, False)
u.log('SSW snow material saved')

