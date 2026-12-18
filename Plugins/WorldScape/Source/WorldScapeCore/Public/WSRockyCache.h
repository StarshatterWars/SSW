#pragma once
#include "CoreMinimal.h"
#include "NoiseData.h"

// One cache per near terrain LOD. Its mesh worker is the sole writer.
// Only the pre-volume RockyWorlds result is reusable. Live masks, grade,
// coastline and local climate are still evaluated on every query.
struct FWSRockyCache
{
    struct FEntry
    {
        FVector Point=FVector::ZeroVector;
        FNoiseData Noise;
    };
    TArray<FEntry> Slots;
    TArray<double> Parameters;
    int32 Hits=0, Samples=0;

    void Begin(TArray<double>&& Inputs,int32 VertexCount)
    {
        const int32 Size=FMath::RoundUpToPowerOfTwo(FMath::Clamp(VertexCount*2,256,32768));
        if (Slots.Num()!=Size || Parameters!=Inputs)
        {
            Parameters=MoveTemp(Inputs);
            Slots.Reset(Size);
            Slots.SetNum(Size);
        }
        Hits=Samples=0;
    }

    template<typename F>
    FORCEINLINE FNoiseData Sample(const FVector& Point,F&& Compute)
    {
        if (Point.IsZero() || Slots.IsEmpty()) return Compute();
        ++Samples;
        // Two ways per bucket. A hash collision only evicts a sample.
        const uint32 I=GetTypeHash(Point)&uint32(Slots.Num()-2);
        FEntry& A=Slots[I];
        FEntry& B=Slots[I+1];
        if (Point==A.Point) { ++Hits; return A.Noise; }
        if (Point==B.Point) { ++Hits; return B.Noise; }
        B=A;
        A.Point=Point;
        A.Noise=Compute();
        return A.Noise;
    }
};

#if WITH_DEV_AUTOMATION_TESTS
WORLDSCAPECORE_API bool WSCompareTerrainReuse(class AWorldScapeRoot& Root,FString& Result);
#endif
