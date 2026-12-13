#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "StarshatterGameDataSubsystem.h"
#include "SSWGameInstance.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "Serialization/JsonSerializer.h"
#include "JsonObjectConverter.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMissionJsonParityTest,"Starshatter.Missions.JsonDefinitionParity",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FMissionJsonParityTest::RunTest(const FString&)
{
    auto* Data = NewObject<UStarshatterGameDataSubsystem>(NewObject<USSWGameInstance>());
    TArray<FString> Files;
    IFileManager::Get().FindFilesRecursive(Files, *(FPaths::ProjectContentDir() / TEXT("GameData")),
        TEXT("*.json"), true, false);
    int32 Checked = 0;
    for (const FString& Path : Files)
    {
        FString NormalizedPath = Path;
        FPaths::NormalizeFilename(NormalizedPath);
        if (NormalizedPath.Contains(TEXT("/Agents/")) || NormalizedPath.Contains(TEXT("/Templates/")))
            continue;

        FString Text;
        TSharedPtr<FJsonObject> Root;
        if (!FFileHelper::LoadFileToString(Text, *Path) ||
            !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) ||
            !Root.IsValid() || !Root->HasField(TEXT("missionName")) || !Root->HasField(TEXT("element")))
            continue;

        FS_CampaignMission Original;
        if (!TestTrue(*FString::Printf(TEXT("Authored mission JSON loads: %s"), *Path),
            Data->ReadLooseMission(Path, Original))) continue;
        for (const auto& Recording : Original.BriefingVoiceOverAssets)
        {
            TestFalse(TEXT("Approved recording has a speaker preset"), Recording.Key.TrimStartAndEnd().IsEmpty());
            TestTrue(TEXT("Approved recording is a mission audio asset"),
                Recording.Value.StartsWith(TEXT("/Game/Audio/Mission/")));
            TestFalse(TEXT("Approved recording has dialogue for captions"), Original.BriefingVoiceOver.TrimStartAndEnd().IsEmpty());
        }

        FString Saved;
        FS_CampaignMission Reloaded;
        const bool bRoundTrip = FJsonObjectConverter::UStructToJsonObjectString(Original, Saved) &&
            FJsonObjectConverter::JsonObjectStringToUStruct(Saved, &Reloaded) &&
            FS_CampaignMission::StaticStruct()->CompareScriptStruct(&Original, &Reloaded, 0);
        TestTrue(*FString::Printf(TEXT("Every reflected mission field survives JSON: %s"), *Path), bRoundTrip);
        ++Checked;
    }
    TestTrue(TEXT("The full legacy mission inventory has current JSON definitions"), Checked >= 153);
    return true;
}
#endif
