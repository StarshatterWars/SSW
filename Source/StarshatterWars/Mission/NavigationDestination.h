#pragma once

#include "CoreMinimal.h"

enum class ENavigationDestinationKind : uint8 { System, Body, Sector, Station };

struct FNavigationDestination
{
    ENavigationDestinationKind Kind=ENavigationDestinationKind::System;
    FString System;
    FString Name;
    FString Sector;

    bool Matches(const FString& Query) const
    {
        return Name.Contains(Query) || System.Contains(Query) || Sector.Contains(Query);
    }

    FString Label() const
    {
        return Kind==ENavigationDestinationKind::System ? Name :
            Sector.IsEmpty() || Sector==Name ? FString::Printf(TEXT("%s  /  %s"),*Name,*System) :
            FString::Printf(TEXT("%s  /  %s  /  %s"),*Name,*Sector,*System);
    }
};
