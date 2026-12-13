#include "MeshTerrainWeldBinding.h"
#if WITH_NSAI_MESHTERRAIN_INTEGRATION
#include "MeshTerrainTopologyBinding.h"
#include "Modifiers/MeshPartitionMeshProvider.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "EdgeSpan.h"
#include "Operations/WeldEdgeSequence.h"
#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>
namespace NSAIMeshTerrainWeld
{
namespace
{
bool MakeSpan(UE::Geometry::FDynamicMesh3& Mesh,const TArray<int32>& Vertices,UE::Geometry::FEdgeSpan& Span,FString& Error)
{
 using namespace UE::Geometry;
 if(Vertices.Num()<2||Vertices.Num()>512){Error=TEXT("Weld spans require2..512 unique ordered native vertex IDs");return false;}
 TSet<int32> Seen;TArray<int32> Edges;
 for(int32 I=0;I<Vertices.Num();++I)
 {
  if(!Mesh.IsVertex(Vertices[I])||Seen.Contains(Vertices[I])){Error=TEXT("Weld span vertices must exist and be unique; closed loops are unsupported");return false;}Seen.Add(Vertices[I]);
  if(I)
  {
   const int32 Edge=Mesh.FindEdge(Vertices[I-1],Vertices[I]);
   if(!Mesh.IsEdge(Edge)||!Mesh.IsBoundaryEdge(Edge)){Error=TEXT("Every consecutive weld vertex pair must be a boundary edge");return false;}
   const double LengthSquared=(Mesh.GetVertex(Vertices[I])-Mesh.GetVertex(Vertices[I-1])).SquaredLength();
   if(!FMath::IsFinite(LengthSquared)||LengthSquared<=1e-24){Error=TEXT("Weld span has a zero or numerically degenerate edge");return false;}
   Edges.Add(Edge);
  }
 }
 // InitializeFromVertices checkf's on an invalid edge; construct only from the
 // fully checked lists. Native orientation determines the actual pairing.
 Span=FEdgeSpan(&Mesh,Vertices,Edges);Span.SetCorrectOrientation();
 for(int32 I=0;I<Span.Edges.Num();++I){const auto Oriented=Mesh.GetOrientedBoundaryEdgeV(Span.Edges[I]);if(Oriented.A!=Span.Vertices[I]||Oriented.B!=Span.Vertices[I+1]){Error=TEXT("Weld span has inconsistent boundary orientation");return false;}}
 return true;
}
bool ValidateOutput(const UE::Geometry::FDynamicMesh3& Mesh,FString& Error)
{
 using namespace UE::Geometry;
 if(Mesh.VertexCount()>65536||Mesh.TriangleCount()>131072||Mesh.MaxVertexID()>65536||Mesh.MaxTriangleID()>131072||Mesh.MaxEdgeID()>393216){Error=TEXT("Weld output exceeds geometry/index budgets");return false;}
 if(Mesh.TriangleCount()==0){Error=TEXT("Weld cannot delete all source triangles");return false;}
 if(!Mesh.CheckValidity(FDynamicMesh3::FValidityOptions(),EValidityCheckFailMode::ReturnOnly)){Error=TEXT("Weld output failed strict native mesh validity");return false;}
 for(int32 V:Mesh.VertexIndicesItr())
 {
  auto P=Mesh.GetVertex(V);for(int32 Axis=0;Axis<3;++Axis)if(!FMath::IsFinite(P[Axis])||FMath::Abs(P[Axis])>1e8){Error=TEXT("Weld output coordinates exceed finite bounds");return false;}
  if((Mesh.HasVertexNormals()&&Mesh.GetVertexNormal(V).ContainsNaN())||(Mesh.HasVertexColors()&&Mesh.GetVertexColor(V).ContainsNaN())||(Mesh.HasVertexUVs()&&Mesh.GetVertexUV(V).ContainsNaN())){Error=TEXT("Weld generated nonfinite legacy vertex attributes");return false;}
 }
 if(Mesh.HasAttributes())
 {
  const auto* A=Mesh.Attributes();
  for(int32 L=0;L<A->NumUVLayers();++L)for(int32 E:A->GetUVLayer(L)->ElementIndicesItr())if(A->GetUVLayer(L)->GetElement(E).ContainsNaN()){Error=TEXT("Weld generated nonfinite UV attributes");return false;}
  for(int32 L=0;L<A->NumNormalLayers();++L)for(int32 E:A->GetNormalLayer(L)->ElementIndicesItr())if(A->GetNormalLayer(L)->GetElement(E).ContainsNaN()){Error=TEXT("Weld generated nonfinite normal attributes");return false;}
  if(A->HasPrimaryColors())for(int32 E:A->PrimaryColors()->ElementIndicesItr()){const auto Color=A->PrimaryColors()->GetElement(E);for(int32 Axis=0;Axis<4;++Axis)if(!FMath::IsFinite(Color[Axis])){Error=TEXT("Weld generated nonfinite color attributes");return false;}}
  for(int32 Layer=0;Layer<A->NumWeightLayers();++Layer)for(int32 V:Mesh.VertexIndicesItr()){float Value;A->GetWeightLayer(Layer)->GetValue(V,&Value);if(!FMath::IsFinite(Value)){Error=TEXT("Weld generated nonfinite channel weights");return false;}}
  for(int32 L=0;L<A->NumUVLayers();++L)if(A->GetUVLayer(L)->MaxElementID()>393216){Error=TEXT("Weld UV overlay exceeds element budget");return false;}
  for(int32 L=0;L<A->NumNormalLayers();++L)if(A->GetNormalLayer(L)->MaxElementID()>393216){Error=TEXT("Weld normal overlay exceeds element budget");return false;}
  if(A->HasPrimaryColors()&&A->PrimaryColors()->MaxElementID()>393216){Error=TEXT("Weld color overlay exceeds element budget");return false;}
 }
 return true;
}
}
bool WeldSource(UE::MeshPartition::UMeshProviderModifier* Source,const TArray<int32>& KeepVertices,
 const TArray<int32>& DiscardVertices,double MaxDistance,double Interpolation,bool AllowTriangleDeletion,
 FLuaSessionData& Session,FWeldResult& Out,FString& Error)
{
 using namespace UE::Geometry;
 Out=FWeldResult();
 if(!FMath::IsFinite(MaxDistance)||MaxDistance<1e-6||MaxDistance>1e8||!FMath::IsFinite(Interpolation)||Interpolation<0||Interpolation>1){Error=TEXT("max_distance must be1e-6..1e8 world cm and interpolation0..1");return false;}
 return NSAIMeshTerrainTopology::EditSourceMesh(Source,TEXT("Weld Mesh Terrain boundary spans"),Session,
 [&](FDynamicMesh3& Mesh,const FTransform& Transform,FString& StageError)
 {
  FEdgeSpan Keep,Discard;if(!MakeSpan(Mesh,KeepVertices,Keep,StageError)||!MakeSpan(Mesh,DiscardVertices,Discard,StageError))return false;
  TSet<int32> SharedEdges;for(int32 E:Keep.Edges)SharedEdges.Add(E);for(int32 E:Discard.Edges)if(SharedEdges.Contains(E)){StageError=TEXT("Weld spans cannot overlap boundary edges");return false;}
  // Shared endpoints are supported only when native reverse pairing coincides.
  for(int32 I=0;I<Keep.Vertices.Num();++I)for(int32 J=0;J<Discard.Vertices.Num();++J)if(Keep.Vertices[I]==Discard.Vertices[J]&&!((I==0&&J==Discard.Vertices.Num()-1)||(I==Keep.Vertices.Num()-1&&J==0))){StageError=TEXT("Weld spans may share only corresponding endpoints");return false;}
  Out.VerticesBefore=Mesh.VertexCount();Out.TrianglesBefore=Mesh.TriangleCount();
  TSet<int32> OriginalVertices,OriginalTriangles;for(int32 V:Mesh.VertexIndicesItr())OriginalVertices.Add(V);for(int32 T:Mesh.TriangleIndicesItr())OriginalTriangles.Add(T);
  Out.EqualizationSplits=FMath::Abs(Keep.Vertices.Num()-Discard.Vertices.Num());
  if(Mesh.MaxVertexID()+Out.EqualizationSplits>65536||Mesh.MaxTriangleID()+Out.EqualizationSplits>131072||Mesh.MaxEdgeID()+Out.EqualizationSplits*3>393216){StageError=TEXT("Weld equalization would exceed geometry/index budgets");return false;}
  // Native splits the longest edge on the shorter span, not by arc-length
  // resampling. Do it once on detached storage so distance validation matches.
  auto Equalized=FWeldEdgeSequence::SplitEdgesToEqualizeSpanLengths(Mesh,Keep,Discard);
  if(Equalized!=FWeldEdgeSequence::EWeldResult::Ok){StageError=TEXT("Native weld span equalization failed");return false;}
  if(!ValidateOutput(Mesh,StageError))return false;
  for(int32 I=0;I<Keep.Vertices.Num();++I)
  {
   const FVector A=Transform.TransformPosition(FVector(Mesh.GetVertex(Keep.Vertices[I]))),B=Transform.TransformPosition(FVector(Mesh.GetVertex(Discard.Vertices[Discard.Vertices.Num()-1-I])));
   const double Distance=FVector::Distance(A,B);if(!FMath::IsFinite(Distance)||Distance>MaxDistance){StageError=TEXT("Native oriented weld pairing exceeds max_distance in world cm");return false;}Out.MaximumPairDistance=FMath::Max(Out.MaximumPairDistance,Distance);
  }
  TSet<int32> BeforeWeldTriangles;for(int32 T:Mesh.TriangleIndicesItr())BeforeWeldTriangles.Add(T);
  FWeldEdgeSequence Welder(&Mesh,Discard,Keep);Welder.InterpolationT=Interpolation;Welder.bAllowFailedMerge=false;Welder.bAllowIntermediateTriangleDeletion=AllowTriangleDeletion;
  const auto Result=Welder.Weld();
  if(Result!=FWeldEdgeSequence::EWeldResult::Ok||!Welder.UnmergedEdgePairsOut.IsEmpty()){StageError=TEXT("Native weld did not completely join the requested spans (code ")+FString::FromInt(int32(Result))+TEXT(")");return false;}
  // UE5.8 only reads bAllowIntermediateTriangleDeletion in a deprecated helper;
  // its active MergeVertices path can delete triangles regardless of that flag.
  if(!AllowTriangleDeletion)for(int32 T:BeforeWeldTriangles)if(!Mesh.IsTriangle(T)){StageError=TEXT("Weld requires triangle deletion; allow_triangle_deletion is false");return false;}
  if(!ValidateOutput(Mesh,StageError))return false;
  for(int32 I=0;I<Keep.Vertices.Num();++I)
  {
   const int32 K=Keep.Vertices[I],D=Discard.Vertices[Discard.Vertices.Num()-1-I];
   if(K!=D&&Mesh.IsVertex(K)&&Mesh.IsVertex(D)){StageError=TEXT("Native weld left an unmerged vertex pair");return false;}
  }
  for(int32 T:Mesh.TriangleIndicesItr())if(!FMath::IsFinite(Mesh.GetTriArea(T))||Mesh.GetTriArea(T)<=1e-20){StageError=TEXT("Weld would leave zero-area or numerically degenerate triangles");return false;}
  for(int32 V:Mesh.VertexIndicesItr())if(!OriginalVertices.Contains(V))Out.AddedVertexIds.Add(V);
  for(int32 V:OriginalVertices)if(!Mesh.IsVertex(V))Out.RemovedVertexIds.Add(V);
  for(int32 T:Mesh.TriangleIndicesItr())if(!OriginalTriangles.Contains(T))Out.AddedTriangleIds.Add(T);
  for(int32 T:OriginalTriangles)if(!Mesh.IsTriangle(T))Out.RemovedTriangleIds.Add(T);
  Out.AddedVertexIds.Sort();Out.RemovedVertexIds.Sort();Out.AddedTriangleIds.Sort();Out.RemovedTriangleIds.Sort();
  Out.VerticesAfter=Mesh.VertexCount();Out.TrianglesAfter=Mesh.TriangleCount();return true;
 },Out.Changed,Error);
}
void BindWeldSource(sol::state& Lua,FLuaSessionData& Session,sol::table& Handle,const FString& Path)
{
 using namespace UE::Geometry;
 Handle.set_function("weld",[&Lua,&Session,Path](sol::object,sol::table Options)->sol::object
 {
  auto Fail=[&](const FString& E){Session.Log(TEXT("[FAIL] mesh_terrain_source weld -> ")+E);return sol::make_object(Lua,sol::lua_nil);};
  for(auto Pair:Options){if(!Pair.first.is<std::string>())return Fail(TEXT("Unknown weld option"));const auto K=Pair.first.as<std::string>();if(K!="keep_vertices"&&K!="discard_vertices"&&K!="max_distance"&&K!="interpolation"&&K!="allow_triangle_deletion")return Fail(TEXT("Unknown weld option"));}
  auto ReadIDs=[&](sol::object Object,TArray<int32>& IDs)->bool
  {
   if(!Object.is<sol::table>())return false;TMap<int32,int32> Ordered;int32 Count=0;
   for(auto Pair:Object.as<sol::table>())
   {
    if(++Count>512||!Pair.first.is<double>()||!Pair.second.is<double>())return false;
    const double I=Pair.first.as<double>(),V=Pair.second.as<double>();
    if(!FMath::IsFinite(I)||I<1||I>512||I!=FMath::FloorToDouble(I)||!FMath::IsFinite(V)||V<0||V>65535||V!=FMath::FloorToDouble(V))return false;Ordered.Add(int32(I),int32(V));
   }
   for(int32 I=1;I<=Count;++I){const int32* V=Ordered.Find(I);if(!V)return false;IDs.Add(*V);}return Count>=2;
  };
  TArray<int32> Keep,Discard;if(!ReadIDs(Options["keep_vertices"],Keep)||!ReadIDs(Options["discard_vertices"],Discard))return Fail(TEXT("Weld spans require dense arrays of2..512 native vertex IDs"));
  sol::object Distance=Options["max_distance"],Interpolation=Options["interpolation"],Deletion=Options["allow_triangle_deletion"];
  if(!Distance.is<double>()||(Interpolation.valid()&&Interpolation!=sol::lua_nil&&!Interpolation.is<double>())||(Deletion.valid()&&Deletion!=sol::lua_nil&&!Deletion.is<bool>()))return Fail(TEXT("max_distance/interpolation must be numeric and allow_triangle_deletion boolean"));
  auto* Source=Path.StartsWith(TEXT("/"))?FindObject<UE::MeshPartition::UMeshProviderModifier>(nullptr,*Path):nullptr;if(!IsValid(Source)||Source->GetPathName()!=Path)return Fail(TEXT("Expected exact loaded source provider path"));
  FWeldResult Result;FString Error;if(!WeldSource(Source,Keep,Discard,Distance.as<double>(),Options.get_or("interpolation",0.0),Options.get_or("allow_triangle_deletion",false),Session,Result,Error))return Fail(Error);
  auto Array=[&](const TArray<int32>& Values){sol::table T=Lua.create_table();int32 I=1;for(int32 V:Values)T[I++]=V;return T;};
  sol::table R=Lua.create_table();R["source_id"]=TCHAR_TO_UTF8(*Path);R["changed"]=Result.Changed;R["saved"]=false;R["vertices_before"]=Result.VerticesBefore;R["vertices_after"]=Result.VerticesAfter;R["triangles_before"]=Result.TrianglesBefore;R["triangles_after"]=Result.TrianglesAfter;R["equalization_splits"]=Result.EqualizationSplits;R["maximum_pair_distance"]=Result.MaximumPairDistance;R["added_vertex_ids"]=Array(Result.AddedVertexIds);R["removed_vertex_ids"]=Array(Result.RemovedVertexIds);R["added_triangle_ids"]=Array(Result.AddedTriangleIds);R["removed_triangle_ids"]=Array(Result.RemovedTriangleIds);return sol::make_object(Lua,R);
 });
}
}
#endif
