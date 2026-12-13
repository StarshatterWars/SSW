"""Run in the editor. Bake the MWR reverse once, then bind the full high-resolution deck."""
import unreal as u
assets=u.get_editor_subsystem(u.EditorAssetSubsystem)
world=u.get_editor_subsystem(u.UnrealEditorSubsystem).get_editor_world()
r=u.RenderingLibrary
v=u.Vector2D
c=u.LinearColor
folder='/Game/ThirdPerson/OrionRecreation/'
base='/Game/TeddysPokerClub/'
deck=base+'RingGamePokerBlueprint/Textures/CardDeck/'
suits=('Spades','Clubs','Diamonds','Hearts')
faces={s:[assets.load_asset(deck+'T_2ColorCards_Deck1_HighRes_'+s+rank+'_Diffuse') for rank in ('A','2','3','4','5','6','7','8','9','10','J','Q','K')] for s in suits}
assert all(t for cards in faces.values() for t in cards)
from pathlib import Path
import math
rt=r.create_render_target2d(world,512,768,u.TextureRenderTargetFormat.RTF_RGBA8_SRGB)
r.clear_render_target2d(world,rt,c(.018,.077,.225,1))
canvas,size,ctx=r.begin_draw_canvas_to_render_target(world,rt)
try:
    # Orion, north up. Head, shoulders, belt, sword, knees.
    stars=[(231,115,9),(106,204,18),(369,225,14),(205,387,13),(251,363,14),(298,338,13),
           (152,597,13),(425,545,18),(258,425,6),(268,454,8),(278,483,6)]
    for a,b in ((1,0),(0,2),(1,3),(3,4),(4,5),(5,2),(3,6),(5,7),(4,8),(8,9),(9,10)):
        canvas.draw_line(v(*stars[a][:2]),v(*stars[b][:2]),5,c(.34,.7,.99,1))
    for x,y,radius in stars:
        for angle in (0,math.pi/2):
            dx,dy=math.cos(angle)*radius*1.85,math.sin(angle)*radius*1.85
            canvas.draw_line(v(x-dx,y-dy),v(x+dx,y+dy),3,c(.7,.93,1,1))
        for dy in range(-radius,radius+1):
            dx=math.sqrt(radius*radius-dy*dy)
            canvas.draw_line(v(x-dx,y+dy),v(x+dx,y+dy),2,c(.9,.97,1,1))
    for offset,weight,tint in [(5,10,c(.84,.91,1,1)),(23,3,c(.44,.72,.95,1)),(31,1,c(.56,.78,1,1))]:
        canvas.draw_box(v(offset,offset),v(512-2*offset,768-2*offset),weight,tint)
finally:
    r.end_draw_canvas_to_render_target(world,ctx)
out=Path(u.Paths.project_dir()).resolve()/'ArtSource/UI/Orion/MWR'
r.export_render_target(world,rt,str(out),'T_MWR_OrionBack.png')
back=assets.load_asset(folder+'T_CardBack')
assert back
r.convert_render_target_to_texture2d_editor_only(world,rt,back)
back.set_editor_property('srgb',True)
assert assets.save_loaded_asset(back,False)
for label,tex in [('Ace',faces['Spades'][0]),('Queen',faces['Hearts'][11]),('Back',back)]:
    mat=assets.load_asset(folder+'M_Card'+label)
    edit=u.MaterialEditingLibrary
    edit.delete_all_material_expressions(mat)
    node=edit.create_material_expression(mat,u.MaterialExpressionTextureSample,-300,0)
    node.set_editor_property('texture',tex)
    assert edit.connect_material_property(node,'RGB',u.MaterialProperty.MP_BASE_COLOR)
    edit.recompile_material(mat)
    assert assets.save_loaded_asset(mat,False)
for model in ('BlackJackBlueprint/Versions/Version1/DA_BlackJackVersion1_DataAsset','VideoPokerBlueprint/VideoPokerVersions/Version1/DA_VideoPokerVersion1_DataAsset'):
    data=assets.load_asset(base+model)
    for suit in suits:
        key=suit+'Textures'
        old=data.get_editor_property(key)
        assert len(old)==13
        replacements=[assets.load_asset(deck+'T_2ColorCards_Deck1_HighRes_'+a.get_name()[2:]) if '_HighRes_' not in a.get_name() else a for a in old]
        assert all(replacements)
        data.set_editor_property(key,replacements)
    data.set_editor_property('BackFaceTexture',back)
    assert assets.save_loaded_asset(data,False)
    u.log('MWRDeck '+model)
