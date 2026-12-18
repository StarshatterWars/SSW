#include "OrionIslandElevator.h"

#include "Components/BoxComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"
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
    Platform->ComponentTags.AddUnique(TEXT("OrionLiftFrame"));
    Platform->SetMobility(EComponentMobility::Movable);
    Platform->SetCollisionProfileName(TEXT("BlockAllDynamic"));

    UpperGate = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("UpperGate"));
    UpperGate->SetupAttachment(GetRootComponent());
    UpperGate->SetMobility(EComponentMobility::Movable);
    UpperGate->SetCollisionProfileName(TEXT("BlockAllDynamic"));

    LowerGate = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("LowerGate"));
    CabinDoorPort = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("CabinDoorPort"));
    CabinDoorStarboard = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("CabinDoorStarboard"));
    for (UStaticMeshComponent* Mesh : { LowerGate.Get(), CabinDoorPort.Get(), CabinDoorStarboard.Get() })
    {
        Mesh->SetupAttachment(GetRootComponent());
        Mesh->SetMobility(EComponentMobility::Movable);
        Mesh->SetCollisionProfileName(TEXT("BlockAllDynamic"));
    }

    Boarding = CreateDefaultSubobject<UBoxComponent>(TEXT("Boarding"));
    Boarding->SetupAttachment(Platform);
    Boarding->SetRelativeLocation(FVector(0.0, 0.0, 120.0));
    Boarding->InitBoxExtent(FVector(105.0, 100.0, 125.0));

    LowerCall = CreateDefaultSubobject<UBoxComponent>(TEXT("LowerCall"));
    LowerCall->SetupAttachment(GetRootComponent());
    LowerCall->SetRelativeLocation(FVector(335.0, 0.0, 110.0));
    LowerCall->InitBoxExtent(FVector(135.0, 220.0, 115.0));

    UpperCall = CreateDefaultSubobject<UBoxComponent>(TEXT("UpperCall"));
    UpperCall->SetupAttachment(GetRootComponent());
    UpperCall->InitBoxExtent(FVector(135.0, 220.0, 115.0));

    LowerCallLabel = CreateDefaultSubobject<UTextRenderComponent>(TEXT("LowerCallButton"));
    UpperCallLabel = CreateDefaultSubobject<UTextRenderComponent>(TEXT("UpperCallButton"));
    for (UTextRenderComponent* Label : { LowerCallLabel.Get(), UpperCallLabel.Get() })
    {
        Label->SetupAttachment(GetRootComponent());
        Label->SetText(FText::GetEmpty());
        Label->SetWorldSize(11.f);
        Label->SetHorizontalAlignment(EHTA_Center);
        Label->SetTextRenderColor(FColor(144, 221, 255));
        Label->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Label->SetCastShadow(false);
    }

    Boarding->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    Boarding->SetCollisionResponseToAllChannels(ECR_Ignore);
    Boarding->SetCollisionResponseToChannel(ECC_Pawn, ECR_Overlap);
    Boarding->SetGenerateOverlapEvents(true);
    LowerCall->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    UpperCall->SetCollisionEnabled(ECollisionEnabled::NoCollision);
}

void AOrionIslandElevator::Configure(const FOrionLiftPlacement& Placement)
{
    UStaticMeshComponent* Mechanism[] = { Platform, LowerGate, UpperGate, CabinDoorPort, CabinDoorStarboard };
    if (Placement.Mechanism.Num() != UE_ARRAY_COUNT(Mechanism))
        return;

    TravelCentimeters = Placement.Travel;
    SpeedCentimeters = Placement.Speed;
    const auto Apply = [](UStaticMeshComponent& Component, const FOrionLiftPart& Part)
    {
        Component.SetStaticMesh(Part.Mesh);
        Component.SetMaterial(0, Part.Material);
        Component.SetRelativeTransform(Part.Transform);
        Component.SetCollisionEnabled(Part.bCollision ? ECollisionEnabled::QueryOnly : ECollisionEnabled::NoCollision);
        Component.SetCollisionResponseToAllChannels(ECR_Ignore);
        Component.SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
    };
    for (int32 Index = 0; Index < Placement.Mechanism.Num(); ++Index)
        Apply(*Mechanism[Index], Placement.Mechanism[Index]);
    for (const FOrionLiftPart& Part : Placement.Cabin)
    {
        auto* Mesh = NewObject<UStaticMeshComponent>(this);
        Mesh->SetupAttachment(Platform);
        Mesh->SetMobility(EComponentMobility::Movable);
        Apply(*Mesh, Part);
        Mesh->RegisterComponent();
    }
}

