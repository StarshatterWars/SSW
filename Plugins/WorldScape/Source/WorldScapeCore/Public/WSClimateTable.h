#pragma once

#include "CoreMinimal.h"

// Immutable after publication. Both terrain and foliage workers use this transfer
// function without game objects, per-vertex catalog queries or asset reads.
struct FWSClimateTable
{
    static constexpr int32 N = 9;
    FVector2f Values[N*N*N];
    bool bVegetated = false;

    // Body-fixed positions on the reference sphere. Checked before terrain
    // sampling, so a base exclusion survives world rebases and globe rotation.
    TArray<FVector> ProtectedSites;
    bool IsProtected(const FVector& Surface) const
    {
        for (const FVector& Site: ProtectedSites)
            if (FVector::DistSquared(Surface,Site)<=1500.*1500.) return true;
        return false;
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
