#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "MissionBriefingContent.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMissionBriefingContentTest, "Starshatter.Mission.SharedBriefingContent",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FMissionBriefingContentTest::RunTest(const FString&)
{
    Mission Model;
    Model.SetSystem("Janus");
    Model.SetRegion("Janek");
    Model.SetDescription("Carrier launch and recovery.");
    Model.SetObjective("Return to Archon.");
    Model.SetSituation("Third Fleet training exercise.");
    const FString Body = MissionBriefingContent::Build(Model);
    TestTrue(TEXT("Briefing contains its origin"), Body.Contains(TEXT("Janus / Janek")));
    TestTrue(TEXT("Description remains available in live objectives"), Body.Contains(TEXT("Carrier launch and recovery.")));
    TestTrue(TEXT("Objectives retained"), Body.Contains(TEXT("Return to Archon.")));
    TestTrue(TEXT("Situation retained"), Body.Contains(TEXT("Third Fleet training exercise.")));
    Model.SetDescription("");
    TestFalse(TEXT("Missing description does not create a blank section"), MissionBriefingContent::Build(Model).Contains(TEXT("BRIEFING\n")));
    const MissionText::FTokens Tokens{TEXT("Captain"), TEXT("Alex $GROUP"), TEXT("Third Fleet"), TEXT("Day 03 08:15:00")};
    TestEqual(TEXT("Intel tokens resolve once and repeated tokens keep the same value"),
        MissionText::Expand(TEXT("TO: $RANK $NAME\nCO: $GROUP\nPATH: $GROUP\nTimestamp: $TIME"), Tokens),
        FString(TEXT("TO: Captain Alex $GROUP\nCO: Third Fleet\nPATH: Third Fleet\nTimestamp: Day 03 08:15:00")));
    TestEqual(TEXT("Unknown tokens and currency remain intact"),
        MissionText::Expand(TEXT("$RANKING, $NAME. 500 $"), Tokens), FString(TEXT("$RANKING, Alex $GROUP. 500 $")));
    Model.SetDescription("Report to $GROUP at $TIME.");
    TestFalse(TEXT("The shared briefing body expands authored placeholders"), MissionBriefingContent::Build(Model).Contains(TEXT("$")));

    using MissionBriefingContent::LoadingArtworkPackage;
    TestTrue(TEXT("Opening Highland replay retains its original phase"), LoadingArtworkPackage(2, false,
        TEXT("01-News-Start"), true, true).EndsWith(TEXT("/Map_Blockade")));
    TestTrue(TEXT("Renser buildup story stays in the relief phase"), LoadingArtworkPackage(2, false,
        TEXT("06-Renser-Buildup"), true, true).EndsWith(TEXT("/Map_Relief")));
    TestTrue(TEXT("Renser invasion story selects the third map"), LoadingArtworkPackage(2, false,
        TEXT("13-Renser-Invasion"), false, false).EndsWith(TEXT("/Map_Renser")));
    TestTrue(TEXT("Generated Highland mission follows the blockade"), LoadingArtworkPackage(2, false,
        FString(), true, false).EndsWith(TEXT("/Map_Relief")));
    TestTrue(TEXT("Generated Highland mission follows the Renser offensive"), LoadingArtworkPackage(2, false,
        FString(), true, true).EndsWith(TEXT("/Map_Renser")));
    for (int32 Campaign = 3; Campaign <= 5; ++Campaign)
    {
        const FString Folder = FString::Printf(TEXT("/Game/UI/Campaigns/%02d/"), Campaign);
        TestEqual(TEXT("Marakan operation has its own map"), LoadingArtworkPackage(Campaign, true,
            FString(), false, false), Folder + TEXT("Map_Marakan"));
        TestEqual(TEXT("Alliance operation uses the established map"), LoadingArtworkPackage(Campaign, false,
            FString(), false, false), Folder + TEXT("Map"));
    }
    TestTrue(TEXT("No campaign uses the Terellian flight card"), LoadingArtworkPackage(0, false,
        FString(), false, false).EndsWith(TEXT("/Loading_Terellian")));
    TestTrue(TEXT("Marakan free fight uses the Hegemony flight card"), LoadingArtworkPackage(0, true,
        FString(), false, false).EndsWith(TEXT("/Loading_Marakan")));
    using MissionBriefingContent::LoadingArtworkCompanions;
    TestEqual(TEXT("The blockade rotates the fleet and opening approach cards"),
        LoadingArtworkCompanions(2, false, TEXT("/Game/UI/Campaigns/02/Map_Blockade")).Num(), 2);
    const TArray<FString> RenserCards{TEXT("/Game/UI/MissionCards/C02_Fleet")};
    TestTrue(TEXT("The Renser phase has its own map and the Campaign 2 fleet card"),
        LoadingArtworkCompanions(2, false, TEXT("/Game/UI/Campaigns/02/Map_Renser")) == RenserCards);
    const TArray<FString> GarrisonCards{TEXT("/Game/UI/Campaigns/05/Card_Garrison"), TEXT("/Game/UI/Splash/Loading_Marakan")};
    TestTrue(TEXT("A story briefing includes its site artwork in the appropriate faction rotation"),
        LoadingArtworkCompanions(5, true, FString(), TEXT("09-Garrison-Station")) == GarrisonCards);
    for (int32 Campaign = 1; Campaign <= 5; ++Campaign)
    {
        const TArray<FString> AllianceCards{FString::Printf(TEXT("/Game/UI/MissionCards/C%02d_Fleet"), Campaign)};
        const TArray<FString> MarakanCards{TEXT("/Game/UI/Splash/Loading_Marakan")};
        TestTrue(TEXT("Each Alliance campaign draws from its own fleet artwork"),
            LoadingArtworkCompanions(Campaign, false, FString()) == AllianceCards);
        TestTrue(TEXT("Marakan maps rotate with the Marakan faction card"),
            LoadingArtworkCompanions(Campaign, true, FString()) == MarakanCards);
    }
    TestTrue(TEXT("Free flight keeps its faction card"), LoadingArtworkCompanions(0, false, FString()).IsEmpty());
    Model.SetSource(EMissionSource::Template);
    Model.SetMissionType(static_cast<int32>(EMissionType::ASSAULT));
    Model.SetObjective("Destroy Udell.");
    TestTrue(TEXT("Ship destruction uses its recorded template"),
        Model.GetBriefingVoiceOverAsset(TEXT("Zuri")).EndsWith(TEXT(".VO_Template_DestroyShip")));
    TestTrue(TEXT("The ship destruction caption matches the recording"),
        Model.GetBriefingCaptionText().StartsWith(TEXT("Your target is the ship")));
    Model.SetObjective("Clear Minefield A.");
    TestTrue(TEXT("Minefields use their own template even when the mission role is assault"),
        Model.GetBriefingVoiceOverAsset(TEXT("Zuri")).EndsWith(TEXT(".VO_Template_ClearMinefield")));
    Model.SetSource(EMissionSource::Scripted);
    TestTrue(TEXT("Scripted missions use authored briefings"), Model.GetBriefingVoiceOverAsset(TEXT("Zuri")).IsEmpty());
    Model.SetIdentity(Mission::RegionalAgentMissionOffset + 1);
    Model.SetObjective("Independent Strike assignment in Highland.");
    TestTrue(TEXT("Regional strikes target a flight rather than a single ship"),
        Model.GetBriefingVoiceOverAsset(TEXT("Zuri")).EndsWith(TEXT(".VO_Template_Strike")));
    Model.SetMissionType(static_cast<int32>(EMissionType::DEFEND));
    Model.SetObjective("Independent Defend assignment in Highland.");
    TestTrue(TEXT("Regional defense briefings name the transport even before it spawns"),
        Model.GetBriefingVoiceOverAsset(TEXT("Zuri")).EndsWith(TEXT(".VO_Template_Defend")));
    Model.SetMissionType(static_cast<int32>(EMissionType::CARGO));
    Model.SetObjective("Independent OreDelivery assignment in Highland.");
    TestTrue(TEXT("Ore deliveries have their own briefing"),
        Model.GetBriefingVoiceOverAsset(TEXT("Zuri")).EndsWith(TEXT(".VO_Template_OreDelivery")));
    return true;
}
#endif
