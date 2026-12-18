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
        // Eight neighbours share a bucket. Promote recently reused coordinates
        // so an incoming row does not evict the rest of the moving patch.
        constexpr uint32 Ways=8;
        const uint32 I=GetTypeHash(Point)&uint32(Slots.Num()-Ways);
        FEntry* Bucket=Slots.GetData()+I;
        uint32 Index=0;
        while (Index<Ways && Bucket[Index].Point!=Point) ++Index;
        if (Index==0) { ++Hits; return Bucket[0].Noise; }
        FNoiseData Value;
        if (Index<Ways) { ++Hits; Value=Bucket[Index].Noise; }
        else { Value=Compute(); Index=Ways-1; }
        for (;Index>0;--Index) Bucket[Index]=Bucket[Index-1];
        Bucket[0].Point=Point;
        Bucket[0].Noise=Value;
        return Value;
    }
};

#if WITH_DEV_AUTOMATION_TESTS
WORLDSCAPECORE_API bool WSCompareTerrainReuse(class AWorldScapeRoot& Root,FString& Result);
#endif
