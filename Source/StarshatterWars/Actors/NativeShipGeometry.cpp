#include "NativeShipGeometry.h"
#include "ShipActor.h"
#include "ShipWeaponMountComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "PhysicsEngine/BodySetup.h"
#include "Chaos/TriangleMeshImplicitObject.h"
#include "StaticMeshResources.h"
#include "SimModel.h"
#include "Surface.h"
#include "MeshCollision.h"
#include "Camera.h"

namespace
{
FTransform SimPose(const Camera& Frame)
{
    const FVector R=Frame.vrt(),U=Frame.vup(),F=Frame.vpn(),P=Frame.Pos();
    return FTransform(FMatrix(FPlane(R,0),FPlane(U,0),FPlane(F,0),FPlane(P,1)));
}
FTransform PartPose(const AShipActor& Actor,const UStaticMeshComponent& Part,const Camera& Frame)
{
    const FTransform Relative=Actor.GetSimulationPartTransform(Part);
    const FTransform Permute(FMatrix(FPlane(0,0,1,0),FPlane(1,0,0,0),FPlane(0,1,0,0),FPlane(0,0,0,1)));
    return Relative*Permute*SimPose(Frame);
}
void AddFaces(SimModel& Model,const TArray<FVector>& Vertices,const TArray<int32>& Indices)
{
    constexpr int32 Batch=2048;
    for(int32 First=0;First<Indices.Num()/3;First+=Batch)
    {
        const int32 Count=FMath::Min(Batch,Indices.Num()/3-First);
        auto* SurfaceData=new Surface;SurfaceData->CreateVerts(Count*3);SurfaceData->CreatePolys(Count);
        auto* V=SurfaceData->GetVertexSet();auto* P=SurfaceData->GetPolys();
        for(int32 I=0;I<Count;++I)
        {
            P[I].nverts=3;P[I].vertex_set=V;
            for(int32 C=0;C<3;++C) {const int32 Index=I*3+C;V->loc[Index]=Vertices[Indices[(First+I)*3+C]];P[I].verts[C]=Index;}
        }
        Model.AddSurface(SurfaceData);
    }
}
void Collect(AShipActor const& Actor,TArray<TPair<UStaticMeshComponent*,Weapon*>>& Parts)
{
    if(Actor.HullMesh && Actor.HullMesh->GetStaticMesh()) Parts.Emplace(Actor.HullMesh,nullptr);
    TArray<UShipWeaponMountComponent*> Mounts;Actor.GetComponents(Mounts);
    for(auto* Mount:Mounts) if(Mount && !Mount->bLoadoutHardpoint && Mount->RuntimeWeapon)
    {
        auto Add=[&](AActor* Child)
        {
            if(!IsValid(Child)) return;
            TArray<UStaticMeshComponent*> Meshes;Child->GetComponents(Meshes,true);
            for(auto* Mesh:Meshes) if(Mesh && Mesh->GetStaticMesh()) Parts.Emplace(Mesh,Mount->RuntimeWeapon);
        };
        Add(Mount->GetChildActor());for(const auto& Barrel:Mount->BarrelComponents) if(Barrel) Add(Barrel->GetChildActor());
    }
}
}
TSharedPtr<SimModel> FNativeShipGeometry::Model(UStaticMesh* Mesh)
{
    if(!Mesh) return {};
    if(auto* Cached=Models.Find(Mesh)) return *Cached;
    TArray<FVector> Vertices;TArray<int32> Indices;
    if(UBodySetup* Body=Mesh->GetBodySetup())
    {
        Body->CreatePhysicsMeshes();
        for(const auto& Tri:Body->TriMeshGeometries) if(Tri)
        {
            const int32 Base=Vertices.Num();
            for(int32 I=0;I<int32(Tri->Particles().Size());++I) Vertices.Add(FVector(Tri->Particles().GetX(I)));
            const auto& Buffer=Tri->Elements();
            auto Add=[&](const auto& Faces){for(const auto& Face:Faces) for(int32 C=0;C<3;++C) Indices.Add(Base+int32(Face[C]));};
            if(Buffer.RequiresLargeIndices()) Add(Buffer.GetLargeIndexBuffer());else Add(Buffer.GetSmallIndexBuffer());
        }
    }
    // Editor/CPU-readable assets can lack a cooked triangle mesh during construction.
    if(Indices.IsEmpty())
    {
        Vertices.Reset();
        const FStaticMeshRenderData* Render=Mesh->GetRenderData();
        if(Render && Render->LODResources.Num()>0 && (GIsEditor || Mesh->bAllowCPUAccess))
        {
            const auto& LOD=Render->LODResources[0];
            for(uint32 I=0;I<LOD.VertexBuffers.PositionVertexBuffer.GetNumVertices();++I) Vertices.Add(FVector(LOD.VertexBuffers.PositionVertexBuffer.VertexPosition(I)));
            for(int32 I=0;I<LOD.IndexBuffer.GetNumIndices();++I) Indices.Add(LOD.IndexBuffer.GetIndex(I));
        }
    }
    TSharedPtr<SimModel> Result;
    if(!Vertices.IsEmpty() && !Indices.IsEmpty()) {Result=MakeShared<SimModel>();AddFaces(*Result,Vertices,Indices);}
    else UE_LOG(LogTemp,Warning,TEXT("[NativeHullCollision] No cooked/CPU triangle geometry for %s; legacy fallback retained"),*Mesh->GetPathName());
    Models.Add(Mesh,Result);return Result;
}
int32 FNativeShipGeometry::Ray(const AShipActor& Actor,const Camera& Frame,const FVector& Origin,const FVector& Direction,double Length,FVector& Hit,Weapon*& HitWeapon)
{
    TArray<TPair<UStaticMeshComponent*,Weapon*>> Parts;Collect(Actor,Parts);
    bool HullAvailable=false,Found=false;double Best=Length;HitWeapon=nullptr;
    for(const auto& Part:Parts)
    {
        auto Data=Model(Part.Key->GetStaticMesh());if(!Data) continue;
        if(Part.Key==Actor.HullMesh) HullAvailable=true;
        FVector Candidate;Poly* Polygon=nullptr;
        if(MeshCollision::Ray(*Data,PartPose(Actor,*Part.Key,Frame),Origin,Direction,Best,true,Candidate,Polygon))
        {Best=FVector::Distance(Origin,Candidate);Hit=Candidate;HitWeapon=Part.Value;Found=true;}
    }
    return Found?1:HullAvailable?0:-1;
}
int32 FNativeShipGeometry::Overlap(const AShipActor& Actor,const Camera& Frame,FNativeShipGeometry& Other,const AShipActor& OtherActor,const Camera& OtherFrame)
{
    auto A=Actor.HullMesh?Model(Actor.HullMesh->GetStaticMesh()):TSharedPtr<SimModel>();
    auto B=OtherActor.HullMesh?Other.Model(OtherActor.HullMesh->GetStaticMesh()):TSharedPtr<SimModel>();
    if(!A || !B) return -1;
    return MeshCollision::Overlap(*A,PartPose(Actor,*Actor.HullMesh,Frame),*B,PartPose(OtherActor,*OtherActor.HullMesh,OtherFrame))?1:0;
}

