#include "MeshCollision.h"
#include "Surface.h"
#include "SimModel.h"
#include "Algo/Partition.h"
#include "Algo/Sort.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace
{
FBox TriangleBounds(const FSurfaceCollisionCache& C, int32 T)
{
    FBox Box(ForceInit);
    for (int32 I=0; I<3; ++I) Box += C.LocalVerts[C.Indices[3*T+I]];
    return Box;
}
int32 BuildNode(FSurfaceCollisionCache& C, TConstArrayView<FBox> BoundsByTriangle, int32 First, int32 Count)
{
    const int32 Id = C.Nodes.AddDefaulted();
    FBox Box(ForceInit);
    for (int32 I=First; I<First+Count; ++I) Box += BoundsByTriangle[C.TriangleOrder[I]];
    C.Nodes[Id].Bounds=Box;
    if (Count<=8) { C.Nodes[Id].First=First; C.Nodes[Id].Count=Count; return Id; }
    FBox Centres(ForceInit);
    TArrayView<int32> Order = MakeArrayView(C.TriangleOrder.GetData() + First, Count);
    for (int32 Triangle : Order)
        Centres += BoundsByTriangle[Triangle].GetCenter();
    const FVector Span = Centres.GetSize();
    const int32 Axis = Span.X > Span.Y ? (Span.X > Span.Z ? 0 : 2) : (Span.Y > Span.Z ? 1 : 2);
    int32 LeftCount = 0;

    // Prefer disjoint small boxes to a median split through a dense group of faces.
    constexpr int32 BinCount = 8;
    if (Count >= 16 && Span[Axis] > UE_DOUBLE_SMALL_NUMBER)
    {
        struct FBin
        {
            FBox Bounds{ForceInit};
            int32 Count = 0;
        };
        FBin Bins[BinCount];
        const auto BinFor = [BoundsByTriangle, Axis, Origin = Centres.Min[Axis], InvWidth = BinCount / Span[Axis]](int32 Triangle)
        {
            return FMath::Clamp(int32((BoundsByTriangle[Triangle].GetCenter()[Axis] - Origin) * InvWidth), 0, BinCount - 1);
        };
        for (int32 Triangle : Order)
        {
            FBin& Bin = Bins[BinFor(Triangle)];
            Bin.Bounds += BoundsByTriangle[Triangle];
            ++Bin.Count;
        }

        const auto Area = [](const FBox& Bounds)
        {
            const FVector D = Bounds.GetSize();
            return D.X * D.Y + D.Y * D.Z + D.Z * D.X;
        };
        FBox Tail(ForceInit);
        double RightAreas[BinCount - 1];
        for (int32 I = BinCount - 1; I > 0; --I)
        {
            Tail += Bins[I].Bounds;
            RightAreas[I - 1] = Tail.IsValid ? Area(Tail) : 0.0;
        }
        FBox Head(ForceInit);
        int32 HeadCount = 0;
        int32 Split = INDEX_NONE;
        double BestCost = TNumericLimits<double>::Max();
        for (int32 I = 0; I < BinCount - 1; ++I)
        {
            Head += Bins[I].Bounds;
            HeadCount += Bins[I].Count;
            if (HeadCount < Count / 8 || Count - HeadCount < Count / 8) continue;
            const double Cost = HeadCount * Area(Head) + (Count - HeadCount) * RightAreas[I];
            if (Cost < BestCost)
            {
                BestCost = Cost;
                Split = I;
            }
        }
        if (Split != INDEX_NONE)
            LeftCount = Algo::Partition(Order, [&](int32 Triangle) { return BinFor(Triangle) <= Split; });
    }
    if (LeftCount == 0 || LeftCount == Count)
    {
        Algo::Sort(Order, [BoundsByTriangle, Axis](int32 A, int32 B)
        {
            return BoundsByTriangle[A].GetCenter()[Axis] < BoundsByTriangle[B].GetCenter()[Axis];
        });
        LeftCount = Count / 2;
    }
    const int32 Left = BuildNode(C, BoundsByTriangle, First, LeftCount);
    const int32 Right = BuildNode(C, BoundsByTriangle, First + LeftCount, Count - LeftCount);
    C.Nodes[Id].Left=Left; C.Nodes[Id].Right=Right;
    return Id;
}
bool RayBox(const FBox& Box,const FVector& O,const FVector& D,double Limit)
{
    double Near=0,Far=Limit;
    for(int32 I=0;I<3;++I)
    {
        if(FMath::Abs(D[I])<1.e-12) { if(O[I]<Box.Min[I] || O[I]>Box.Max[I])return false; }
        else
        {
            double A=(Box.Min[I]-O[I])/D[I],B=(Box.Max[I]-O[I])/D[I];
            if(A>B)Swap(A,B);
            Near=FMath::Max(Near,A);Far=FMath::Min(Far,B);
            if(Near>Far)return false;
        }
    }
    return true;
}
bool RayTriangle(const FVector& O,const FVector& D,const FVector& A,const FVector& B,const FVector& C,double Limit,double& Distance)
{
    const FVector E=B-A,F=C-A,P=FVector::CrossProduct(D,F);
    const double Det=FVector::DotProduct(E,P);
    if(FMath::Abs(Det)<1.e-12)return false;
    const FVector T=O-A,Q=FVector::CrossProduct(T,E);
    const double U=FVector::DotProduct(T,P)/Det,V=FVector::DotProduct(D,Q)/Det;
    Distance=FVector::DotProduct(F,Q)/Det;
    return U>=-1.e-9 && V>=-1.e-9 && U+V<=1.+1.e-9 && Distance>=0 && Distance<=Limit;
}
bool Separated(const FVector* A,const FVector* B,const FVector& RawAxis)
{
    if(RawAxis.SizeSquared()<1.e-20)return false;
    const FVector Axis=RawAxis.GetSafeNormal();
    double AMin=FVector::DotProduct(A[0],Axis),AMax=AMin;
    double BMin=FVector::DotProduct(B[0],Axis),BMax=BMin;
    for(int32 I=1;I<3;++I)
    {
        const double DA=FVector::DotProduct(A[I],Axis),DB=FVector::DotProduct(B[I],Axis);
        AMin=FMath::Min(AMin,DA);AMax=FMath::Max(AMax,DA);
        BMin=FMath::Min(BMin,DB);BMax=FMath::Max(BMax,DB);
    }
    return AMax<BMin-1.e-6 || BMax<AMin-1.e-6;
}
struct FOverlapTriangle
{
    FVector Vertices[3];
    FBox Bounds;
    mutable FVector Edges[3];
    mutable FVector InPlaneAxes[3];
    mutable FVector Normal;
    mutable bool bAxesReady = false;

    void Init(const FSurfaceCollisionCache& Cache, int32 Triangle, const FTransform& Pose)
    {
        for (int32 I = 0; I < 3; ++I)
            Vertices[I] = Pose.TransformPosition(Cache.LocalVerts[Cache.Indices[3 * Triangle + I]]);
        Bounds = FBox(Vertices, UE_ARRAY_COUNT(Vertices));
        bAxesReady = false;
    }

    void PrepareAxes() const
    {
        if (bAxesReady) return;
        for (int32 I = 0; I < 3; ++I)
            Edges[I] = Vertices[(I + 1) % 3] - Vertices[I];
        Normal = FVector::CrossProduct(Edges[0], Edges[1]);
        for (int32 I = 0; I < 3; ++I)
            InPlaneAxes[I] = FVector::CrossProduct(Normal, Edges[I]);
        bAxesReady = true;
    }
};
bool TrianglesOverlap(const FOverlapTriangle& A, const FOverlapTriangle& B)
{
    A.PrepareAxes();
    B.PrepareAxes();
    const FVector* AV = A.Vertices;
    const FVector* BV = B.Vertices;
    if (Separated(AV, BV, A.Normal) || Separated(AV, BV, B.Normal)) return false;
    for (int32 I = 0; I < 3; ++I)
    {
        // In-plane axes are required for coplanar triangles.
        if (Separated(AV, BV, A.InPlaneAxes[I]) || Separated(AV, BV, B.InPlaneAxes[I])) return false;
        for (int32 J = 0; J < 3; ++J)
            if (Separated(AV, BV, FVector::CrossProduct(A.Edges[I], B.Edges[J]))) return false;
    }
    return true;
}
struct FOverlapPose
{
    const FTransform& World;
    FMatrix WorldMatrix;
    FMatrix HullFrameMatrix;
};
struct FOverlapBounds
{
    FOverlapBounds(const FBox& Local, const FOverlapPose& Pose)
        : World(Local.TransformBy(Pose.WorldMatrix)) {}

    const FBox& GetAligned(const FBox& Local, const FOverlapPose& Pose) const
    {
        if (!Aligned.IsValid)
            Aligned = Local.TransformBy(Pose.HullFrameMatrix);
        return Aligned;
    }

    FBox World;
    mutable FBox Aligned{ForceInit};
};
bool NodeOverlap(const FSurfaceCollisionCache& A, int32 AI, const FOverlapPose& AP, const FOverlapBounds& ABounds,
                 const FSurfaceCollisionCache& B, int32 BI, const FOverlapPose& BP, const FOverlapBounds& BBounds)
{
    if (!ABounds.World.Intersect(BBounds.World)) return false;
    const auto& AN=A.Nodes[AI];const auto& BN=B.Nodes[BI];
    // A node remains fixed while descending the other hull's tree. Reuse its
    // bounds in A's frame, and keep the contact tolerance in metres.
    const FBox AlignedBounds = ABounds.GetAligned(AN.Bounds, AP).ExpandBy(1.e-5);
    if (!AlignedBounds.Intersect(BBounds.GetAligned(BN.Bounds, BP))) return false;
    if(AN.Count && BN.Count)
    {
        TArray<FOverlapTriangle, TInlineAllocator<8>> BTriangles;
        BTriangles.SetNumUninitialized(BN.Count);
        for (int32 J = 0; J < BN.Count; ++J)
            BTriangles[J].Init(B, B.TriangleOrder[BN.First + J], BP.World);
        for(int32 I=AN.First;I<AN.First+AN.Count;++I)
        {
            FOverlapTriangle ATriangle;
            ATriangle.Init(A, A.TriangleOrder[I], AP.World);
            // Preserve near-contact tolerance before running the exact triangle test.
            const FBox Bounds = ATriangle.Bounds.ExpandBy(1.e-5);
            for (const FOverlapTriangle& BTriangle : BTriangles)
                if (Bounds.Intersect(BTriangle.Bounds) && TrianglesOverlap(ATriangle, BTriangle)) return true;
        }
        return false;
    }

    // Split the larger branch first so widely separated subtrees are rejected near their roots.
    if (!AN.Count && (BN.Count || ABounds.World.GetSize().SizeSquared() >= BBounds.World.GetSize().SizeSquared()))
        return NodeOverlap(A, AN.Left, AP, {A.Nodes[AN.Left].Bounds, AP}, B, BI, BP, BBounds) ||
               NodeOverlap(A, AN.Right, AP, {A.Nodes[AN.Right].Bounds, AP}, B, BI, BP, BBounds);
    return NodeOverlap(A, AI, AP, ABounds, B, BN.Left, BP, {B.Nodes[BN.Left].Bounds, BP}) ||
           NodeOverlap(A, AI, AP, ABounds, B, BN.Right, BP, {B.Nodes[BN.Right].Bounds, BP});
}

template <typename VisitTriangle, typename MaxDistance>
void VisitNearTriangles(SimModel& Model, const FVector& Scale, const FVector& Point,
    VisitTriangle&& Visit, MaxDistance&& DistanceLimitSquared)
{
    struct FSearchNode
    {
        int32 Index;
        double DistanceSquared;
    };
    const auto NodeDistance = [&Scale, &Point](const FBox& Bounds)
    {
        const FVector P = Bounds.Min * Scale;
        const FVector Q = Bounds.Max * Scale;
        return FBox(P.ComponentMin(Q), P.ComponentMax(Q)).ComputeSquaredDistanceToPoint(Point);
    };

    for (ListIter<Surface> It = Model.GetSurfaces(); ++It;)
    {
        Surface* MeshSurface = It.value();
        if (!MeshSurface) continue;
        MeshSurface->BuildCollisionCache();
        const auto& Tree = MeshSurface->GetCollisionCache();
        if (Tree.Nodes.IsEmpty()) continue;

        TArray<FSearchNode, TInlineAllocator<32>> Stack;
        Stack.Add({0, NodeDistance(Tree.Nodes[0].Bounds)});
        while (!Stack.IsEmpty())
        {
            const FSearchNode Entry = Stack.Pop(EAllowShrinking::No);
            if (Entry.DistanceSquared > DistanceLimitSquared()) continue;
            const auto& Node = Tree.Nodes[Entry.Index];
            if (!Node.Count)
            {
                FSearchNode Near{Node.Left, NodeDistance(Tree.Nodes[Node.Left].Bounds)};
                FSearchNode Far{Node.Right, NodeDistance(Tree.Nodes[Node.Right].Bounds)};
                if (Far.DistanceSquared < Near.DistanceSquared) Swap(Near, Far);
                Stack.Add(Far);
                Stack.Add(Near);
                continue;
            }
            for (int32 Index = Node.First; Index < Node.First + Node.Count; ++Index)
            {
                const int32 Triangle = Tree.TriangleOrder[Index];
                FVector Vertices[3];
                for (int32 Corner = 0; Corner < 3; ++Corner)
                    Vertices[Corner] = Tree.LocalVerts[Tree.Indices[3 * Triangle + Corner]];
                Visit(*MeshSurface, Triangle, Vertices);
            }
        }
    }
}
}

