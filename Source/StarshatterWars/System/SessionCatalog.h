#pragma once
#include "CoreMinimal.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

// A managed Freeverse process receives one version of the authored catalog.
// No global overrides for campaign, editor or standalone processes.
namespace SSWSessionCatalog
{
    inline bool IsManaged()
    {
        FString Path;
        return FParse::Value(FCommandLine::Get(),TEXT("SSWFreeverseCatalog="),Path) && !Path.IsEmpty();
    }

    inline FString Root()
    {
        FString Path;
        if (FParse::Value(FCommandLine::Get(),TEXT("SSWFreeverseCatalog="),Path))
            return Path;
        return FPaths::ProjectContentDir()/TEXT("GameData");
    }
}
