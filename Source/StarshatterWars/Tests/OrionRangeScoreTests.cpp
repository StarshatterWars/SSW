#if WITH_DEV_AUTOMATION_TESTS

#include "../Actors/OrionRangeScore.h"
#include "../Actors/OrionRangeTarget.h"
#include "../Actors/OrionLaunchBayComponent.h"
#include "../Actors/OrionShipActor.h"
#include "ScopedTestWorldContext.h"
#include "Engine/Level.h"
#include "Engine/LevelStreamingDynamic.h"
#include "../AIAgent/TransactionAI.h"
#include "../System/StarshatterPlayerSubsystem.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/GameInstance.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/ScopeExit.h"
#include "UObject/StrongObjectPtr.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOrionRangeScoreTest, "Starshatter.Presentation.Orion.RangeScore",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOrionRangeScoreTest::RunTest(const FString& Parameters)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    if (!TestNotNull(TEXT("Test world"), World))
    {
        return false;
    }

    AOrionRangeScore* Lane = World->SpawnActor<AOrionRangeScore>();
    AOrionRangeTarget* Target = World->SpawnActor<AOrionRangeTarget>();
    AOrionRangeTarget* AdjacentTarget = World->SpawnActor<AOrionRangeTarget>();
    Lane->LaneTarget = Target;

    FHitResult Bullseye(Target, Target->FindComponentByClass<UStaticMeshComponent>(),
        Target->GetActorLocation(), FVector::ForwardVector);
    Bullseye.bBlockingHit = true;
    Lane->RecordShot(Bullseye);

    FHitResult OuterRing = Bullseye;
    OuterRing.ImpactPoint.Y += 25.0;
    Lane->RecordShot(OuterRing);

    FHitResult AdjacentImpact(AdjacentTarget, AdjacentTarget->FindComponentByClass<UStaticMeshComponent>(),
        AdjacentTarget->GetActorLocation(), FVector::ForwardVector);
    AdjacentImpact.bBlockingHit = true;
    Lane->RecordShot(AdjacentImpact);
    Lane->RecordShot(FHitResult());

    TestEqual(TEXT("All four resolved shots count"), Lane->Shots, 4);
    TestEqual(TEXT("Only hits on the assigned target count"), Lane->Hits, 2);
    TestEqual(TEXT("Bullseye and outer ring points"), Lane->Score, 12);
    TestEqual(TEXT("An incomplete round cannot redeem points"), Lane->GetRedeemableCredits(), 0);
    for (int32 Index = 0; Index < 7; ++Index)
    {
        Lane->RecordShot(Bullseye);
    }

    TestEqual(TEXT("Round stops at ten shots"), Lane->Shots, 10);
    TestEqual(TEXT("Only complete groups of ten points convert"), Lane->GetRedeemableCredits(), 7);
    TStrongObjectPtr<UGameInstance> Owner(NewObject<UGameInstance>());
    TStrongObjectPtr<UStarshatterPlayerSubsystem> Players(NewObject<UStarshatterPlayerSubsystem>(Owner.Get()));
    const FString SaveSlot = TEXT("Automation/Range/") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT("/PlayerSave");
    Players->SetSaveSlot(SaveSlot, 0);
    const FString IndexSlot = Players->GetPlayerIndexSlot();
    ON_SCOPE_EXIT
    {
        UGameplayStatics::DeleteGameInSlot(SaveSlot, 0);
        UGameplayStatics::DeleteGameInSlot(IndexSlot, 0);
    };
    Players->LoadPlayer();
    Players->ResetToDefaults();
    const int64 BalanceBefore = TransactionAI::Balance(Players->GetEconomy());
    TestTrue(TEXT("Completed round pays once"), Lane->RedeemRoundFor(*Players));
    TestFalse(TEXT("Second claim does not pay"), Lane->RedeemRoundFor(*Players));
    TestEqual(TEXT("Seven credits added"), TransactionAI::Balance(Players->GetEconomy()), BalanceBefore + 7);

    TStrongObjectPtr<UStarshatterPlayerSubsystem> Reloaded(NewObject<UStarshatterPlayerSubsystem>(Owner.Get()));
    Reloaded->SetSaveSlot(SaveSlot, 0);
    Reloaded->LoadPlayer();
    TestTrue(TEXT("Round wallet reloads from disk"), Reloaded->HadExistingSaveOnLoad());
    TestTrue(TEXT("Top score survives reload exactly once"),
        Reloaded->GetPlayerInfo().OrionGroposTopScores == TArray<int32>{72});
    TestEqual(TEXT("Credits persist"), TransactionAI::Balance(Reloaded->GetEconomy()), BalanceBefore + 7);
    TestFalse(TEXT("Claim still blocked after reload"), Lane->RedeemRoundFor(*Reloaded));
    TestEqual(TEXT("Reloaded wallet still has only one payout"), TransactionAI::Balance(Reloaded->GetEconomy()), BalanceBefore + 7);
    Lane->ResetScore();
    TestEqual(TEXT("Reset clears shots"), Lane->Shots, 0);
    TestEqual(TEXT("Reset clears hits"), Lane->Hits, 0);
    TestEqual(TEXT("Reset clears score"), Lane->Score, 0);

    World->DestroyWorld(false);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOrionLiveDeck07RangeTest, "Starshatter.Presentation.Orion.LiveDeck07Range",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOrionLiveDeck07RangeTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    if (!TestNotNull(TEXT("Test world"), World))
        return false;
    FScopedSSWTestWorldContext Context(World);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };

    const auto* Layout = LoadObject<UOrionLaunchBayLayout>(nullptr,
        TEXT("/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay.DA_OrionLaunchBay"));
    UClass* OrionClass = LoadClass<AOrionShipActor>(nullptr, TEXT("/Game/Models/Orion/BP_Orion.BP_Orion_C"));
    if (!TestNotNull(TEXT("Live carrier class"), OrionClass) || !TestNotNull(TEXT("Live layout"), Layout)
        || !TestEqual(TEXT("Two installed suites"), Layout->Deck07GroposMaps.Num(), 2))
        return false;

    AOrionShipActor* Orion = World->SpawnActor<AOrionShipActor>(OrionClass);
    if (!TestNotNull(TEXT("Live Orion"), Orion))
        return false;
    Orion->SetPresentationUnitsPerMeter(100.0);
    auto* Deck = Orion->FindComponentByClass<UOrionLaunchBayComponent>();
    if (!TestTrue(TEXT("Live Orion layout installed"), Deck && Deck->LoadLayout(*Orion->HullMesh)))
        return false;

    TArray<ULevelStreamingDynamic*> Streams;
    for (int32 Side = 0; Side < 2; ++Side)
    {
        const FVector Origin = Deck->GetComponentTransform().TransformPosition(
            FVector(-73750, Side == 0 ? -1500 : 1500, 3800));
        bool bStarted = false;
        ULevelStreamingDynamic* Stream = ULevelStreamingDynamic::LoadLevelInstanceBySoftObjectPtr(
            World, Layout->Deck07GroposMaps[Side], Origin, Deck->GetComponentRotation(), bStarted);
        if (!TestTrue(TEXT("Cookable room map streams"), bStarted && Stream))
            return false;
        Streams.Add(Stream);
    }
    World->FlushLevelStreaming(EFlushLevelStreamingType::Full);

    const FTransform DeckPose = Deck->GetComponentTransform();
    for (double Side : {-1.0, 1.0})
    {
        for (double X : {-72700.0, -71350.0})
        {
            FHitResult Obstacle;
            const bool bBlocked = World->SweepSingleByChannel(Obstacle,
                DeckPose.TransformPosition({X, Side*200, 3890}),
                DeckPose.TransformPosition({X, Side*400, 3890}), FQuat::Identity,
                ECC_Pawn, FCollisionShape::MakeCapsule(32.f, 85.f));
            TestFalse(FString::Printf(TEXT("Doorway %.0f side %.0f allows a pilot capsule; blocker %s"),
                X, Side, *GetNameSafe(Obstacle.GetActor())), bBlocked);
        }
    }

    for (double Side : {-1.0, 1.0})
    {
        const auto ProbeLowPassage = [&](double Z, float HalfHeight)
        {
            FHitResult Hit;
            return World->SweepSingleByChannel(Hit,
                DeckPose.TransformPosition({-71100.0, Side*1459.0, Z}),
                DeckPose.TransformPosition({-71100.0, Side*1779.0, Z}),
                FQuat::Identity, ECC_Pawn, FCollisionShape::MakeCapsule(32.f, HalfHeight));
        };
        TestTrue(TEXT("Low passage blocks a standing pilot"), ProbeLowPassage(3890.0, 85.f));
        TestFalse(TEXT("Low passage clears a crouched pilot"), ProbeLowPassage(3860.0, 55.f));
    }

    AOrionRangeScore* Lane = nullptr;
    FHitResult Impact;
    for (ULevelStreamingDynamic* Stream : Streams)
    {
        const ULevel* Room = Stream->GetLoadedLevel();
        if (!TestNotNull(TEXT("GROPOS room loaded"), Room))
            return false;

        int32 Lanes = 0;
        for (AActor* Actor : Room->Actors)
        {
            auto* Score = Cast<AOrionRangeScore>(Actor);
            if (Score && Score->LaneTarget)
            {
                ++Lanes;
                AOrionRangeTarget* TargetActor = Score->LaneTarget;
                auto* Plate = TargetActor->FindComponentByClass<UStaticMeshComponent>();
                if (!TestNotNull(TEXT("Live target mesh"), Plate))
                    return false;

                // The preview world streams the map without starting gameplay.
                // Initialize the rail at its authored deployed position before firing.
                TargetActor->DispatchBeginPlay();
                const FVector Target = Plate->Bounds.Origin;
                const FVector AlongLane = TargetActor->GetActorForwardVector();
                FHitResult LaneImpact;
                const bool bHit = World->LineTraceSingleByChannel(LaneImpact,
                    Target - AlongLane * 120.0, Target + AlongLane * 25.0,
                    ECC_Visibility, FCollisionQueryParams(SCENE_QUERY_STAT(OrionLiveRangeTest), true));
                if (!TestTrue(FString::Printf(TEXT("Deployed target %s can be hit; trace hit %s"),
                    *TargetActor->GetPathName(), *GetNameSafe(LaneImpact.GetComponent())),
                    bHit && TargetActor->GetHitPoints(LaneImpact) > 0))
                    return false;

                if (!Lane)
                {
                    Lane = Score;
                    Impact = LaneImpact;
                }
            }
        }
        TestEqual(TEXT("Two scoring lanes in the loaded room"), Lanes, 2);
    }
    if (!TestNotNull(TEXT("Live range lane"), Lane))
        return false;

    for (int32 Shot = 0; Shot < 10; ++Shot)
        Lane->RecordShot(Impact);
    TestEqual(TEXT("Ten live target hits recorded"), Lane->Hits, 10);

    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>());
    TStrongObjectPtr<UStarshatterPlayerSubsystem> Profile(NewObject<UStarshatterPlayerSubsystem>(Game.Get()));
    const FString Slot = TEXT("Automation/LiveDeck07/") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT("/PlayerSave");
    Profile->SetSaveSlot(Slot, 0);
    const FString IndexSlot = Profile->GetPlayerIndexSlot();
    ON_SCOPE_EXIT
    {
        UGameplayStatics::DeleteGameInSlot(Slot, 0);
        UGameplayStatics::DeleteGameInSlot(IndexSlot, 0);
    };
    Profile->LoadPlayer();
    Profile->ResetToDefaults();
    const int64 Initial = TransactionAI::Balance(Profile->GetEconomy());
    const int32 Award = Lane->GetRedeemableCredits();
    TestTrue(TEXT("Live round earns credits"), Award > 0);
    TestTrue(TEXT("First claim pays"), Lane->RedeemRoundFor(*Profile));
    TestFalse(TEXT("Second claim pays nothing"), Lane->RedeemRoundFor(*Profile));

    TStrongObjectPtr<UStarshatterPlayerSubsystem> Reloaded(NewObject<UStarshatterPlayerSubsystem>(Game.Get()));
    Reloaded->SetSaveSlot(Slot, 0);
    Reloaded->LoadPlayer();
    TestTrue(TEXT("Pilot was reloaded from disk"), Reloaded->HadExistingSaveOnLoad());
    TestFalse(TEXT("Claim stays blocked after reload"), Lane->RedeemRoundFor(*Reloaded));
    TestTrue(TEXT("The live round appears once on the persisted board"),
        Reloaded->GetPlayerInfo().OrionGroposTopScores == TArray<int32>{Lane->Score});
    TestEqual(TEXT("Only one award survives reload"), TransactionAI::Balance(Reloaded->GetEconomy()), Initial + Award);
    return true;
}
#endif
