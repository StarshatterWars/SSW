#pragma once
#include "GameStructs.h"

namespace FighterIdleGlow
{
    inline bool Applies(int32 Type)
    {
        return Type == int32(CLASSIFICATION::FIGHTER) || Type == int32(CLASSIFICATION::ATTACK);
    }
    inline bool Powered(EOPSMode Phase, SYSTEM_STATUS Status, bool bPower)
    {
        return bPower && Status == SYSTEM_STATUS::NOMINAL &&
            Phase >= EOPSMode::LOCKED && Phase <= EOPSMode::RECOVERY;
    }
}
