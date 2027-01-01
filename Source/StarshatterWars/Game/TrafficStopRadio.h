#pragma once
#include "PilotRadioCalls.h"
#include "../../../EconomyServer/include/TrafficStop.h"

namespace PilotRadio
{
    // Read only public inspection outcomes. The hidden runner slot is never a radio input.
    inline int TrafficCall(const ssw::traffic::State& Before, const ssw::traffic::State& After, bool First)
    {
        using Phase = ssw::traffic::Phase;
        if (Before.phase != After.phase)
        {
            switch (After.phase)
            {
            case Phase::Pursue: return Pursuit;
            case Phase::Return: return Detained;
            case Phase::Harm: return Harmed;
            case Phase::Escape: return Escaped;
            default: return -1;
            }
        }
        if (Before.clearMask != After.clearMask) return Cleared;
        if (Before.scanning != After.scanning && After.scanning >= 0)
            return After.phase == Phase::Pursue ? StopEngines : Scan;
        return First && After.phase == Phase::Inspect ? int(OnStation) : -1;
    }
}
