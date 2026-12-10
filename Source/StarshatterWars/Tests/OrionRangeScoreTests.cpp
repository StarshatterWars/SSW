#if WITH_DEV_AUTOMATION_TESTS

#include "../Actors/OrionRangeScore.h"
#include "../Actors/OrionRangeTarget.h"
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

#endif
