#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "OrionLaunchBayComponent.h"
#include "OrionReadyRoomTerminal.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOrionGalleyTest, "Starshatter.Orion.Galleys",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOrionGalleyTest::RunTest(const FString&)
{
    const auto* Layout = LoadObject<UOrionLaunchBayLayout>(nullptr,
        TEXT("/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay.DA_OrionLaunchBay"));
    if (!TestNotNull(TEXT("Orion layout"), Layout)) return false;
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    int32 Rooms = 0, Tables = 0, Seats = 0;
    for (const auto& Ref : Layout->InteriorSections)
    {
        auto* Section = Ref.Asset.LoadSynchronous();
        if (!TestNotNull(TEXT("Streamed room section"), Section)) continue;
        for (const auto& Placement : Section->Rooms)
        {
            TArray<FBoxSphereBounds> Tops;
            TMap<FName, int32> Counts;
            TArray<const FOrionQuarterProp*> Chairs;
            bool bKitchen = false;
            for (const auto& Prop : Placement.Furnishings)
            {
                if (!Prop.Mesh) continue;
                const auto Name = Prop.Mesh->GetFName();
                ++Counts.FindOrAdd(Name);
                bKitchen |= Name == TEXT("SM_OrionGalleyRange");
                if (Name == TEXT("SM_OrionMessTable") || Name == TEXT("SM_OrionEnlistedTable"))
                    Tops.Add(Prop.Mesh->GetBounds().TransformBy(Prop.Transform));
                if (Name == TEXT("SM_OrionMessSeat")) Chairs.Add(&Prop);
            }
            if (!bKitchen) continue;
            ++Rooms;
            Tables += Tops.Num();
            Seats += Chairs.Num();
            for (const TCHAR* Asset : { TEXT("SM_OrionCoffeeStation"), TEXT("SM_OrionWasteBin"), TEXT("SM_OrionTrayReturn"), TEXT("SM_OrionHotSign"), TEXT("SM_OrionMessServingLine") })
                TestEqual(Asset, Counts.FindRef(FName(Asset)), 1);
            TestEqual(TEXT("Cold drinks"), Counts.FindRef(TEXT("SM_OrionMessDrinkStation")), 2);
            TestEqual(TEXT("Cold placards"), Counts.FindRef(TEXT("SM_OrionColdSign")), 2);
            for (const auto& Top : Tops)
            {
                int32 Left = 0, Right = 0;
                const int32 Expected = Top.BoxExtent.X > 260 ? 7 : Top.BoxExtent.X > 150 ? 5 : 2;
                for (auto* Chair : Chairs)
                {
                    const FVector Delta = Chair->Transform.TransformPosition(Chair->Mesh->GetBounds().Origin) - Top.Origin;
                    if (FMath::Abs(Delta.X) > Top.BoxExtent.X || FMath::Abs(FMath::Abs(Delta.Y)-86.) > .5) continue;
                    if (Delta.Y > 0.) ++Right; else ++Left;
                    TestTrue(TEXT("Backrest faces away from table"), Chair->Transform.GetUnitAxis(EAxis::X).Y * Delta.Y > 85.);
                }
                TestEqual(TEXT("Left row"), Left, Expected);
                TestEqual(TEXT("Right row"), Right, Expected);
            }
            const auto Mount = Placement.Transform;
            auto* Room = World->SpawnActorDeferred<AOrionOfficerQuarters>(Placement.RoomClass, Mount,
                nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
            if (!TestNotNull(TEXT("Mess spawn"), Room)) continue;
            Room->Furnishings = Placement.Furnishings;
            Room->FinishSpawning(Mount);
            if (!Room->HasActorBegunPlay()) Room->DispatchBeginPlay();
            TArray<AActor*> Children;
            Room->GetAttachedActors(Children);
            int32 Feeds = 0;
            for (AActor* Child : Children)
                if (const auto* Screen = Cast<AOrionReadyRoomTerminal>(Child))
                    if (Screen->Screen == EOrionReadyRoomScreen::Footage && Screen->bDisplayOnly) ++Feeds;
            TestEqual(TEXT("One video screen per galley"), Feeds, 1);
        }
    }
    TestEqual(TEXT("Partitioned galleys"), Rooms, 13);
    TestEqual(TEXT("Dining tables"), Tables, 54);
    TestEqual(TEXT("Dining chairs"), Seats, 468);
    World->DestroyWorld(false);
    return true;
}
#endif
