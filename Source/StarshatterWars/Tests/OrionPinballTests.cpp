#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "PinballMachineActor.h"
#include "Engine/World.h"
#include "Camera/CameraTypes.h"
#include "Components/WidgetComponent.h"
#include "Engine/Texture2D.h"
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
    Machine->Nudge(FVector2D(105.,0.));
    TestTrue(TEXT("Plunger lane ignores nudges"), Machine->Velocity.IsNearlyZero());
    Machine->bInPlay = Machine->bEnteredField = true;
    Machine->Ball = FVector2D(191.5, 465.);
    Machine->bPaused = true;
    Machine->Step(1. / 240.);
    TestTrue(TEXT("Pause suspends physics"), Machine->Velocity.IsNearlyZero());
    Machine->bPaused = false;
    Machine->Nudge(FVector2D(105.,0.));
    TestTrue(TEXT("Left bump moves the ball"), Machine->Velocity.X > 0.);
    Machine->Nudge(FVector2D(-105.,0.));
    Machine->Nudge(FVector2D(0.,-135.));
    TestTrue(TEXT("Repeated bumps tilt the table"), Machine->bTilted);
    for (int32 Step = 0; Step < 480 && Machine->bInPlay; ++Step)
        Machine->Step(1. / 240.);
    TestEqual(TEXT("Center drain between lowered flippers"), Machine->Balls, 2);
    TestFalse(TEXT("Tilt clears on next ball"), Machine->bTilted);
    Machine->ActiveBoard = Machine->BoardTexture.LoadSynchronous();
    TestNotNull(TEXT("Quantum Drive playfield texture"), Machine->ActiveBoard.Get());
    const FTransform Cabinet(FRotator(0., 90., 0.), FVector(46724., -19267., 2825.));
    Machine->MountPlayfield(Cabinet);
    auto* Surface = Machine->TableScreen.Get();
    TestTrue(TEXT("Active cabinet owns the playfield"), Surface && Surface->GetSlateWidget().IsValid());
    if (Surface)
    {
        Machine->Screen = Surface->GetSlateWidget();
        TestTrue(TEXT("Surface faces up"), Surface->GetForwardVector().Z > .98);
        TestTrue(TEXT("Rear of board rises toward backglass"), Surface->GetUpVector().Z > .12);
        TestTrue(TEXT("Glass has no interaction collision"), Surface->GetCollisionEnabled() == ECollisionEnabled::NoCollision);
        FMinimalViewInfo View;
        Machine->CalcCamera(0.f, View);
        TestTrue(TEXT("Camera looks down the selected cabinet"), FVector::DotProduct(View.Rotation.Vector(),
            (Surface->GetComponentLocation()-View.Location).GetSafeNormal()) > .999);
        Machine->ToggleZoom();
        TestTrue(TEXT("Zoom stops surface updates"), Machine->bZoomed && !Surface->IsComponentTickEnabled());
        Machine->ToggleZoom();
        TestTrue(TEXT("Table resumes on return"), !Machine->bZoomed && Surface->IsVisible());
        Machine->Close();
        TestTrue(TEXT("Exit removes playfield and tick"), !Machine->TableScreen && !Machine->IsActorTickEnabled());
    }
    World->DestroyWorld(false);
    return true;
}
#endif
