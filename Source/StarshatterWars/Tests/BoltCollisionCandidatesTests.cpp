#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "BoltCollisionCandidates.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBoltCandidatesTest,"Starshatter.Weapons.ParallelBoltCandidates",
    EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::EngineFilter)
bool FBoltCandidatesTest::RunTest(const FString&)
{
    TArray<SSWBoltCollision::FHull> Hulls;
    for(int32 Index=0;Index<1031;++Index)
        Hulls.Add({FVector(Index*17-5000,(Index%19)*11,Index%7),double(Index%31)});
    Hulls[0]={FVector(50,2,0),1};
    Hulls[1]={FVector(50,2.001,0),1};
    for(const FVector End:{FVector(100,0,0),FVector::ZeroVector,FVector(-2000,140,5)})
    {
        TArray<uint8> Serial,Parallel;
        SSWBoltCollision::FindCandidates(Hulls,FVector::ZeroVector,End,Serial,false);
        SSWBoltCollision::FindCandidates(Hulls,FVector::ZeroVector,End,Parallel,true);
        TestTrue(TEXT("Parallel output preserves every candidate and ordering"),Serial==Parallel);
        for(int32 Index=0;Index<Hulls.Num();++Index)
        {
            const auto& Hull=Hulls[Index];
            const bool Expected=!(FVector::DistSquared(FMath::ClosestPointOnSegment(Hull.Position,FVector::ZeroVector,End),Hull.Position)>FMath::Square(Hull.Radius*2.0));
            if(!TestEqual(TEXT("Matches native rejection"),bool(Parallel[Index]),Expected)) break;
        }
    }
    TArray<SSWBoltCollision::FHull> GridHulls = {
        {FVector(4098, 2, 0), 1},
        {FVector(-4100, 0, 0), 1},
        {FVector(50000, 50000, 50000), 30000},
        {FVector(9e12, 0, 0), 1},
        {FVector(4096, 0, 0), 5000},
    };
    FRandomStream Random(821947);
    for (int32 Index = 0; Index < 800; ++Index)
    {
        GridHulls.Add({FVector(Random.FRandRange(-50000, 50000), Random.FRandRange(-50000, 50000),
            Random.FRandRange(-50000, 50000)), Random.FRandRange(0.0f, 4000.0f)});
    }

    SSWBoltCollision::FSpatialGrid Grid;
    Grid.Build(GridHulls);
    TArray<int32> Candidates;
    TestTrue(TEXT("Swept bolt crosses a positive cell boundary"), Grid.Query(FVector(4095, 0, 0), FVector(4098, 0, 0), Candidates));
    TestTrue(TEXT("Hull touching the bolt at twice its radius is included"), Candidates.Contains(0));
    TestTrue(TEXT("Large and unbounded hulls are included"), Candidates.Contains(2) && Candidates.Contains(3));
    TestFalse(TEXT("Distant small hull is excluded"), Candidates.Contains(1));
    TestTrue(TEXT("Negative cells use floor rather than truncation"), Grid.Query(FVector(-4097, 0, 0), FVector(-4098, 0, 0), Candidates) && Candidates.Contains(1));
    TestFalse(TEXT("Long sweeps ask the caller for the native fallback"), Grid.Query(FVector::ZeroVector, FVector(1e8, 0, 0), Candidates));

    for (int32 Sweep = 0; Sweep < 300; ++Sweep)
    {
        const FVector Start = GridHulls[5 + Sweep].Position;
        const FVector End = Start + FVector(Random.FRandRange(-12000, 12000), Random.FRandRange(-12000, 12000),
            Random.FRandRange(-12000, 12000));
        if (!TestTrue(TEXT("Bounded sweep uses the grid"), Grid.Query(Start, End, Candidates)))
            return false;

        for (int32 Index = 1; Index < Candidates.Num(); ++Index)
            if (!TestTrue(TEXT("Grid candidates are unique and in native ship order"), Candidates[Index - 1] < Candidates[Index]))
                return false;

        TArray<uint8> Serial;
        SSWBoltCollision::FindCandidates(GridHulls, Start, End, Serial, false);
        for (int32 Index = 0; Index < Serial.Num(); ++Index)
            if (Serial[Index] && !TestTrue(TEXT("Grid retains every hull that passes the native distance check"), Candidates.Contains(Index)))
                return false;
    }
    return true;
}
#endif
