#include "OrionCrewPatrolComponent.h"

#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "../StarshatterWarsCharacter.h"

namespace
{
    constexpr double FlightDeckZ = -2034.1747;
    constexpr double MezzanineZ = FlightDeckZ + 1800.0;

    FLinearColor CrewUniformColor(EOrionCrewRoute Duty, double Side)
    {
        switch (Duty)
        {
        case EOrionCrewRoute::Deck11:
            return Side < 0.0 ? FLinearColor(FColor(230, 230, 225))     // Quality assurance
                              : FLinearColor(FColor(125, 80, 47));      // Plane captain
        case EOrionCrewRoute::Deck12:
            return Side < 0.0 ? FLinearColor(FColor(244, 185, 32))      // Aircraft director
                              : FLinearColor(FColor(43, 150, 60));      // Maintenance
        case EOrionCrewRoute::EndStairs:
            return FLinearColor(FColor(34, 99, 193));                   // Aircraft support
        }
        return FLinearColor::White;
    }

    TArray<FVector> MakePatrol(double Side, EOrionCrewRoute Duty)
    {
        if (Duty == EOrionCrewRoute::Deck11)
            return {{68400, Side * 130, MezzanineZ}, {67550, Side * 130, MezzanineZ},
                {65000, Side * 130, MezzanineZ}};
        if (Duty == EOrionCrewRoute::Deck12)
            return {{70500, Side * 8200, FlightDeckZ}, {70500, Side * 8900, FlightDeckZ}};

        // The four Fenris flights and return landings in OrionReadyRoomReview.
        TArray<FVector> Route = {{70650, Side * 9100, MezzanineZ}, {70650, Side * 9600, MezzanineZ}};
        for (int32 Flight = 0; Flight < 4; ++Flight)
        {
            const double Heading = Flight % 2 == 0 ? -1.0 : 1.0;
            const double StartX = Heading < 0.0 ? 70155.0 : 69405.0;
            const double StartY = Side * (9600.0 - Flight * 320.0);
            const double TopZ = MezzanineZ - 450.0 * Flight;
            Route.Emplace(StartX, StartY, TopZ);
            Route.Emplace(StartX + Heading * 750.0, StartY, TopZ - 450.0);
            if (Flight < 3)
            {
                Route.Emplace(StartX + Heading * 880.0, StartY, TopZ - 450.0);
                Route.Emplace(StartX + Heading * 880.0, StartY - Side * 320.0, TopZ - 450.0);
            }
        }
        Route.Emplace(70500, Side * 8640, FlightDeckZ);
        return Route;
    }
}

UOrionCrewPatrolComponent::UOrionCrewPatrolComponent()
{
    PrimaryComponentTick.bCanEverTick = true;
}

APawn* UOrionCrewPatrolComponent::Spawn(USceneComponent& DeckFrame, UClass& CharacterClass, double Side, EOrionCrewRoute Duty)
{
    auto* World = DeckFrame.GetWorld();
    const auto* Defaults = CharacterClass.GetDefaultObject<AStarshatterWarsCharacter>();
    if (!World || !Defaults)
        return nullptr;

    TArray<FVector> RoutePoints = MakePatrol(Side, Duty);
    const FTransform Transform = DeckFrame.GetComponentTransform();
    const FVector Entry = Transform.TransformPosition(RoutePoints[0]);
    const FVector Heading = Transform.TransformVectorNoScale(RoutePoints[1] - RoutePoints[0]);
    FCollisionQueryParams Query(SCENE_QUERY_STAT(OrionCrewSpawn));
    Query.bTraceComplex = true;
    FHitResult Floor;
    if (!World->LineTraceSingleByChannel(Floor, Entry + FVector(0, 0, 55),
        Entry - FVector(0, 0, 65), ECC_Pawn, Query) || Floor.ImpactNormal.Z < .7)
        return nullptr;

    FActorSpawnParameters Params;
    Params.Owner = DeckFrame.GetOwner();
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::DontSpawnIfColliding;
    const double HalfHeight = Defaults->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    auto* Crew = World->SpawnActor<AStarshatterWarsCharacter>(&CharacterClass,
        Floor.ImpactPoint + FVector(0, 0, HalfHeight + 3), Heading.Rotation(), Params);
    if (!Crew)
        return nullptr;

    Crew->AutoPossessPlayer = EAutoReceiveInput::Disabled;

    Crew->GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Pawn, ECR_Ignore);


    auto* Movement = Crew->GetCharacterMovement();
    Movement->bRunPhysicsWithNoController = true;
    Movement->SetMovementMode(MOVE_Walking);
    Movement->MaxWalkSpeed = 145.f;

    // Manny's existing paint mask supplies a readable role color on the stand-in.
    auto* Mesh = Crew->GetMesh();
    const FHashedMaterialParameterInfo Tint(TEXT("Tint"));
    const FLinearColor UniformColor = CrewUniformColor(Duty, Side);
    for (int32 Slot = 0; Slot < Mesh->GetNumMaterials(); ++Slot)
    {
        FLinearColor DefaultTint;
        UMaterialInterface* Material = Mesh->GetMaterial(Slot);
        if (Material && Material->GetVectorParameterValue(Tint, DefaultTint))
            if (auto* Uniform = Mesh->CreateDynamicMaterialInstance(Slot))
                Uniform->SetVectorParameterValue(TEXT("Tint"), UniformColor);
    }

    auto* Patrol = NewObject<UOrionCrewPatrolComponent>(Crew);
    Crew->AddInstanceComponent(Patrol);
    Patrol->Frame = &DeckFrame;
    Patrol->Route = MoveTemp(RoutePoints);
    Patrol->RegisterComponent();
    Movement->AddTickPrerequisiteComponent(Patrol);
    return Crew;
}

void UOrionCrewPatrolComponent::TickComponent(float DeltaTime, ELevelTick TickType,
    FActorComponentTickFunction* TickFunction)
{
    Super::TickComponent(DeltaTime, TickType, TickFunction);
    auto& Crew = *CastChecked<AStarshatterWarsCharacter>(GetOwner());
    const auto* DeckFrame = Frame.Get();
    if (!DeckFrame || !Crew.GetCharacterMovement()->IsMovingOnGround())
        return;

    const FVector Feet = Crew.GetActorLocation() - FVector(0, 0, Crew.GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
    const FVector Target = DeckFrame->GetComponentTransform().TransformPosition(Route[Stop]);
    const FVector Delta = Target - Feet;
    if (Delta.SizeSquared2D() <= FMath::Square(22.0) && FMath::Abs(Delta.Z) < 44.0)
    {
        if (Stop == 0 || Stop == Route.Num() - 1)
        {
            // Pause at a duty point before returning on the same route.
            Wait += DeltaTime;
            if (Wait < 3.f)
                return;
            Wait = 0.f;
            Direction = -Direction;
        }
        Stop += Direction;
        return;
    }

    const FVector Heading = Delta.GetSafeNormal2D();
    const FVector LookAhead = Feet + Heading * 45.0;
    FCollisionQueryParams Query(SCENE_QUERY_STAT(OrionCrewRoute), true, &Crew);
    FHitResult Floor;
    if (GetWorld()->LineTraceSingleByChannel(Floor, LookAhead + FVector(0, 0, 65),
        LookAhead - FVector(0, 0, 65), ECC_Pawn, Query) && Floor.ImpactNormal.Z >= .7)
        Crew.AddMovementInput(Heading, 1.f, true);
}
