#include "../StarshatterWarsCharacter.h"
#include "OrionMoverComponent.h"

#include "Animation/AnimSequence.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/PackageName.h"

namespace
{
const FName OrionTraversalPose(TEXT("OrionTraversal"));
}

void AStarshatterWarsCharacter::JumpOrTraverse()
{
    if (!BeginOrionTraversal())
        Jump();
}

bool AStarshatterWarsCharacter::BeginOrionTraversal()
{
    if (!bUseOrionWalkCamera || !IsLocallyControlled() || IsMoveInputIgnored()
        || bOrionCrouchHeld || bIsCrouched || (OrionMover && OrionMover->IsCrouching())
        || !GetActivePoseAction().IsNone() || !GetCharacterMovement()->IsMovingOnGround())
        return false;

    const FVector Forward = GetControlRotation().Vector().GetSafeNormal2D();
    if (FVector::DotProduct(GetLastMovementInputVector(), Forward) < .55)
        return false;

    const UCapsuleComponent* Capsule = GetCapsuleComponent();
    const double HalfHeight = Capsule->GetScaledCapsuleHalfHeight();
    const double Radius = Capsule->GetScaledCapsuleRadius();
    const FVector Up = FVector::UpVector;
    const FVector Feet = GetActorLocation() - Up * HalfHeight;
    const ECollisionChannel Channel = Capsule->GetCollisionObjectType();
    FCollisionQueryParams Query(SCENE_QUERY_STAT(OrionTraversalProbe), false, this);
    const FVector WallProbe = Feet + Up * 38.0;
    FHitResult Wall;
    if (!GetWorld()->LineTraceSingleByChannel(Wall, WallProbe, WallProbe + Forward * (Radius + 65.0), Channel, Query)
        || FVector::DotProduct(Wall.ImpactNormal, Forward) > -.65)
        return false;

    const auto FindFloor = [this, Channel, &Query, Up](const FVector& Point, FHitResult& Floor)
    {
        return GetWorld()->LineTraceSingleByChannel(Floor, Point + Up * 150.0, Point - Up * 15.0, Channel, Query)
            && GetCharacterMovement()->IsWalkable(Floor);
    };

    const FVector Near = FVector(Wall.ImpactPoint.X, Wall.ImpactPoint.Y, Feet.Z) + Forward * (Radius + 10.0);
    FHitResult UpperFloor;
    if (!FindFloor(Near, UpperFloor))
        return false;

    const double ObstacleHeight = UpperFloor.ImpactPoint.Z - Feet.Z;
    if (ObstacleHeight < 42.0 || ObstacleHeight > 125.0)
        return false;

    FHitResult FarFloor;
    const bool bVault = ObstacleHeight <= 82.0 && FindFloor(Near + Forward * (2.0 * Radius + 30.0), FarFloor)
        && FMath::Abs(FarFloor.ImpactPoint.Z - Feet.Z) < 25.0;
    const FVector End = (bVault ? FarFloor.ImpactPoint : UpperFloor.ImpactPoint) + Up * (HalfHeight + 3.0);

    const FVector Start = GetActorLocation();
    const double ClearZ = UpperFloor.ImpactPoint.Z + HalfHeight + 8.0;
    const FVector Rise(Start.X, Start.Y, ClearZ);
    const FVector Cross(End.X, End.Y, ClearZ);
    const FCollisionShape Shape = FCollisionShape::MakeCapsule(Radius, HalfHeight);
    const auto Blocks = [this, &Shape, Channel, &Query](const FVector& From, const FVector& To)
    {
        return GetWorld()->SweepTestByChannel(From, To, FQuat::Identity, Channel, Shape, Query);
    };
    if (Blocks(Start, Rise) || Blocks(Rise, Cross) || Blocks(Cross, End))
        return false;

    const TCHAR* Package = bVault ? TEXT("/Game/Orion/Movement/Traversal/AS_OrionVault")
        : TEXT("/Game/Orion/Movement/Traversal/AS_OrionMantle");
    if (!FPackageName::DoesPackageExist(Package))
        return false;
    const TCHAR* AssetName = bVault ? TEXT("AS_OrionVault") : TEXT("AS_OrionMantle");
    UAnimSequence* Clip = LoadObject<UAnimSequence>(nullptr, *FString::Printf(TEXT("%s.%s"), Package, AssetName));
    if (!Clip || !BeginPoseAction(OrionTraversalPose, Clip, GetMesh()->GetComponentTransform()))
        return false;

    OrionTraversalStart = Start;
    OrionTraversalTop = Rise;
    OrionTraversalEnd = End;
    OrionTraversalElapsed = 0.f;
    OrionTraversalDuration = FMath::Max(.1f, Clip->GetPlayLength());
    return true;
}

void AStarshatterWarsCharacter::UpdateOrionTraversal(float DeltaTime)
{
    if (GetActivePoseAction() != OrionTraversalPose || OrionTraversalDuration <= 0.f)
        return;

    OrionTraversalElapsed = FMath::Min(OrionTraversalElapsed + DeltaTime, OrionTraversalDuration);
    const float Alpha = OrionTraversalElapsed / OrionTraversalDuration;
    const FVector Cross(OrionTraversalEnd.X, OrionTraversalEnd.Y, OrionTraversalTop.Z);
    FVector Target;
    if (Alpha < .32f)
        Target = FMath::Lerp(OrionTraversalStart, OrionTraversalTop, FMath::SmoothStep(0.f, .32f, Alpha));
    else if (Alpha < .80f)
        Target = FMath::Lerp(OrionTraversalTop, Cross, FMath::SmoothStep(.32f, .80f, Alpha));
    else
        Target = FMath::Lerp(Cross, OrionTraversalEnd, FMath::SmoothStep(.80f, 1.f, Alpha));

    FHitResult Obstacle;
    SetActorLocation(Target, true, &Obstacle);
    if (Obstacle.bBlockingHit || Alpha >= 1.f)
    {
        OrionTraversalDuration = 0.f;
        EndPoseAction();
        GetCharacterMovement()->SetMovementMode(MOVE_Falling);
    }
}