void Surface::BuildCollisionCache()
{
    if(Collision.bValid)return;
    Collision.Reset();
    if(vertex_set && vertex_set->loc && polys)
    {
        Collision.LocalVerts.Append(vertex_set->loc,vertex_set->nverts);
        for(int32 P=0;P<npolys;++P)
        {
            const Poly& Face=polys[P];
            if(Face.nverts<3 || Face.nverts>Poly::MAX_VERTS)continue;
            for(int32 I=1;I+1<Face.nverts;++I)
            {
                const int32 A=Face.verts[0],B=Face.verts[I],C=Face.verts[I+1];
                if(!Collision.LocalVerts.IsValidIndex(A)||!Collision.LocalVerts.IsValidIndex(B)||!Collision.LocalVerts.IsValidIndex(C))continue;
                const FVector VA=Collision.LocalVerts[A],VB=Collision.LocalVerts[B],VC=Collision.LocalVerts[C];
                if(VA.ContainsNaN()||VB.ContainsNaN()||VC.ContainsNaN()||FVector::CrossProduct(VB-VA,VC-VA).SizeSquared()<1.e-20)continue;
                Collision.Indices.Append({A,B,C});Collision.PolyIds.Add(P);
                Collision.LocalBounds+=VA;Collision.LocalBounds+=VB;Collision.LocalBounds+=VC;
            }
        }
    }
    if (!Collision.PolyIds.IsEmpty())
    {
        TArray<FBox> BoundsByTriangle;
        BoundsByTriangle.Reserve(Collision.PolyIds.Num());
        Collision.TriangleOrder.Reserve(Collision.PolyIds.Num());
        for (int32 I = 0; I < Collision.PolyIds.Num(); ++I)
        {
            Collision.TriangleOrder.Add(I);
            BoundsByTriangle.Add(TriangleBounds(Collision, I));
        }
        BuildNode(Collision, BoundsByTriangle, 0, Collision.TriangleOrder.Num());
    }
    Collision.bValid=true;
}

