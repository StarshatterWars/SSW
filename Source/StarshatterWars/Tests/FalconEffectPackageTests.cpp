#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "GameFramework/Actor.h"

// Run against staged IoStore packages. Editor-only loading cannot detect
// missing cooked Niagara curve archetypes on embedded child actor templates.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFalconEffectPackageTest, "Starshatter.Presentation.FalconEffectPackages",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FFalconEffectPackageTest::RunTest(const FString&)
{
    const TCHAR* Packages[] = {
        TEXT("/Game/Models/Falcon/BP_Falcon"),
        TEXT("/Game/Models/Weapons/Bolt/Delta/BP_DeltaBolt"),
        TEXT("/Game/Models/Weapons/Bolt/Phalanx/BP_PhalanxBolt"),
        TEXT("/Game/Models/Weapons/Bolt/Vanguard/BP_VanguardBolt"),
        TEXT("/Game/Models/Weapons/Harpoon/BP_Harpoon"),
        TEXT("/Game/Models/Weapons/Javelin/BP_Javelin"),
        TEXT("/Game/Models/Weapons/Rocket/BP_Rocket"),
        TEXT("/Game/Models/Weapons/Vector/BP_Vector")
    };
    for (const TCHAR* Package : Packages)
    {
        const FString Path = FString(Package) + TEXT(".") + FPackageName::GetShortName(Package) + TEXT("_C");
        if (UClass* Class = LoadClass<AActor>(nullptr, *Path))
            TestNotNull(Path, Class->GetDefaultObject());
        else
            AddError(FString::Printf(TEXT("Could not load %s"), *Path));
    }
    return !HasAnyErrors();
}
#endif
