#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "../StarshatterWarsCharacter.h"
#include "Animation/AnimSequence.h"
#include "Camera/CameraTypes.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "UnrealClient.h"
#include "PersonnelSlidingDoor.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "../OrionCharacterMovement.h"
#include "../OrionLocomotionAnimInstance.h"
#include "../Hyper/OrionMoverComponent.h"
#include "../Actors/OrionMovingWalkway.h"
#include "MoverDataModelTypes.h"
#include "MovementMode.h"
#include "Engine/GameViewportClient.h"
#include "InputKeyEventArgs.h"
#include "TimerManager.h"
#include "../Display/QuitMissionMenu.h"
#include "Components/Button.h"
#include "Components/TextBlock.h"
#include "Components/TextRenderComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Blueprint/WidgetTree.h"
#include "../OrionPilotRetargetAnimInstance.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "ScopedTestWorldContext.h"

#include "../Actors/OrionLaunchBayComponent.h"
#include "MoverSimulationTypes.h"

// Run with -game /Engine/Maps/Entry. No campaign, player profile or ship is required.
static FAutoConsoleCommandWithWorld OrionGaitReview(TEXT("Orion.GaitReview"),
    TEXT("Exercise the possessed Orion pawn on a flat test deck."),
    FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
    {
        if (!World || World->WorldType != EWorldType::Game || World->GetNetMode() != NM_Standalone ||
            !World->GetMapName().EndsWith(TEXT("Entry"))) return;
        auto* PC = World->GetFirstPlayerController();
        auto* Type = LoadClass<AStarshatterWarsCharacter>(nullptr,
            TEXT("/Game/ThirdPerson/Blueprints/BP_ThirdPersonCharacter.BP_ThirdPersonCharacter_C"));
        if (!PC || !Type) return;
        auto* Floor = World->SpawnActor<AActor>();
        auto* Deck = NewObject<UBoxComponent>(Floor);
        Floor->SetRootComponent(Deck);
        Deck->SetBoxExtent(FVector(20000, 2000, 20));
        Deck->SetCollisionProfileName(TEXT("BlockAll"));
        Deck->RegisterComponent();
        Deck->SetWorldLocation(FVector(0,0,-20));
        auto* Pawn = World->SpawnActor<AStarshatterWarsCharacter>(Type, FVector(1000,0,110), FRotator::ZeroRotator);
        if (!Pawn) return;
        PC->Possess(Pawn);
        Pawn->ConfigureOrionWalkCamera();
        Pawn->RestoreOrionPilotOutfit();
        Pawn->SetOrionFirstPerson(false);
        PC->SetInputMode(FInputModeGameOnly());
        PC->ResetIgnoreMoveInput();
        PC->ResetIgnoreLookInput();
        ACameraActor* SideView = nullptr;
        if (FParse::Param(FCommandLine::Get(), TEXT("GaitShots")))
        {
            SideView = World->SpawnActor<ACameraActor>();
            SideView->GetCameraComponent()->SetFieldOfView(48.f);
            PC->ConsoleCommand(TEXT("viewmode unlit"));
        }
        FTimerHandle Clock;
        World->GetTimerManager().SetTimer(Clock, FTimerDelegate::CreateWeakLambda(Pawn,
            [PC,Pawn,World,SideView,Start=World->GetTimeSeconds(),Next=1]() mutable
        {
            const double Time = World->GetTimeSeconds() - Start;
            if (Time < Next || Next > 43) return;
            const auto Key = [PC](FKey Button, bool bDown)
            {
                PC->InputKey(FInputKeyEventArgs(nullptr, FInputDeviceId::CreateFromInternalId(0),
                    Button, bDown ? IE_Pressed : IE_Released, bDown ? 1.f : 0.f, false, FPlatformTime::Cycles64()));
            };
            if (Next == 1 || Next == 11) Key(EKeys::W, Next == 1);
            if (Next >= 2 && Next <= 5) Key(EKeys::V, Next % 2 == 0);
            if (Next == 5 || Next == 6) Key(EKeys::CapsLock, Next == 5);
            if (Next == 6 || Next == 7) Key(EKeys::MouseScrollDown, Next == 6);
            if (Next == 7 || Next == 8) Key(EKeys::B, Next == 7);
            if (Next == 16 || Next == 17) Key(EKeys::Q, Next == 16);
            if (Next == 17 || Next == 18) Key(EKeys::X, Next == 17);
            if (Next == 18 || Next == 20) Key(EKeys::LeftControl, Next == 18);
            if (Next == 19 || Next == 23) Key(EKeys::W, Next == 19);
            if (Next == 19)
            {
                auto* Beam = World->SpawnActor<AActor>();
                auto* Roof = NewObject<UBoxComponent>(Beam);
                Beam->SetRootComponent(Roof);
                Roof->SetBoxExtent(FVector(140, 150, 10));
                Roof->SetCollisionProfileName(TEXT("BlockAll"));
                Roof->RegisterComponent();
                Roof->SetWorldLocation(FVector(Pawn->GetActorLocation().X + 100.,0,170));
            }
            if (Next == 16)
            {
                TArray<USkeletalMeshComponent*> Parts;
                Pawn->GetComponents(Parts, true);
                for (auto* Part : Parts)
                    if (Part == Pawn->GetMesh() || Cast<UOrionPilotRetargetAnimInstance>(Part->GetAnimInstance()))
                        Part->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
            }
            if (Next == 32 || Next == 33) Key(EKeys::C, Next == 32);
            if (Next == 34 || Next == 35 || Next == 36 || Next == 37) Key(EKeys::P, Next % 2 == 0);
            if (Next == 37 || Next == 38) Key(EKeys::Hyphen, Next == 37);
            if (Next == 37 || Next == 42) Key(EKeys::W, Next == 37);
            if (Next >= 38 && Next <= 41) Key(EKeys::RightShift, Next % 2 == 0);
            if (Next >= 32)
                UE_LOG(LogTemp, Display, TEXT("GroundQA t=%d prone=%d lean=%.2f"), Next, Pawn->IsOrionProne(), Pawn->GetOrionLean());
            if ((Next >= 17 && Next <= 24) || (Next >= 32 && Next <= 37))
            {
                if (SideView && (Next <= 21 || Next >= 32))
                {
                    const FVector Focus(Pawn->GetActorLocation().X, 0., Pawn->IsOrionProne() ? 45. : 85.);
                    const FVector Eye = Focus + FVector(130., -390., 5.);
                    SideView->SetActorLocationAndRotation(Eye, (Focus - Eye).Rotation());
                    PC->SetViewTarget(SideView);
                    FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() /
                        FString::Printf(TEXT("CrouchQA%d.png"), Next)), false, false);
                }
                if (SideView && (Next == 22 || Next == 37)) PC->SetViewTarget(Pawn);
                TArray<USkeletalMeshComponent*> Parts;
                Pawn->GetComponents(Parts, true);
                for (auto* Part : Parts)
                {
                    if (Part != Pawn->GetMesh() && !Cast<UOrionPilotRetargetAnimInstance>(Part->GetAnimInstance())) continue;
                    UE_LOG(LogTemp, Display, TEXT("CrouchQA t=%d body=%d head=%.1f hip=%.1f foot=%.1f forward=%.1f capsule=%.1f"),
                        Next, Part != Pawn->GetMesh(), Part->GetSocketLocation(TEXT("head")).Z,
                        Part->GetSocketLocation(TEXT("pelvis")).Z, FMath::Min(Part->GetSocketLocation(TEXT("foot_l")).Z,
                        Part->GetSocketLocation(TEXT("foot_r")).Z),
                        FVector::DotProduct(Part->GetSocketLocation(TEXT("head")) - Part->GetSocketLocation(TEXT("pelvis")),
                            Pawn->GetActorForwardVector()), Pawn->GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
                }
            }
            if (Next == 24 || Next == 25) Key(EKeys::SpaceBar, Next == 24);
            if (Next == 26 || Next == 27) Key(EKeys::J, Next == 26);
            if (Next == 28) Pawn->Tags.AddUnique(TEXT("JetpackEquipped"));
            if (Next >= 28 && Next <= 31) Key(EKeys::J, Next % 2 == 0);
            if (Next == 8 || Next == 11) Key(EKeys::LeftShift, Next == 8);
            FMinimalViewInfo View;
            static_cast<AActor*>(Pawn)->CalcCamera(1.f/60.f, View);
            UE_LOG(LogTemp, Display, TEXT("GaitReview t=%d mover=%d speed=%.1f x=%.1f z=%.2f camera=%.2f distance=%.1f yaw=%.1f side=%.1f mode=%d"),
                Next, Pawn->FindComponentByClass<UOrionMoverComponent>() != nullptr,
                Pawn->GetVelocity().Size2D(), Pawn->GetActorLocation().X, Pawn->GetActorLocation().Z,
                View.Location.Z, FVector::Dist(View.Location,Pawn->GetActorLocation()), View.Rotation.Yaw, View.Location.Y, int32(Pawn->GetCharacterMovement()->MovementMode));
            if (Next == 12 || Next == 14)
            {
                const bool bSit = Next == 12;
                auto* Clip = LoadObject<UAnimSequence>(nullptr, bSit
                    ? TEXT("/Game/ThirdPerson/Animations/Orion/Pilots/MM_Orion_SittingTalking.MM_Orion_SittingTalking")
                    : TEXT("/Game/ThirdPerson/Animations/Orion/Pilots/MM_Orion_ClimbingToTop.MM_Orion_ClimbingToTop"));
                const bool bStarted = Pawn->BeginPoseAction(bSit ? TEXT("Sit") : TEXT("BoardFighter"),
                    Clip, Pawn->GetMesh()->GetComponentTransform(), bSit, 0.f);
                UE_LOG(LogTemp, Display, TEXT("GaitReview pose=%d started=%d moverSuspended=%d"), Next,
                    bStarted, !Pawn->FindComponentByClass<UOrionMoverComponent>());
            }
            if (Next == 13 || Next == 15) Pawn->EndPoseAction();
            if (Next == 43)
            {
                auto* Class = LoadClass<UQuitMissionMenu>(nullptr, TEXT("/Game/Screens/Mission/WBP_QuitMissionMenu.WBP_QuitMissionMenu_C"));
                if (auto* Menu = CreateWidget<UQuitMissionMenu>(PC, Class))
                {
                    Menu->AddToViewport(2000);
                    auto* Exit = Cast<UButton>(Menu->WidgetTree->FindWidget(TEXT("ExitWindowsBtn")));
                    auto* Label = Exit ? Cast<UTextBlock>(Exit->GetContent()) : nullptr;
                    UE_LOG(LogTemp, Display, TEXT("GaitReview exit=%s"), Label ? *Label->GetText().ToString() : TEXT("missing"));
                }
            }
            ++Next;
        }), .1f, true);
    }));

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
    TestTrue(TEXT("Camera reaches its normal distance"), FMath::IsNearlyEqual(Free.Location.X, -200.0, 1.0));
    TestTrue(TEXT("Shipboard jump is limited to a short hop"),
        Pilot->GetCharacterMovement()->JumpZVelocity > 0.f && Pilot->GetCharacterMovement()->JumpZVelocity <= 350.f);
    // Simulate the capsule rising under thin geometry missed by the custom channel.
    Blocker->SetCollisionResponseToAllChannels(ECR_Ignore);
    Blocker->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
    Blocker->SetBoxExtent(FVector(45., 130., 2.));
    Blocker->SetWorldLocation(FVector(-155., 0., 110.));
    Blocker->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    const FVector JumpOrigin = Pilot->GetActorLocation();
    Pilot->SetActorLocation(JumpOrigin + FVector(0., 0., 60.));
    FMinimalViewInfo JumpView;
    static_cast<AActor*>(Pilot)->CalcCamera(1.f / 60.f, JumpView);
    TestTrue(TEXT("Jump camera stays in front of or below an overhead panel"),
        JumpView.Location.Z <= 96. || JumpView.Location.X > -110.);
    Pilot->SetActorLocation(JumpOrigin);
    Blocker->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Blocker->SetBoxExtent(FVector(10, 200, 160));
    Blocker->SetCollisionResponseToAllChannels(ECR_Ignore);
    Blocker->SetCollisionResponseToChannel(ECC_GameTraceChannel1, ECR_Block);
    Blocker->SetWorldLocation(FVector(-130, 0, 60));
    static_cast<AActor*>(Pilot)->CalcCamera(.2f, Free);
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
        TestEqual(TEXT("Spawn walking"), Movement->GetMaxSpeed(), 155.f);
        Movement->StepPace(-1);
        TestTrue(TEXT("Pace trim"), FMath::IsNearlyEqual(Movement->GetMaxSpeed(),139.5f));
        Movement->StepPace(1);
        Movement->SetSprintInput(true);
        Movement->SetExhaustion(0.f);
        TestEqual(TEXT("Exhausted sprint falls back to walking"), Movement->GetMaxSpeed(), 155.f);
        Movement->SetExhaustion(14.f);
        TestEqual(TEXT("Recovery hysteresis"), Movement->GetMaxSpeed(), 155.f);
        Movement->SetExhaustion(15.f);
        TestEqual(TEXT("Recovered sprint"), Movement->GetMaxSpeed(), 700.f);
        Movement->SetSprintInput(false);
        FOrionDeckMotion Deck;
        {
            auto* ShipRoot=NewObject<USceneComponent>(Pilot);
            ShipRoot->ComponentTags.Add(TEXT("OrionShipFrame"));
            auto* Tile=NewObject<USceneComponent>(Pilot);
            Tile->SetupAttachment(ShipRoot);
            auto* LiftRoot=NewObject<USceneComponent>(Pilot);
            LiftRoot->ComponentTags.Add(TEXT("OrionLiftFrame"));
            LiftRoot->SetupAttachment(ShipRoot);
            LiftRoot->SetWorldLocation(FVector(100,0,0));
            FOrionDeckMotion Foot;
            const auto Sample=[&](USceneComponent* Base,double X,double Z) {
                return Foot.SampleContact(Base,FVector(X,0,Z),FVector::RightVector,.05);
            };
            Sample(ShipRoot,85,0);
            TestEqual(TEXT("Tile change preserves stride"),Sample(Tile,90,0),5.);
            TestEqual(TEXT("Boarding preserves stride"),Sample(LiftRoot,95,0),5.);
            LiftRoot->SetWorldLocation(FVector(105,0,50));
            TestEqual(TEXT("Lift movement is not walking"),Sample(LiftRoot,100,50),0.);
            TestEqual(TEXT("Exit preserves stride"),Sample(Tile,105,50),5.);
            TestEqual(TEXT("Airborne transition resets contact"),Sample(nullptr,109,55),0.);
            TestEqual(TEXT("Landing resets contact"),Sample(Tile,112,50),0.);
            // Lift and carrier move together between successive observations.
            FOrionDeckMotion Rider;
            const FVector Planted(5,3,0);
            const auto Ride=[&]()
            {
                return Rider.SampleContact(LiftRoot,LiftRoot->GetComponentTransform().TransformPositionNoScale(Planted),
                    FVector::RightVector,.05);
            };
            Ride();
            ShipRoot->SetWorldRotation(FRotator(0,25,0));
            LiftRoot->SetRelativeLocation(FVector(105,0,75));
            TestTrue(TEXT("Simultaneous lift travel and yaw"),Ride()<.001);
            const FVector StepOff=LiftRoot->GetComponentTransform().TransformPositionNoScale(Planted+FVector(4,0,0));
            TestTrue(TEXT("Exit adds only one stride"),FMath::IsNearlyEqual(
                Rider.SampleContact(Tile,StepOff,FVector::RightVector,.05),4.,.001));
        }
        const FVector Local(200,40,0);
        const FTransform Moved(FRotator(0,30,0), FVector(12,8,25));
        Deck.Measure(Pilot, NAME_None, FTransform::Identity, Local, FVector::RightVector, .1);
        TestTrue(TEXT("A moving rotating base contributes no foot travel"), Deck.Measure(Pilot, NAME_None, Moved,
            Moved.TransformPosition(Local), FVector::RightVector,.1) < .01);
        TestTrue(TEXT("Deck-local stride"), FMath::IsNearlyEqual(Deck.Measure(Pilot, NAME_None, Moved,
            Moved.TransformPosition(Local + FVector(10,0,0)), FVector::RightVector,.1),10.,.01));
        TestEqual(TEXT("Changing supports resets stride"),Deck.Measure(nullptr, NAME_None, FTransform::Identity,
            Local, FVector::RightVector,.1),0.);
        Movement->SetPrecisionWalk(false);
        TestEqual(TEXT("Toggle run"), Movement->GetMaxSpeed(), 420.f);
        Movement->SetSprintInput(true);
        TestEqual(TEXT("Sprint from run"), Movement->GetMaxSpeed(), 700.f);
        Movement->SetSprintInput(false);
        TestEqual(TEXT("Release sprint returns to run"), Movement->GetMaxSpeed(), 420.f);
        Movement->SetPrecisionWalk(true);
        TestEqual(TEXT("Hyper precision walk gait"), Movement->GetMaxSpeed(), 155.f);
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
                Free.Location.X < OrionPilot->GetActorLocation().X - 199.);
            TestTrue(TEXT("Switching camera does not replace the MetaHuman body"), OrionPilot->HasOrionPilotBody());
            TestTrue(TEXT("MetaHuman can draw the Orion carry item"), OrionPilot->SetOrionCarryItemHolstered(false));
            TestTrue(TEXT("MetaHuman can stow the carry item"), OrionPilot->SetOrionCarryItemHolstered(true));

            if (OrionMovement)
            {
                USkeletalMeshComponent* Driver = OrionPilot->GetMesh();
                TestTrue(TEXT("Reinstalling the locomotion driver succeeds"), UOrionLocomotionAnimInstance::Install(*Driver));
                for (const TCHAR* Gait : {TEXT("Walk_F"), TEXT("Walk_RR"), TEXT("Walk_B"), TEXT("Walk_LL"),
                    TEXT("Run_F"), TEXT("Run_RR"), TEXT("Run_B"), TEXT("Run_LL"), TEXT("Sprint_F")})
                {
                    const FString Path = FString::Printf(TEXT("/Game/Orion/Movement/Gaits/AS_Hyper_%s"), Gait);
                    auto* Clip = LoadObject<UAnimSequence>(nullptr, *Path);
                    TestTrue(FString::Printf(TEXT("Hyper %s has a playable in-place loop on the driver skeleton"), Gait),
                        Clip && Clip->GetPlayLength() > 0.f && Clip->bForceRootLock && !Clip->bEnableRootMotion &&
                        Driver->GetSkeletalMeshAsset() && Clip->GetSkeleton() == Driver->GetSkeletalMeshAsset()->GetSkeleton());
                }
                TArray<USkeletalMeshComponent*> Meshes;
                OrionPilot->GetComponents(Meshes, true);
                USkeletalMeshComponent* Body = nullptr;
                for (auto* Part : Meshes)
                    if (Cast<UOrionPilotRetargetAnimInstance>(Part->GetAnimInstance())) Body = Part;
                if (TestNotNull(TEXT("Retargeted gait body"), Body))
                {
                    OrionMovement->SetMovementMode(MOVE_Walking);
                    // Start the transition from a settled idle after the sidearm exercise.
                    OrionMovement->StopMovementImmediately();
                    OrionMovement->UpdateComponentVelocity();
                    for (int Frame = 0; Frame < 60; ++Frame)
                        for (auto* Part : {Driver, Body})
                        {
                            Part->TickAnimation(1.f / 60.f, false);
                            Part->RefreshBoneTransforms();
                        }
                    for (const float Speed : {155.f, 420.f, 700.f})
                    {
                        OrionMovement->SetPrecisionWalk(Speed < 200.f);
                        OrionMovement->SetSprintInput(Speed > 500.f);
                        OrionMovement->Velocity = OrionPilot->GetActorForwardVector() * Speed;
                        OrionMovement->UpdateComponentVelocity();
                        double Low = 1.e9, High = -1.e9, PeakStep = 0.;
                        int PeakFrame = 0;
                        FVector PreviousFoot[2] = {Body->GetSocketLocation(TEXT("foot_l")), Body->GetSocketLocation(TEXT("foot_r"))};
                        double StartFootTravel = 0.;
                        for (int Frame = 0; Frame < 360; ++Frame)
                        {
                            for (auto* Part : {Driver, Body})
                            {
                                Part->TickAnimation(1.f / 60.f, false);
                                Part->RefreshBoneTransforms();
                            }
                            for (int32 Side = 0; Side < 2; ++Side)
                            {
                                const FVector Foot = Body->GetSocketLocation(Side ? TEXT("foot_r") : TEXT("foot_l"));
                                const double Step = FVector::Dist(PreviousFoot[Side], Foot);
                                if (Frame < 5) StartFootTravel += Step;
                                if (Step > PeakStep)
                                {
                                    PeakStep = Step;
                                    PeakFrame = Frame;
                                }
                                PreviousFoot[Side] = Foot;
                            }
                            if (Frame < 30) continue;
                            const double Height = Body->GetSocketLocation(TEXT("pelvis")).Z;
                            Low = FMath::Min(Low, Height);
                            High = FMath::Max(High, Height);
                        }
                        if (Speed == 155.f)
                        {
                            AddInfo(FString::Printf(TEXT("First five walk frames, combined foot travel %.2f cm"), StartFootTravel));
                            TestTrue(TEXT("Walk moves the feet during the first five frames"), StartFootTravel > 1.);
                            TestTrue(TEXT("Steady walk vertical travel stays below 3.5 cm"), High - Low < 3.5);
                        }
                        if (Speed == 420.f)
                            TestTrue(TEXT("Steady run vertical travel stays below 4 cm"), High - Low < 4.);
                        if (Speed == 700.f)
                            TestTrue(TEXT("Sprint retains lift without bounding"), High - Low < 6.);
                        AddInfo(FString::Printf(TEXT("GroundGait %.0f cm/s pelvis travel %.2f cm"), Speed, High - Low));
                        AddInfo(FString::Printf(TEXT("Foot travel at %.0f cm/s max %.2f cm/frame at frame %d"), Speed, PeakStep, PeakFrame));
                        TestTrue(TEXT("No discontinuous foot jumps at 60 Hz"), PeakStep > .1 && PeakStep < 10. + Speed / 30.);
                        TestTrue(TEXT("Gait animates the pelvis"), High - Low > .1);
                    }
                    OrionMovement->StopMovementImmediately();
                    OrionMovement->SetSprintInput(false);
                    OrionMovement->SetPrecisionWalk(true);
                }
                // Exercise the same post-movement callback with character ticking off.
                auto* TestMover = NewObject<UOrionMoverComponent>(OrionPilot);
                const FVector Origin = OrionPilot->GetActorLocation();
                auto* Belt = World->SpawnActor<AOrionMovingWalkway>(Origin - FVector(0,0,95), FRotator::ZeroRotator);
                Belt->DispatchBeginPlay();
                OrionMovement->SetUpdatedComponent(OrionPilot->GetCapsuleComponent());
                OrionMovement->SetMovementMode(MOVE_Walking);
                const bool TickEnabled = OrionMovement->IsComponentTickEnabled();
                OrionMovement->SetComponentTickEnabled(false);
                FMoverTimeStep Time; Time.StepMs = 20.f;
                for (double Sign : {-1., 1.})
                {
                    const FVector Start = Origin + FVector(0., -78. * Sign, 0.);
                    OrionPilot->SetActorLocation(Start);
                    OrionPilot->GetCapsuleComponent()->UpdateOverlaps();
                    FMoverTickEndData OutputState;
                    auto& Sync = OutputState.SyncState;
                    Sync.MovementMode = DefaultModeNames::Walking;
                    auto& State = Sync.SyncStateCollection.FindOrAddMutableDataByType<FMoverDefaultSyncState>();
                    State.SetTransforms_WorldSpace(Start, FRotator::ZeroRotator, FVector::ZeroVector, FVector::ZeroVector);
                    for (int32 Frame=0; Frame<25; ++Frame) TestMover->ApplyDeckCarry(Time, OutputState);
                    AddInfo(FString::Printf(TEXT("Rider carry %.2f overlap=%d grounded=%d pose=%s"), (OrionPilot->GetActorLocation()-Start).X,
                        OrionPilot->IsOverlappingActor(Belt), OrionMovement->IsMovingOnGround(), *OrionPilot->GetActivePoseAction().ToString()));
                    TestTrue(TEXT("Idle rider travels 90 cm in half a second"), State.GetLocation_WorldSpace().Equals(Start + FVector(Sign*90.,0,0), .1));
                    TestTrue(TEXT("Carry does not animate an idle rider"), State.GetVelocity_WorldSpace().IsNearlyZero());
                    const FVector Against(-Sign*155.,0.,0.);
                    OrionPilot->AddActorWorldOffset(Against*.02);
                    State.SetTransforms_WorldSpace(OrionPilot->GetActorLocation(), FRotator::ZeroRotator, Against, FVector::ZeroVector);
                    TestMover->ApplyDeckCarry(Time, OutputState);
                    TestTrue(TEXT("Counterwalking retains relative speed"), State.GetVelocity_WorldSpace().Equals(Against,.01) &&
                        State.GetLocation_WorldSpace().Equals(Start + FVector(Sign*90.5,0,0), .1));
                    Sync.MovementMode = DefaultModeNames::Falling;
                    const FVector BeforeJump = OrionPilot->GetActorLocation();
                    TestMover->ApplyDeckCarry(Time, OutputState);
                    TestTrue(TEXT("No belt carry while airborne"), OrionPilot->GetActorLocation().Equals(BeforeJump,.01));
                }
                // A carrier transform change must not reindex the belt, which
                // spans both sides of a local cell boundary at the origin.
                auto* Carrier = World->SpawnActor<AActor>();
                auto* Bay = NewObject<UOrionLaunchBayComponent>(Carrier);
                Carrier->SetRootComponent(Bay);
                Bay->RegisterComponent();
                Belt->AttachToComponent(Bay, FAttachmentTransformRules::SnapToTargetNotIncludingScale);
                Belt->SetDeckNumber(11);
                const TInlineComponentArray<UTextRenderComponent*> Markers(Belt);
                TestEqual(TEXT("Deck and direction flank each destination arrow"), Markers.Num(), 4);
                for (const auto* Mark : Markers)
                {
                    const FVector At = Mark->GetRelativeLocation();
                    const double Side = FMath::Abs(At.Y - FMath::Sign(At.X) * 61.);
                    const double HalfWidth = Mark->GetTextLocalSize().Y * .5;
                    TestTrue(TEXT("Caption fits between arrow shaft and border"),
                        FMath::IsNearlyEqual(FMath::Abs(At.X), 1555.) &&
                        HalfWidth > 0. && Side - HalfWidth > 11. && Side + HalfWidth < 42.);
                }
                int32 Lanes = 0;
                for (const auto* Part : TInlineComponentArray<UInstancedStaticMeshComponent*>(Belt))
                    if (Part->GetInstanceCount() == 116) ++Lanes;
                TestEqual(TEXT("The two cached lanes keep all 232 treads"), Lanes, 2);
                for (int32 Deck = 6; Deck <= 10; ++Deck)
                {
                    auto* Other = World->SpawnActor<AOrionMovingWalkway>();
                    Other->SetDeckNumber(Deck);
                    for (const auto* Mark : TInlineComponentArray<UTextRenderComponent*>(Other))
                        TestTrue(TEXT("Floor lettering stays within a lane"), Mark->GetTextLocalSize().Y <= 76.1);
                    Other->Destroy();
                }
                for (const double Yaw : {0., 90., 179.})
                {
                    Carrier->SetActorLocationAndRotation(FVector(15000., -8100., 3120.), FRotator(0., Yaw, 0.));
                    const FTransform Frame = Bay->GetComponentTransform();
                    for (double Sign : {-1., 1.})
                    {
                        const FVector Rider = Frame.TransformPosition(FVector(Sign * 700., -78. * Sign, 95.));
                        const FVector Expected = Frame.TransformVectorNoScale(FVector(Sign * 90., 0., 0.));
                        TestTrue(TEXT("Local belt follows the ship and lane direction"),
                            Bay->DeckCarryAt(Rider, .5f).Equals(Expected, .01));
                        TestTrue(TEXT("The next deck gets no belt motion"),
                            Bay->DeckCarryAt(Rider + FVector(0., 0., 280.), .5f).IsNearlyZero());
                    }
                }
                Belt->Destroy();
                TestTrue(TEXT("Unloaded deck has no stale belt"), Bay->DeckCarryAt(
                    Bay->GetComponentTransform().TransformPosition(FVector(0., 78., 95.)), .5f).IsNearlyZero());
                Carrier->Destroy();
                OrionPilot->SetActorLocation(Origin);
                OrionMovement->SetComponentTickEnabled(TickEnabled);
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
#include "OrionDeckProbe.inl"
#include "JanekApronProbe.inl"