bool MeshCollision::RaySphere(const FVector& O,const FVector& D,double Length,const FVector& Center,double Radius,FVector& Hit)
{
    if(Length<0 || Radius<0 || !FMath::IsFinite(Length))return false;
    const FVector Offset=O-Center;
    const double C=Offset.SizeSquared()-Radius*Radius;
    if(C<=0){Hit=O;return true;}
    const double B=FVector::DotProduct(Offset,D),Disc=B*B-C;
    if(Disc<0)return false;
    const double T=-B-FMath::Sqrt(Disc);
    if(T<0 || T>Length)return false;
    Hit=O+D*T;return true;
}
bool MeshCollision::HasGeometry(SimModel& Model)
{
    ListIter<Surface> It=Model.GetSurfaces();
    while(++It){Surface* S=It.value();if(S){S->BuildCollisionCache();if(!S->GetCollisionCache().Nodes.IsEmpty())return true;}}
    return false;
}
bool MeshCollision::ClosestPoint(SimModel& Model, const FTransform& Pose, const FVector& Position,
    FVector& Hit, FVector& Normal)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(SSW_HullSurfaceClosestPoint);
    // Rotate out the hull pose, but keep distances in world units under nonuniform scale.
    const FQuat Rotation = Pose.GetRotation();
    const FVector Point = Rotation.UnrotateVector(Position - Pose.GetTranslation());
    double BestDistanceSquared = TNumericLimits<double>::Max();
    double SearchDistanceSquared = BestDistanceSquared;
    const double RoundoffMargin = (Position.GetAbsMax() + Pose.GetTranslation().GetAbsMax() + 1.0) * 1.e-14;
    const Surface* BestSurface = nullptr;
    int32 BestTriangle = INDEX_NONE;
    FVector BestPoint, BestNormal;
    VisitNearTriangles(Model, Pose.GetScale3D(), Point,
        [&](const Surface& MeshSurface, int32 Triangle, const FVector (&Vertices)[3])
        {
            const FVector A = Pose.TransformPosition(Vertices[0]);
            const FVector B = Pose.TransformPosition(Vertices[1]);
            const FVector C = Pose.TransformPosition(Vertices[2]);
            const FVector FaceNormal =
                FVector::CrossProduct(B - A, C - A).GetSafeNormal();
            if (FaceNormal.IsNearlyZero()) return;
            const FVector Contact = FMath::ClosestPointOnTriangleToPoint(Position, A, B, C);
            const double DistanceSquared = FVector::DistSquared(Position, Contact);
            // Keep source triangle order when two faces share the same closest point.
            if (DistanceSquared < BestDistanceSquared ||
                (DistanceSquared == BestDistanceSquared && BestSurface == &MeshSurface && Triangle < BestTriangle))
            {
                BestDistanceSquared = DistanceSquared;
                SearchDistanceSquared = FMath::Square(FMath::Sqrt(DistanceSquared) + RoundoffMargin);
                BestSurface = &MeshSurface;
                BestTriangle = Triangle;
                BestPoint = Contact;
                BestNormal = FaceNormal;
            }
        },
        [&] { return SearchDistanceSquared; });
    if (!BestSurface) return false;
    Hit = BestPoint;
    Normal = BestNormal;
    return true;
}

