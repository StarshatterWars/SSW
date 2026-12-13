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

    TestEqual(TEXT("Three beacon bonus doubled by gate"),Machine->Score,5100);
    Machine->Step(1./240.);
    TestEqual(TEXT("No repeated drain"),Machine->Balls,2);
    Machine->StartGame();
    TestEqual(TEXT("Replay restores three balls"), Machine->Balls, 3);
    TestEqual(TEXT("Replay retains the session best"), Machine->BestScore, 5100);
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
    Machine->StartGame();
    Machine->bInPlay=Machine->bEnteredField=true;
    Machine->SaveSeconds=4.;
    Machine->SkillSeconds=1.;
    Machine->HitTarget(1);
    TestEqual(TEXT("Skill shot"),Machine->Score,3000);
    Machine->Drain();
    TestEqual(TEXT("Ball saved once"),Machine->Balls,3);
    Machine->bInPlay=Machine->bEnteredField=true;
    Machine->Drain();
    TestEqual(TEXT("Saved relaunch drains normally"),Machine->Balls,2);
    TestEqual(TEXT("Bonus carried across save"),Machine->Score,3600);
    Machine->StartGame();
    Machine->bInPlay=Machine->bEnteredField=true;
    for(int32 Run=0;Run<4;++Run)
    {
        for(int32 I=0;I<3;++I) Machine->HitTarget(I);
        Machine->Ball=FVector2D(286,80);
        Machine->Step(1./240.);
    }
    TestEqual(TEXT("One extra ball after three sorties"),Machine->Balls,4);
    Machine->SaveSeconds=3.;
    for(int32 I=0;I<3;++I) Machine->Nudge(FVector2D(10.,0.));
    const int32 TiltScore=Machine->Score;
    Machine->Drain();
    TestEqual(TEXT("Tilt forfeits bonus"),Machine->Score,TiltScore);
    TestEqual(TEXT("Tilt cancels save"),Machine->Balls,3);
    TestEqual(TEXT("Drain resets clean run"),Machine->CleanSorties,0);
    Machine->StartGame();
    Machine->bInPlay=Machine->bEnteredField=true;
    Machine->CleanSorties=5;
    for(int32 I=0;I<3;++I) Machine->HitTarget(I);
    Machine->Ball=FVector2D(191.,400.);
    Machine->Step(1./240.);
    TestTrue(TEXT("Final gate is timed"),Machine->AceSeconds>3.9);
    Machine->AceSeconds=.001;
    Machine->Step(1./240.);
    TestTrue(TEXT("Expired gate loses run"),!Machine->bAce && Machine->CleanSorties==0 && !Machine->bTargetHit[0]);
    TestEqual(TEXT("Timed-out attempt retains beacon points"),Machine->Score,1500);
    const int32 BeforeAce=Machine->Score;
    for(int32 Run=0;Run<6;++Run)
    {
        for(int32 I=0;I<3;++I) Machine->HitTarget(I);
        Machine->Ball=FVector2D(286,80);
        Machine->Step(1./240.);
        TestEqual(TEXT("Ace only on final gate"),Machine->bAce,Run==5);
    }
    TestEqual(TEXT("Ace scoring with six launches"),Machine->Score-BeforeAce,138250);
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
