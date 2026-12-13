#include "MeshTerrainNativeCapAttributes.h"
#if WITH_NSAI_MESHTERRAIN_INTEGRATION
#include "MeshTerrainWorkerMeshCodec.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/DynamicMeshAABBTree3.h"
#include "Intersection/IntrTriangle3Triangle3.h"
namespace NSAIMeshTerrainNativeCapAttributes
{
namespace
{
bool FiniteVector(const FVector& V){return !V.ContainsNaN()&&V.GetAbsMax()<=1e8;}
double Cross2(const FVector2d& A,const FVector2d& B){return A.X*B.Y-A.Y*B.X;}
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
bool Apply(UE::Geometry::FDynamicMesh3& Result,const UE::Geometry::FDynamicMesh3& Original,const FTransform& Transform,
 const NSAIMeshTerrainHoleFill::FHoleFillOptions& O,const TArray<int32>& CapTriangles,FString& Error)
{
 using namespace UE::Geometry;
 Error.Reset();auto Fail=[&](const TCHAR* Message){Error=Message;return false;};
 FVector N=O.Normal,X=O.XAxis;const FVector Scale=Transform.GetScale3D();
 if(Transform.ContainsNaN()||!Transform.GetRotation().IsNormalized()||Scale.X<1e-6||Scale.X>1e4||!Scale.Equals(FVector(Scale.X),1e-8)||!FiniteVector(Transform.GetLocation())||!FiniteVector(O.Origin)||!FiniteVector(N)||!FiniteVector(X)||!N.Normalize()||!X.Normalize()||FMath::Abs(N.Dot(X))>1e-6)
  return Fail(TEXT("Native cap requires finite positive uniform transform and explicit orthogonal UV frame"));
 if(CapTriangles.IsEmpty()||CapTriangles.Num()>131072||O.MaterialSlot<0||O.MaterialSlot>100000000||O.TriangleGroup<0||O.TriangleGroup>100000000||O.UVLayers.Num()>8||O.PolygroupValues.Num()>128)return Fail(TEXT("Native cap options exceed schema/index limits"));
 for(int K=0;K<4;++K)if(!FMath::IsFinite(O.Color[K])||O.Color[K]<0||O.Color[K]>1)return Fail(TEXT("Native cap color requires RGBA0..1"));
 for(const auto& UV:O.UVLayers)if(!FMath::IsFinite(UV.ScaleCm)||UV.ScaleCm<1e-4||UV.ScaleCm>1e8||UV.Offset.ContainsNaN()||UV.Offset.GetAbsMax()>1e8)return Fail(TEXT("Native cap UV scales/offsets are invalid"));
 TArray<uint8> Validation;if(!NSAIMeshTerrainWorkerMesh::Encode(Result,Validation,Error)||!NSAIMeshTerrainWorkerMesh::Encode(Original,Validation,Error))return false;Validation.Empty();
 const auto* SourceAttributes=Result.Attributes();if(!SourceAttributes||!SourceAttributes->HasMaterialID()||!Result.HasTriangleGroups()||SourceAttributes->NumUVLayers()!=O.UVLayers.Num()||SourceAttributes->NumPolygroupLayers()!=O.PolygroupValues.Num())return Fail(TEXT("Native cap requires matching UV/named group schema and material/group storage"));
 for(int L=0;L<SourceAttributes->NumPolygroupLayers();++L){const FName Name=SourceAttributes->GetPolygroupLayer(L)->GetName();const int32* Value=O.PolygroupValues.Find(Name);if(!Value||*Value<0||*Value>100000000)return Fail(TEXT("Native cap named group values do not match mesh schema"));}
 TSet<int32> CapIds;for(int T:CapTriangles){if(!Result.IsTriangle(T)||CapIds.Contains(T))return Fail(TEXT("Native cap triangle provenance is invalid or duplicated"));CapIds.Add(T);}
 const int64 Extra=int64(CapTriangles.Num())*3;
 for(int L=0;L<SourceAttributes->NumUVLayers();++L)if(SourceAttributes->GetUVLayer(L)->MaxElementID()+Extra>393216)return Fail(TEXT("Native cap UV overlay budget exceeded"));
 for(int L=0;L<SourceAttributes->NumNormalLayers();++L)if(SourceAttributes->GetNormalLayer(L)->MaxElementID()+Extra>393216)return Fail(TEXT("Native cap normal overlay budget exceeded"));
 const int64 ColorElements=SourceAttributes->HasPrimaryColors()?SourceAttributes->PrimaryColors()->MaxElementID():int64(Result.TriangleCount()-CapTriangles.Num())*3;
 if(ColorElements+Extra>393216)return Fail(TEXT("Native cap color overlay budget exceeded"));
 for(int V:Result.VertexIndicesItr())if(!FiniteVector(Transform.TransformPosition(Result.GetVertex(V))))return Fail(TEXT("Native result exceeds finite world coordinate bounds"));
 FDynamicMesh3 Mesh(Result);auto* Attr=Mesh.Attributes();const FVector Y=N.Cross(X).GetSafeNormal();FString& E=Error;
 if(!Attr->HasPrimaryColors())
 {
  Attr->EnablePrimaryColors();auto* Colors=Attr->PrimaryColors();
  for(int T:Mesh.TriangleIndicesItr())if(!CapIds.Contains(T))
  {
   const auto Vertices=Mesh.GetTriangle(T);FIndex3i Elements;
   for(int K=0;K<3;++K){const FVector3f RGB=Mesh.HasVertexColors()?Mesh.GetVertexColor(Vertices[K]):FVector3f(1,1,1);Elements[K]=Colors->AppendElement(FVector4f(RGB.X,RGB.Y,RGB.Z,1));}
   if(Colors->SetTriangle(T,Elements)!=EMeshResult::Ok)return Fail(TEXT("Could not initialize native noncap colors from legacy RGB/white"));
  }
 }
  for(int32 T:CapTriangles)
  {
   const FIndex3i V=Mesh.GetTriangle(T);
   // UE Geometry uses edge2.Cross(edge1), opposite the usual right-handed
   // cross product. Match native geometric normals and actual render winding.
   FVector3d Normal=Mesh.GetTriNormal(T);if(!Normal.Normalize()||Mesh.GetTriArea(T)<=1e-20){E=TEXT("Cap generated a degenerate triangle");return false;}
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
 // Unrestricted native smoothing can reuse IDs and move existing vertices.
 // Detect geometric changes by topology AND positions, not just new IDs.
 TSet<int32> Changed=CapIds;
 for(int T:Mesh.TriangleIndicesItr())
 {
  if(!Original.IsTriangle(T)||Mesh.GetTriangle(T)!=Original.GetTriangle(T)){Changed.Add(T);continue;}
  const auto Vertices=Mesh.GetTriangle(T);for(int K=0;K<3;++K)if(!Original.IsVertex(Vertices[K])||Mesh.GetVertex(Vertices[K])!=Original.GetVertex(Vertices[K])){Changed.Add(T);break;}
 }
 if(!NSAIMeshTerrainWorkerMesh::Encode(Mesh,Validation,Error))return false;
 FDynamicMeshAABBTree3 Tree(&Mesh,true);int32 Tests=0;bool Bad=false;const double Epsilon=1e-8/Scale.X;
 for(int T:Changed)
 {
  const double Area=Mesh.GetTriArea(T);if(!FMath::IsFinite(Area)||Area<=1e-20)return Fail(TEXT("Native fill changed geometry contains a degenerate triangle"));
  FAxisAlignedBox3d Box;const auto Vertices=Mesh.GetTriangle(T);for(int K=0;K<3;++K)Box.Contain(Mesh.GetVertex(Vertices[K]));Box.Expand(Epsilon*4);
  FDynamicMeshAABBTree3::FTreeTraversal Visit;
  Visit.NextBoxF=[&](const FAxisAlignedBox3d& B,int){return !Bad&&Box.Intersects(B);};
  Visit.NextTriangleF=[&](int32 Other){if(Bad||Other==T||(Changed.Contains(Other)&&Other<T))return;if(++Tests>1000000||HasForbiddenIntersection(Mesh,T,Other,Epsilon))Bad=true;};
  Tree.DoTraversal(Visit);if(Bad)return Fail(TEXT("Native fill changed geometry intersects beyond shared contact or exceeds intersection work budget"));
 }
 Result=MoveTemp(Mesh);return true;
}
}
#endif