double MeshCollision::FindNozzleRadius(SimModel& Model, const FTransform& Pose, const FVector& Position,
    const FVector& Axis, double MaximumRadius)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(SSW_HullNozzleRadius);
    const FQuat Rotation = Pose.GetRotation();
    const FVector Point = Rotation.UnrotateVector(Position - Pose.GetTranslation());
    const FVector LocalAxis = Rotation.UnrotateVector(Axis);
    const FVector Scale = Pose.GetScale3D();
    const double MaxAxial = MaximumRadius * .35;
    const double MinRadial = MaximumRadius * .05;
    double Nearest = MaximumRadius;
    VisitNearTriangles(Model, Scale, Point,
        [&](const Surface&, int32, const FVector (&Vertices)[3])
        {
            const FVector A = Vertices[0] * Scale;
            const FVector B = Vertices[1] * Scale;
            const FVector C = Vertices[2] * Scale;
            const FVector Normal =
                FVector::CrossProduct(B - A, C - A).GetSafeNormal();
            if (Normal.IsNearlyZero() || FMath::Abs(FVector::DotProduct(Normal, LocalAxis)) > .80) return;
            for (const FVector& Vertex : {A, B, C})
            {
                const FVector Delta = Vertex - Point;
                const double Axial = FVector::DotProduct(Delta, LocalAxis);
                if (FMath::Abs(Axial) > MaxAxial) continue;
                const double Radial = (Delta - LocalAxis * Axial).Size();
                if (Radial > MinRadial && Radial < Nearest) Nearest = Radial;
            }
        },
        [&] { return FMath::Square(Nearest) + FMath::Square(MaxAxial); });
    return Nearest < MaximumRadius ? Nearest : 0.0;
}

