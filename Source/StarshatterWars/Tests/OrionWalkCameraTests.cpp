#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "../StarshatterWarsCharacter.h"
#include "Animation/AnimSequence.h"
#include "Camera/CameraTypes.h"
#include "PersonnelSlidingDoor.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "../OrionCharacterMovement.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "ScopedTestWorldContext.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOrionWalkCameraCollisionTest, "Starshatter.Presentation.Orion.WalkCamera",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOrionWalkCameraCollisionTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    FScopedSSWTestWorldContext Context(World);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };

    auto* Pilot = World->SpawnActor<AStarshatterWarsCharacter>();
    if (!TestNotNull(TEXT("Orion pawn"), Pilot))
        return false;
    Pilot->ConfigureOrionWalkCamera();

    auto* Wall = World->SpawnActor<AActor>();
    UBoxComponent* Blocker = NewObject<UBoxComponent>(Wall);
    Wall->SetRootComponent(Blocker);
    Blocker->SetBoxExtent(FVector(10, 200, 160));
    Blocker->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    Blocker->SetCollisionResponseToAllChannels(ECR_Ignore);
    Blocker->SetCollisionResponseToChannel(ECC_GameTraceChannel1, ECR_Block);
    Blocker->SetWorldLocation(FVector(-130, 0, 60));
    Blocker->RegisterComponent();

    FMinimalViewInfo Tight;
    static_cast<AActor*>(Pilot)->CalcCamera(1.f / 60.f, Tight);
    TestTrue(TEXT("Hard wall immediately retracts the camera without penetration"),
        Tight.Location.X > -110.0 && Tight.Location.X < -60.0);
    TestTrue(TEXT("Collision preserves controller-relative viewing direction"),
        Tight.Rotation.Equals(FRotator::ZeroRotator, .1));

    Blocker->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    FMinimalViewInfo Releasing;
    static_cast<AActor*>(Pilot)->CalcCamera(1.f / 60.f, Releasing);
    TestTrue(TEXT("Camera zooms back gradually when the wall clears"),
        Releasing.Location.X < Tight.Location.X && Releasing.Location.X > -200.0);

    FMinimalViewInfo Free;
    static_cast<AActor*>(Pilot)->CalcCamera(.2f, Free);
    TestTrue(TEXT("Camera reaches its normal distance"), FMath::IsNearlyEqual(Free.Location.X, -265.0, 1.0));
    auto* Door = World->SpawnActor<APersonnelSlidingDoor>(
        FVector(-130, 0, 70), FRotator(0, 90, 0));
    if (!TestNotNull(TEXT("Personnel door"), Door))
        return false;
    static_cast<AActor*>(Pilot)->CalcCamera(1.f / 60.f, Tight);
    TestTrue(TEXT("The moving leaf blocks the camera channel"),
        Tight.Location.X > -110.0 && Tight.Location.X < -60.0);
    TestTrue(TEXT("Near plane fits inside the collision probe"),
        FMath::IsNearlyEqual(Tight.PerspectiveNearClipPlane, 4.f));
    Pilot->SetOrionFirstPerson(true);
    FMinimalViewInfo FirstPerson;
    static_cast<AActor*>(Pilot)->CalcCamera(1.f / 60.f, FirstPerson);
    TestTrue(TEXT("First-person view starts inside the collision capsule"),
        FVector::Dist(FirstPerson.Location, Pilot->GetActorLocation()) < Pilot->GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
    TestTrue(TEXT("First-person interaction ray uses the eye point"),
        FirstPerson.Location.Equals(Pilot->GetPawnViewLocation(), .1));
    TestTrue(TEXT("First person retains the viewing direction"),
        FirstPerson.Rotation.Equals(FRotator::ZeroRotator, .1));

    auto* Movement = Cast<UOrionCharacterMovement>(Pilot->GetCharacterMovement());
    if (TestNotNull(TEXT("Player uses native Hyper gait adapter"), Movement))
    {
        Movement->SetMovementMode(MOVE_Walking);
        TestEqual(TEXT("Hyper run gait"), Movement->GetMaxSpeed(), 500.f);
        Movement->SetPrecisionWalk(true);
        TestEqual(TEXT("Hyper precision walk gait"), Movement->GetMaxSpeed(), 200.f);
        Movement->SetSprintInput(true);
        TestEqual(TEXT("Hyper sprint gait"), Movement->GetMaxSpeed(), 700.f);
        Movement->SetMovementMode(MOVE_None);
        TestEqual(TEXT("Scripted poses still prevent acceleration by input"), Movement->GetMaxSpeed(), 0.f);
        Movement->SetSprintInput(false);
    }
    Pilot->SetOrionFirstPerson(false);
    static_cast<AActor*>(Pilot)->CalcCamera(1.f / 60.f, Tight);
    TestTrue(TEXT("Returning to third person still respects the door"), Tight.Location.X > -110.0 && Tight.Location.X < -60.0);
    auto* Controller = World->SpawnActor<APlayerController>();
    if (TestNotNull(TEXT("Pilot controller for reload"), Controller))
    {
        Controller->Possess(Pilot);
        Blocker->SetWorldLocation(Pilot->GetPawnViewLocation() + FVector(50, 0, 0));
        Blocker->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        Pilot->RestoreOrionStandingView(FRotator::ZeroRotator);
        TestTrue(TEXT("Reload turns the view away from a close bulkhead"),
            FMath::Abs(FRotator::NormalizeAxis(Controller->GetControlRotation().Yaw)) >= 90.);
        Blocker->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Pilot->RestoreOrionStandingView(FRotator(-12., 15., 0.));
        TestTrue(TEXT("An unobstructed saved view keeps its facing"),
            Controller->GetControlRotation().Equals(FRotator(-12., 15., 0.), .1));
        Controller->UnPossess();
    }
    UClass* PilotClass = LoadClass<AStarshatterWarsCharacter>(nullptr,
        TEXT("/Game/ThirdPerson/Blueprints/BP_ThirdPersonCharacter.BP_ThirdPersonCharacter_C"));
    if (TestNotNull(TEXT("Orion mode character Blueprint loads"), PilotClass))
    {
        auto* OrionPilot = World->SpawnActor<AStarshatterWarsCharacter>(PilotClass, FVector(900,0,0), FRotator::ZeroRotator);
        if (TestNotNull(TEXT("Orion mode character spawns"), OrionPilot))
        {
            OrionPilot->DispatchBeginPlay();
            OrionPilot->ConfigureOrionWalkCamera();
            TestTrue(TEXT("Orion mode character uses the existing retargeted MetaHuman body"),
                OrionPilot->RestoreOrionPilotOutfit() && OrionPilot->HasOrionPilotBody());
            auto* OrionMovement = Cast<UOrionCharacterMovement>(OrionPilot->GetCharacterMovement());
            TestNotNull(TEXT("Orion mode Blueprint uses native Hyper gaits"), OrionMovement);
            OrionPilot->SetOrionFirstPerson(true);
            static_cast<AActor*>(OrionPilot)->CalcCamera(1.f / 60.f, FirstPerson);
            TestTrue(TEXT("Orion mode MetaHuman uses the stable first-person eye point"),
                FirstPerson.Location.Equals(OrionPilot->GetPawnViewLocation(), .1));
            OrionPilot->SetOrionFirstPerson(false);
            static_cast<AActor*>(OrionPilot)->CalcCamera(1.f / 60.f, Free);
            TestTrue(TEXT("Orion mode MetaHuman third-person camera returns behind the pilot"),
                Free.Location.X < OrionPilot->GetActorLocation().X - 200.);
            TestTrue(TEXT("Switching camera does not replace the MetaHuman body"), OrionPilot->HasOrionPilotBody());
            TestTrue(TEXT("MetaHuman can draw the Orion carry item"), OrionPilot->SetOrionCarryItemHolstered(false));
            TestTrue(TEXT("MetaHuman can stow the carry item"), OrionPilot->SetOrionCarryItemHolstered(true));

            if (OrionMovement)
            {
                auto* Floor = World->SpawnActor<AActor>();
                auto* Deck = NewObject<UBoxComponent>(Floor);
                Floor->SetRootComponent(Deck);
                Deck->SetBoxExtent(FVector(450, 450, 20));
                Deck->SetCollisionProfileName(TEXT("BlockAll"));
                Deck->RegisterComponent();
                Deck->SetWorldLocation(OrionPilot->GetActorLocation()
                    - FVector(0,0,OrionPilot->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() + 21.0));
                OrionMovement->SetUpdatedComponent(OrionPilot->GetCapsuleComponent());
                OrionMovement->bRunPhysicsWithNoController = true;
                const auto Walk = [OrionPilot, OrionMovement](FVector Direction)
                {
                    const FVector Start = OrionPilot->GetActorLocation();
                    OrionMovement->StopMovementImmediately();
                    OrionMovement->SetMovementMode(MOVE_Walking);
                    for (int32 Frame = 0; Frame < 24; ++Frame)
                    {
                        OrionPilot->AddMovementInput(Direction, 1.f, true);
                        OrionMovement->TickComponent(1.f / 60.f, LEVELTICK_All, &OrionMovement->PrimaryComponentTick);
                    }
                    return FVector::DotProduct(OrionPilot->GetActorLocation() - Start, Direction);
                };
                OrionPilot->SetOrionFirstPerson(true);
                TestTrue(TEXT("First-person movement advances on the deck"), Walk(FVector::ForwardVector) > 20.);
                OrionPilot->SetOrionFirstPerson(false);
                TestTrue(TEXT("Third-person movement strafes on the deck"), Walk(FVector::RightVector) > 20.);
                TestTrue(TEXT("Native jump still launches the MetaHuman pawn"), OrionMovement->DoJump(false, 1.f / 60.f));
                TestTrue(TEXT("Jump enters falling mode with upward velocity"), OrionMovement->IsFalling() && OrionMovement->Velocity.Z > 0.);

                auto* Sit = LoadObject<UAnimSequence>(nullptr,
                    TEXT("/Game/ThirdPerson/Animations/Orion/Pilots/MM_Orion_SittingTalking.MM_Orion_SittingTalking"));
                if (TestNotNull(TEXT("Orion seated animation"), Sit))
                {
                    OrionMovement->StopMovementImmediately();
                    OrionMovement->SetMovementMode(MOVE_Walking);
                    OrionPilot->SetOrionFirstPerson(true);
                    const FTransform SeatAnchor = OrionPilot->GetMesh()->GetComponentTransform();
                    TestTrue(TEXT("The Orion mode MetaHuman can take a seat from first person"),
                        OrionPilot->BeginPoseAction(TEXT("Sit"), Sit, SeatAnchor, true));
                    TestTrue(TEXT("Seating suspends character motion"), OrionMovement->MovementMode == MOVE_None);
                    OrionPilot->EndPoseAction();
                    TestTrue(TEXT("Standing restores walking"), OrionMovement->IsMovingOnGround());
                    static_cast<AActor*>(OrionPilot)->CalcCamera(1.f / 60.f, FirstPerson);
                    TestTrue(TEXT("Standing restores the first-person eye point"),
                        FirstPerson.Location.Equals(OrionPilot->GetPawnViewLocation(), .1));
                    TestTrue(TEXT("The MetaHuman remains equipped after standing"), OrionPilot->HasOrionPilotBody());
                }
            }
        }
    }
    return !HasAnyErrors();
}
#endif
