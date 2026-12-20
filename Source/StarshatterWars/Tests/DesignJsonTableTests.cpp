#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "DesignTableJson.h"
#include "Engine/DataTable.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "StarshatterShipDesignSubsystem.h"
#include "StarshatterWeaponDesignSubsystem.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDesignJsonTablesTest, "Starshatter.Designs.JsonTableParity",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDesignJsonTablesTest::RunTest(const FString&)
{
    const auto* SavedShips = LoadObject<UDataTable>(nullptr, TEXT("/Game/Game/DT_ShipDesign.DT_ShipDesign"));
    const auto* SavedWeapons = LoadObject<UDataTable>(nullptr, TEXT("/Game/Game/DT_WeaponDesign.DT_WeaponDesign"));
    if (!TestNotNull(TEXT("Saved ship table"), SavedShips) ||
        !TestNotNull(TEXT("Saved weapon table"), SavedWeapons)) return false;

    auto* Ships = NewObject<UDataTable>();
    auto* Weapons = NewObject<UDataTable>();
    const FString GameData = FPaths::ProjectContentDir() / TEXT("GameData");
    if (!TestTrue(TEXT("Import ship JSON"), UStarshatterShipDesignSubsystem::ImportJsonCatalog(*Ships, GameData / TEXT("Ships/ships.json"))) ||
        !TestTrue(TEXT("Import weapon JSON"), UStarshatterWeaponDesignSubsystem::ImportJsonCatalog(*Weapons, GameData / TEXT("Weapons/wep.json"))))
        return false;

    TestTrue(TEXT("Persisted ship table exactly matches JSON"), DesignTableJson::Compare(*SavedShips, *Ships));
    TestTrue(TEXT("Persisted weapon table exactly matches JSON"), DesignTableJson::Compare(*SavedWeapons, *Weapons));
    const auto CheckComputers=[this, Ships](FName Key, int32 Expected)
    {
        const auto* Row=Ships->FindRow<FShipDesign>(Key,TEXT("Computer fit"),false);
        if (!TestNotNull(*Key.ToString(),Row)) return;
        int32 Tactical=0, Communications=0;
        for (const auto& Unit : Row->Computer) {
            if (Unit.Type==EComputerType::TACTICAL) ++Tactical;
            else if (Unit.Type==EComputerType::COMMUNICATIONS) ++Communications;
            else continue;
            TestTrue(TEXT("Computer has valid power feed and mount"),Row->Power.IsValidIndex(Unit.SourceIndex) && Unit.Size>0);
            TestEqual(TEXT("Computer template"),Unit.DesignName,
                FString(Unit.Type==EComputerType::TACTICAL?TEXT("Tactical"):TEXT("Communications")));
        }
        TestEqual(*FString::Printf(TEXT("%s tactical fit"),*Key.ToString()),Tactical,Expected);
        TestEqual(*FString::Printf(TEXT("%s communications fit"),*Key.ToString()),Communications,Expected);
    };
    CheckComputers(TEXT("Falcon"),1);
    CheckComputers(TEXT("IM3500"),1);
    CheckComputers(TEXT("Spectre"),2);
    CheckComputers(TEXT("Aegis"),2);
    CheckComputers(TEXT("Praesidium"),2);
    CheckComputers(TEXT("Ironwatch"),2);
    const auto CheckPennant = [&](const TCHAR* Key, const TCHAR* Code)
    {
        const auto* Hull = Ships->FindRow<FShipDesign>(FName(Key), TEXT("Naval pennants"), false);
        if (TestNotNull(Key, Hull)) TestEqual(Key, Hull->Abrv, FString(Code));
    };
    CheckPennant(TEXT("Goliath"), TEXT("FC"));
    CheckPennant(TEXT("VendettaM"), TEXT("BC"));
    for (const TCHAR* Key : {TEXT("Wolf"), TEXT("Volnaris"), TEXT("Ironwatch")})
        CheckPennant(Key, TEXT("WC"));
    CheckPennant(TEXT("Baikal"), TEXT("ES"));
    CheckPennant(TEXT("Orion"), TEXT("CV"));
    CheckPennant(TEXT("Aegis"), TEXT("DD"));
    for (const TCHAR* Key : {TEXT("Aegis"),TEXT("Praesidium"),TEXT("Ironwatch"),
                             TEXT("CourageousM"),TEXT("ImperialM"),TEXT("VendettaM")}) {
        const auto* ShipRow=Ships->FindRow<FShipDesign>(FName(Key),TEXT("Missile refits"),false);
        TestTrue(Key,ShipRow && ShipRow->Weapon.ContainsByPredicate([](const auto& Mount) {
            return Mount.WeaponType==TEXT("Mk7 Interceptor") && Mount.DesignName==TEXT("Missile Weapon") &&
                !Mount.Muzzles.IsEmpty();
        }));
    }
    CheckComputers(TEXT("VolnarisEW"),2);
    CheckComputers(TEXT("Orion"),3);
    CheckComputers(TEXT("JanekStation"),4);
    CheckComputers(TEXT("Observatory"),0);
    TestNotNull(TEXT("A key containing a space survives import"),
        Ships->FindRow<FShipDesign>(TEXT("Mining Station"), TEXT("JSON parity"), false));
    return true;
}

#endif
