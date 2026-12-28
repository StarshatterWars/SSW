#pragma once
#include "CoreMinimal.h"

namespace SurfaceIce
{
    // Gameplay thickness in metres. Smooth the thermal history at water level,
    // not at the aircraft, and use separate freeze points for fresh/salt water.
    struct FState
    {
        double Thickness=0.;
        double LastTime=0.;
        bool Initialized=false;
        bool Solid=false;
        void Update(double Now,double AirC,bool Salt)
        {
            const double Cold=(Salt ? -1.8 : 0.)-AirC;
            if (!Initialized || Now<LastTime)
            {
                Thickness=FMath::Clamp((Cold-2.)*.018,0.,.42);
                Initialized=true;
                Solid=false;
            }
            const double Days=FMath::Clamp((Now-LastTime)/86400.,0.,7.);
            if (Cold>0.)
                Thickness=FMath::Min(.80,FMath::Sqrt(Thickness*Thickness+.0008*Cold*Days));
            else
                Thickness=FMath::Max(0.,Thickness+.006*Cold*Days);
            Solid=Thickness>=(Solid ? .08 : .12);
            LastTime=Now;
        }
    };

    inline bool Wet(double Soil,double Level,bool Native)
    {
        return FMath::IsFinite(Soil) && FMath::IsFinite(Level) &&
            (Native ? FMath::Abs(Soil-Level)<.001 : Soil<Level-.05);
    }
}
