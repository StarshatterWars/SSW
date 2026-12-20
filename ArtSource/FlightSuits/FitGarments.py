"""Run in Marvelous Designer 2026.2 on a blank scene, after FlightImport.py.
Writes only new fitting projects. Set jobs to the missing variants to rebuild.
"""
import ApiTypes,import_api as imp,export_api as exp,pattern_api as pat,utility_api as util,fabric_api as fab
from pathlib import Path
root=Path('D:/SSW/ArtSource/FlightSuits')
qa=Path('D:/SSW/Saved/OrionQA/FlightSuits')
def load_flight(size,faction):
    name=faction+'_'+size+'_Flight'
    opt=ApiTypes.ImportExportOption()
    opt.scale=1.0
    opt.bAddArrangementPoints=False
    opt.bAutoCreateFittingSuit=False
    opt.ImportObjectType=0
    opt.bAdd=False
    util.NewProject()
    print('avatar',size)
    if not imp.ImportOBJ((qa/(size+'_Form_mm.obj')).as_posix(),opt): raise RuntimeError('Import failed for '+name)
    opt.bAdd=True
    opt.ImportObjectType=2
    opt.bTrace2DPatternsUVMap=True
    print('garment',name)
    if not imp.ImportOBJ((root/(name+'.obj')).as_posix(),opt): raise RuntimeError('Import failed for '+name)
    print('panels',pat.GetPatternCount(),'fabric',fab.GetFabricCount(True))
    for i in range(pat.GetPatternCount()):
        box=pat.GetBoundingBoxOfPattern(i)
        print(i,round(float(box['Width'])),round(float(box['Height'])),round(pat.GetPatternPieceArea(i)))
    print('texture',fab.GetBaseTextureMapImageFilePath(fab.GetFabricIndexForPattern(0)))
def fit():
    assert pat.GetPatternCount()==15
    counts={}
    order=sorted(range(15),key=pat.GetPatternPieceArea)
    for i in range(15):
        box=pat.GetBoundingBoxOfPattern(i)
        w,h=float(box['Width']),float(box['Height'])
        area=pat.GetPatternPieceArea(i)
        if i in order[:4]:
            part='Pressure seal'
            across,along=89,78
        elif i==order[-1]:
            part='Back'
            across,along=79,88
        elif i in order[10:14]:
            part='Leg'
            across,along=92,92
        elif i in order[4:6]:
            part='Undersleeve'
            across,along=78,86
        elif i in order[8:10]:
            part='Front'
            across,along=79,88
        else:
            part='Outer sleeve'
            across,along=77,88
        counts[part]=counts.get(part,0)+1
        pat.SetPatternPieceName(i,part+' '+str(counts[part]))
        if w>h: across,along=along,across
        pat.SetWidthShrinkagePercentage(i,across)
        pat.SetHeightShrinkagePercentage(i,along)
        pat.SetParticleDistanceOfPattern(i,8 if min(w,h)<120 else 14)
    assert counts=={'Pressure seal':4,'Outer sleeve':2,'Undersleeve':2,'Front':2,'Back':1,'Leg':4}
    print(counts)
    if not util.Simulate(85): raise RuntimeError('Drape simulation failed')

    print('fitted')
def save_flight(size,faction):
    name=faction+'_'+size+'_Flight'
    project=root/(name+'.zprj')
    if project.exists(): raise FileExistsError(project)
    assert pat.GetPatternCount()==15
    assert Path(fab.GetBaseTextureMapImageFilePath(fab.GetFabricIndexForPattern(0))).name==name+'.png'
    util.SetCamViewPoint(3)
    util.SetZoomView()
    print('save',exp.ExportZPrj(project.as_posix(),True))
    assert project.is_file()
    exp.ExportStdViewImage(3,(root/(name+'_View.png')).as_posix(),0,960,1280,True)
    for i in (2,8):
        exp.ExportStdViewImage(i,(qa/(name+str(i)+'.png')).as_posix(),0,360,510,True)
    print('done',name)

jobs=[(size,faction) for size in ('Pilot','Zuri') for faction in ('Alliance','Marakan')]
if pat.GetPatternCount() or util.GetProjectFilePath().lower().endswith('_flight.zprj'):
    raise RuntimeError('Start with an empty project.')
for size,faction in jobs:
    if (root/(faction+'_'+size+'_Flight.zprj')).exists():
        raise FileExistsError('Fitting already exists for '+faction+' '+size)
for size,faction in jobs:
    load_flight(size,faction)
    fit()
    save_flight(size,faction)
