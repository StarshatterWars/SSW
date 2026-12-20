#pragma once
#include "Ship.h"
#include "WeaponDesign.h"

inline double TurretYawStep(double Current, double Desired, double Limit)
{
    const double Delta = FMath::FindDeltaAngleRadians(Current,Desired);
    return FMath::UnwindRadians(Current+FMath::Clamp(Delta,-Limit,Limit));
}

// Legacy mount coordinates are right/up/forward. The deck plane rolls with the
// hull. Equatorial mounts have no side and retain their authored firing basket.
inline bool InsideDeckArc(const Ship* Hull, const WeaponDesign* Design, double Height, const FVector& Direction)
{
    if (!Hull || !Design || !Design->turret.length() || Hull->IsGroundUnit() || Height == 0.) return true;
    const double Pitch = FVector::DotProduct(Direction,Hull->GetCam().vup());
    return Height > 0. ? Pitch >= -1.e-7 : Pitch <= 1.e-7;
}