void AOrionIslandElevator::BeginPlay()
{
    Super::BeginPlay();
    // The trigger's extents are in shaft coordinates, independent of platform scale.
    Boarding->SetAbsolute(false, false, true);
    Boarding->SetWorldScale3D(FVector::OneVector);
    Boarding->SetRelativeLocation(FVector(0.0, 0.0, 120.0 / Platform->GetRelativeScale3D().Z));
    UpperCall->SetRelativeLocation(FVector(335.0, 0.0, TravelCentimeters + 110.0));
    if (UsesAutomaticBoarding())
    {
        for (UTextRenderComponent* Label : { LowerCallLabel.Get(), UpperCallLabel.Get() })
        {
            const double Height = (Label == UpperCallLabel ? TravelCentimeters : 0.0) + 158.0;
            Label->SetRelativeLocation(FVector(207, 188, Height));
            AddControlPanel(GetRootComponent(), FVector(200, 188, Height), FVector2D(150, 34));
        }
    }
    Boarding->OnComponentBeginOverlap.AddDynamic(this, &AOrionIslandElevator::OnPawnEntered);
    UpdateCabinDoors();
    UpdateLandingGates();
}

void AOrionIslandElevator::AddControlPanel(USceneComponent* Parent, const FVector& Center, const FVector2D& Size)
{
    auto* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    auto* DisplayMaterial = LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingLocatorDisplay.M_OrionWayfindingLocatorDisplay"));
    const FVector ParentScale = Parent == Platform ? Platform->GetRelativeScale3D() : FVector::OneVector;
    const auto AddPart = [this, Parent, Cube, &ParentScale](const TCHAR* Name,
        const FVector& Position, const FVector& Dimensions, UMaterialInterface* Material)
    {
        auto* Part = NewObject<UStaticMeshComponent>(this, MakeUniqueObjectName(this,
            UStaticMeshComponent::StaticClass(), FName(Name)));
        Part->SetupAttachment(Parent);
        Part->SetMobility(EComponentMobility::Movable);
        Part->SetStaticMesh(Cube);
        Part->SetMaterial(0, Material);
        Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Part->SetCastShadow(false);
        Part->SetRelativeLocation(Position / ParentScale);
        Part->SetRelativeScale3D(Dimensions / ParentScale / 100.0);
        Part->RegisterComponent();
    };
    AddPart(TEXT("LiftControlHousing"), Center, FVector(8, Size.X, Size.Y), UpperGate->GetMaterial(0));
    AddPart(TEXT("LiftControlFace"), Center + FVector(4, 0, 0),
        FVector(2, Size.X - 8, Size.Y - 8), DisplayMaterial);
}

bool AOrionIslandElevator::CallFromLanding(const ACharacter& Character, bool bExecute)
{
    const auto ContainsCaller = [&Character](const UBoxComponent& CallZone)
    {
        const FVector Extent = CallZone.GetUnscaledBoxExtent();
        const FVector LocalPosition = CallZone.GetComponentTransform().InverseTransformPosition(Character.GetActorLocation());
        return FBox(-Extent, Extent).IsInsideOrOn(LocalPosition);
    };
    const bool bUpper = ContainsCaller(*UpperCall);
    if (Character.GetMovementBaseObject() == Platform || (!bUpper && !ContainsCaller(*LowerCall)))
        return false;

    if (!bExecute)
        return true;
    if (Phase == EPhase::Idle && bAtUpper != bUpper)
        MoveTo(bUpper);
    return true;
}

void AOrionIslandElevator::OnPawnEntered(UPrimitiveComponent* Zone, AActor* Other,
    UPrimitiveComponent*, int32, bool, const FHitResult&)
{
    ACharacter* Character = Cast<ACharacter>(Other);
    if (!UsesAutomaticBoarding() || !Character || !Character->IsPlayerControlled())
        return;

    if (Zone == Boarding && (Phase == EPhase::Idle || Phase == EPhase::Opening))
    {
        BoardingCharacter = Character;
        if (Phase == EPhase::Idle)
            GetWorldTimerManager().SetTimer(BoardingTimer, this, &AOrionIslandElevator::StartBoardedRide, .65f);
    }
}

