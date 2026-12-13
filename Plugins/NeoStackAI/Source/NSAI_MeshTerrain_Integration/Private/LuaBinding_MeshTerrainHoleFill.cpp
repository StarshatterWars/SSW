#include "MeshTerrainHoleFillBinding.h"
#if WITH_NSAI_MESHTERRAIN_INTEGRATION
#include "MeshTerrainTopologyBinding.h"
#include "MeshTerrainNativeFillJobs.h"
#include "Modifiers/MeshPartitionMeshProvider.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/DynamicMeshAABBTree3.h"
#include "MeshBoundaryLoops.h"
#include "Operations/SimpleHoleFiller.h"
#include "Intersection/IntrTriangle3Triangle3.h"
#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>
namespace NSAIMeshTerrainHoleFill
{
namespace
{
bool FiniteVector(const FVector& V){return FMath::IsFinite(V.X)&&FMath::IsFinite(V.Y)&&FMath::IsFinite(V.Z)&&V.GetAbsMax()<=1e8;}
double Cross2(const FVector2d& A,const FVector2d& B){return A.X*B.Y-A.Y*B.X;}
bool SegmentsTouch(const FVector2d& A,const FVector2d& B,const FVector2d& C,const FVector2d& D,double E)
{
 using namespace UE::Geometry;
 auto On=[&](const FVector2d& P,const FVector2d& Q,const FVector2d& R){return FMath::Abs(Cross2(Q-P,R-P))<=E&&(R-P).Dot(R-Q)<=E;};
 const double A0=Cross2(B-A,C-A),A1=Cross2(B-A,D-A),B0=Cross2(D-C,A-C),B1=Cross2(D-C,B-C);
 return ((A0> E&&A1< -E)||(A0< -E&&A1> E))&&((B0> E&&B1< -E)||(B0< -E&&B1> E))||On(A,B,C)||On(A,B,D)||On(C,D,A)||On(C,D,B);
}
// Shared native vertices/edges are the only permitted cap contact. Coplanar
// overlaps must be enabled explicitly: the native intersection default misses them.
bool HasForbiddenIntersection(const UE::Geometry::FDynamicMesh3& Mesh,int32 A,int32 B,double E)
{
 using namespace UE::Geometry;
 const FIndex3i AV=Mesh.GetTriangle(A),BV=Mesh.GetTriangle(B);
 FTriangle3d AT(Mesh.GetVertex(AV.A),Mesh.GetVertex(AV.B),Mesh.GetVertex(AV.C));
 FTriangle3d BT(Mesh.GetVertex(BV.A),Mesh.GetVertex(BV.B),Mesh.GetVertex(BV.C));
 FIntrTriangle3Triangle3d Query(AT,BT);Query.SetTolerance(E);Query.SetReportCoplanarIntersection(true);
 if(!Query.Find())return false;
 TArray<FVector3d> Shared;for(int I=0;I<3;++I)for(int J=0;J<3;++J)if(AV[I]==BV[J])Shared.Add(Mesh.GetVertex(AV[I]));
 if(Shared.IsEmpty()||Shared.Num()==3||Query.Quantity==0)return true;
 for(int I=0;I<Query.Quantity;++I)
 {
  double DistanceSquared=(Query.Points[I]-Shared[0]).SquaredLength();
  if(Shared.Num()==2){const auto D=Shared[1]-Shared[0];const double T=FMath::Clamp((Query.Points[I]-Shared[0]).Dot(D)/D.SquaredLength(),0.0,1.0);DistanceSquared=(Query.Points[I]-(Shared[0]+T*D)).SquaredLength();}
  if(DistanceSquared>E*E*16)return true;
 }
 return false;
}
}
bool FillHoleSource(UE::MeshPartition::UMeshProviderModifier* Source,const FHoleFillOptions& O,FLuaSessionData& Session,FHoleFillResult& Out,FString& Error)
{
 using namespace UE::Geometry;
 Out=FHoleFillResult();Out.Method=O.Method;Out.CenterAttributes=O.CenterAttributes;
 if(O.Method!=EHoleFillMethod::Planar&&O.Method!=EHoleFillMethod::EarClip3D&&O.Method!=EHoleFillMethod::Fan){Error=TEXT("Unknown hole fill method");return false;}
 const bool Planar=O.Method==EHoleFillMethod::Planar,Fan=O.Method==EHoleFillMethod::Fan;
 if(O.CenterAttributes!=ECenterAttributes::BoundaryAverage&&O.CenterAttributes!=ECenterAttributes::NativeDefaults){Error=TEXT("Unknown center_attributes policy");return false;}
 if(!Fan&&O.CenterAttributesSpecified){Error=TEXT("center_attributes is only accepted by fan hole fill");return false;}
 if(!Planar&&O.PlaneToleranceSpecified){Error=TEXT("plane_tolerance is only accepted by planar hole fill");return false;}
 FVector N=O.Normal,X=O.XAxis;
 if(O.BoundaryEdgeId<0||O.BoundaryEdgeId>=393216||!FiniteVector(O.Origin)||!FiniteVector(N)||!FiniteVector(X)||!N.Normalize()||!X.Normalize()||FMath::Abs(N.Dot(X))>1e-6
  ||!FMath::IsFinite(O.PlaneTolerance)||O.PlaneTolerance<1e-6||O.PlaneTolerance>1||O.MaterialSlot<0||O.TriangleGroup<0||O.TriangleGroup>100000000||O.UVLayers.Num()>8||O.PolygroupValues.Num()>128)
 {Error=TEXT("Cap requires bounded edge ID, finite orthogonal frame, plane_tolerance1e-6..1cm and nonnegative material/group IDs");return false;}
 const FVector Y=N.Cross(X).GetSafeNormal();
 for(int I=0;I<4;++I)if(!FMath::IsFinite(O.Color[I])||O.Color[I]<0||O.Color[I]>1){Error=TEXT("Cap color must contain finite RGBA values0..1");return false;}
 for(const auto& UV:O.UVLayers)if(!FMath::IsFinite(UV.ScaleCm)||UV.ScaleCm<1e-4||UV.ScaleCm>1e8||!FMath::IsFinite(UV.Offset.X)||!FMath::IsFinite(UV.Offset.Y)||FMath::Abs(UV.Offset.X)>1e8||FMath::Abs(UV.Offset.Y)>1e8){Error=TEXT("Cap UV scales must be1e-4..1e8cm and offsets finite within +/-1e8");return false;}
 for(const auto& G:O.PolygroupValues)if(G.Key.IsNone()||G.Key.ToString().Len()>128||G.Value<0||G.Value>100000000){Error=TEXT("Cap polygroup names and values are invalid");return false;}
 return NSAIMeshTerrainTopology::EditSourceMesh(Source,TEXT("Fill Mesh Terrain Hole"),Session,[&](FDynamicMesh3& Mesh,const FTransform& Transform,FString& E)
 {
  auto* Component=Cast<UDynamicMeshComponent>(Source->GetDefaultSubobjectByName(TEXT("MeshComponent")));
  // BaseDynamicMeshComponent returns null for absent slots; its native scene
  // proxy uses the default surface material. Preserve that implicit slot0
  // without inventing authored material references on ordinary rectangles.
  if(!Component||O.MaterialSlot>=FMath::Max(1,Component->GetNumMaterials())){E=TEXT("Cap material_slot must reference an existing source slot or implicit default slot0 for an empty material list");return false;}
  auto* Attr=Mesh.HasAttributes()?Mesh.Attributes():nullptr;
  if(!Attr||!Attr->HasMaterialID()||!Mesh.HasTriangleGroups()||(Attr->NumNormalLayers()!=0&&Attr->NumNormalLayers()!=1&&Attr->NumNormalLayers()!=3)||O.UVLayers.Num()!=Attr->NumUVLayers()||O.PolygroupValues.Num()!=Attr->NumPolygroupLayers())
  {E=TEXT("Cap requires material/group attributes, normal layout0/1/3, and explicit values for every UV/polygroup layer");return false;}
  TSet<FName> GroupNames;for(int L=0;L<Attr->NumPolygroupLayers();++L){const FName Name=Attr->GetPolygroupLayer(L)->GetName();if(Name.IsNone()||GroupNames.Contains(Name)||!O.PolygroupValues.Contains(Name)){E=TEXT("Cap requires uniquely named polygroup layers and matching explicit values");return false;}GroupNames.Add(Name);}
  if(!Mesh.IsEdge(O.BoundaryEdgeId)||!Mesh.IsBoundaryEdge(O.BoundaryEdgeId)){E=TEXT("Cap edge must be an existing boundary edge");return false;}
  FMeshBoundaryLoops Boundaries(&Mesh,false);Boundaries.SpanBehavior=FMeshBoundaryLoops::ESpanBehaviors::Abort;Boundaries.FailureBehavior=FMeshBoundaryLoops::EFailureBehaviors::Abort;
  if(!Boundaries.Compute()||Boundaries.bAborted||Boundaries.bSawOpenSpans||Boundaries.bFellBackToSpansOnFailure){E=TEXT("Cap requires unambiguous closed native boundary loops");return false;}
  const int32 LoopIndex=Boundaries.FindLoopContainingEdge(O.BoundaryEdgeId);if(!Boundaries.Loops.IsValidIndex(LoopIndex)){E=TEXT("Cap boundary loop was not found");return false;}
  const FEdgeLoop Loop=Boundaries.Loops[LoopIndex];const int32 Count=Loop.Vertices.Num();
  if(Count<3||Count>512||Loop.Edges.Num()!=Count){E=TEXT("Cap loop must contain3..512 edges");return false;}
  const bool AddCenter=Fan&&Count>3;
  const int32 Added=AddCenter?Count:Count-2,AddedEdges=AddCenter?Count:Count-3;
  if(Mesh.MaxVertexID()+(AddCenter?1:0)>65536||Mesh.MaxTriangleID()+Added>131072||Mesh.MaxEdgeID()+AddedEdges>393216){E=TEXT("Cap exceeds geometry index budgets");return false;}
  for(int L=0;L<Attr->NumUVLayers();++L)if(Attr->GetUVLayer(L)->MaxElementID()+Added*3>393216){E=TEXT("Cap exceeds UV overlay budget");return false;}
  for(int L=0;L<Attr->NumNormalLayers();++L)if(Attr->GetNormalLayer(L)->MaxElementID()+Added*3>393216){E=TEXT("Cap exceeds normal overlay budget");return false;}
  if((Attr->HasPrimaryColors()?Attr->PrimaryColors()->MaxElementID()+Added*3:(Mesh.TriangleCount()+Added)*3)>393216){E=TEXT("Cap exceeds color overlay budget");return false;}
  TSet<int32> Seen;TArray<FVector2d> Polygon;double Area=0;
  for(int I=0;I<Count;++I)
  {
   const int32 V=Loop.Vertices[I];if(Seen.Contains(V)){E=TEXT("Cap loop repeats a vertex");return false;}Seen.Add(V);
   const FIndex2i EdgeV=Mesh.GetOrientedBoundaryEdgeV(Loop.Edges[I]);if(EdgeV.A!=V||EdgeV.B!=Loop.Vertices[(I+1)%Count]){E=TEXT("Cap boundary winding is inconsistent");return false;}
   const FVector W=Transform.TransformPosition(FVector(Mesh.GetVertex(V)))-O.Origin;
   const double Deviation=FMath::Abs(W.Dot(N));Out.MaximumPlaneDeviation=FMath::Max(Out.MaximumPlaneDeviation,Deviation);
   if(!FiniteVector(W)||(Planar&&Deviation>O.PlaneTolerance)){E=TEXT("Cap boundary is nonplanar within the requested world tolerance");return false;}
   Polygon.Add(FVector2d(W.Dot(X),W.Dot(Y)));
  }
  for(int I=0;I<Count;++I)
  {
   const FVector2d A=Polygon[I],B=Polygon[(I+1)%Count];if((B-A).SquaredLength()<=1e-12){E=TEXT("Cap has a degenerate projected edge");return false;}Area+=Cross2(A-Polygon[0],B-Polygon[0]);
   for(int J=I+1;J<Count;++J)if(J!=I+1&&!(I==0&&J==Count-1)&&SegmentsTouch(A,B,Polygon[J],Polygon[(J+1)%Count],1e-10)){E=TEXT("Cap projected loop self-intersects or touches itself");return false;}
  }
  if(!FMath::IsFinite(Area)||FMath::Abs(Area)<=1e-10){E=TEXT("Cap projected loop has zero area");return false;}
  if(AddCenter)
  {
   FVector2d Center=FVector2d::ZeroVector;for(const auto& P:Polygon)Center+=P/double(Count);
   for(int I=0;I<Count;++I)if(Cross2(Polygon[(I+1)%Count]-Polygon[I],Center-Polygon[I])*(Area>0?1:-1)<=1e-10)
   {E=TEXT("Fan arithmetic center lies outside the strict projected polygon kernel");return false;}
  }
  const int32 OriginalVertices=Mesh.VertexCount(),OriginalTriangles=Mesh.TriangleCount();
  if(!Attr->HasPrimaryColors())
  {
   // Preserve prior rendered colors while adding the schema needed for an
   // explicit cap color. Existing legacy vertex arrays remain untouched.
   Attr->EnablePrimaryColors();Out.ColorOverlayCreated=true;auto* Colors=Attr->PrimaryColors();
   for(int32 T:Mesh.TriangleIndicesItr())
   {
    const auto V=Mesh.GetTriangle(T);FIndex3i Elements;
    for(int J=0;J<3;++J){const FVector3f RGB=Mesh.HasVertexColors()?Mesh.GetVertexColor(V[J]):FVector3f(1,1,1);Elements[J]=Colors->AppendElement(FVector4f(RGB.X,RGB.Y,RGB.Z,1));}
    if(Colors->SetTriangle(T,Elements)!=EMeshResult::Ok){E=TEXT("Could not preserve prior colors when enabling cap color overlay");return false;}
   }
  }
  FSimpleHoleFiller Filler(&Mesh,Loop,Fan?FSimpleHoleFiller::EFillType::TriangleFan:FSimpleHoleFiller::EFillType::PolygonEarClipping);Filler.bAutoFillPrimaryColors=false;
  if(Filler.Validate()!=EOperationValidationResult::Ok||!Filler.Fill(O.TriangleGroup)||Filler.NewTriangles.Num()!=Added||(AddCenter?!Mesh.IsVertex(Filler.NewVertex):Filler.NewVertex!=INDEX_NONE)||Mesh.VertexCount()!=OriginalVertices+(AddCenter?1:0)||Mesh.TriangleCount()!=OriginalTriangles+Added)
  {E=TEXT("Native cap triangulation failed completely; source untouched");return false;}
  const FVector3d LocalFrameNormal=Transform.InverseTransformVectorNoScale(N).GetSafeNormal();
  for(int32 T:Filler.NewTriangles)
  {
   const FIndex3i V=Mesh.GetTriangle(T);
   // UE Geometry uses edge2.Cross(edge1), opposite the usual right-handed
   // cross product. Match native geometric normals and actual render winding.
   FVector3d Normal=Mesh.GetTriNormal(T);if(!Normal.Normalize()||Mesh.GetTriArea(T)<=1e-20){E=TEXT("Cap generated a degenerate triangle");return false;}
   if(Normal.Dot(LocalFrameNormal)*(Area>0?1:-1)<=0){E=TEXT("Cap triangle winding does not match the selected loop");return false;}
   // Use the actual UV0 derivatives for an orthonormal tangent frame. On a
   // nonplanar triangle projecting frame X onto its plane is not dP/du.
   // A mesh without UV overlays uses the same explicit frame as implicit UVs.
   FVector2d TangentUV[3];for(int J=0;J<3;++J){const FVector W=Transform.TransformPosition(FVector(Mesh.GetVertex(V[J])))-O.Origin;TangentUV[J]=FVector2d(W.Dot(X),W.Dot(Y));}
   Attr->GetMaterialID()->SetValue(T,O.MaterialSlot);Mesh.SetTriangleGroup(T,O.TriangleGroup);
   for(int L=0;L<Attr->NumPolygroupLayers();++L)Attr->GetPolygroupLayer(L)->SetValue(T,O.PolygroupValues[Attr->GetPolygroupLayer(L)->GetName()]);
   for(int L=0;L<Attr->NumUVLayers();++L)
   {
    auto* Overlay=Attr->GetUVLayer(L);FIndex3i Elements;FVector2f Values[3];
    for(int J=0;J<3;++J){const FVector W=Transform.TransformPosition(FVector(Mesh.GetVertex(V[J])))-O.Origin;const auto& Spec=O.UVLayers[L];Values[J]=FVector2f(W.Dot(X)/Spec.ScaleCm+Spec.Offset.X,W.Dot(Y)/Spec.ScaleCm+Spec.Offset.Y);if(Values[J].ContainsNaN()){E=TEXT("Cap UV overflow");return false;}Elements[J]=Overlay->AppendElement(Values[J]);}
    if(L==0)for(int J=0;J<3;++J)TangentUV[J]=FVector2d(Values[J]);
    if(FMath::Abs(Cross2(FVector2d(Values[1]-Values[0]),FVector2d(Values[2]-Values[0])))<=1e-20||Overlay->SetTriangle(T,Elements)!=EMeshResult::Ok){E=TEXT("Cap UV projection is degenerate or invalid");return false;}
   }
   const FVector2d UV1=TangentUV[1]-TangentUV[0],UV2=TangentUV[2]-TangentUV[0];
   const double Determinant=Cross2(UV1,UV2);
   if(!FMath::IsFinite(Determinant)||FMath::Abs(Determinant)<=1e-20){E=TEXT("Cap tangent UV derivatives are degenerate");return false;}
   const FVector3d Edge1=Mesh.GetVertex(V.B)-Mesh.GetVertex(V.A),Edge2=Mesh.GetVertex(V.C)-Mesh.GetVertex(V.A);
   const FVector3d DerivativeU=(Edge1*UV2.Y-Edge2*UV1.Y)/Determinant,DerivativeV=(Edge2*UV1.X-Edge1*UV2.X)/Determinant;
   FVector3d Tangent=DerivativeU-Normal*DerivativeU.Dot(Normal);
   if(DerivativeU.ContainsNaN()||DerivativeV.ContainsNaN()||!Tangent.Normalize()){E=TEXT("Cap tangent derivatives are nonfinite or degenerate");return false;}
   const double Handedness=Normal.Cross(Tangent).Dot(DerivativeV);
   if(!FMath::IsFinite(Handedness)||Handedness==0){E=TEXT("Cap bitangent derivative is degenerate");return false;}
   const FVector3d Bitangent=Normal.Cross(Tangent)*(Handedness>0?1.0:-1.0);
   for(int L=0;L<Attr->NumNormalLayers();++L){auto* Overlay=Attr->GetNormalLayer(L);const FVector3f Value(L==0?Normal:(L==1?Tangent:Bitangent));FIndex3i Elements;for(int J=0;J<3;++J)Elements[J]=Overlay->AppendElement(Value);if(Overlay->SetTriangle(T,Elements)!=EMeshResult::Ok){E=TEXT("Cap normal/tangent assignment failed");return false;}}
   if(Attr->HasPrimaryColors()){auto* Overlay=Attr->PrimaryColors();FIndex3i Elements;for(int J=0;J<3;++J)Elements[J]=Overlay->AppendElement(O.Color);if(Overlay->SetTriangle(T,Elements)!=EMeshResult::Ok){E=TEXT("Cap color assignment failed");return false;}}
  }
  if(AddCenter)
  {
   const int32 Center=Filler.NewVertex;
   if(!FiniteVector(FVector(Mesh.GetVertex(Center)))){E=TEXT("Fan center exceeds finite coordinate bounds");return false;}
   if(O.CenterAttributes==ECenterAttributes::BoundaryAverage)
   {
    // This explicit adapter policy extends native fan filling. AppendVertex
    // alone initializes weights0 and legacy normalY/color1/UV0 instead.
    FVector3d AverageNormal=FVector3d::ZeroVector,AverageColor=FVector3d::ZeroVector;
    FVector2d AverageUV=FVector2d::ZeroVector;
    for(int32 V:Loop.Vertices)
    {
     if(Mesh.HasVertexNormals())AverageNormal+=FVector3d(Mesh.GetVertexNormal(V))/double(Count);
     if(Mesh.HasVertexColors())AverageColor+=FVector3d(Mesh.GetVertexColor(V))/double(Count);
     if(Mesh.HasVertexUVs())AverageUV+=FVector2d(Mesh.GetVertexUV(V))/double(Count);
    }
    if(AverageNormal.ContainsNaN()||AverageColor.ContainsNaN()||AverageUV.ContainsNaN()){E=TEXT("Fan boundary attribute average is nonfinite");return false;}
    if(Mesh.HasVertexNormals())
    {
     if(!AverageNormal.Normalize())
     {
      AverageNormal=FVector3d::ZeroVector;
      for(int32 T:Filler.NewTriangles)AverageNormal+=Mesh.GetTriNormal(T)*Mesh.GetTriArea(T);
      if(AverageNormal.ContainsNaN()||!AverageNormal.Normalize()){E=TEXT("Fan average normal and geometric fallback are degenerate");return false;}
     }
     Mesh.SetVertexNormal(Center,FVector3f(AverageNormal));
    }
    const FVector3f Color(AverageColor);const FVector2f UV(AverageUV);
    if(Color.ContainsNaN()||UV.ContainsNaN()){E=TEXT("Fan boundary attribute average exceeds float storage");return false;}
    if(Mesh.HasVertexColors())Mesh.SetVertexColor(Center,Color);
    if(Mesh.HasVertexUVs())Mesh.SetVertexUV(Center,UV);
    for(int L=0;L<Attr->NumWeightLayers();++L)
    {
     auto* Layer=Attr->GetWeightLayer(L);double Sum=0;
     for(int32 V:Loop.Vertices){float Value=0;Layer->GetValue(V,&Value);if(!FMath::IsFinite(Value)){E=TEXT("Fan boundary weight is nonfinite");return false;}Sum+=double(Value)/double(Count);}
     const float Average=float(Sum);if(!FMath::IsFinite(Sum)||!FMath::IsFinite(Average)){E=TEXT("Fan boundary weight average is nonfinite");return false;}Layer->SetValue(Center,&Average);
    }
   }
   Out.AddedVertexIds.Add(Center);
  }
  if(!Mesh.CheckValidity(FDynamicMesh3::FValidityOptions(),EValidityCheckFailMode::ReturnOnly)){E=TEXT("Cap failed strict native mesh validity");return false;}
  for(int32 Edge:Loop.Edges)if(!Mesh.IsEdge(Edge)||Mesh.IsBoundaryEdge(Edge)){E=TEXT("Cap did not close the entire selected boundary");return false;}
  // One tree for the completed staged mesh, cap-only queries; worst-case
  // overlapping geometry is refused after a bounded number of exact tests.
  FDynamicMeshAABBTree3 Tree(&Mesh,true);int32 Tests=0;bool Bad=false;TSet<int32> CapIds;for(int32 T:Filler.NewTriangles)CapIds.Add(T);
  const double Epsilon=1e-8/Transform.GetScale3D().X;
  for(int32 T:Filler.NewTriangles)
  {
   FAxisAlignedBox3d Box;const auto V=Mesh.GetTriangle(T);for(int J=0;J<3;++J)Box.Contain(Mesh.GetVertex(V[J]));Box.Expand(Epsilon*4);
   FDynamicMeshAABBTree3::FTreeTraversal Visit;
   Visit.NextBoxF=[&](const FAxisAlignedBox3d& B,int){return !Bad&&Box.Intersects(B);};
   Visit.NextTriangleF=[&](int32 Other){if(Bad||Other==T||(CapIds.Contains(Other)&&Other<T))return;if(++Tests>1000000||HasForbiddenIntersection(Mesh,T,Other,Epsilon))Bad=true;};
   Tree.DoTraversal(Visit);if(Bad){E=TEXT("Cap intersects existing geometry beyond shared boundary contact or exceeds intersection budget");return false;}
  }
  Out.BoundaryVertices=Count;Out.AddedTriangleIds=Filler.NewTriangles;Out.AddedTriangleIds.Sort();return true;
 },Out.Changed,Error);
}

namespace
{
bool Keys(sol::table T,std::initializer_list<const char*> Allowed)
{
 for(auto P:T){if(!P.first.is<std::string>())return false;bool Found=false;for(const char* K:Allowed)if(P.first.as<std::string>()==K){Found=true;break;}if(!Found)return false;}return true;
}
bool Numeric(sol::object V,double& Out)
{
 if(!V.is<double>())return false;Out=V.as<double>();return FMath::IsFinite(Out);
}
bool Integer(sol::object V,int32& Out,int32 Max=100000000)
{
 double D = 0.0;if(!Numeric(V,D)||D<0||D>Max||D!=FMath::FloorToDouble(D))return false;Out=int32(D);return true;
}
bool Vector(sol::object V,FVector& Out)
{
 if(!V.is<sol::table>())return false;sol::table T=V.as<sol::table>();return Keys(T,{"x","y","z"})&&Numeric(T["x"],Out.X)&&Numeric(T["y"],Out.Y)&&Numeric(T["z"],Out.Z);
}
}
const TCHAR* MethodName(EHoleFillMethod M)
{
 switch(M){case EHoleFillMethod::EarClip3D:return TEXT("ear_clip_3d");case EHoleFillMethod::Fan:return TEXT("fan");case EHoleFillMethod::Minimal:return TEXT("minimal");case EHoleFillMethod::Smooth:return TEXT("smooth");default:return TEXT("planar");}
}
bool ParseCapOptions(sol::table Options,std::initializer_list<const char*> ExtraKeys,FHoleFillOptions& O,FString& Error)
{
 O=FHoleFillOptions();
 auto Fail=[&](const TCHAR* E){Error=E;return false;};
 for(auto P:Options)
 {
  if(!P.first.is<std::string>())return Fail(TEXT("Hole fill options require string keys"));
  const std::string K=P.first.as<std::string>();bool Found=false;
  for(const char* A:{"method","center_attributes","boundary_edge_id","frame","plane_tolerance","material_slot","triangle_group","polygroup_values","uv_layers","color"})if(K==A){Found=true;break;}
  for(const char* A:ExtraKeys)if(K==A){Found=true;break;}
  if(!Found)return Fail(TEXT("Unknown hole fill option"));
 }
 sol::object Method=Options["method"];
 if(Method.valid()&&Method!=sol::lua_nil){if(!Method.is<std::string>())return Fail(TEXT("method must be planar, ear_clip_3d, fan, minimal or smooth"));const auto Name=Method.as<std::string>();if(Name=="ear_clip_3d")O.Method=EHoleFillMethod::EarClip3D;else if(Name=="fan")O.Method=EHoleFillMethod::Fan;else if(Name=="minimal")O.Method=EHoleFillMethod::Minimal;else if(Name=="smooth")O.Method=EHoleFillMethod::Smooth;else if(Name!="planar")return Fail(TEXT("method must be planar, ear_clip_3d, fan, minimal or smooth"));}
 sol::object Policy=Options["center_attributes"];
 if(Policy.valid()&&Policy!=sol::lua_nil)
 {
  O.CenterAttributesSpecified=true;
  if(O.Method!=EHoleFillMethod::Fan)return Fail(TEXT("center_attributes is only accepted by fan hole fill"));
  if(!Policy.is<std::string>())return Fail(TEXT("center_attributes must be boundary_average or native_defaults"));
  const auto Name=Policy.as<std::string>();if(Name=="native_defaults")O.CenterAttributes=ECenterAttributes::NativeDefaults;else if(Name!="boundary_average")return Fail(TEXT("center_attributes must be boundary_average or native_defaults"));
 }
 if(!Integer(Options["boundary_edge_id"],O.BoundaryEdgeId,393215)||!Integer(Options["material_slot"],O.MaterialSlot)||!Integer(Options["triangle_group"],O.TriangleGroup))return Fail(TEXT("Cap requires explicit nonnegative boundary_edge_id, material_slot and triangle_group integers"));
 sol::object Frame=Options["frame"],Tolerance=Options["plane_tolerance"],UVs=Options["uv_layers"],Groups=Options["polygroup_values"],Color=Options["color"];
 if(!Frame.is<sol::table>())return Fail(TEXT("Cap requires explicit frame origin/normal/x_axis"));
 sol::table F=Frame.as<sol::table>();if(!Keys(F,{"origin","normal","x_axis"})||!Vector(F["origin"],O.Origin)||!Vector(F["normal"],O.Normal)||!Vector(F["x_axis"],O.XAxis))return Fail(TEXT("Cap frame requires finite complete x/y/z vectors"));
 if(Tolerance.valid()&&Tolerance!=sol::lua_nil){O.PlaneToleranceSpecified=true;if(O.Method!=EHoleFillMethod::Planar)return Fail(TEXT("plane_tolerance is only accepted by planar hole fill"));if(!Numeric(Tolerance,O.PlaneTolerance))return Fail(TEXT("plane_tolerance must be numeric"));}
 if(!UVs.is<sol::table>()||!Groups.is<sol::table>()||!Color.is<sol::table>())return Fail(TEXT("Cap requires explicit uv_layers, polygroup_values and color tables"));
 TMap<int32,FCapUV> Ordered;int32 Count=0;
 for(auto P:UVs.as<sol::table>())
 {
  int32 Index;if(++Count>8||!Integer(P.first,Index,8)||Index<1||!P.second.is<sol::table>())return Fail(TEXT("uv_layers must be a dense array of at most8 specifications"));
  sol::table T=P.second.as<sol::table>();FCapUV UV;sol::object Offset=T["offset"];
  if(!Keys(T,{"scale_cm","offset"})||!Numeric(T["scale_cm"],UV.ScaleCm)||!Offset.is<sol::table>())return Fail(TEXT("Each cap UV specification requires scale_cm and offset={u,v}"));
  sol::table OT=Offset.as<sol::table>();if(!Keys(OT,{"u","v"})||!Numeric(OT["u"],UV.Offset.X)||!Numeric(OT["v"],UV.Offset.Y))return Fail(TEXT("UV offset requires finite u/v"));Ordered.Add(Index,UV);
 }
 for(int I=1;I<=Count;++I){const auto* UV=Ordered.Find(I);if(!UV)return Fail(TEXT("uv_layers must be dense"));O.UVLayers.Add(*UV);}
 for(auto P:Groups.as<sol::table>())
 {
  int32 Value;if(O.PolygroupValues.Num()>=128||!P.first.is<std::string>()||!Integer(P.second,Value))return Fail(TEXT("polygroup_values requires at most128 named integer values"));
  const FString Name=UTF8_TO_TCHAR(P.first.as<std::string>().c_str());const FName Key(*Name);
  if(Name.IsEmpty()||Name.Len()>128||Key.IsNone()||O.PolygroupValues.Contains(Key))return Fail(TEXT("Polygroup names must be unique nonempty native names"));O.PolygroupValues.Add(Key,Value);
 }
 sol::table C=Color.as<sol::table>();if(!Keys(C,{"r","g","b","a"}))return Fail(TEXT("Cap color requires r/g/b/a only"));
 const char* Channels[]={"r","g","b","a"};for(int I=0;I<4;++I){double D;if(!Numeric(C[Channels[I]],D)||D<0||D>1)return Fail(TEXT("Cap color requires finite RGBA values0..1"));O.Color[I]=float(D);}
 return true;
}
void BindHoleFillSource(sol::state& Lua,FLuaSessionData& Session,sol::table& Handle,const FString& Path)
{
 Handle.set_function("fill_hole",[&Lua,&Session,Path](sol::object,sol::table Options)->sol::object
 {
  auto Fail=[&](const FString& E){Session.Log(TEXT("[FAIL] mesh_terrain_source fill_hole -> ")+E);return sol::make_object(Lua,sol::lua_nil);};
  sol::object RequestedMethod=Options["method"];
  if(RequestedMethod.is<std::string>())
  {
   const auto Name=RequestedMethod.as<std::string>();
   if(Name=="minimal"||Name=="smooth")return NSAIMeshTerrainNativeFillJobs::Queue(Lua,Session,Path,Options);
  }
  FHoleFillOptions O;FString Error;
  if(!ParseCapOptions(Options,{},O,Error))return Fail(Error);
  auto* Source=Path.StartsWith(TEXT("/"))?FindObject<UE::MeshPartition::UMeshProviderModifier>(nullptr,*Path):nullptr;
  if(!IsValid(Source)||Source->GetPathName()!=Path)return Fail(TEXT("Expected exact loaded native source path"));
  FHoleFillResult R;if(!FillHoleSource(Source,O,Session,R,Error))return Fail(Error);
  sol::table Out=Lua.create_table(),IDs=Lua.create_table();int32 I=1;for(int32 T:R.AddedTriangleIds)IDs[I++]=T;
  Out["method"]=std::string(TCHAR_TO_UTF8(MethodName(R.Method)));
  sol::table Vertices=Lua.create_table();I=1;for(int32 V:R.AddedVertexIds)Vertices[I++]=V;Out["added_vertex_ids"]=Vertices;
  if(R.Method==EHoleFillMethod::Fan)Out["center_attributes"]=R.CenterAttributes==ECenterAttributes::BoundaryAverage?"boundary_average":"native_defaults";
  Out["source_id"]=std::string(TCHAR_TO_UTF8(*Path));Out["changed"]=R.Changed;Out["color_overlay_created"]=R.ColorOverlayCreated;Out["saved"]=false;Out["boundary_vertices"]=R.BoundaryVertices;Out["maximum_plane_deviation"]=R.MaximumPlaneDeviation;Out["added_triangle_ids"]=IDs;return sol::make_object(Lua,Out);
 });
}
}
#endif
