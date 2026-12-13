#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "OrionDoorIdentificationPanel.h"
#include "OrionKeypadLockComponent.h"
#include "OrionCabinControl.h"
#include "OrionBedActor.h"
#include "OrionOfficerQuarters.h"
#include "EngineUtils.h"
#include "PersonnelSlidingDoor.h"
#include "Components/PointLightComponent.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/Character.h"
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
        auto* Keypad = Deck->BerthKeypads.FindRef(FName(*Case.Value)).Get();
        if (!TestNotNull(TEXT("Assigned berth has a keypad"), Keypad))
            return false;
        auto* Door = Keypad->ControlledDoor.Get();
        if (!TestNotNull(TEXT("Keypad is linked to the berth door"), Door))
            return false;
        if (Case.Key == 1)
        {
            if (!Door->HasActorBegunPlay())
                Door->DispatchBeginPlay();
            auto* Leaf = FindObjectFast<UBoxComponent>(Door, TEXT("LeafCollision"));
            if (!TestNotNull(TEXT("Sliding berth leaf"), Leaf))
                return false;

            const FVector Threshold = Door->GetActorLocation();
            const FVector Out = Keypad->GetActorRightVector();
            const FVector Far = Threshold + Out * 600.0;
            const FVector Closed = Leaf->GetRelativeLocation();
            FActorSpawnParameters Spawn;
            Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
            auto* Walker = World->SpawnActor<ACharacter>(Far, FRotator::ZeroRotator, Spawn);
            if (!TestNotNull(TEXT("Pawn for automatic berth exit"), Walker))
                return false;
            Walker->GetCapsuleComponent()->SetGenerateOverlapEvents(true);
            Walker->SetActorLocation(Threshold + Out * 90.0);
            Door->Tick(1.0f);
            TestTrue(TEXT("A pawn approaching from the corridor leaves the door shut"),
                Leaf->GetRelativeLocation().Equals(Closed, 1.0));
            Walker->SetActorLocation(Far);
            Walker->SetActorLocation(Threshold - Out * 90.0);
            Door->Tick(1.0f);
            TestFalse(TEXT("A pawn approaching from the cabin opens the door automatically"),
                Leaf->GetRelativeLocation().Equals(Closed, 1.0));
            Walker->SetActorLocation(Far);
            Door->Tick(1.0f);
            TestTrue(TEXT("The door closes when the exit is clear"),
                Leaf->GetRelativeLocation().Equals(Closed, 1.0));
            Walker->Destroy();
        }
        for (int32 Digit : {9, 9, 9, 9})
            Keypad->PressDigit(Digit);
        TestFalse(TEXT("Incorrect code cannot open the berth"), Door->HasAuthorizedBerthEntry());
        const FString Digits = Case.Value.Replace(TEXT("-"), TEXT("")).Replace(TEXT("P"), TEXT(""));
        for (TCHAR Digit : Digits)
            Keypad->PressDigit(Digit - TEXT('0'));
        TestTrue(TEXT("Berth number authorizes entry"), Door->HasAuthorizedBerthEntry());
    }
    Deck->SetPlayerBerth(1, Name, Callsign);
    if (auto* Room = Deck->ResolvePlayerSidearmSafeRoom())
    {
        Room->ShowPlayerSidearmSafe(TEXT("11-P02"));
        AOrionDoorIdentificationPanel* Safe = nullptr;
        for (TActorIterator<AOrionDoorIdentificationPanel> It(World); It; ++It)
            if (It->GetOwner() == Room && It->bSidearmSafe)
                Safe = *It;
        if (TestNotNull(TEXT("Assigned cabin has a sidearm keypad"), Safe))
        {
            Safe->KeypadLock->SetEntry(TEXT("1102"));
            TestTrue(TEXT("Safe uses the four berth digits"), Safe->KeypadLock->TryUnlock([] { return true; }));
            TestTrue(TEXT("Lock resets after a grant"), Safe->KeypadLock->IsLocked());
            for (int32 Digit : {1, 1, 0, 2})
                Safe->PressDigit(Digit);
            TestEqual(TEXT("Code without an interacting pilot cannot authorize storage"),
                Safe->Readout->TextRenderColor, FColor(255, 105, 105));
            Room->HidePlayerSidearmSafe();
            TestTrue(TEXT("Clearing the berth removes the safe keypad"), Safe->IsActorBeingDestroyed() || !IsValid(Safe));
        }
    }
    else
        AddError(TEXT("Player berth has no officer quarters for the safe"));
    int32 Cabins = 0;
    for (TActorIterator<AOrionOfficerQuarters> It(World); It; ++It)
    {
        const FString Class = It->GetClass()->GetName();
        if (!Class.Contains(TEXT("JuniorOfficerQuarters")) && !Class.Contains(TEXT("SeniorOfficerQuarters")))
            continue;

        int32 WoodBoards = 0;
        for (const FOrionQuarterProp& Prop : It->Furnishings)
            for (UMaterialInterface* Material : Prop.Materials)
                WoodBoards += Material && Material->GetFName() == TEXT("MI_Beach_Brown_Wood");
        TestEqual(TEXT("Wood cladding stays on the senior dry interior walls"), WoodBoards,
            Class.Contains(TEXT("SeniorOfficerQuarters")) ? 17 : 0);
        TestEqual(TEXT("Cabin and head each have an emissive fixture"),
            It->Furnishings.FilterByPredicate([](const FOrionQuarterProp& Prop)
            {
                return Prop.Mesh && Prop.Mesh->GetFName() == TEXT("SM_OrionOfficerCabinCeilingFixture");
            }).Num(), 2);
        int32 WardrobeDoors = 0;
        int32 HeadDoors = 0;
        int32 ShowerDoors = 0;
        for (const FOrionCabinetDoorPlacement& Door : It->InteriorDoors)
        {
            if (!Door.Mesh || FMath::IsNearlyZero(Door.SwingDegrees))
                continue;
            if (Door.ClosedCollisionExtent.IsZero())
                ++WardrobeDoors;
            else if (Door.Mesh->GetFName() == TEXT("Fenris_Bathroom_StallDoor02_1"))
                ++ShowerDoors;
            else
                ++HeadDoors;
        }
        TestEqual(TEXT("Cabin has exactly three authored interior doors"), It->InteriorDoors.Num(), 3);
        TestEqual(TEXT("Wardrobe has a swinging non-blocking door"), WardrobeDoors, 1);
        TestEqual(TEXT("Private head has a swinging door with a closed barrier"), HeadDoors, 1);
        TestEqual(TEXT("Enclosed shower has a swinging door with a closed barrier"), ShowerDoors, 1);
        double ToiletY = MAX_dbl;
        double ShowerY = -MAX_dbl;
        for (const FOrionQuarterProp& Prop : It->Furnishings)
        {
            if (!Prop.Mesh)
                continue;
            const FName MeshName = Prop.Mesh->GetFName();
            const double Y = Prop.Transform.TransformPosition(Prop.Mesh->GetBounds().Origin).Y;
            if (MeshName == TEXT("SM_BedroomToliet") || MeshName == TEXT("SM_BedroomToliet_LidUp") ||
                MeshName == TEXT("SM_OrionHeadToilet") || MeshName == TEXT("SM_OrionHeadToilet_LidUp"))
                ToiletY = Y;
            if (MeshName == TEXT("SM_ShowerHeadFaucet") || MeshName == TEXT("SM_OrionHeadShowerFixture"))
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
            const auto* Switch = It->FindComponentByClass<UStaticMeshComponent>();
            if (TestNotNull(TEXT("Cabin lights have a visible switch"), Switch))
                TestTrue(TEXT("Cabin switch keeps its authored dimensions on the scaled ship"),
                    Switch->GetComponentScale().Equals(FVector(.16, .035, .105), .001));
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
