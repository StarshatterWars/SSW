#include "OrionRangeTarget.h"

#include "Components/BoxComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Curves/CurveFloat.h"
#include "Engine/HitResult.h"
#include "Engine/StaticMesh.h"

AOrionRangeTarget::AOrionRangeTarget()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = false;

    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("RailOrigin")));
    TargetMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("TargetMesh"));
    TargetMesh->SetupAttachment(GetRootComponent());
    TargetMesh->SetMobility(EComponentMobility::Movable);
    TargetPlate = CreateDefaultSubobject<UBoxComponent>(TEXT("ScoringPlate"));
    TargetPlate->SetupAttachment(TargetMesh);
    TargetPlate->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    TargetPlate->SetCollisionResponseToAllChannels(ECR_Ignore);
    TargetPlate->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
    TargetPlate->SetGenerateOverlapEvents(false);
}

void AOrionRangeTarget::BeginPlay()
{
    Super::BeginPlay();

    if (const UStaticMesh* Mesh = TargetMesh->GetStaticMesh())
    {
        const FBoxSphereBounds Bounds = Mesh->GetBounds();
        TargetPlate->SetRelativeLocation(Bounds.Origin);
        TargetPlate->SetBoxExtent(Bounds.BoxExtent.ComponentMax(FVector(1.0)));
        TargetMesh->SetCollisionResponseToChannel(ECC_Visibility, ECR_Ignore);
        TargetPlate->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    }
    RetrievedLocation = TargetMesh->GetRelativeLocation();
    bDeployRequested = bStartsDeployed;
    TravelProgress = bStartsDeployed ? 1.0f : 0.0f;
    UpdateTargetPosition();
}

void AOrionRangeTarget::SetTargetDeployed(bool bDeployed)
{
    bDeployRequested = bDeployed;
    SetActorTickEnabled(TravelProgress != (bDeployRequested ? 1.0f : 0.0f));
}

void AOrionRangeTarget::ToggleTargetRetrieval()
{
    SetTargetDeployed(!bDeployRequested);
}

void AOrionRangeTarget::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);

    const float Destination = bDeployRequested ? 1.0f : 0.0f;
    const float ProgressPerSecond = 1.0f / FMath::Max(TravelSeconds, 0.01f);
    TravelProgress = FMath::FInterpConstantTo(TravelProgress, Destination, DeltaSeconds, ProgressPerSecond);
    UpdateTargetPosition();

    if (TravelProgress == Destination)
    {
        SetActorTickEnabled(false);
    }
}

void AOrionRangeTarget::UpdateTargetPosition()
{
    float Position = TravelProgress;
    if (TravelCurve && TravelProgress > 0.0f && TravelProgress < 1.0f)
    {
        Position = FMath::Clamp(TravelCurve->GetFloatValue(TravelProgress), 0.0f, 1.0f);
    }

    TargetMesh->SetRelativeLocation(RetrievedLocation + DeployedOffset * Position);
}

int32 AOrionRangeTarget::GetHitPoints(const FHitResult& Impact) const
{
    if (Impact.GetComponent() != TargetMesh.Get() && Impact.GetComponent() != TargetPlate.Get())
    {
        return 0;
    }

    const FVector Delta = TargetMesh->GetComponentTransform().InverseTransformPosition(Impact.ImpactPoint) - Bullseye;
    const double RadiusFraction = FVector2D(Delta.Y, Delta.Z).Size() / FMath::Max(OuterRingRadius, 1.0f);
    if (RadiusFraction > 1.0)
    {
        return 1;
    }

    return FMath::Clamp(10 - FMath::FloorToInt(RadiusFraction * 10.0), 1, 10);
}

AOrionRangeRetrievalButton::AOrionRangeRetrievalButton()
{
    ButtonMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("ButtonMesh"));
    SetRootComponent(ButtonMesh);
    ButtonMesh->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    ButtonMesh->SetCollisionResponseToAllChannels(ECR_Ignore);
    ButtonMesh->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
}

bool AOrionRangeRetrievalButton::CanPress() const
{
    return IsValid(LaneTarget);
}

bool AOrionRangeRetrievalButton::Press()
{
    if (!CanPress())
    {
        return false;
    }

    LaneTarget->ToggleTargetRetrieval();
    return true;
}
