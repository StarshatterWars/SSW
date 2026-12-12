#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "PinballMachineActor.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOrionPinballTest, "Starshatter.Orion.Pinball",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOrionPinballTest::RunTest(const FString& Parameters)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    auto* Machine = World->SpawnActor<APinballMachineActor>();
    TestFalse(TEXT("Unused cabinet has no tick"), Machine->IsActorTickEnabled());
    for (double Charge : {0., 0.5, 1.})
    {
        Machine->StartGame();
        Machine->Charge = Charge;
        Machine->Launch();
        for (int32 Step = 0; Step < 720 && !Machine->bEnteredField; ++Step)
            Machine->Step(1. / 240.);
        TestTrue(FString::Printf(TEXT("Plunger charge %.1f can reach the playfield"), Charge), Machine->bEnteredField);
    }

    Machine->StartGame();
    for (int32 Index = 0; Index < 3; ++Index)
        Machine->HitTarget(Index);
    TestEqual(TEXT("Three beacons register 1500 points"), Machine->Score, 1500);
    Machine->bInPlay = Machine->bEnteredField = true;
    Machine->Ball = FVector2D(286, 80);
    Machine->Step(1. / 240.);
    TestEqual(TEXT("Launch gate completes a sortie"), Machine->Sorties, 1);
    TestEqual(TEXT("Launch gate applies its score once"), Machine->Score, 4500);
    Machine->Step(1. / 240.);
    TestEqual(TEXT("Launch gate goes dark after scoring"), Machine->Score, 4500);
    Machine->Ball = FVector2D(190, 642);
    Machine->Step(1. / 240.);
    TestEqual(TEXT("Drain consumes a ball"), Machine->Balls, 2);
    TestFalse(TEXT("Drain holds the next ball at the plunger"), Machine->bInPlay);

    Machine->StartGame();
    TestEqual(TEXT("Replay restores three balls"), Machine->Balls, 3);
    TestEqual(TEXT("Replay retains the session best"), Machine->BestScore, 4500);
    World->DestroyWorld(false);
    return true;
}
#endif
