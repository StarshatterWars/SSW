#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "OrionDoorIdentificationPanel.h"
#include "OrionCabinControl.h"
#include "OrionBedActor.h"
#include "OrionOfficerQuarters.h"
#include "EngineUtils.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "NiagaraComponent.h"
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
    int32 Cabins = 0;
    for (TActorIterator<AOrionOfficerQuarters> It(World); It; ++It)
    {
        const FString Class = It->GetClass()->GetName();
        if (!Class.Contains(TEXT("JuniorOfficerQuarters")) && !Class.Contains(TEXT("SeniorOfficerQuarters")))
            continue;

        TestEqual(TEXT("Cabin and head each have an emissive fixture"),
            It->Furnishings.FilterByPredicate([](const FOrionQuarterProp& Prop)
            {
                return Prop.Mesh && Prop.Mesh->GetFName() == TEXT("SM_OrionOfficerCabinCeilingFixture");
            }).Num(), 2);
        TestEqual(TEXT("Wardrobe and hand-operated head door are authored"), It->InteriorDoors.Num(), 2);
        double ToiletY = MAX_dbl;
        double ShowerY = -MAX_dbl;
        for (const FOrionQuarterProp& Prop : It->Furnishings)
        {
            if (!Prop.Mesh)
                continue;
            const FName MeshName = Prop.Mesh->GetFName();
            const double Y = Prop.Transform.TransformPosition(Prop.Mesh->GetBounds().Origin).Y;
            if (MeshName == TEXT("SM_BedroomToliet") || MeshName == TEXT("SM_BedroomToliet_LidUp"))
                ToiletY = Y;
            if (MeshName == TEXT("SM_ShowerHeadFaucet"))
                ShowerY = Y;
        }
        TestTrue(TEXT("Toilet is by the cubicle entrance and shower is at the back"), ToiletY < 785 && ShowerY > ToiletY + 120);
        It->DispatchBeginPlay();
        ++Cabins;
    }
    TestEqual(TEXT("Eight fitted officer cabins"), Cabins, 8);
    for (const int32 Rank : {1, 3, 5})
    {
        Deck->SetPlayerBerth(Rank, Name, Callsign);
        const auto* Bed = Deck->ResolvePlayerBerthBed();
        if (TestNotNull(FString::Printf(TEXT("Rank %d resolves its assigned bed"), Rank), Bed))
        {
            const FTransform Frame = Deck->GetComponentTransform();
            const FVector Local = Frame.InverseTransformPosition(Bed->GetActorLocation());
            TestTrue(TEXT("Assigned bed is on the port side"), Local.Y < 0.0);
            TestTrue(TEXT("Assigned bed is on the right deck"), Rank >= 5 ? Local.Z > 16000.0 : Local.Z < 0.0);
        }
    }
    int32 Fixtures = 0;
    int32 RunningWaterEffects = 0;
    int32 LightSwitches = 0;
    for (TActorIterator<AOrionCabinControl> It(World); It; ++It)
    {
        if (It->IsLightSwitch())
        {
            TestTrue(TEXT("Cabin lights start on"), It->AreLightsOn());
            It->Use();
            TestFalse(TEXT("Switch turns off ceiling emissive"), It->AreLightsOn());
            It->Use();
            TestTrue(TEXT("Switch turns emissive back on"), It->AreLightsOn());
            auto* Room = CastChecked<AOrionOfficerQuarters>(It->GetOwner());
            TArray<UStaticMeshComponent*> Emitters;
            Room->GetComponents(Emitters);
            for (UStaticMeshComponent* Part : Emitters)
            {
                const int32 Slot = Part->GetMaterialIndex(TEXT("Indicator"));
                if (Slot != INDEX_NONE)
                    TestEqual(TEXT("Enabled cabin emitter material"), Part->GetMaterial(Slot)->GetFName(),
                        FName(TEXT("M_BriefingWallIndicator")));
            }
            It->Use();
            for (UStaticMeshComponent* Part : Emitters)
            {
                const int32 Slot = Part->GetMaterialIndex(TEXT("Indicator"));
                if (Slot != INDEX_NONE)
                    TestEqual(TEXT("Disabled cabin emitter material"), Part->GetMaterial(Slot)->GetFName(),
                        FName(TEXT("M_BriefingWallVent")));
            }
            for (UPointLightComponent* Light : Room->CabinPointLights)
                TestFalse(TEXT("Local light turns off too"), Light->IsVisible());
            It->Use();
            ++LightSwitches;
            continue;
        }
        auto* Water = It->FindComponentByClass<UNiagaraComponent>();
        if (!TestNotNull(TEXT("Head fixture owns Niagara water"), Water))
            continue;
        It->Use();
        if (Water->IsActive())
        {
            ++RunningWaterEffects;
            It->Use();
            TestFalse(TEXT("The second use stops particle emission"), It->IsWaterRunning());
        }
        ++Fixtures;
    }
    TestEqual(TEXT("One light switch per cabin"), LightSwitches, 8);
    TestEqual(TEXT("Eight sinks, showers and toilets"), Fixtures, 24);
    TestEqual(TEXT("Water activates only at sinks and showers"), RunningWaterEffects, 16);
    return true;
}
#endif
