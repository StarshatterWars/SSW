#pragma once
#include "CoreMinimal.h"
#include "Async/ParallelFor.h"

// Immutable values only: workers never access ships, shots, actors or inventories.
namespace SSWBoltCollision
{
struct FHull { FVector Position=FVector::ZeroVector; double Radius=0; };

// The sparse grid supplies hull indices in the same order as the native ship list.
// Oversized or invalid hulls stay in a conservative overflow list.
class FSpatialGrid
{
public:
    void Build(TConstArrayView<FHull> Hulls)
    {
        Cells.Reset();
        Overflow.Reset();
        for (int32 Index = 0; Index < Hulls.Num(); ++Index)
        {
            const FHull& Hull = Hulls[Index];
            const FVector Reach(FMath::Abs(Hull.Radius) * 2.0 + 1.0);
            FIntVector Min, Max;
            if (!GetRange(Hull.Position - Reach, Hull.Position + Reach, 64, Min, Max))
            {
                Overflow.Add(Index);
                continue;
            }
            Visit(Min, Max, [this, Index](const FIntVector& Cell) { Cells.FindOrAdd(Cell).Add(Index); });
        }
    }

    bool Query(const FVector& Start, const FVector& End, TArray<int32>& Candidates) const
    {
        Candidates.Reset();
        if (Start.ContainsNaN() || End.ContainsNaN()) return false;
        FIntVector Min, Max;
        if (!GetRange(Start.ComponentMin(End), Start.ComponentMax(End), 128, Min, Max)) return false;

        Candidates.Append(Overflow);
        Visit(Min, Max, [this, &Candidates](const FIntVector& Cell)
        {
            if (const auto* Hulls = Cells.Find(Cell)) Candidates.Append(Hulls->GetData(), Hulls->Num());
        });
        Candidates.Sort();
        int32 UniqueCount = 0;
        for (const int32 Index : Candidates)
            if (UniqueCount == 0 || Candidates[UniqueCount - 1] != Index)
                Candidates[UniqueCount++] = Index;
        Candidates.SetNum(UniqueCount, EAllowShrinking::No);
        return true;
    }

private:
    static bool GetRange(const FVector& Lower, const FVector& Upper, int64 MaxCells, FIntVector& Min, FIntVector& Max)
    {
        constexpr double CellSize = 4096.0;
        constexpr double CoordinateLimit = CellSize * 1000000000.0;
        if (Lower.ContainsNaN() || Upper.ContainsNaN() || Lower.GetAbsMax() > CoordinateLimit ||
            Upper.GetAbsMax() > CoordinateLimit) return false;

        const auto CellOf = [](const FVector& Position)
        {
            return FIntVector(FMath::FloorToInt(Position.X / CellSize), FMath::FloorToInt(Position.Y / CellSize),
                FMath::FloorToInt(Position.Z / CellSize));
        };
        Min = CellOf(Lower);
        Max = CellOf(Upper);
        const FIntVector Extent = Max - Min + FIntVector(1);
        return Extent.X <= MaxCells && Extent.Y <= MaxCells && Extent.Z <= MaxCells &&
            int64(Extent.X) * Extent.Y * Extent.Z <= MaxCells;
    }

    template <typename FVisit>
    static void Visit(const FIntVector& Min, const FIntVector& Max, FVisit&& Callback)
    {
        for (int32 X = Min.X; X <= Max.X; ++X)
            for (int32 Y = Min.Y; Y <= Max.Y; ++Y)
                for (int32 Z = Min.Z; Z <= Max.Z; ++Z)
                    Callback(FIntVector(X, Y, Z));
    }

    TMap<FIntVector, TArray<int32, TInlineAllocator<8>>> Cells;
    TArray<int32> Overflow;
};

inline void FindCandidates(TConstArrayView<FHull> Hulls,const FVector& Start,const FVector& End,
    TArray<uint8>& Results,bool AllowParallel=true)
{
    Results.SetNumUninitialized(Hulls.Num());
    const auto Evaluate=[&](int32 Index)
    {
        const auto& Hull=Hulls[Index];
        const FVector Nearest=FMath::ClosestPointOnSegment(Hull.Position,Start,End);
        // Match Ship::HitBy's rejection exactly, including non-finite inputs.
        Results[Index]=!(FVector::DistSquared(Nearest,Hull.Position)>FMath::Square(Hull.Radius*2.0));
    };
    // Small scenes remain serial; at most four chunks avoid flooding worker threads.
    if(AllowParallel && Hulls.Num()>=256)
        ParallelFor(4,[&](int32 Chunk)
        {
            const int32 Begin=static_cast<int32>(static_cast<int64>(Hulls.Num())*Chunk/4);
            const int32 Finish=static_cast<int32>(static_cast<int64>(Hulls.Num())*(Chunk+1)/4);
            for(int32 Index=Begin;Index<Finish;++Index) Evaluate(Index);
        });
    else for(int32 Index=0;Index<Hulls.Num();++Index) Evaluate(Index);
}
}
