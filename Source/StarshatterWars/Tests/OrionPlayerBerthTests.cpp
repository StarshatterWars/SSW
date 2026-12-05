#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "OrionDoorIdentificationPanel.h"
#include "OrionLaunchBayComponent.h"
#include "OrionShipActor.h"
#include "ScopedTestWorldContext.h"

#include "Components/TextRenderComponent.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOrionPlayerBerthTest, "Starshatter.Presentation.Orion.PlayerBerth",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOrionPlayerBerthTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    FScopedSSWTestWorldContext Context(World);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* Orion = World->SpawnActor<AOrionShipActor>();
    Orion->SetPresentationUnitsPerMeter(100.0);
    auto* Deck = Orion->FindComponentByClass<UOrionLaunchBayComponent>();
    if (!TestTrue(TEXT("Live Orion layout"), Deck && Deck->LoadLayout(*Orion->HullMesh)))
        return false;

    const FText Name = INVTEXT("Mara Venn");
    const FText Callsign = INVTEXT("Delta 1");
    AOrionDoorIdentificationPanel* Previous = nullptr;
    for (const auto& Case : {TPair<int32, FString>(1, TEXT("11-P02")), {3, TEXT("11-P01")}, {5, TEXT("02-01")}})
    {
        Deck->SetPlayerBerth(Case.Key, Name, Callsign);
        auto* Plate = Deck->PlayerBerthPlate.Get();
        if (!TestNotNull(TEXT("Player berth plate"), Plate))
            return false;
        if (Previous)
            TestFalse(TEXT("Promotion clears the old berth name"), Previous->PrimaryLine.EqualTo(Name));
        Previous = Plate;
        auto* Number = FindObjectFast<UTextRenderComponent>(Plate, TEXT("BerthNumber"));
        if (!TestNotNull(TEXT("Berth-number row"), Number))
            return false;
        TestEqual(TEXT("Correct berth for rank"), Number->Text.ToString(), Case.Value);
        TestEqual(TEXT("Reads pilot name"), Plate->PrimaryLine.ToString(), Name.ToString());
        TestEqual(TEXT("Reads pilot callsign"), Plate->SecondaryLine.ToString(), Callsign.ToString());
    }
    return true;
}
#endif
