#include "SSWLegacyCameraViewActor.h"
#include "ZodiacShipActor.h"

#include "GameFramework/PlayerController.h"
#include "Math/RotationMatrix.h"
#include "Engine/World.h"

ASSWLegacyCameraViewActor::ASSWLegacyCameraViewActor()
{
    PrimaryActorTick.bCanEverTick = false;
}

void ASSWLegacyCameraViewActor::ActivateView(float BlendSeconds)
{
    if (UWorld* World = GetWorld())
    {
        if (APlayerController* PC = World->GetFirstPlayerController())
        {
            PC->bAutoManageActiveCameraTarget = false;
            PC->SetViewTargetWithBlend(this, FMath::Max(0.0f, BlendSeconds));
        }
    }
}

void ASSWLegacyCameraViewActor::ApplyLegacyView(
    const FVector& WorldPosition,
    const FVector& WorldForward,
    const FVector& WorldRight,
    const FVector& WorldUp,
    float NearClip)
{
    if (WorldPosition.ContainsNaN() || WorldForward.ContainsNaN() ||
        WorldRight.ContainsNaN() || WorldUp.ContainsNaN())
        return;

    const FVector Forward = WorldForward.GetSafeNormal();
    const FVector Up = (WorldUp - Forward * FVector::DotProduct(WorldUp, Forward)).GetSafeNormal();
    if (Forward.IsNearlyZero() || Up.IsNearlyZero())
        return;

    // Same view-basis conversion as the existing ASSWCameraManager bridge.
    // Keep the (X,Y,Z)->(Z,X,Y) simulation axis mapping in the runtime.
    CabinNearClip = NearClip;
    ZodiacFlightDeck.Reset();
    SetActorLocationAndRotation(WorldPosition,
        FRotationMatrix::MakeFromXZ(Forward, Up).Rotator());
}

void ASSWLegacyCameraViewActor::FollowZodiacFlightDeck(AZodiacShipActor* Cabin)
{
    ZodiacFlightDeck = Cabin;
}

void ASSWLegacyCameraViewActor::CalcCamera(float DeltaTime, FMinimalViewInfo& OutResult)
{
    Super::CalcCamera(DeltaTime, OutResult);
    if (const AZodiacShipActor* Cabin = ZodiacFlightDeck.Get())
    {
        // Evaluate in the same frame as rendering, after the ship visual moves.
        // A pose cached in the simulation tick can lag by one full frame.
        const FTransform View = Cabin->GetCinematicFlightDeckView();
        OutResult.Location = View.GetLocation();
        OutResult.Rotation = View.Rotator();
        OutResult.FOV = 78.f;
        OutResult.PerspectiveNearClipPlane = FMath::Max(.05f, static_cast<float>(View.GetScale3D().GetAbsMin()));
    }
    else if (CabinNearClip > 0.f)
        OutResult.PerspectiveNearClipPlane = CabinNearClip;
}
