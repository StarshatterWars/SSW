#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "OrionCrewPatrolComponent.h"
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
        const auto* Appearance = FindObjectFast<UChildActorComponent>(Walker, TEXT("OrionPilotAppearance"));
        const AActor* Pilot = Appearance ? Appearance->GetChildActor() : nullptr;
        TestTrue(FString::Printf(TEXT("Crew %d displays the Orion MetaHuman pilot"), Index),
            IsValid(Pilot) && !Pilot->IsHidden() && !Walker->GetMesh()->IsVisible());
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
