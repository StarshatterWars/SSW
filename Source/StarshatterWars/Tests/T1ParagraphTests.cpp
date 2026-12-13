#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "AudioRouting.h"
#include "Sound/SoundWave.h"
#include "Engine/GameInstance.h"
#include "StarshatterGameDataSubsystem.h"
#include "Reader.h"
#include "Parser.h"
#include "ParseUtil.h"
#include "Term.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FT1ParagraphTest,"Starshatter.Mission.T1Paragraphs",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FT1ParagraphTest::RunTest(const FString&)
{
    TArray<uint8> Bytes;const FString Path=FPaths::ProjectContentDir()/TEXT("GameData/Campaigns/01/Scenes/T1.def");
    if(!TestTrue(TEXT("Current T1 DEF loads"),FFileHelper::LoadFileToArray(Bytes,*Path)))return false;
    Bytes.Add(0);Parser Parser(new BlockReader(reinterpret_cast<const char*>(Bytes.GetData())));
    FString Sitrep;int32 Id=0;
    while(Term* Node=Parser.ParseTerm()){
        if(auto* Def=Node->isDef()){
            if(Def->name()->value()=="sitrep"){Text Value;GetDefText(Value,Def,TCHAR_TO_ANSI(*Path));Sitrep=ANSI_TO_TCHAR(Value.data());}
            if(Def->name()->value()=="id" && Def->term()->isNumber())Id=int32(Def->term()->isNumber()->value());
        }
        delete Node;
    }
    Sitrep.ReplaceInline(TEXT("\r\n"),TEXT("\n"));
    TestEqual(TEXT("Multiline text retains following mission identity"),Id,101);
    TestTrue(TEXT("Parsed situation has a real blank line"),Sitrep.Contains(TEXT("\n\n")));
    TestFalse(TEXT("Parsed situation has no literal backslash-n"),Sitrep.Contains(TEXT("\\n")));
    TestTrue(TEXT("Second paragraph retained"),Sitrep.Contains(TEXT("fleet carrier Archon")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FT1FactionCalloutsTest, "Starshatter.Mission.T1FactionCallouts",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FT1FactionCalloutsTest::RunTest(const FString&)
{
    auto* Data = NewObject<UStarshatterGameDataSubsystem>(NewObject<UGameInstance>());
    constexpr double OriginalTimes[] = {2, 35, 50, 75, 100, 125, 135, 170, 170, 170};
    for (const TCHAR* Faction : {TEXT("Alliance"), TEXT("Marakan")})
    {
        const bool bMarakan = FCString::Strcmp(Faction, TEXT("Marakan")) == 0;
        const FString Path = FPaths::ProjectContentDir() / (bMarakan
            ? TEXT("GameData/Campaigns/Training/Marakan/Scenes/T1.json")
            : TEXT("GameData/Campaigns/01/Scenes/T1.json"));
        FS_CampaignMission Mission;
        if (!TestTrue(Faction, Data->ReadLooseMission(Path, Mission)) ||
            !TestEqual(TEXT("T1 cue count"), Mission.Event.Num(), static_cast<int32>(UE_ARRAY_COUNT(OriginalTimes))))
            return false;

        for (int32 Index = 0; Index < Mission.Event.Num(); ++Index)
        {
            const auto& Cue = Mission.Event[Index];
            const bool bSharedLesson = Index >= 2 && Index <= 7;
            const TCHAR* RecordingFaction = bSharedLesson ? TEXT("Alliance") : Faction;
            const FString Name = FString::Printf(TEXT("Train-01-%s-%02d"), RecordingFaction, Index + 1);
            TestEqual(TEXT("Uses the expected shared lesson or carrier call"), Cue.EventSound, Name);
            TestEqual(TEXT("Original cue time"), Cue.EventTime, OriginalTimes[Index]);
            TestEqual(TEXT("Original event delay"), Cue.EventDelay, Index == 9 ? 25 : 0);
            const auto Trigger = Index < 8 ? MISSIONEVENT_TRIGGER::TRIGGER_TIME :
                Index == 8 ? MISSIONEVENT_TRIGGER::TRIGGER_NAVPT : MISSIONEVENT_TRIGGER::TRIGGER_EVENT;
            TestEqual(TEXT("Original cue trigger"), Cue.EventTrigger, Trigger);
            if (Index == 8)
                TestTrue(TEXT("Return cue waits for waypoint five"), Cue.TriggerShip == TEXT("Delta") &&
                    Cue.TriggerParam.IsValidIndex(0) && Cue.TriggerParam[0] == 5 && Cue.EventId == 100);
            if (Index == 9)
                TestTrue(TEXT("Docking cue follows the return cue"),
                    Cue.TriggerParam.IsValidIndex(0) && Cue.TriggerParam[0] == 100);
            const auto* Recording = Cast<USoundWave>(SSWAudioRouting::LoadAsset(Cue.EventSound));
            if (TestNotNull(Name, Recording))
                TestTrue(TEXT("The narration has playable audio"), Recording->GetDuration() > 0.f);
        }
        TestTrue(TEXT("The return cue identifies its own carrier"),
            Mission.Event[8].EventMessage.Contains(bMarakan ? TEXT("Manticore") : TEXT("Archon")));
    }
    return true;
}
#endif
