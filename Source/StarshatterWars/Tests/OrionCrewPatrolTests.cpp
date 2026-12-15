#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "OrionCrewPatrolComponent.h"
#include "OrionDutyCrew.h"
#include "OrionOfficerQuarters.h"
#include "Animation/AnimSequence.h"
#include "Engine/SkeletalMesh.h"
#include "Materials/MaterialInterface.h"
#include "Sound/SoundWave.h"
#include "Engine/PointLight.h"
#include "Components/PointLightComponent.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "GameFramework/PlayerController.h"
#include "Engine/GameViewportClient.h"
#include "TimerManager.h"
#include "OrionLaunchBayComponent.h"
#include "OrionShipActor.h"
#include "ScopedTestWorldContext.h"

#include "Engine/World.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "StaticMeshCompiler.h"
#include "Components/ChildActorComponent.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// Repeatable visual check in a disposable -game /Engine/Maps/Entry world.
static FAutoConsoleCommandWithWorld OrionDutyReview(TEXT("Orion.DutyReview"),
    TEXT("Capture the starboard club and a green deck uniform in Entry."),
    FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
    {
        if (!World || !World->IsGameWorld() || !World->GetMapName().EndsWith(TEXT("Entry"))) return;
        auto* PC = World->GetFirstPlayerController();
        auto* Type = LoadClass<AOrionOfficerQuarters>(nullptr,
            TEXT("/Game/Models/Orion/Quarters/BP_OrionDeck10OfficersClub.BP_OrionDeck10OfficersClub_C"));
        if (!PC || !Type) return;
        auto* Room = World->SpawnActor<AOrionOfficerQuarters>(Type, FTransform::Identity);
        if (!Room) return;
        Room->InstallClubBand();
        const FVector Eye(-360,490,162);
        for (double Y : {255., 725., 490.})
        {
            auto* Light = World->SpawnActor<APointLight>(FVector(Y == 490. ? -1190. : -600.,Y,260), FRotator::ZeroRotator);
            if (!Light) continue;
            auto* Bulb = CastChecked<UPointLightComponent>(Light->GetLightComponent());
            Bulb->SetMobility(EComponentMobility::Movable);
            Bulb->SetIntensity(Y == 490. ? 950.f : 1350.f);
        }
        auto* Cam = World->SpawnActor<ACameraActor>(Eye, (FVector(-870,490,100)-Eye).Rotation());
        if (!Cam) return;
        PC->SetViewTarget(Cam);
        FTimerHandle Capture, Signal, Detail, Reverse, ReverseCapture;
        World->GetTimerManager().SetTimer(Capture, FTimerDelegate::CreateWeakLambda(Room, []()
        {
            FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(
                FPaths::ProjectSavedDir()/TEXT("DutyBand.png")), false, false);
        }), 6.f, false);
        World->GetTimerManager().SetTimer(Signal, FTimerDelegate::CreateWeakLambda(Room, [Room]()
        {
            auto* Driver = OrionDutyCrew::Staff(*Room->GetRootComponent(), FTransform(FVector(-590,465,0)),
                TEXT("Isaiah"), TEXT("Aircraft_Marshalling_Animation"), true);
            if (Driver) Driver->PlayAnimation(LoadObject<UAnimSequence>(nullptr,
                TEXT("/Game/Aircraft_Marshalling_Animation/Animations/AS_MarshallAircraft_AllClear_Loop")), true);
        }), 8.f, false);
        World->GetTimerManager().SetTimer(Detail, FTimerDelegate::CreateWeakLambda(Room, []()
        {
            FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(
                FPaths::ProjectSavedDir()/TEXT("DutySignal.png")), false, false);
        }), 12.f, false);
        World->GetTimerManager().SetTimer(Reverse, FTimerDelegate::CreateWeakLambda(Cam, [Cam]()
        {
            const FVector Behind(-1150,490,295);
            Cam->SetActorLocationAndRotation(Behind, (FVector(-906,490,89)-Behind).Rotation());
            Cam->GetCameraComponent()->SetFieldOfView(105.f);
        }), 13.f, false);
        World->GetTimerManager().SetTimer(ReverseCapture, FTimerDelegate::CreateWeakLambda(Room, []()
        {
            FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(
                FPaths::ProjectSavedDir()/TEXT("DutyInstruments.png")), false, false);
        }), 15.f, false);
    }));

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOrionDutyStationTest, "Starshatter.Presentation.Orion.DutyStations",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOrionDutyStationTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    FScopedSSWTestWorldContext Context(World);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* Room = World->SpawnActor<AOrionOfficerQuarters>();
    if (!TestNotNull(TEXT("Stage room"), Room)) return false;
    Room->InstallClubBand();
    Room->InstallClubBand();
    TInlineComponentArray<UStaticMeshComponent*> Props(Room);
    for (const TCHAR* Prop : {TEXT("SM_Synthesizer"), TEXT("SM_KickDrum"), TEXT("SM_CrashCymbalStand")})
    {
        int32 Count = 0;
        for (const auto* Part : Props)
            if (Part->GetStaticMesh() && Part->GetStaticMesh()->GetFName() == FName(Prop))
                ++Count;
        TestEqual(Prop, Count, FName(Prop) == TEXT("SM_CrashCymbalStand") ? 2 : 1);
    }
    TestNotNull(TEXT("Club track"), LoadObject<USoundWave>(nullptr, TEXT("/Game/Audio/Afterglow/QuantumFlash")));
    const TCHAR* Crew[] = {TEXT("Isaiah"), TEXT("Omari"), TEXT("Aera"), TEXT("Omari")};
    const TCHAR* Parts[] = {TEXT("Piano/AS_Piano_Stand"), TEXT("Drum/AS_Drum_V1"), TEXT("Singing/AS_Singing_V1")};
    for (int32 I = 0; I < 4; ++I)
    {
        const bool Green = I == 3;
        auto* Source = OrionDutyCrew::Staff(*Room->GetRootComponent(), FTransform::Identity, Crew[I],
            Green ? TEXT("Aircraft_Marshalling_Animation") : TEXT("Musician_Concert_Animation"), Green);
        if (!TestNotNull(Crew[I], Source)) continue;
        AActor* Person = Source->GetOwner();
        TestFalse(TEXT("Cosmetic crew have no collision"), Person->GetActorEnableCollision());
        for (const TCHAR* Garment : {TEXT("Crew_Shirt_Combat"), TEXT("Crew_Pants_Cargo"), TEXT("Crew_OrionDutyBoots")})
        {
            auto* Mesh = FindObjectFast<USkeletalMeshComponent>(Person, FName(Garment));
            TestTrue(Garment, Mesh && Mesh->LeaderPoseComponent.IsValid() && Mesh->GetMaterial(0));
        }
        TArray<FString> Paths;
        if (Green)
        {
            for (const TCHAR* Signal : {TEXT("StandBy"), TEXT("StartEngine"), TEXT("StraightAhead"),
                TEXT("AllClear"), TEXT("SlowDown"), TEXT("NormalStop")})
                Paths.Add(FString::Printf(TEXT("/Game/Aircraft_Marshalling_Animation/Animations/AS_MarshallAircraft_%s_Loop"), Signal));
        }
        else Paths.Add(FString(TEXT("/Game/Musician_Concert_Animation/Animations/")) + Parts[I]);
        for (const FString& Path : Paths)
        {
            auto* Clip = LoadObject<UAnimSequence>(nullptr, *Path);
            TestTrue(Path, Clip && Clip->GetPlayLength() > 0 &&
                Clip->GetSkeleton() == Source->GetSkeletalMeshAsset()->GetSkeleton());
            if (Clip)
            {
                Source->PlayAnimation(Clip, true);
                TestTrue(TEXT("Station plays"), Source->IsPlaying());
            }
        }
        Person->Destroy();
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOrionCrewPatrolTest, "Starshatter.Presentation.Orion.CrewPatrol",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOrionCrewPatrolTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    FScopedSSWTestWorldContext Context(World);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };

    UClass* OrionClass = LoadClass<AOrionShipActor>(nullptr, TEXT("/Game/Models/Orion/BP_Orion.BP_Orion_C"));
    if (!TestNotNull(TEXT("Live Orion Blueprint"), OrionClass))
        return false;
    const auto* Layout = LoadObject<UOrionLaunchBayLayout>(nullptr,
        TEXT("/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay.DA_OrionLaunchBay"));
    if (!TestNotNull(TEXT("Live Orion layout asset"), Layout))
        return false;
    TArray<UStaticMesh*> CollisionMeshes;
    for (const FOrionLaunchMeshGroup& Group : Layout->MeshGroups)
        if (Group.bWalkCollision && Group.Mesh)
            CollisionMeshes.AddUnique(Group.Mesh.Get());
    FStaticMeshCompilingManager::Get().FinishCompilation(CollisionMeshes);

    auto* Orion = World->SpawnActor<AOrionShipActor>(OrionClass);
    if (!TestNotNull(TEXT("Live Orion"), Orion))
        return false;
    Orion->SetPresentationUnitsPerMeter(100.0);
    auto* Deck = Orion ? Orion->FindComponentByClass<UOrionLaunchBayComponent>() : nullptr;
    if (!TestTrue(TEXT("Live Orion geometry is loaded"), Deck && Deck->LoadLayout(*Orion->HullMesh)))
        return false;

    UClass* Manny = LoadClass<ACharacter>(nullptr,
        TEXT("/Game/ThirdPerson/Blueprints/BP_ThirdPersonCharacter.BP_ThirdPersonCharacter_C"));
    if (!TestNotNull(TEXT("Crew character"), Manny))
        return false;

    TArray<TWeakObjectPtr<APawn>> Crew;
    Orion->SpawnReadyingCrew(*Manny, Crew);
    if (!TestEqual(TEXT("Port and starboard crew spawn on both decks"), Crew.Num(), 6))
        return false;

    for (int32 Index = 0; Index < Crew.Num(); ++Index)
    {
        auto* Walker = CastChecked<ACharacter>(Crew[Index].Get());
        Walker->DispatchBeginPlay();
        auto* Appearance = FindObjectFast<UChildActorComponent>(Walker, TEXT("OrionPilotAppearance"));
        AActor* Pilot = Appearance ? Appearance->GetChildActor() : nullptr;
        TestTrue(FString::Printf(TEXT("Crew %d displays the Orion MetaHuman pilot"), Index),
            IsValid(Pilot) && !Pilot->IsHidden() && !Walker->GetMesh()->IsVisible());
        auto* Shirt = Pilot ? FindObjectFast<USkeletalMeshComponent>(Pilot, TEXT("Crew_Shirt_Combat")) : nullptr;
        TestTrue(TEXT("Crew route selects duty colour"), Shirt && Shirt->GetMaterial(0) &&
            Shirt->GetMaterial(0)->GetName().EndsWith(Index % 3 == 1 ? TEXT("_Green") : TEXT("_Blue")));
        auto* Movement = Walker->GetCharacterMovement();
        Movement->SetUpdatedComponent(Walker->GetCapsuleComponent());
        Movement->SetMovementMode(MOVE_Walking);
        UActorComponent* Patrol = Walker->FindComponentByClass<UOrionCrewPatrolComponent>();
        const FVector Start = Walker->GetActorLocation();
        const bool bUsesStairs = Index % 3 == 0;
        bool bReachedStation = false;
        bool bReturned = false;

        constexpr float Step = 1.f / 30.f;
        for (int32 Frame = 0; Frame < 3000 && !bReturned; ++Frame)
        {
            Patrol->TickComponent(Step, LEVELTICK_All, &Patrol->PrimaryComponentTick);
            Movement->TickComponent(Step, LEVELTICK_All, &Movement->PrimaryComponentTick);
            const FVector Offset = Walker->GetActorLocation() - Start;
            bReachedStation |= bUsesStairs ? Offset.Z < -1700.0 : Offset.Size2D() > (Index % 3 == 1 ? 650.0 : 3300.0);
            bReturned = bReachedStation && Offset.Size() < 110.0 && Movement->IsMovingOnGround();
        }

        TestTrue(FString::Printf(TEXT("Crew %d reaches its duty station"), Index), bReachedStation);
        TestTrue(FString::Printf(TEXT("Crew %d returns to its starting deck"), Index), bReturned);
        if (bUsesStairs && !bReturned)
        {
            const FTransform DeckTransform = Deck->GetComponentTransform();
            for (const double X : {70155.0, 70000.0, 69700.0, 69405.0})
            {
                const double Y = Index == 0 ? -9600.0 : 9600.0;
                FHitResult Hit;
                FCollisionQueryParams Query(NAME_None, true, Walker);
                if (World->LineTraceSingleByChannel(Hit, DeckTransform.TransformPosition({X, Y, -180.0}),
                    DeckTransform.TransformPosition({X, Y, -800.0}), ECC_Pawn, Query))
                {
                    auto* Mesh = Cast<UInstancedStaticMeshComponent>(Hit.GetComponent());
                    FTransform Part;
                    if (Mesh)
                        Mesh->GetInstanceTransform(Hit.Item, Part);
                    AddInfo(FString::Printf(TEXT("Stair trace %.0f: %s, mesh %s, instance %s, hit %s"), X,
                        *GetNameSafe(Hit.GetComponent()), *GetNameSafe(Mesh ? Mesh->GetStaticMesh() : nullptr),
                        *Part.GetLocation().ToCompactString(),
                        *DeckTransform.InverseTransformPosition(Hit.Location).ToCompactString()));
                }
            }
        }
        if (!bReturned)
            AddInfo(FString::Printf(TEXT("Crew %d finished at deck-local %s from %s"), Index,
                *Deck->GetComponentTransform().InverseTransformPosition(Walker->GetActorLocation()).ToCompactString(),
                *Deck->GetComponentTransform().InverseTransformPosition(Start).ToCompactString()));
    }
    return true;
}
#endif
