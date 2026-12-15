#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "OrionCrewPatrolComponent.h"
#include "OrionDutyCrew.h"
#include "OrionPilotWardrobeComponent.h"
#include "OrionOpsManual.h"
#include "AfterglowDance.h"
#include "AfterglowStage.h"
#include "Components/SpotLightComponent.h"
#include "Components/AudioComponent.h"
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

static FAutoConsoleCommandWithWorld OrionConcertReview(TEXT("Orion.ConcertReview"),
    TEXT("Run the main O-Club performance in Entry using the real proximity and audio callbacks."),
    FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
    {
        if (!World || !World->IsGameWorld() || !World->GetMapName().EndsWith(TEXT("Entry"))) return;
        auto* PC = World->GetFirstPlayerController();
        auto* Type = LoadClass<AOrionOfficerQuarters>(nullptr,
            TEXT("/Game/Models/Orion/Quarters/BP_OrionMainOfficersClub.BP_OrionMainOfficersClub_C"));
        if (!PC || !Type) return;
        auto* Section = LoadObject<UOrionRoomSection>(nullptr,
            TEXT("/Game/Models/Orion/LaunchBay/InteriorSections/DA_OrionRooms_P2_N1_N1"));
        const auto* Placement = Section ? Section->Rooms.FindByPredicate([Type](const FOrionQuartersPlacement& P)
            { return P.RoomClass.Get() == Type; }) : nullptr;
        if (!Placement) { UE_LOG(LogTemp,Error,TEXT("[ConcertQA] Missing room placement")); return; }
        auto* Club = World->SpawnActorDeferred<AOrionOfficerQuarters>(Type, FTransform::Identity, nullptr,
            nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        if (!Club) return;
        if (!Placement->Furnishings.IsEmpty()) Club->Furnishings = Placement->Furnishings;
        Club->FinishSpawning(FTransform::Identity);
        if (!Club->FindComponentByClass<UAfterglowStage>())
        {
            UE_LOG(LogTemp,Error,TEXT("[ConcertQA] Stage missing from %d furnishings"),Club->Furnishings.Num());
            return;
        }
        const auto* Stage = Club->Furnishings.FindByPredicate([](const auto& P)
            { return P.Mesh && P.Mesh->GetFName() == TEXT("SM_OrionCommonRoomStage"); });
        if (!Stage) return;
        const auto Bounds = Stage->Mesh->GetBounds().TransformBy(Stage->Transform);
        const FVector Top = Bounds.Origin + FVector(0,0,Bounds.BoxExtent.Z);
        const FVector Eye = Top + FVector(0,-314,124);
        auto* Cam = World->SpawnActor<ACameraActor>(Eye, (Top + FVector(0,0,100)-Eye).Rotation());
        if (!Cam) return;
        Cam->GetCameraComponent()->SetFieldOfView(70);
        PC->SetViewTarget(Cam);
        UE_LOG(LogTemp,Display,TEXT("[ConcertQA] watching %s"),*Top.ToString());
        FTimerHandle Probe;
        World->GetTimerManager().SetTimer(Probe, FTimerDelegate::CreateWeakLambda(Club,
            [Club, Next = 1, Previous = -1.f, Samples = 0, Ended = false]() mutable
        {
            if (Ended) return;
            TInlineComponentArray<USkeletalMeshComponent*> Members(Club);
            TInlineComponentArray<USpotLightComponent*> Spots(Club);
            TInlineComponentArray<UAudioComponent*> Audio(Club);
            int32 Seen = 0, Mic = 0, Playing = 0;
            float Clock = -1;
            for (auto* Sound : Audio) Playing += Sound->IsPlaying() ? 1 : 0;
            for (auto* Member : Members)
            {
                auto* Dance = Cast<UAfterglowDance>(Member->GetAnimInstance());
                if (!Dance) continue;
                Clock = Dance->SongTime;
                ++Seen;
                for (const USceneComponent* Child : Member->GetAttachChildren())
                    if (Child && Child->ComponentHasTag(TEXT("AfterglowMic"))) ++Mic;
                UE_LOG(LogTemp,Display,TEXT("[ConcertPose] %d %.3f %d %.3f %.1f %.1f %.1f %d"),
                    Dance->SingerIndex, Clock, Member->WasRecentlyRendered(.4f), Member->GetMorphTarget(TEXT("jawOpen")),
                    Member->GetRelativeLocation().X,Member->GetSocketLocation(TEXT("hand_l")).Z,
                    Member->GetSocketLocation(TEXT("hand_r")).Z, Playing);
            }
            if (Seen == 0 && Samples > 0)
            {
                UE_LOG(LogTemp,Display,TEXT("[ConcertQA] ended at %.3f samples=%d playing=%d lights=%d"), Previous,Samples,Playing,Spots.Num());
                Ended = true;
                return;
            }
            if (!Seen) return;
            ++Samples;
            if (Clock >= Next || Clock < Previous || Seen != 4)
            {
                UE_LOG(LogTemp,Display,TEXT("[ConcertQA] time=%.3f previous=%.3f members=%d mic=%d audio=%d lights=%d power=%.2f"),
                    Clock,Previous,Seen,Mic,Playing,Spots.Num(),Spots.Num()?Spots[0]->Intensity:0.f);
                FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(
                    FPaths::ProjectSavedDir()/FString::Printf(TEXT("Concert_%03d.png"),Next)),false,false);
                Next += 3;
            }
            Previous = Clock;
        }), .1f, true);
    }));

