#pragma once
#include "CoreMinimal.h"

namespace TransportDefense
{
    // Bias only the steering direction. Never replace the destination or the
    // distance used for gate, escort and cargo transfer checks.
    inline FVector Course(FVector Route, FVector Danger, double Pressure)
    {
        const double Range=Route.Size();
        if (Range<=3000. || Pressure<=0. || Danger.IsNearlyZero()) return Route;
        const FVector Axis=Route/Range;
        FVector Side=FVector::VectorPlaneProject(-Danger.GetSafeNormal(),Axis);
        if (Side.SizeSquared()<.01)
            Side=FVector::CrossProduct(Axis,FMath::Abs(Axis.Y)<.9 ? FVector(0,1,0) : FVector(1,0,0));
        const double Weight=FMath::Clamp(Pressure,0.,1.)*FMath::SmoothStep(3000.,7000.,Range);
        return (Axis+Side.GetSafeNormal()*(Weight*.55)).GetSafeNormal()*Range;
    }
}
