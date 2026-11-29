#include "FlightDeckShield.h"

#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace
{
    constexpr float RippleDuration = 0.85f;
    const FName PulseName(TEXT("PassagePulse"));
    const FName CenterName(TEXT("PassageCenter"));
    const FName ProgressName(TEXT("PassageProgress"));
}

AFlightDeckShield::AFlightDeckShield()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = false;
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Opening")));
    Surface = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("ShieldSurface"));
    Surface->SetupAttachment(RootComponent);
    Surface->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Surface->SetGenerateOverlapEvents(false);
    Surface->SetCastShadow(false);
    Surface->SetVisibility(false);
}

void AFlightDeckShield::ConfigureOpening(UStaticMesh* Mesh, UMaterialInterface* Material, FVector2D Extent)
{
    Surface->SetStaticMesh(Mesh);
    Surface->SetMaterial(0, Material);
    Surface->SetRelativeRotation(FRotator(0.0, 0.0, 90.0));
    ResizeOpening(Extent);
}

void AFlightDeckShield::ResizeOpening(FVector2D Extent)
{
    HalfOpening = Extent;
    Surface->SetRelativeScale3D(FVector(Extent.X / 50.0, Extent.Y / 50.0, 1.0));
}

bool AFlightDeckShield::CheckPassage(FVector PreviousLocal, FVector CurrentLocal)
{
    if (PreviousLocal.ContainsNaN() || CurrentLocal.ContainsNaN() ||
        (PreviousLocal.Y < 0.0) == (CurrentLocal.Y < 0.0) ||
        HalfOpening.X <= 0.0 || HalfOpening.Y <= 0.0 ||
        FMath::Abs(PreviousLocal.Y - CurrentLocal.Y) > 40000.0)
    {
        return false;
    }

    const double Fraction = PreviousLocal.Y / (PreviousLocal.Y - CurrentLocal.Y);
    const FVector Crossing = FMath::Lerp(PreviousLocal, CurrentLocal, Fraction);
    if (FMath::Abs(Crossing.X) > HalfOpening.X || FMath::Abs(Crossing.Z) > HalfOpening.Y)
        return false;

    if (!RippleMaterial)
        RippleMaterial = Surface->CreateDynamicMaterialInstance(0);
    if (!RippleMaterial)
        return false;

    const float U = static_cast<float>(0.5 + Crossing.X / (2.0 * HalfOpening.X));
    const float V = static_cast<float>(0.5 - Crossing.Z / (2.0 * HalfOpening.Y));
    RippleMaterial->SetVectorParameterValue(CenterName, FLinearColor(U, V, 0.0f, 0.0f));
    RippleMaterial->SetScalarParameterValue(PulseName, 1.0f);
    RippleMaterial->SetScalarParameterValue(ProgressName, 0.0f);
    TimeSincePassage = 0.0f;
    Surface->SetVisibility(true);
    SetActorTickEnabled(true);
    return true;
}

void AFlightDeckShield::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    TimeSincePassage += DeltaSeconds;
    const float Progress = FMath::Min(1.0f, TimeSincePassage / RippleDuration);
    RippleMaterial->SetScalarParameterValue(ProgressName, Progress);
    RippleMaterial->SetScalarParameterValue(PulseName, 1.0f - Progress);
    if (Progress == 1.0f)
    {
        Surface->SetVisibility(false);
        SetActorTickEnabled(false);
    }
}
