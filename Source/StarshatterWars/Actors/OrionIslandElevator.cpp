#include "OrionIslandElevator.h"

#include "Components/BoxComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "TimerManager.h"

AOrionIslandElevator::AOrionIslandElevator()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = false;
    PrimaryActorTick.TickGroup = TG_PrePhysics;

    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Shaft")));
    Platform = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Platform"));
    Platform->SetupAttachment(GetRootComponent());
    Platform->SetMobility(EComponentMobility::Movable);
    Platform->SetCollisionProfileName(TEXT("BlockAllDynamic"));

    UpperGate = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("UpperGate"));
    UpperGate->SetupAttachment(GetRootComponent());
    UpperGate->SetMobility(EComponentMobility::Movable);
    UpperGate->SetCollisionProfileName(TEXT("BlockAllDynamic"));

    Boarding = CreateDefaultSubobject<UBoxComponent>(TEXT("Boarding"));
    Boarding->SetupAttachment(Platform);
    Boarding->SetRelativeLocation(FVector(0.0, 0.0, 120.0));
    Boarding->InitBoxExtent(FVector(105.0, 100.0, 125.0));

    LowerCall = CreateDefaultSubobject<UBoxComponent>(TEXT("LowerCall"));
    LowerCall->SetupAttachment(GetRootComponent());
    LowerCall->SetRelativeLocation(FVector(260.0, 0.0, 110.0));
    LowerCall->InitBoxExtent(FVector(60.0, 135.0, 115.0));

    UpperCall = CreateDefaultSubobject<UBoxComponent>(TEXT("UpperCall"));
    UpperCall->SetupAttachment(GetRootComponent());
    UpperCall->InitBoxExtent(FVector(60.0, 135.0, 115.0));

    for (UBoxComponent* Zone : { Boarding.Get(), LowerCall.Get(), UpperCall.Get() })
    {
        Zone->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        Zone->SetCollisionResponseToAllChannels(ECR_Ignore);
        Zone->SetCollisionResponseToChannel(ECC_Pawn, ECR_Overlap);
        Zone->SetGenerateOverlapEvents(true);
    }
}

void AOrionIslandElevator::BeginPlay()
{
    Super::BeginPlay();
    // The trigger's extents are in shaft coordinates, independent of platform scale.
    Boarding->SetAbsolute(false, false, true);
    Boarding->SetWorldScale3D(FVector::OneVector);
    Boarding->SetRelativeLocation(FVector(0.0, 0.0, 120.0 / Platform->GetRelativeScale3D().Z));
    UpperCall->SetRelativeLocation(FVector(260.0, 0.0, TravelCentimeters + 110.0));
    for (UBoxComponent* Zone : { Boarding.Get(), LowerCall.Get(), UpperCall.Get() })
    {
        Zone->OnComponentBeginOverlap.AddDynamic(this, &AOrionIslandElevator::OnPawnEntered);
    }
    UpdateGate();
}

void AOrionIslandElevator::OnPawnEntered(UPrimitiveComponent* Zone, AActor* Other,
    UPrimitiveComponent*, int32, bool, const FHitResult&)
{
    ACharacter* Character = Cast<ACharacter>(Other);
    if (!Character || !Character->IsPlayerControlled() || bMoving)
        return;

    if (Zone == Boarding)
    {
        BoardingCharacter = Character;
        GetWorldTimerManager().SetTimer(BoardingTimer, this, &AOrionIslandElevator::StartBoardedRide, .65f);
    }
    else if (!Boarding->IsOverlappingActor(Character) &&
             ((Zone == UpperCall && !bAtUpper) || (Zone == LowerCall && bAtUpper)))
    {
        MoveTo(Zone == UpperCall);
    }
}

void AOrionIslandElevator::StartBoardedRide()
{
    const ACharacter* Character = BoardingCharacter.Get();
    if (!bMoving && Character && Character->GetMovementBase() == Platform)
        MoveTo(!bAtUpper);
}

void AOrionIslandElevator::MoveTo(bool bUpper)
{
    GetWorldTimerManager().ClearTimer(BoardingTimer);
    bTargetUpper = bUpper;
    bMoving = true;
    UpdateGate();
    SetActorTickEnabled(true);
}

void AOrionIslandElevator::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    FVector Location = Platform->GetRelativeLocation();
    const float Destination = bTargetUpper ? TravelCentimeters : 0.0f;
    Location.Z = FMath::FInterpConstantTo(Location.Z, Destination, DeltaSeconds, SpeedCentimeters);
    Platform->SetRelativeLocation(Location);
    if (FMath::IsNearlyEqual(Location.Z, Destination, .01))
    {
        bAtUpper = bTargetUpper;
        bMoving = false;
        SetActorTickEnabled(false);
        UpdateGate();
    }
}

void AOrionIslandElevator::UpdateGate()
{
    const bool bOpen = bAtUpper && !bMoving;
    UpperGate->SetVisibility(!bOpen);
    UpperGate->SetCollisionEnabled(bOpen ? ECollisionEnabled::NoCollision : ECollisionEnabled::QueryAndPhysics);
}
