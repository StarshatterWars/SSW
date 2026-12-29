#pragma once

#include "CoreMinimal.h"

struct FSSWBeltRock
{
    FVector Offset;
    double Mass;
};

const TArray<FSSWBeltRock>* FindBakedAsteroids(const FString& Region);

template <typename Visitor>
void VisitAsteroidField(const TCHAR* RegionName, int32 Count, Visitor&& Visit)
{
    const auto* Rocks = FindBakedAsteroids(RegionName);
    if (!Rocks || Rocks->Num() != Count)
    {
        UE_LOG(LogTemp, Error, TEXT("Missing or stale asteroid catalog for %s (%d)"), RegionName, Count);
        return;
    }
    for (int32 Index = 0; Index < Count; ++Index)
    {
        const auto& Rock = (*Rocks)[Index];
        Visit(Rock.Offset, Index, Rock.Mass);
    }
}
