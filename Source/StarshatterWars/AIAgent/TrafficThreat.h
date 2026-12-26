#pragma once
#include "Ship.h"
#include "SimShot.h"

namespace SSWTrafficThreat
{
    inline bool ActiveSeeker(SimShot& Shot, const SimRegion* Region)
    {
        if (!Region || !Shot.IsMissile() || Shot.GetLife()<=0) return false;
        auto* Object=Shot.SeekerAssignment();
        if (!Object || Object->GetType()!=ESimObject::SHIP) return false;
        const Ship* Target=static_cast<Ship*>(Object);
        return Target->GetRegion()==Region && !Target->IsDead() && !Target->IsDying() &&
               Shot.HasSeekerAssignment(Target);
    }

    inline bool NeedsSimulation(Ship& Craft)
    {
        for (ListIter<SimShot> Shot=Craft.GetThreatList(); ++Shot;)
            if (Shot.value() && Shot->HasSeekerAssignment(&Craft) && ActiveSeeker(*Shot.value(),Craft.GetRegion())) return true;
        return false;
    }
}
