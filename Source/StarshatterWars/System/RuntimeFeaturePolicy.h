#pragma once
#include "CoreMinimal.h"

enum class ESSWLaunchMode : uint8 { Game, StrikeWing, Gropos, ModEditor };

struct FSSWFeaturePolicy
{
    static ESSWLaunchMode ParseLaunchMode(const TCHAR* Command);
    static ESSWLaunchMode LaunchMode();
    static bool Multiplayer();
    static bool ModEditor();
    static bool Gropos() { return LaunchMode() == ESSWLaunchMode::Gropos; }
};
