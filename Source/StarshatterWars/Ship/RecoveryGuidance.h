#pragma once
#include "CoreMinimal.h"
// Legacy FlightDeck::Orient lays four hoops at 1/4, 1/2, 3/4 and 1 of the
// end-to-start vector. These named cues identify the outer, middle and inner
// stations on that same final corridor; they do not redefine the AI route.
namespace RecoveryGuidance
{
    // Positive is above the assigned glide path. Project the carrier up vector
    // off the approach axis so roll, pitch and lateral offsets do not bias it.
    inline bool Ball(const FVector& Start,const FVector& End,const FVector& Up,
                     const FVector& Eye,double& Indication)
    {
        Indication=0.;
        const FVector Axis=Start-End;
        const double Length=Axis.Size();
        if(Length<1. || Eye.ContainsNaN()) return false;
        const FVector Out=Axis/Length;
        const FVector Vertical=FVector::VectorPlaneProject(Up,Out).GetSafeNormal();
        const double Range=FVector::DotProduct(Eye-End,Out);
        if(Vertical.IsNearlyZero() || Range<=0. || Range>Length*1.1) return false;
        const double Error=FVector::DotProduct(Eye-End,Vertical);
        // Full travel at one degree. Floor the denominator on short final.
        Indication=FMath::Clamp(Error/(FMath::Max(120.,Range)*.0174550649),-1.,1.);
        return true;
    }
    inline FVector Marker(const FVector& Start,const FVector& End,int32 Index)
    { const double Fraction=Index==0?1.0:Index==1?0.5:0.25;return End+(Start-End)*Fraction; }
    inline const TCHAR* Name(int32 Index) {return Index==0?TEXT("OUTER"):Index==1?TEXT("MIDDLE"):TEXT("INNER");}
}