// Repeatable visual check in a disposable -game /Engine/Maps/Entry world.
static FAutoConsoleCommandWithWorld OrionDutyReview(TEXT("Orion.DutyReview"),
    TEXT("Capture the starboard club and a helmeted flight director in Entry."),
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
                TEXT("Isaiah"), TEXT("Aircraft_Marshalling_Animation"), OrionDeckRoles::EJob::Director);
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
        FTimerHandle Manual, Page;
        World->GetTimerManager().SetTimer(Manual, FTimerDelegate::CreateWeakLambda(Room, [World]()
        {
            if (auto* Viewport = World->GetGameViewport())
                Viewport->AddViewportWidgetContent(SNew(SBox).Padding(36)[OrionOpsManual::Build()], 2000);
        }), 17.f, false);
        World->GetTimerManager().SetTimer(Page, FTimerDelegate::CreateWeakLambda(Room, []()
        {
            FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(
                FPaths::ProjectSavedDir()/TEXT("DutyManual.png")), true, false);
        }), 19.f, false);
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
    OrionOpsManual::Build()->SlatePrepass(1.f);
    for (const auto& Role : OrionDeckRoles::Roles)
        TestNotNull(Role.Colour, LoadObject<UMaterialInterface>(nullptr,
            *(FString(TEXT("/Game/OrionWardrobe/Equipment/M_OrionFlightArmor")) + Role.Colour)));
    const TCHAR* Crew[] = {TEXT("Isaiah"), TEXT("Omari"), TEXT("Aera"), TEXT("Omari")};
    const TCHAR* Parts[] = {TEXT("Piano/AS_Piano_Stand"), TEXT("Drum/AS_Drum_V1"), TEXT("Singing/AS_Singing_V1")};
    for (int32 I = 0; I < 4; ++I)
    {
        const bool bDirector = I == 3;
        auto* Source = OrionDutyCrew::Staff(*Room->GetRootComponent(), FTransform::Identity, Crew[I],
            bDirector ? TEXT("Aircraft_Marshalling_Animation") : TEXT("Musician_Concert_Animation"),
            bDirector ? TOptional<OrionDeckRoles::EJob>(OrionDeckRoles::EJob::Director) : TOptional<OrionDeckRoles::EJob>());
        if (!TestNotNull(Crew[I], Source)) continue;
        AActor* Person = Source->GetOwner();
        TestFalse(TEXT("Cosmetic crew have no collision"), Person->GetActorEnableCollision());
        if (bDirector)
        {
            auto* Gear = Person->FindComponentByClass<UOrionPilotWardrobeComponent>();
            TestTrue(TEXT("Director helmet worn"), Gear && Gear->GetHelmetState() == EOrionPilotHelmetState::Worn);
            bool Yellow = false;
            TInlineComponentArray<USkeletalMeshComponent*> Uniform(Person);
            for (auto* Part : Uniform)
                if (Part->IsVisible() && Part->LeaderPoseComponent.IsValid() && Part->GetMaterial(0) &&
                    Part->GetMaterial(0)->GetName() == TEXT("M_OrionFlightArmorYellow")) Yellow = true;
            TestTrue(TEXT("Director wears yellow"), Yellow);
        }
        else for (const TCHAR* Garment : {TEXT("Crew_Shirt_Combat"), TEXT("Crew_Pants_Cargo"), TEXT("Crew_OrionDutyBoots")})
        {
            auto* Mesh = FindObjectFast<USkeletalMeshComponent>(Person, FName(Garment));
            TestTrue(Garment, Mesh && Mesh->LeaderPoseComponent.IsValid() && Mesh->GetMaterial(0));
        }
        TArray<FString> Paths;
        if (bDirector)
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
