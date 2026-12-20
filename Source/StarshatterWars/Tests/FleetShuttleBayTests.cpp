#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Camera.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/DataTable.h"
#include "ExternalBerthGuidance.h"
#include "FlightDeck.h"
#include "LandingGear.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "NativeShipGeometry.h"
#include "ScopedTestWorldContext.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Ship.h"
#include "ShipActor.h"
#include "ShipDesignRegistry.h"
#include "ShipVisualCatalog.h"
#include "StarshatterShipDesignSubsystem.h"
#include "StarshatterWeaponDesignSubsystem.h"
#include "WeaponDesignRegistry.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFleetShuttleBayTest, "Starshatter.Facilities.FleetShuttleBays",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFleetShuttleBayTest::RunTest(const FString&)
{

    const FString DataRoot = FPaths::ProjectContentDir()/TEXT("GameData/Ships");
    FString Json;
    TArray<TSharedPtr<FJsonValue>> Bays;
    if (!FFileHelper::LoadFileToString(Json,*(DataRoot/TEXT("fleet_shuttle_bays.json"))) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json),Bays))
        return false;

    const auto Previous = ShipDesignRegistry::GetAll();
    const auto PreviousWeapons = WeaponDesignRegistry::GetAll();
    ON_SCOPE_EXIT
    {
        ShipDesignRegistry::Clear();
        WeaponDesignRegistry::Clear();
        for (const auto& Pair : PreviousWeapons)
            WeaponDesignRegistry::RegisterDesign(Pair.Key,Pair.Value);
        for (const auto& Pair : Previous)
            ShipDesignRegistry::RegisterDesign(Pair.Key,Pair.Value);
    };
    auto* Weapons = NewObject<UDataTable>();
    if (!TestTrue(TEXT("The weapon catalog loads"),UStarshatterWeaponDesignSubsystem::ImportJsonCatalog(
        *Weapons,FPaths::ProjectContentDir()/TEXT("GameData/Weapons/wep.json"))))
        return false;
    for (const auto& Pair : Weapons->GetRowMap())
        WeaponDesignRegistry::RegisterDesign(Pair.Key,*reinterpret_cast<const FWeaponDesign*>(Pair.Value));

    auto* Designs = NewObject<UDataTable>();
    Designs->RowStruct = FShipDesign::StaticStruct();
    if (!TestTrue(TEXT("The current design table loads"), UStarshatterShipDesignSubsystem::ImportJsonCatalog(
        *Designs, DataRoot/TEXT("ships.json"))))
        return false;
    const FName ShuttleName(TEXT("Zodiac"));
    const auto* ShuttleRow = Designs->FindRow<FShipDesign>(ShuttleName,TEXT("Fleet shuttle recovery"));
    if (!TestNotNull(TEXT("Zodiac design"),ShuttleRow))
        return false;
    ShipDesignRegistry::RegisterDesign(ShuttleName,*ShuttleRow);
    auto* ShuttleDesign = ShipDesignRegistry::FindLegacy(ShuttleName);
    if (!TestNotNull(TEXT("Zodiac legacy flight model"),ShuttleDesign))
        return false;

    auto* World = UWorld::CreateWorld(EWorldType::EditorPreview,false);
    FScopedSSWTestWorldContext Context(World);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    Camera Pose;
    FNativeShipGeometry Geometry;
    int32 Counter = 0;
    for (const auto& Row : Bays)
    {
        const FString Name = Row->AsObject()->GetStringField(TEXT("Design"));
        const FName Key(*Name);
        const auto* Design = Designs->FindRow<FShipDesign>(Key,TEXT("Fleet shuttle bay"));
        if (!TestNotNull(*Name, Design))
            continue;
        ShipDesignRegistry::RegisterDesign(Key,*Design);
        auto* Legacy = ShipDesignRegistry::FindLegacy(Key);
        if (!TestNotNull(*Name,Legacy))
            continue;
        Ship Runtime(TCHAR_TO_UTF8(*Name),"",Legacy,1,0,nullptr,false);
        Runtime.CloneCam(Pose);
        // Registration gives the design a single shared landing and departure slot.
        if (!TestEqual(*FString::Printf(TEXT("%s has a single deck"),*Name),Runtime.NumFlightDecks(),1))
            continue;
        auto* Deck = Runtime.GetFlightDeck(0);
        TestTrue(TEXT("One deck handles launch and recovery"),Deck->IsSharedShuttleBay() &&
            Deck->IsLaunchDeck() && Deck->IsRecoveryDeck());
        TestEqual(TEXT("The deck only accepts one shuttle"),Deck->SpaceLeft(static_cast<int32>(CLASSIFICATION::LCA)),1);
        TestEqual(TEXT("The ship cannot use the shuttle bay as a fighter launch bay"),
            Deck->SpaceLeft(static_cast<int32>(CLASSIFICATION::FIGHTER)),0);

        auto* Class = ShipVisualCatalog::Resolve(Name,Design->Model);
        if (!TestNotNull(*Name,Class))
            continue;
        auto* Visual = World->SpawnActor<AShipActor>(Class,FVector::ZeroVector,FRotator::ZeroRotator);
        if (!TestNotNull(*Name,Visual))
            continue;
        Visual->SetActorScale3D(FVector(Design->Scale));
        Visual->BindRuntimeShip(&Runtime);
        ON_SCOPE_EXIT { Visual->BindRuntimeShip(nullptr); Visual->Destroy(); };
        const auto* Facilities = Visual->FindComponentByTag<UStaticMeshComponent>(TEXT("FleetCargoFacilities"));
        if (!TestNotNull(*FString::Printf(TEXT("%s has mounted facilities on %s"),*Name,
            *GetNameSafe(Visual->HullMesh ? Visual->HullMesh->GetStaticMesh().Get() : nullptr)),Facilities))
            continue;
        if (!TestTrue(TEXT("The pad has an authored center socket"),Facilities->DoesSocketExist(TEXT("DeckSurface"))))
            continue;
        TestTrue(TEXT("Live hull uses a derived shell with an internal bay aperture"),
            Visual->HullMesh->GetStaticMesh() && Visual->HullMesh->GetStaticMesh()->GetName().EndsWith(TEXT("_ShuttleBayHull")));
        auto* Door = Visual->FindComponentByTag<UStaticMeshComponent>(TEXT("FleetShuttleBayDoor"));
        TestTrue(*FString::Printf(TEXT("%s seals its idle bay"),*Name),Door && Door->IsVisible());
        Deck->Orient(&Runtime);
        const FVector Pad = Visual->GetSimulationPartTransform(*Facilities).TransformPosition(
            Facilities->GetSocketTransform(TEXT("DeckSurface"),RTS_Component).GetLocation());
        const FVector PadLegacy(Pad.Y,Pad.Z,Pad.X);
        TestTrue(*FString::Printf(TEXT("%s landing spot matches the pad"),*Name),
            PadLegacy.Equals(Deck->GetMountLocation(),7.5));
        const FVector Path = Deck->EndPoint()-Deck->StartPoint();
        TestEqual(TEXT("The shared bay has an ILS marker at each approach gate"),Deck->NumHoops(),4);
        for (int32 Marker=0; Marker<4; ++Marker)
        {
            FVector Corners[4];
            if (!TestTrue(TEXT("Each ILS gate has four corners"),Deck->GetILSHoopCorners(Marker,Corners)))
                continue;
            FVector Center=FVector::ZeroVector;
            for (const FVector& Corner:Corners)
                Center+=Corner*.25;
            TestTrue(TEXT("ILS markers follow the internal bay centerline"),
                Center.Equals(Deck->EndPoint()-Path*((Marker+1)/4.),.10));
        }
        FVector Hit;
        Weapon* HitWeapon = nullptr;
        TestEqual(*FString::Printf(TEXT("%s has a clear shuttle approach"),*Name),
            Geometry.Ray(*Visual,Pose,Deck->StartPoint(),Path.GetSafeNormal(),Path.Size(),Hit,HitWeapon),0);
        if (Facilities->DoesSocketExist(TEXT("CargoPortA")))
        {
            FVector Berth,Outward;
            const bool HasBerth = Visual->GetCargoPort(Pose,0,90.,Berth,Outward);
            TestTrue(TEXT("The internal cargo bay has one approach endpoint"),HasBerth);
            TestFalse(TEXT("There is no separate exterior cargo port"),Visual->GetCargoPort(Pose,1,90.,Berth,Outward));
            if (HasBerth)
                TestTrue(TEXT("Cargo guidance and shuttle recovery use the same approach side"),
                    FVector::DotProduct(-Path.GetSafeNormal(),Outward)>.99);
        }

        Ship Shuttle("Recovery Zodiac","",ShuttleDesign,1,0,nullptr,false);
        Camera InboundFrame;
        InboundFrame.Clone(Runtime.GetCam());
        InboundFrame.Yaw(Deck->Azimuth());
        Shuttle.CloneCam(InboundFrame);
        Shuttle.MoveTo(Deck->EndPoint()-Path.GetSafeNormal()*20.0);
        Shuttle.SetFlightPhase(EOPSMode::APPROACH);
        auto* Inbound = new InboundSlot(&Shuttle,Deck,0,1);
        Deck->Inbound(Inbound);
        Inbound->Clear(false);
        TestFalse(TEXT("Uncleared approach keeps bay sealed"),Deck->NeedsSharedBayDoorsOpen());
        TestFalse(TEXT("Uncleared shuttle cannot capture"),Deck->Dock(&Shuttle));
        Inbound->Clear();
        TestTrue(TEXT("Cleared final approach requests open doors"),Deck->NeedsSharedBayDoorsOpen());
        Visual->UpdateFleetShuttleBayDoor(1.5f);
        TestTrue(TEXT("Open bay door clears the aperture"),Door && !Door->IsVisible());
        if (TestTrue(*FString::Printf(TEXT("%s captures a cleared Zodiac"),*Name),
            Deck->Recover(&Shuttle) && Shuttle.GetFlightPhase() == EOPSMode::DOCKING))
        {
            const LandingGear* Gear = Shuttle.GetGear();
            const double Clearance = Gear ? Gear->GetClearance() : 0.0;
            const FVector Start = Shuttle.GetLocation();
            const FVector Stop = Deck->GetMountLocation()+Runtime.GetCam().vup()*Clearance;
            Deck->ExecFrame(2.0);
            TestTrue(TEXT("Capture advances toward the deck stop without snapping to it"),
                FVector::Dist(Shuttle.GetLocation(),Stop)<FVector::Dist(Start,Stop) && !Shuttle.GetLocation().Equals(Stop,.01));
            const FVector CarrierDelta(30.,-17.,42.);
            Runtime.MoveTo(Runtime.GetLocation()+CarrierDelta);
            Runtime.SetVelocity(FVector(10.,0.,15.));
            Deck->ExecFrame(3.0);
            Deck->ExecFrame(.01);
            TestEqual(TEXT("Zodiac completes docking"),Shuttle.GetFlightPhase(),EOPSMode::DOCKED);
            TestTrue(TEXT("Zodiac reaches the deck stop on a moving freighter"),
                Shuttle.GetLocation().Equals(Stop+CarrierDelta,.10) && Shuttle.GetVelocity().Equals(Runtime.GetVelocity(),.10));
            TestTrue(TEXT("The parked shuttle keeps its single slot"),Deck->GetShip(0)==&Shuttle);
            TestTrue(TEXT("The captured shuttle leaves the approach queue"),!Shuttle.GetInbound());
            TestFalse(TEXT("Parked shuttle requests closed doors"),Deck->NeedsSharedBayDoorsOpen());
            Visual->UpdateFleetShuttleBayDoor(2.f);
            TestTrue(TEXT("Door seals after the shuttle parks"),Door && Door->IsVisible());
        }
        ++Counter;
    }
    TestEqual(TEXT("All active noncarrier fleet designs and the Q-ship are checked"),Counter,28+3+3);
    return true;
}
#endif
