#pragma once

#include "GameFramework/Character.h"

// Measure displacement in the support frame, including rotating lift platforms.
struct FOrionDeckMotion
{
    TWeakObjectPtr<UObject> Base;
    FName Bone;
    FVector Last = FVector::ZeroVector;
    FVector LastSurfaceVelocity = FVector::ZeroVector;
    bool bReady = false;
    bool bHaveVelocity = false;
    double SideLoad = 0.;

    double Sample(const ACharacter& Walker, const FVector& WorldPosition, float DeltaSeconds)
    {
        const auto* Support = Walker.GetMovementBaseInterfaceData();
        const FName CurrentBone = Walker.GetBasedMovement().BoneName;
        FVector Origin;
        FQuat Rotation;
        const bool bBased = Walker.GetMovementBaseObject() && Support &&
            MovementBaseUtility::GetMovementBaseTransform(Support, CurrentBone, Origin, Rotation);
        return Measure(bBased ? Walker.GetMovementBaseObject() : nullptr, CurrentBone,
            bBased ? FTransform(Rotation, Origin) : FTransform::Identity,
            WorldPosition, Walker.GetActorRightVector(), DeltaSeconds);
    }

    double Measure(UObject* Object, FName CurrentBone, const FTransform& Frame,
                   const FVector& Position, const FVector& Right, double Dt)
    {
        const FVector Local = Frame.InverseTransformPositionNoScale(Position);
        const bool bContinuous = bReady && !Base.IsStale() && Base.Get() == Object && Bone == CurrentBone &&
            Dt > UE_SMALL_NUMBER && Dt < .25 && FVector::DistSquared(Local, Last) < FMath::Square(250.);
        const double Distance = bContinuous ? FVector::Dist2D(Local, Last) : 0.;
        SideLoad = 0.;
        if (bContinuous && Object)
        {
            const FVector Surface = (Frame.TransformPositionNoScale(Last) - LastWorld) / Dt;
            if (bHaveVelocity && Surface.SizeSquared() < FMath::Square(2500.))
                SideLoad = FVector::DotProduct(Surface - LastSurfaceVelocity, Right) / Dt;
            LastSurfaceVelocity = Surface;
            bHaveVelocity = Surface.SizeSquared() < FMath::Square(2500.);
        }
        else bHaveVelocity = false;
        LastWorld = Position;
        Base = Object;
        Bone = CurrentBone;
        Last = Local;
        bReady = true;
        return Distance;
    }
private:
    FVector LastWorld = FVector::ZeroVector;
};
