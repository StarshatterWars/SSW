#pragma once

#include "CoreMinimal.h"
#include "WSBiomeRules.h"

// The game thread publishes the accepted districts once, before foliage starts.
// Workers can then skip unsuitable cells with a single spatial hash lookup.
struct FWSSettlementMask
{
    TAtomic<bool> Ready{false};
    TSet<FIntVector> Occupied;
    static FIntVector Key(const FVector& P)
    {
        return FIntVector(FMath::FloorToInt(P.X/512.),FMath::FloorToInt(P.Y/512.),FMath::FloorToInt(P.Z/512.));
    }
    void Cover(const FVector& P,double Radius)
    {
        check(!Ready.Load());
        const auto A=Key(P-FVector(Radius)), B=Key(P+FVector(Radius));
        for (int32 X=A.X;X<=B.X;++X)
        for (int32 Y=A.Y;Y<=B.Y;++Y)
        for (int32 Z=A.Z;Z<=B.Z;++Z)
        {
            const FIntVector Cell(X,Y,Z);
            const FVector Corner=FVector(Cell)*512.;
            if (FBox(Corner,Corner+FVector(512.)).ComputeSquaredDistanceToPoint(P)<=Radius*Radius)
                Occupied.Add(Cell);
        }
    }
};

// Immutable after publication. Both terrain and foliage workers use this transfer
// function without game objects, per-vertex catalog queries or asset reads.
struct FWSClimateTable
{
    static constexpr int32 N = 9;
    FVector2f Values[N*N*N];
    bool bVegetated = false;

    // Body-fixed positions on the reference sphere. Checked before terrain
    // sampling, so a base exclusion survives world rebases and globe rotation.
    FWSBiomeRules Rules;
    TArray<FVector> ProtectedSites;
    // A port whose legacy coordinates fall in deep ocean can author an island
    // on the mission sea datum. Keep terrain and height-only queries identical.
    FVector PortCentre=FVector::ZeroVector;
    double PortHeight(const FVector& Surface,double Original,double Datum) const
    {
        if (PortCentre.IsZero()) return Original;
        const double D2=FVector::DistSquared(Surface,PortCentre);
        if (D2>=FMath::Square(57000.)) return Original;
        const double Edge=23500.+9000.*Rules.Field(Surface,9000.,431);
        const double Blend=1.-FMath::SmoothStep(Edge,Edge+25000.,FMath::Sqrt(D2));
        const double Shelf=Datum+26.+14.*Rules.Field(Surface,6200.,211);
        // Grade both ridges and depressions. A minimum height alone leaves the live
        // planetary relief protruding through the port and its satellite lots.
        return FMath::Lerp(Original,Shelf,Blend);
    }
    TSharedPtr<FWSSettlementMask,ESPMode::ThreadSafe> Districts;
    bool IsProtected(const FVector& Surface) const
    {
        for (const FVector& Site: ProtectedSites)
            if (FVector::DistSquared(Surface,Site)<=1500.*1500.) return true;
        return Districts && Districts->Ready.Load() && Districts->Occupied.Contains(FWSSettlementMask::Key(Surface));
    }

    FVector2f Sample(float Warmth, float Moisture, float Highland) const
    {
        const FVector3f P = FVector3f(FMath::Clamp(Warmth,0.f,1.f),
            FMath::Clamp(Moisture,0.f,1.f), FMath::Clamp(Highland,0.f,1.f)) * float(N-1);
        const int32 X = FMath::Min(int32(P.X),N-2);
        const int32 Y = FMath::Min(int32(P.Y),N-2);
        const int32 Z = FMath::Min(int32(P.Z),N-2);
        const auto Slice = [&](int32 Layer)
        {
            const auto* Row = Values + X + N*(Y + N*Layer);
            return FMath::Lerp(FMath::Lerp(Row[0],Row[1],P.X-X),
                FMath::Lerp(Row[N],Row[N+1],P.X-X),P.Y-Y);
        };
        return FMath::Lerp(Slice(Z),Slice(Z+1),P.Z-Z);
    }
};
