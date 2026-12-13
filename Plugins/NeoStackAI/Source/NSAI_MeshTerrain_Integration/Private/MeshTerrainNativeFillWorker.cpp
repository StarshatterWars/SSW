#include "MeshTerrainNativeFillWorker.h"
#if WITH_NSAI_MESHTERRAIN_INTEGRATION
#include "MeshTerrainWorkerMeshCodec.h"
#include "Operations/MinimalHoleFiller.h"
#include "Operations/SmoothHoleFiller.h"
#include "EdgeLoop.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
namespace NSAIMeshTerrainNativeFillWorker
{
bool Execute(const UE::Geometry::FDynamicMesh3& Input,const TArray<int32>& LoopVertices,const FOptions& O,
 UE::Geometry::FDynamicMesh3& Output,TArray<int32>& CapTriangles,FString& Error)
{
 using namespace UE::Geometry;
 Error.Reset();auto Fail=[&](const TCHAR* Message){Error=Message;return false;};
 if(!FParse::Param(FCommandLine::Get(),TEXT("NeoStackMeshWorker")))return Fail(TEXT("Native minimal/smooth fill requires a disposable -NeoStackMeshWorker process"));
 if(LoopVertices.Num()<3||LoopVertices.Num()>512)return Fail(TEXT("Native fill requires 3..512 distinct ordered boundary vertices"));
 if(!FMath::IsFinite(O.DevelopabilityTolerance)||O.DevelopabilityTolerance<0||O.DevelopabilityTolerance>1||!FMath::IsFinite(O.InteriorSmoothness)||O.InteriorSmoothness<0||O.InteriorSmoothness>10||!FMath::IsFinite(O.FillDensityScalar)||O.FillDensityScalar<.01||O.FillDensityScalar>16||O.RemeshingExteriorRegionWidth<0||O.RemeshingExteriorRegionWidth>16||O.SmoothingExteriorRegionWidth<0||O.SmoothingExteriorRegionWidth>16||O.SmoothingInteriorRegionWidth<0||O.SmoothingInteriorRegionWidth>16)
  return Fail(TEXT("Native fill options require finite tolerance0..1, smoothness0..10, density.01..16 and ring counts0..16"));
 // This validates supported schemas, finite data, topology and work/byte caps.
 // It does not make the internal native remesher/solver safe in the editor.
 TArray<uint8> InputValidation;if(!NSAIMeshTerrainWorkerMesh::Encode(Input,InputValidation,Error))return false;InputValidation.Empty();
 for(int V:Input.VertexIndicesItr())if(Input.GetVertex(V).GetAbsMax()>1e8)return Fail(TEXT("Native fill coordinates exceed +/-1e8cm"));
 TSet<int32> Seen;
 for(int32 V:LoopVertices){if(!Input.IsVertex(V)||Seen.Contains(V))return Fail(TEXT("Boundary loop contains missing or duplicate vertices"));Seen.Add(V);}
 FDynamicMesh3 Mesh(Input);FEdgeLoop Loop(&Mesh);
 if(!Loop.InitializeFromVertices(LoopVertices,true)||!Loop.IsBoundaryLoop(&Mesh))return Fail(TEXT("Vertices do not describe one closed native boundary loop"));
 for(int E:Loop.Edges){const auto Vertices=Mesh.GetEdgeV(E);const double LengthSquared=(Mesh.GetVertex(Vertices.A)-Mesh.GetVertex(Vertices.B)).SquaredLength();if(!FMath::IsFinite(LengthSquared)||LengthSquared<=1e-16)return Fail(TEXT("Native fill boundary has a nonfinite or degenerate edge"));}
 // Native smooth filters its output by group. A preexisting matching group
 // would misclassify surrounding faces when exterior remeshing is enabled.
 if(!Mesh.HasTriangleGroups())Mesh.EnableTriangleGroups();TSet<int32> UsedGroups;
 for(int T:Mesh.TriangleIndicesItr())UsedGroups.Add(Mesh.GetTriangleGroup(T));int32 Group=0;while(UsedGroups.Contains(Group))++Group;
 TArray<int32> NativeCap;
 if(O.Smooth)
 {
  FSmoothHoleFiller Filler(Mesh,Loop);auto& Settings=Filler.FillOptions;
  Settings.bConstrainToHoleInterior=O.ConstrainToHoleInterior;Settings.InteriorSmoothness=O.InteriorSmoothness;
  Settings.RemeshingExteriorRegionWidth=O.RemeshingExteriorRegionWidth;Settings.SmoothingExteriorRegionWidth=O.SmoothingExteriorRegionWidth;Settings.SmoothingInteriorRegionWidth=O.SmoothingInteriorRegionWidth;Settings.FillDensityScalar=O.FillDensityScalar;Settings.bProjectDuringRemesh=O.ProjectDuringRemesh;
  if(!Filler.Fill(Group))return Fail(TEXT("Native smooth filler returned failure"));NativeCap=MoveTemp(Filler.NewTriangles);
 }
 else
 {
  FMinimalHoleFiller Filler(&Mesh,Loop);Filler.bIgnoreBoundaryTriangles=O.IgnoreBoundaryTriangles;Filler.bOptimizeDevelopability=O.OptimizeDevelopability;Filler.bOptimizeTriangles=O.OptimizeTriangles;Filler.DevelopabilityTolerance=O.DevelopabilityTolerance;Filler.bAutoFillPrimaryColors=false;
  if(!Filler.Fill(Group))return Fail(TEXT("Native minimal filler returned failure"));NativeCap=MoveTemp(Filler.NewTriangles);
 }
 if(NativeCap.IsEmpty()||NativeCap.Num()>131072)return Fail(TEXT("Native fill returned empty or oversized cap provenance"));
 // Minimal filling reinserts a remeshed submesh, so the returned IDs and the
 // temporary group may disagree after reinsertion. Own the provenance: union
 // returned existing IDs with temporary-group faces, refuse any unchanged
 // original face, then stamp the temporary group on every cap face.
 int32 Missing=0,Duplicates=0,Mismatched=0;Seen.Reset();
 for(int T:NativeCap){if(!Mesh.IsTriangle(T)){++Missing;continue;}if(Seen.Contains(T)){++Duplicates;continue;}if(Mesh.GetTriangleGroup(T)!=Group)++Mismatched;Seen.Add(T);}
 for(int T:Mesh.TriangleIndicesItr())if(Mesh.GetTriangleGroup(T)==Group)Seen.Add(T);
 if(Seen.IsEmpty()||Seen.Num()>131072)return Fail(*FString::Printf(TEXT("Native fill provenance unusable (returned %d, missing %d, duplicate %d, group-mismatched %d)"),NativeCap.Num(),Missing,Duplicates,Mismatched));
 for(int T:Seen)if(Input.IsTriangle(T)&&Input.GetTriangle(T)==Mesh.GetTriangle(T))return Fail(*FString::Printf(TEXT("Native fill provenance includes unchanged original triangle %d (returned %d, missing %d, duplicate %d, group-mismatched %d)"),T,NativeCap.Num(),Missing,Duplicates,Mismatched));
 for(int T:Seen)Mesh.SetTriangleGroup(T,Group);
 NativeCap=Seen.Array();
 // Native code can return true after an ignored solver/reinsertion failure.
 // Never export an invalid/oversized/nonfinite mesh even if it returned true.
 TArray<uint8> ValidatedOutput;if(!NSAIMeshTerrainWorkerMesh::Encode(Mesh,ValidatedOutput,Error))return false;
 for(int V:Mesh.VertexIndicesItr())if(Mesh.GetVertex(V).GetAbsMax()>1e8)return Fail(TEXT("Native fill result exceeds coordinate bounds"));
 for(int T:NativeCap){const double Area=Mesh.GetTriArea(T);if(!FMath::IsFinite(Area)||Area<=1e-16)return Fail(TEXT("Native fill produced a degenerate cap triangle"));}
 NativeCap.Sort();Output=MoveTemp(Mesh);CapTriangles=MoveTemp(NativeCap);return true;
}
}
#endif