bool MeshCollision::Ray(SimModel& Model,const FTransform& Pose,const FVector& Origin,const FVector& Direction,double Length,bool Translucent,FVector& Hit,Poly*& HitPoly)
{
    // Preserve the caller's world-space ray parameter under uniform/non-uniform
    // mesh scale. Dropping scale from D yields ghost hits at the wrong distance.
    const FVector O=Pose.InverseTransformPosition(Origin),D=Pose.InverseTransformVector(Direction);
    double Closest=Length;bool Found=false;HitPoly=nullptr;
    ListIter<Surface> It=Model.GetSurfaces();
    while(++It)
    {
        Surface* S=It.value();if(!S)continue;S->BuildCollisionCache();const auto& C=S->GetCollisionCache();
        if(C.Nodes.IsEmpty())continue;
        TArray<int32,TInlineAllocator<64>> Stack;Stack.Add(0);
        while(!Stack.IsEmpty())
        {
            const auto& Node=C.Nodes[Stack.Pop(EAllowShrinking::No)];
            if(!RayBox(Node.Bounds,O,D,Closest))continue;
            if(!Node.Count){Stack.Add(Node.Left);Stack.Add(Node.Right);continue;}
            for(int32 I=Node.First;I<Node.First+Node.Count;++I)
            {
                const int32 T=C.TriangleOrder[I];Poly* P=&S->GetPolys()[C.PolyIds[T]];
                if(!Translucent && P->material && !P->material->IsSolid())continue;
                double Distance=0;
                if(RayTriangle(O,D,C.LocalVerts[C.Indices[3*T]],C.LocalVerts[C.Indices[3*T+1]],C.LocalVerts[C.Indices[3*T+2]],Closest,Distance))
                {Closest=Distance;HitPoly=P;Found=true;}
            }
        }
    }
    if(Found)Hit=Origin+Direction*Closest;
    return Found;
}
bool MeshCollision::Overlap(SimModel& A,const FTransform& AP,SimModel& B,const FTransform& BP)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(SSW_MeshOverlap);
    const FQuat WorldToA = AP.GetRotation().Inverse();
    const FTransform AAligned(FQuat::Identity, FVector::ZeroVector, AP.GetScale3D());
    const FTransform BInAFrame(WorldToA * BP.GetRotation(),
        WorldToA.RotateVector(BP.GetTranslation() - AP.GetTranslation()), BP.GetScale3D());
    const FOverlapPose APose{AP, AP.ToMatrixWithScale(), AAligned.ToMatrixWithScale()};
    const FOverlapPose BPose{BP, BP.ToMatrixWithScale(), BInAFrame.ToMatrixWithScale()};
    struct FSurfaceRoot
    {
        const FSurfaceCollisionCache* Cache;
        FOverlapBounds Bounds;
    };
    // Each root's poses are identical against every surface on the other hull.
    // Work out those bounds once even when both meshes have dozens of surfaces.
    TArray<FSurfaceRoot, TInlineAllocator<16>> BRoots;
    for (ListIter<Surface> It = B.GetSurfaces(); ++It;)
    {
        Surface* SurfaceB = It.value();
        if (!SurfaceB) continue;
        SurfaceB->BuildCollisionCache();
        const auto& Cache = SurfaceB->GetCollisionCache();
        if (!Cache.Nodes.IsEmpty())
            BRoots.Add({&Cache, {Cache.Nodes[0].Bounds, BPose}});
    }

    for (ListIter<Surface> It = A.GetSurfaces(); ++It;)
    {
        Surface* SurfaceA = It.value();
        if (!SurfaceA) continue;
        SurfaceA->BuildCollisionCache();
        const auto& Cache = SurfaceA->GetCollisionCache();
        if (Cache.Nodes.IsEmpty()) continue;
        const FOverlapBounds ABounds(Cache.Nodes[0].Bounds, APose);
        for (const FSurfaceRoot& Root : BRoots)
            if (NodeOverlap(Cache, 0, APose, ABounds, *Root.Cache, 0, BPose, Root.Bounds))
                return true;
    }
    return false;
}
