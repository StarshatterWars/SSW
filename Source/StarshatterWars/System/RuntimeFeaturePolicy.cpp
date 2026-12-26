#include "RuntimeFeaturePolicy.h"
#include "HAL/IConsoleManager.h"
namespace
{
TAutoConsoleVariable<int32> MultiplayerEnabled(TEXT("ssw.MultiplayerEnabled"),0,TEXT("Multiplayer is deferred during universe integration."),ECVF_ReadOnly);
TAutoConsoleVariable<int32> ModEditorEnabled(TEXT("ssw.ModEditorEnabled"),0,TEXT("Mod editing is deferred during universe integration."),ECVF_ReadOnly);
}
ESSWLaunchMode FSSWFeaturePolicy::ParseLaunchMode(const TCHAR* Command)
{
    FString Mode;
    if (!Command || FParse::Param(Command,TEXT("SSWFractalVerseClient")) ||
        !FParse::Value(Command, TEXT("-SSWMode="), Mode)) return ESSWLaunchMode::Game;
    if (Mode == TEXT("StrikeWing")) return ESSWLaunchMode::StrikeWing;
    if (Mode == TEXT("GROPOS")) return ESSWLaunchMode::Gropos;
    if (Mode == TEXT("ModEditor")) return ESSWLaunchMode::ModEditor;
    return ESSWLaunchMode::Game;
}

ESSWLaunchMode FSSWFeaturePolicy::LaunchMode()
{
    if (!FCommandLine::IsInitialized() || IsRunningDedicatedServer() || GIsEditor || IsRunningCommandlet())
        return ESSWLaunchMode::Game;
    static const ESSWLaunchMode Mode = ParseLaunchMode(FCommandLine::Get());
    return Mode;
}

bool FSSWFeaturePolicy::Multiplayer()
{
    return LaunchMode() == ESSWLaunchMode::StrikeWing || Gropos() || MultiplayerEnabled.GetValueOnGameThread() != 0;
}
bool FSSWFeaturePolicy::ModEditor(){return LaunchMode() == ESSWLaunchMode::ModEditor || ModEditorEnabled.GetValueOnGameThread()!=0;}
