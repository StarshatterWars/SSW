#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "GalaxyJsonCatalog.h"
#include "SessionCatalog.h"
#include "StarshatterShipDesignSubsystem.h"
#include "StarshatterWeaponDesignSubsystem.h"
#include "StarshatterEnvironmentSubsystem.h"
#include "SSWGameInstance.h"
#include "Engine/DataTable.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGalaxyJsonParityTest,"Starshatter.Data.Galaxy.JsonTableRoundTrip",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FGalaxyJsonParityTest::RunTest(const FString&)
{
    auto* Context=NewObject<USSWGameInstance>();auto* Source=NewObject<UStarshatterEnvironmentSubsystem>(Context);
    Source->GetSSWInstance();
    if (!TestTrue(TEXT("Galaxy load succeeds"),Source->LoadGalaxyMap())) return false;
    if (SSWSessionCatalog::IsManaged())
    {
        auto* Weapons = NewObject<UStarshatterWeaponDesignSubsystem>(Context);
        Weapons->LoadAll(false);
        if(!TestFalse(TEXT("Weapon registry initialized before hulls"),Weapons->GetDesignsByName().IsEmpty()))return false;
        auto* Hulls = NewObject<UStarshatterShipDesignSubsystem>(Context);
        Hulls->LoadAll(false);
        // The legacy "Blockade Mine" row is merged into BlockadeMine on import.
        TestEqual(TEXT("Unique managed hulls after mine normalization"),Hulls->GetDesignsByName().Num(),136);
        TestNotNull(TEXT("Canonical blockade mine"),Hulls->FindDesign(TEXT("BlockadeMine")));
        TestFalse(TEXT("No duplicate mine"),Hulls->GetDesignsByName().Contains(FName(TEXT("Blockade Mine"))));
        TestNotNull(TEXT("Managed Orion design"),Hulls->FindDesign(TEXT("Orion")));
        TestNotNull(TEXT("Managed Falcon design"),Hulls->FindDesign(TEXT("Falcon")));
    }
    TestEqual(TEXT("All 21 systems loaded from JSON"),Source->GalaxyDataArray.Num(),21);
    TArray<FRegion> Regions;
    if(!TestNotNull(TEXT("Parsed region index"),Source->GetRegionsTable()))return false;
    for(const FName Key:Source->GetRegionsTable()->GetRowNames())
        Regions.Add(*Source->GetRegionsTable()->FindRow<FRegion>(Key,TEXT("Galaxy parity")));
    TestEqual(TEXT("Every authored orbit, including moons, populates the table"), Regions.Num(), 167);
    const FString Directory=FPaths::ProjectSavedDir()/TEXT("Automation/GalaxyJson");IFileManager::Get().MakeDirectory(*Directory,true);
    const FString Path=Directory/TEXT("galaxy.json");FString Error;
    if(!TestTrue(TEXT("JSON catalog round trips through compatibility tables"),GalaxyJsonCatalog::Save(Path,Source->GalaxyDataArray,Regions,Error)))
    {AddError(Error);return false;}
    TArray<FS_Galaxy> Systems;TArray<FRegion> LoadedRegions;
    if(!TestTrue(TEXT("Native JSON catalog loads"),GalaxyJsonCatalog::Load(Path,Systems,LoadedRegions,Error)))
    {AddError(Error);return false;}
    TestEqual(TEXT("Every system retained"),Systems.Num(),Source->GalaxyDataArray.Num());
    TestEqual(TEXT("Every region retained"),LoadedRegions.Num(),Regions.Num());
    for(int32 Index=0;Index<Systems.Num();++Index)
        TestTrue(TEXT("All nested stars, planets, moons, locations, orbits and production match"),
            FS_Galaxy::StaticStruct()->CompareScriptStruct(&Systems[Index],&Source->GalaxyDataArray[Index],0));
    for(int32 Index=0;Index<LoadedRegions.Num();++Index)
        TestTrue(TEXT("Every region property retained"),FRegion::StaticStruct()->CompareScriptStruct(&LoadedRegions[Index],&Regions[Index],0));
    FString Saved;
    if (!FFileHelper::LoadFileToString(Saved,*Path)) return false;
    TestTrue(TEXT("Lunar periods exported"),Saved.Contains(TEXT("\"lunarPeriodSeconds\"")));
    const int32 Key=Saved.Find(TEXT("\"yearSeconds\""));
    if (!TestTrue(TEXT("Derived years exported"),Key!=INDEX_NONE)) return false;
    const int32 Colon=Saved.Find(TEXT(":"),ESearchCase::CaseSensitive,ESearchDir::FromStart,Key);
    Saved=Saved.Left(Colon+1)+TEXT("-")+Saved.Mid(Colon+1).TrimStart();
    TestFalse(TEXT("Inconsistent year rejected"),GalaxyJsonCatalog::Parse(Saved,Systems,LoadedRegions,Error));
    const int32 Count=Systems.Num();
    TestFalse(TEXT("Unsupported schema rejected"),GalaxyJsonCatalog::Parse(TEXT("{\"schemaVersion\":999}"),Systems,LoadedRegions,Error));
    TestEqual(TEXT("Failed import preserves published catalog"),Systems.Num(),Count);
    return true;
}
#endif