TSharedPtr<SimModel> FNativeShipGeometry::PortModel(UStaticMesh* Mesh)
{
    if(!Mesh)return {};
    if(auto* Cached=PortModels.Find(Mesh))return *Cached;
    TSharedPtr<SimModel> Result;
    const auto* Render=Mesh->GetRenderData();
    if(Render && Render->LODResources.Num() && (GIsEditor || Mesh->bAllowCPUAccess))
    {
        const auto& LOD=Render->LODResources[0];TArray<FVector> Vertices;TArray<int32> Indices;
        for(uint32 I=0;I<LOD.VertexBuffers.PositionVertexBuffer.GetNumVertices();++I)
            Vertices.Add(FVector(LOD.VertexBuffers.PositionVertexBuffer.VertexPosition(I)));
        for(int32 I=0;I<LOD.IndexBuffer.GetNumIndices();++I)Indices.Add(LOD.IndexBuffer.GetIndex(I));
        if(!Vertices.IsEmpty() && !Indices.IsEmpty()){Result=MakeShared<SimModel>();AddFaces(*Result,Vertices,Indices);}
    }
    PortModels.Add(Mesh,Result);return Result;
}
bool FNativeShipGeometry::ProjectHullPort(const AShipActor& Actor,const FVector& Position,const FVector& Outward,double Distance,FVector& Hit,
    bool bAllowCollisionMesh)
{
    if (!Actor.HullMesh) return false;
    UStaticMesh* Mesh = Actor.HullMesh->GetStaticMesh();
    auto Data = PortModel(Mesh);
    if (!Data && bAllowCollisionMesh) Data = Model(Mesh);
    if(!Data || Outward.IsNearlyZero() || Distance<=0)return false;
    Poly* Polygon=nullptr;
    const FTransform Pose=Actor.HullMesh->GetComponentTransform();
    FVector LocalHit;
    // Preserve the world-distance ray parameter under uniform/non-uniform hull scale.
    if(!MeshCollision::Ray(*Data,FTransform::Identity,Pose.InverseTransformPosition(Position+Outward*Distance),
        Pose.InverseTransformVector(-Outward),Distance*2,true,LocalHit,Polygon))return false;
    Hit=Pose.TransformPosition(LocalHit);
    return FVector::Distance(Hit,Position)<=Distance+.01;
}