void AOrionIslandElevator::StartBoardedRide()
{
    const ACharacter* Character = BoardingCharacter.Get();
    if (Phase != EPhase::Idle || !Character || !Boarding->IsOverlappingActor(Character))
    {
        BoardingCharacter.Reset();
        return;
    }

    if (Character->GetMovementBaseObject() == Platform)
        MoveTo(!bAtUpper);
    else
        // The trigger can overlap the approach before the pawn steps onto the platform.
        GetWorldTimerManager().SetTimer(BoardingTimer, this, &AOrionIslandElevator::StartBoardedRide, .1f);
}

void AOrionIslandElevator::MoveTo(bool bUpper)
{
    GetWorldTimerManager().ClearTimer(BoardingTimer);
    BoardingCharacter.Reset();
    bTargetUpper = bUpper;
    Phase = EPhase::Closing;
    SetActorTickEnabled(true);
}

void AOrionIslandElevator::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);

    constexpr float DoorSpeed = 2.0f;
    switch (Phase)
    {
    case EPhase::Closing:
        DoorOpenFraction = FMath::FInterpConstantTo(DoorOpenFraction, 0.0f, DeltaSeconds, DoorSpeed);
        if (DoorOpenFraction == 0.0f)
        {
            Phase = EPhase::Traveling;
            UpdateLandingGates();
        }
        break;
    case EPhase::Traveling:
    {
        FVector Location = Platform->GetRelativeLocation();
        const float Destination = GetDestinationHeight();
        Location.Z = FMath::FInterpConstantTo(Location.Z, Destination, DeltaSeconds, SpeedCentimeters);
        Platform->SetRelativeLocation(Location);
        if (FMath::IsNearlyEqual(Location.Z, Destination, .01))
        {
            bAtUpper = bTargetUpper;
            Phase = EPhase::Opening;
            UpdateLandingGates();
        }
        break;
    }
    case EPhase::Opening:
        DoorOpenFraction = FMath::FInterpConstantTo(DoorOpenFraction, 1.0f, DeltaSeconds, DoorSpeed);
        if (DoorOpenFraction == 1.0f)
        {
            Phase = EPhase::Idle;
            if (BoardingCharacter.IsValid())
                GetWorldTimerManager().SetTimer(BoardingTimer, this, &AOrionIslandElevator::StartBoardedRide, .65f);
            SetActorTickEnabled(false);
        }
        break;
    case EPhase::Idle:
        break;
    }
    UpdateCabinDoors();
}

float AOrionIslandElevator::GetDestinationHeight() const
{
    return bTargetUpper ? TravelCentimeters : 0.0f;
}

void AOrionIslandElevator::UpdateCabinDoors()
{
    const double Y = FMath::Lerp(40.0, 123.0, static_cast<double>(DoorOpenFraction));
    const double Z = Platform->GetRelativeLocation().Z + 140.0;
    CabinDoorPort->SetRelativeLocation(FVector(184.0, -Y, Z));
    CabinDoorStarboard->SetRelativeLocation(FVector(184.0, Y, Z));
}

void AOrionIslandElevator::UpdateLandingGates()
{
    const auto SetGate = [](UStaticMeshComponent& Gate, bool bOpen)
    {
        Gate.SetVisibility(!bOpen);
        Gate.SetCollisionEnabled(bOpen ? ECollisionEnabled::NoCollision : ECollisionEnabled::QueryAndPhysics);
    };
    const bool bDocked = Phase != EPhase::Traveling;
    SetGate(*LowerGate, bDocked && !bAtUpper);
    SetGate(*UpperGate, bDocked && bAtUpper);
    LowerCallLabel->SetText(bDocked && !bAtUpper ? INVTEXT("LIFT HERE") : FText::GetEmpty());
    UpperCallLabel->SetText(bDocked && bAtUpper ? INVTEXT("LIFT HERE") : FText::GetEmpty());
}
