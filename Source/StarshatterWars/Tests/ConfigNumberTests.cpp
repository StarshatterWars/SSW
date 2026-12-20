#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "ConfigNumbers.h"
#include "KeyMap.h"
#include "ParseUtil.h"
#include "Term.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "HAL/FileManager.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWConfigParsing, "Starshatter.Config.KeyBindingsAndMissionTime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSSWConfigParsing::RunTest(const FString&)
{
    int Time = 0;
    TermDef Start(new TermText("start"),new TermText("2/03:04:05"));
    TestTrue(TEXT("Authored mission time"),GetDefTime(Time,&Start,"fixture"));
    TestEqual(TEXT("Elapsed seconds"),Time,183845);
    TestTrue(TEXT("Hours and minutes"),SSW::ConfigNumbers::MissionSeconds("12:30",Time) && Time==45000);
    TestTrue(TEXT("No day"),SSW::ConfigNumbers::MissionSeconds("00:01:02",Time) && Time==62);
    for (const auto* Invalid : {"", "1:", "1::3", "3:4:5:6", "1:2:3x", "999999/00:00:00"})
    {
        TestFalse(TEXT("Reject malformed or overflowing clock"),SSW::ConfigNumbers::MissionSeconds(Invalid,Time));
        TestEqual(TEXT("Preserve destination"),Time,62);
    }
    TestEqual(TEXT("Explicit positive code"),KeyMap::GetKeyKey("=+42"),42);
    TestEqual(TEXT("Negative code"),KeyMap::GetKeyKey("=-3"),-3);
    TestEqual(TEXT("Overflow"),KeyMap::GetKeyKey("=2147483648"),0);
    const FString Path=FPaths::CreateTempFilename(*FPaths::ProjectSavedDir(),TEXT("Binding"),TEXT(".txt"));
    ON_SCOPE_EXIT { IFileManager::Get().Delete(*Path); };
    const FString Lines=TEXT("KEY_PITCH_UP\tA =2 =12\r\nKEY_PITCH_UP =90oops\nKEY_PITCH_UP\nKEY_PITCH_DOWN =67\n");
    if (!FFileHelper::SaveStringToFile(Lines,*Path,FFileHelper::EEncodingOptions::ForceAnsi)) return false;
    KeyMap Keys;
    Keys.LoadKeyMap(TCHAR_TO_UTF8(*Path));
    const int Up=Keys.FindMapIndex(KeyMap::GetKeyAction("KEY_PITCH_UP"));
    const int Down=Keys.FindMapIndex(KeyMap::GetKeyAction("KEY_PITCH_DOWN"));
    if (!TestTrue(TEXT("Both controls found"), Up>=0 && Down>=0)) return false;
    TestEqual(TEXT("Named primary preserved"),Keys.GetKeyMap(Up)->key,int('A'));
    TestEqual(TEXT("Alternate"),Keys.GetKeyMap(Up)->alt,2);
    TestEqual(TEXT("Joystick"),Keys.GetKeyMap(Up)->joy,12);
    TestEqual(TEXT("Numeric binding"),Keys.GetKeyMap(Down)->key,67);
    TestEqual(TEXT("Optional fields reset"),Keys.GetKeyMap(Down)->alt,0);
    return true;
}
#endif
