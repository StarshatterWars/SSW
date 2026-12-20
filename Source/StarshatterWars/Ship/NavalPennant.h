#pragma once

#include "CoreMinimal.h"
#include "CombatGroup.h"
#include "CombatUnit.h"

namespace SSWNaval
{
    // The Dantari operate captured Marakan designs under their own registry.
    inline const char* TransferredCode(const CombatUnit* Unit, const char* Code)
    {
        const auto* Group = Unit ? Unit->GetCombatGroup() : nullptr;
        if (!Group || Group->GetEmpire() != EEMPIRE_NAME::Dantari) return Code;
        if (!FCStringAnsi::Stricmp(Code, "WC")) return "DD";
        if (!FCStringAnsi::Stricmp(Code, "ES")) return "FF";
        if (!FCStringAnsi::Stricmp(Code, "BC")) return "CA";
        if (!FCStringAnsi::Stricmp(Code, "FC")) return "CV";
        return Code;
    }
}
