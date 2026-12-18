#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Farcaster.h"
#include "Galaxy.h"
#include "OrbitalRegion.h"
#include "QuantumDrive.h"
#include "QuantumTravel.h"
#include "Ship.h"
#include "ShipDesign.h"
#include "ShipDesignRegistry.h"
#include "Sim.h"
#include "SimRegion.h"
#include "StarSystem.h"

namespace
{
    // Provide power and align the approach lane without a mission power grid.
    class FRuntimeGateDrive : public Farcaster
    {
    public:
        FRuntimeGateDrive() : Farcaster(100,10) {}
        void Prime(const FVector& Center, const FVector& Axis)
        {
            start_point = Center;
            approach_point[0] = Center - Axis * 2000.;
            SetPowerOn();
            energy = capacity;
        }
    };

    class FRuntimeGateHull : public Ship
    {
    public:
        FRuntimeGateHull(ShipDesign* Design, const char* Label)
            : Ship(Label,"",Design,0,0,nullptr,false)
        {
            farcaster = &Drive;
            Drive.SetShip(this);
        }
        ~FRuntimeGateHull() override { farcaster = nullptr; }
        FRuntimeGateDrive Drive;
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiveGateTransitTest,"Starshatter.Travel.LiveGate.RoundTrips",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FLiveGateTransitTest::RunTest(const FString&)
{
    Galaxy* Catalog = Galaxy::GetInstance();
    if (!TestNotNull(TEXT("Game galaxy loaded"), Catalog)) return false;
    TUniquePtr<Sim> Owned;
    if (!Sim::GetSim()) Owned = MakeUnique<Sim>(nullptr);
    Sim* Simulation = Sim::GetSim();
    if (!Simulation || Simulation->GetActiveRegion()) return false;
    ShipDesign* Design = ShipDesignRegistry::FindLegacy("Falcon");
    ShipDesign* GateDesign = ShipDesignRegistry::FindLegacy("Farcaster");
    if (!TestNotNull(TEXT("Falcon design loaded"),Design) ||
        !TestNotNull(TEXT("Farcaster design loaded"),GateDesign)) return false;
    auto RoundTrip = [&](const char* From, const char* To)
    {
        StarSystem* Source = Catalog->FindSystemByRegion(From);
        StarSystem* Target = Catalog->FindSystemByRegion(To);
        if (!Source || !Target || Source == Target) { AddError(TEXT("Missing gate systems")); return; }
        OrbitalRegion* First = Source->FindRegion(From);
        OrbitalRegion* Second = Target->FindRegion(To);
        if (!First || !Second) { AddError(TEXT("Missing gate regions")); return; }
        SimRegion A(Simulation,First), B(Simulation,Second);
        auto Link = [](SimRegion& Origin, SimRegion& Destination)
        {
            for (ListIter<Text> It = Origin.GetOrbitalRegion()->GetLinks(); ++It;)
                if (!FCStringAnsi::Stricmp(It.value()->data(),Destination.GetName()))
                    Origin.GetLinks().append(&Destination);
        };
        Link(A,B);
        Link(B,A);
        FRuntimeGateHull Left(GateDesign,From), Right(GateDesign,To);
        Left.SimObject::SetRegion(&A);
        Right.SimObject::SetRegion(&B);
        Left.MoveTo(FVector(5000,6000,7000));
        Right.MoveTo(FVector(-9000,8000,-7000));
        Left.Drive.SetDest(&Right);
        Right.Drive.SetDest(&Left);
        ON_SCOPE_EXIT {
            Left.Drive.SetDest(nullptr);
            Right.Drive.SetDest(nullptr);
            Left.SimObject::SetRegion(nullptr);
            Right.SimObject::SetRegion(nullptr);
        };
        Ship* Pilot = new Ship("Transit pilot","",Design,0,0,nullptr,false);
        A.InsertObject(Pilot);
        A.SetPlayerShip(Pilot);
        auto Cross = [&](SimRegion& Origin, SimRegion& Destination, FRuntimeGateHull& Entry, FRuntimeGateHull& Exit)
        {
            Simulation->RequestHyperJump(Pilot,&Destination,FVector::ZeroVector,0,nullptr,nullptr,false);
            Simulation->ResolveHyperList();
            TestTrue(TEXT("No gate bypass"),Pilot->GetRegion()==&Origin);
            const FVector Axis = Pilot->GetHeading().GetSafeNormal();
            Entry.Drive.Prime(Entry.GetLocation(),Axis);
            Pilot->MoveTo(Entry.GetLocation()-Axis*500.);
            Pilot->SetVelocity(Axis*250.);
            if (!TestTrue(TEXT("Inbound approach accepted"),Entry.Drive.CanEnter(*Pilot))) return false;
            for (int Frame=0; Frame<60 && Pilot->GetRegion()==&Origin; ++Frame)
            {
                Entry.Drive.ExecFrame(1./60.);
                Simulation->ResolveHyperList();
            }
            if (!TestTrue(TEXT("Pilot transferred"),Pilot->GetRegion()==&Destination)) return false;
            TestTrue(TEXT("Single owner"),Destination.GetPlayerShip()==Pilot && !Origin.GetShips().contains(Pilot));
            TestTrue(TEXT("Exit location"),Pilot->GetLocation().Equals(Exit.GetLocation(),1.));
            TestTrue(TEXT("Exit velocity"),Pilot->GetVelocity().Equals(Exit.GetHeading()*500.,1.));
            for (int Frame=0; Frame<48; ++Frame) Exit.Drive.ExecFrame(1./60.);
            TestTrue(TEXT("Warp released"),Pilot->GetWarpFactor()<=1.);
            AddInfo(FString::Printf(TEXT("Crossed %hs -> %hs"),Origin.GetName(),Destination.GetName()));
            return true;
        };
        if (Cross(A,B,Left,Right)) Cross(B,A,Right,Left);
    };
    RoundTrip("Nero","Lornas");
    RoundTrip("Trellis","Khaital");
    return !HasAnyErrors();
}
#endif