bool FNativeShipGeometry::FindHullSurface(const AShipActor& Actor,const FVector& Position,FVector& Hit,FVector& Normal)
{
    if(!Actor.HullMesh)return false;
    UStaticMesh* Mesh=Actor.HullMesh->GetStaticMesh();
    auto Data=PortModel(Mesh);
    if(!Data)Data=Model(Mesh);
    if(!Data)return false;
    const FTransform Pose=Actor.HullMesh->GetComponentTransform();
    double Best=TNumericLimits<double>::Max();
    for(ListIter<Surface> Surfaces=Data->GetSurfaces();++Surfaces;)
    {
        const auto* Vertices=Surfaces->GetVertexSet();
        const auto* Polygons=Surfaces->GetPolys();
        if(!Vertices||!Polygons)continue;
        for(int32 Index=0;Index<Surfaces->GetNumPolys();++Index)
        {
            const auto& Triangle=Polygons[Index];
            if(Triangle.nverts!=3)continue;
            const FVector A=Pose.TransformPosition(Vertices->loc[Triangle.verts[0]]);
            const FVector B=Pose.TransformPosition(Vertices->loc[Triangle.verts[1]]);
            const FVector C=Pose.TransformPosition(Vertices->loc[Triangle.verts[2]]);
            const FVector CandidateNormal=FVector::CrossProduct(B-A,C-A).GetSafeNormal();
            if(CandidateNormal.IsNearlyZero())continue;
            const FVector Point=FMath::ClosestPointOnTriangleToPoint(Position,A,B,C);
            const double Distance=FVector::DistSquared(Position,Point);
            if(Distance>=Best)continue;
            Best=Distance;
            Hit=Point;
            Normal=CandidateNormal;
        }
    }
    if(Best==TNumericLimits<double>::Max())return false;
    if(FVector::DotProduct(Normal,Hit-Actor.HullMesh->Bounds.Origin)<0)Normal=-Normal;
    return true;
}

double FNativeShipGeometry::NozzleRadius(const AShipActor& Actor,const FVector& Position,const FVector& Outward,double MaximumRadius)
{
    auto Data=Actor.HullMesh?PortModel(Actor.HullMesh->GetStaticMesh()):TSharedPtr<SimModel>();
    if(!Data || MaximumRadius<=0 || Outward.IsNearlyZero())return 0;
    const FTransform Pose=Actor.HullMesh->GetComponentTransform();
    const FVector Axis=Outward.GetSafeNormal();
    double Nearest=MaximumRadius;bool Found=false;
    // Read vertices on nozzle walls, not subdivisions inside the flat cap.
    // A cap's central tessellation otherwise looks like a false smaller rim.
    // Spacing/hull limits are applied by the caller.
    for(ListIter<Surface> Surfaces=Data->GetSurfaces();++Surfaces;)
    {
        const auto* Vertices=Surfaces->GetVertexSet();const auto* Polygons=Surfaces->GetPolys();if(!Vertices || !Polygons)continue;
        for(int32 I=0;I<Surfaces->GetNumPolys();++I)
        {
            const auto& Polygon=Polygons[I];if(Polygon.nverts<3)continue;
            const FVector A=Pose.TransformPosition(Vertices->loc[Polygon.verts[0]]);
            const FVector B=Pose.TransformPosition(Vertices->loc[Polygon.verts[1]]);
            const FVector C=Pose.TransformPosition(Vertices->loc[Polygon.verts[2]]);
            const FVector Normal=FVector::CrossProduct(B-A,C-A).GetSafeNormal();
            if(Normal.IsNearlyZero() || FMath::Abs(FVector::DotProduct(Normal,Axis))>.80)continue;
            for(int32 Vertex=0;Vertex<Polygon.nverts;++Vertex)
            {
                const FVector Delta=Pose.TransformPosition(Vertices->loc[Polygon.verts[Vertex]])-Position;
                const double Axial=FVector::DotProduct(Delta,Axis);
                if(FMath::Abs(Axial)>MaximumRadius*.35)continue;
                const double Radial=(Delta-Axis*Axial).Size();
                if(Radial>MaximumRadius*.05 && Radial<Nearest){Nearest=Radial;Found=true;}
            }
        }
    }
    return Found?Nearest*.90:0;
}
