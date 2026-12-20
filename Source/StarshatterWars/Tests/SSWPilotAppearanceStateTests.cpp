#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "../System/SSWPilotAppearanceState.h"
#include "../Actors/OrionArmorVariants.h"
#include "../System/SSWSessionLobbyGameMode.h"
#include "../Util/GameStructs.h"
#include "../Util/OrionPilotAppearance.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWPilotAppearanceStateTest, "Starshatter.Multiplayer.PilotAppearance",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSSWPilotAppearanceStateTest::RunTest(const FString&)
{
    for (auto Empire : {EEMPIRE_NAME::Terellian, EEMPIRE_NAME::Marakan})
    {
        using namespace OrionArmorVariants;
        FS_PlayerGameInfo Pilot;
        Pilot.Empire = static_cast<int32>(Empire);
        Pilot.bOrionDutyJumpsuit = true;
        TestTrue(TEXT("Issue both sets"), IssueUniforms(Pilot) && Pilot.OwnedClothing.Contains(CommandDress) && Pilot.OwnedClothing.Contains(FlightSuit));
        TestFalse(TEXT("Issue is idempotent"), IssueUniforms(Pilot));
        Pilot.OrionDutyDepartment = TEXT("Command");
        TestEqual(TEXT("Command department alone does not qualify"), ActiveUniform(Pilot), FlightSuit);
        Pilot.OrionDutyDepartment = TEXT("Bridge");
        TestEqual(TEXT("Bridge watch"), ActiveUniform(Pilot), CommandDress);
        Pilot.OrionDutyDepartment = TEXT("Flight");
        TestEqual(TEXT("End of watch"), ActiveUniform(Pilot), FlightSuit);
        Pilot.EquippedArmorVariant=NAME_None;
        TestFalse(TEXT("Preserve deliberate gray armor"), IssueUniforms(Pilot));
    }
    FS_PlayerGameInfo Profile;
    Profile.PilotBodyPreset = TEXT("Asha");
    Profile.PilotSex = TEXT("F");
    Profile.PilotBodyHeight = 1.03f;
    Profile.PilotFaceHair.IrisHue = .37f;
    Profile.PilotFaceHair.HairMelanin = .72f;
    Profile.PilotFaceHair.bShaved = true;
    Profile.EquippedArmorVariant = TEXT("Clothing/OrionArmorBlue");
    Profile.OwnedClothing.Add(Profile.EquippedArmorVariant);
    const auto Appearance = FSSWPilotAppearanceState::FromProfile(Profile);
    TestTrue(TEXT("Recorded cosmetics are valid"), Appearance.IsValid());
    for (const bool bFemale : {false, true})
        for (const FName Preset : OrionPilotAppearance::BodyPresets(bFemale))
        {
            FSSWPilotAppearanceState Choice = Appearance;
            Choice.BodyPreset = Preset;
            Choice.Sex = bFemale ? FName(TEXT("F")) : FName(TEXT("M"));
            FConfigFile Config;
            Choice.WriteToConfig(Config);
            FSSWPilotAppearanceState SavedChoice;
            TestTrue(TEXT("Each sculptor choice survives profile reload"),
                SavedChoice.ReadFromConfig(Config) && SavedChoice == Choice);
        }

    FSSWPilotAppearanceState Invalid = Appearance;
    Invalid.BodyPreset = TEXT("/Game/UnknownAsset");
    TestFalse(TEXT("Arbitrary client body assets are rejected"), Invalid.IsValid());
    Invalid = Appearance;
    Invalid.Height = 10.f;
    TestFalse(TEXT("Out-of-bounds proportions are rejected"), Invalid.IsValid());

    const FString Path = FPaths::ProjectSavedDir() / ("AppearanceTest-" + FGuid::NewGuid().ToString() + ".ini");
    ON_SCOPE_EXIT { IFileManager::Get().Delete(*Path); };
    FConfigFile ServerFile;
    ServerFile.SetString(TEXT("Pilot"), TEXT("Sorties"), TEXT("5"));
    Appearance.WriteToConfig(ServerFile);
    TestTrue(TEXT("Appearance can be saved in the pilot record"), ServerFile.Write(Path));

    FConfigFile ReloadedFile;
    ReloadedFile.Read(Path);
    FSSWPilotAppearanceState Reloaded;
    TestTrue(TEXT("Appearance loads from the pilot record"), Reloaded.ReadFromConfig(ReloadedFile));
    TestTrue(TEXT("Saved appearance matches submitted cosmetics"), Reloaded == Appearance);
    int32 Sorties = 0;
    ReloadedFile.GetInt(TEXT("Pilot"), TEXT("Sorties"), Sorties);
    TestEqual(TEXT("Pilot statistics remain intact"), Sorties, 5);

    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    if (!TestNotNull(TEXT("PlayerState test world"), World))
        return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* Original = World->SpawnActor<ASSWSessionPlayerState>();
    auto* Destination = World->SpawnActor<ASSWSessionPlayerState>();
    if (!TestNotNull(TEXT("Original state"), Original) || !TestNotNull(TEXT("Destination state"), Destination))
        return false;
    TestTrue(TEXT("Authority accepts valid appearance"), Original->SetPilotAppearance(Reloaded));
    TestFalse(TEXT("Authority rejects invalid appearance"), Original->SetPilotAppearance(Invalid));
    Original->CopyProperties(Destination);
    TestTrue(TEXT("Travel copies the appearance"), Destination->GetPilotAppearance() == Appearance);
    return true;
}
#endif
