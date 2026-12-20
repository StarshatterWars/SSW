#include "OrionCrewPatrolComponent.h"
#include "OrionDutyCrew.h"
#include "OrionRoute.h"
#include "OrionDuty.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "EconomyServiceSubsystem.h"
#include "Engine/GameInstance.h"
#include "../../../EconomyServer/include/ssw/crew_routines.hpp"
#include "Components/ChildActorComponent.h"

#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "../StarshatterWarsCharacter.h"

namespace
{
    constexpr double FlightDeckZ = -2034.1747;
    constexpr double MezzanineZ = FlightDeckZ + 1800.0;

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

    bool bRecorded = false;
    TArray<FVector> RoutePoints = MakePatrol(Side, Duty);
#if !UE_BUILD_SHIPPING && !UE_SERVER
    // Opt-in rehearsal. Keep assigned watches and the regular route on invalid recordings.
    FString Take;
    if (Duty==EOrionCrewRoute::Deck11 && Side>0 && World->GetNetMode()==NM_Standalone &&
        FParse::Value(FCommandLine::Get(),TEXT("OrionPatrolRoute="),Take))
    {
        TArray<FVector> Recorded;
        if (OrionRoute::Patrol(Take,Recorded))
        {
            bRecorded = true;
            RoutePoints=MoveTemp(Recorded);
            UE_LOG(LogTemp,Display,TEXT("Rehearsing Orion patrol %s with %d waypoints"),*Take,RoutePoints.Num());
        }
    }
#endif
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

    if (!Crew->UseOrionCrewAppearance())
    {
        Crew->Destroy();
        return nullptr;
    }

    auto* Appearance = FindObjectFast<UChildActorComponent>(Crew, TEXT("OrionPilotAppearance"));
    if (!Appearance || !Appearance->GetChildActor() ||
        !OrionDutyCrew::Dress(*Appearance->GetChildActor(), Duty == EOrionCrewRoute::Deck12))
    {
        Crew->Destroy();
        return nullptr;
    }

    auto* Posting = NewObject<UOrionDuty>(Crew);
    Posting->Department = Duty == EOrionCrewRoute::Deck12 ? TEXT("Engineering") : TEXT("Security");
    Crew->AddInstanceComponent(Posting);
    Posting->RegisterComponent();

    auto* Patrol = NewObject<UOrionCrewPatrolComponent>(Crew);
    Crew->AddInstanceComponent(Patrol);
    Patrol->Post = int32(Duty) * 2 + (Side > 0. ? 1 : 0);
    Patrol->Frame = &DeckFrame;
    Patrol->bRehearsing = bRecorded;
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
            // Resolve once per arrival. Never query the service in the movement loop.
            if (Wait == 0.f)
            {
                FString Activity;
                auto* GI = GetWorld()->GetGameInstance();
                const auto* Service = GI ? GI->GetSubsystem<UEconomyServiceSubsystem>() : nullptr;
                // A remote universe still on the previous OOB may publish the old registry.
                if (!Service || (!Service->ReadCrewDuty(TEXT("Alliance/6"), Post, Activity, DutySeconds) &&
                                 !Service->ReadCrewDuty(TEXT("Alliance/69"), Post, Activity, DutySeconds)))
                {
                    for (int32 Relief = 0; Relief < 3; ++Relief)
                    {
                        const auto Duty = ssw::crew::plan(int64(GetWorld()->GetTimeSeconds()), Post, Relief, false);
                        if (!Duty.onDuty) continue;
                        Activity = UTF8_TO_TCHAR(ssw::crew::names[static_cast<unsigned>(Duty.activity)]);
                        DutySeconds = float(Duty.dwell);
                        break;
                    }
                }
                if (!CurrentDuty.IsNone()) Crew.Tags.Remove(CurrentDuty);
                CurrentDuty = FName(*(TEXT("Watch.") + Activity));
                Crew.Tags.AddUnique(CurrentDuty);
            }
            Wait += DeltaTime;
            if (Wait < DutySeconds)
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
    if (bRehearsing && GetWorld()->SweepTestByObjectType(Crew.GetActorLocation(),
        Crew.GetActorLocation() + Heading * 90., FQuat::Identity, FCollisionObjectQueryParams(ECC_Pawn),
        FCollisionShape::MakeSphere(Crew.GetCapsuleComponent()->GetScaledCapsuleRadius()), Query))
        return;
    FHitResult Floor;
    if (GetWorld()->LineTraceSingleByChannel(Floor, LookAhead + FVector(0, 0, 65),
        LookAhead - FVector(0, 0, 65), ECC_Pawn, Query) && Floor.ImpactNormal.Z >= .7)
        Crew.AddMovementInput(Heading, 1.f, true);
}
