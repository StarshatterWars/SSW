#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "Engine/DataTable.h"
#include "GameStructs_System.h"
#include "Power.h"
#include "SpaceBoost.h"
#include "Drive.h"
#include "Ship.h"
#include "ShipDesignRegistry.h"
#include "WeaponDesignRegistry.h"
#include "Misc/ScopeExit.h"
#include "StarshatterShipDesignSubsystem.h"
#include "Engine/GameInstance.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFalconPropulsionTest,"Starshatter.Fighters.FalconPropulsion",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFalconPropulsionTest::RunTest(const FString& Parameters)
{
    auto* Table=LoadObject<UDataTable>(nullptr,TEXT("/Game/Game/DT_ShipDesign.DT_ShipDesign"));
    const auto* F=Table?Table->FindRow<FShipDesign>(TEXT("Falcon"),TEXT("Propulsion")):nullptr;
    const auto* S=Table?Table->FindRow<FShipDesign>(TEXT("Stormhawk"),TEXT("Propulsion")):nullptr;
    if(!TestNotNull(TEXT("Falcon"),F)||!TestNotNull(TEXT("Stormhawk"),S))return false;
    TestEqual(TEXT("Navigation component matches Stormhawk coverage"),F->NavSys.Num(),S->NavSys.Num());
    TestTrue(TEXT("Falcon has navigation"),F->NavSys.Num()>0);
    TestEqual(TEXT("Computer coverage"),F->Computer.Num(),S->Computer.Num());
    if(!TestTrue(TEXT("Reactor and drive exist"),!F->Power.IsEmpty()&&!F->Drive.IsEmpty()))return false;
    TestEqual(TEXT("Authored Falcon reactor output"),F->Power[0].Output,65.f);
    constexpr double FalconScale = 0.067584481;
    const FVector PortNozzle = FVector(-174.0741, 33.3333, 11.1111) * FalconScale;
    const FVector StarboardNozzle(PortNozzle.X, -PortNozzle.Y, PortNozzle.Z);
    if (TestEqual(TEXT("Two Falcon exhaust nozzles"),F->Drive[0].Ports.Num(),2))
    {
        TestTrue(TEXT("Port exhaust matches hull nozzle"),F->Drive[0].Ports[0].Location.Equals(PortNozzle,0.001));
        TestTrue(TEXT("Starboard exhaust matches hull nozzle"),F->Drive[0].Ports[1].Location.Equals(StarboardNozzle,0.001));
    }
    if (TestTrue(TEXT("Falcon RCS ports exist"),!F->Thruster.IsEmpty() && !F->Thruster[0].Ports.IsEmpty()))
        TestTrue(TEXT("RCS shares the engine port scale convention"),F->Thruster[0].Ports[0].Location.Equals(FVector(0, -29.6296, 11.1111) * FalconScale,0.001));
    {
        const FShipDesign CachedFalcon = *F;
        ON_SCOPE_EXIT { Table->AddRow(TEXT("Falcon"), CachedFalcon); };
        auto* Importer = NewObject<UStarshatterShipDesignSubsystem>(NewObject<UGameInstance>());
        TestTrue(TEXT("Definition reparse preserves runtime exhaust coordinates"),Importer->ReimportFalconFlightSystems());
        const auto* Reparsed = Table->FindRow<FShipDesign>(TEXT("Falcon"),TEXT("Reparsed exhaust"));
        if (TestNotNull(TEXT("Reparsed Falcon"),Reparsed) && !Reparsed->Drive.IsEmpty() && !Reparsed->Drive[0].Ports.IsEmpty())
            TestTrue(TEXT("Canonical JSON keeps the Falcon nozzle at the authored scale"),Reparsed->Drive[0].Ports[0].Location.Equals(PortNozzle,0.001));
        if (Reparsed && TestTrue(TEXT("Falcon landing gear definition exists"),!Reparsed->LandingGear.IsEmpty())
            && TestEqual(TEXT("Three authored gear entries"),Reparsed->LandingGear[0].GearItems.Num(),3))
        {
            const auto& Gear = Reparsed->LandingGear[0].GearItems;
            TestTrue(TEXT("Nose endpoint matches the fitted landing gear"),Gear[0].End.Equals(FVector(0,-28,120) * FalconScale,0.001));
            TestTrue(TEXT("Legacy left endpoint scaled once"),Gear[1].End.Equals(FVector(-40,-37,-75) * FalconScale,0.001));
            TestTrue(TEXT("Legacy right endpoint scaled once"),Gear[2].End.Equals(FVector(40,-37,-75) * FalconScale,0.001));
        }
    }
    F=Table->FindRow<FShipDesign>(TEXT("Falcon"),TEXT("Restored propulsion"));
    const auto Original=ShipDesignRegistry::GetAll();
    const auto OriginalWeapons=WeaponDesignRegistry::GetAll();
    ON_SCOPE_EXIT {ShipDesignRegistry::Clear();WeaponDesignRegistry::Clear();for(const auto& P:OriginalWeapons)WeaponDesignRegistry::RegisterDesign(P.Key,P.Value);for(const auto& P:Original)ShipDesignRegistry::RegisterDesign(P.Key,P.Value);};
    auto* Weapons=LoadObject<UDataTable>(nullptr,TEXT("/Game/Game/DT_WeaponDesign.DT_WeaponDesign"));
    if(!TestNotNull(TEXT("Weapons table"),Weapons))return false;
    for(const auto& P:Weapons->GetRowMap())WeaponDesignRegistry::RegisterDesign(P.Key,*reinterpret_cast<const FWeaponDesign*>(P.Value));
    // Reproduce a definition with an unnamed nav block. A row count alone
    // missed the runtime conversion dropping this valid component.
    FShipDesign Unnamed=*F;
    for(auto& N:Unnamed.NavSys)N.DesignName.Empty();
    ShipDesignRegistry::RegisterDesign(FName(TEXT("Falcon")),Unnamed);
    auto* Runtime=ShipDesignRegistry::FindLegacy(FName(TEXT("Falcon")));
    if(!TestNotNull(TEXT("Runtime Falcon design"),Runtime))return false;
    TestTrue(TEXT("Unnamed navigation is created at runtime"),Runtime->navsystems.size()>0);
    TestNotNull(TEXT("Runtime navigation pointer"),Runtime->navsys);
    TestEqual(TEXT("Runtime lift coefficient"),Runtime->CL,F->CL);
    TestEqual(TEXT("Runtime atmospheric agility factor"),Runtime->air_factor,F->AirFactor);
    TestEqual(TEXT("Runtime induced drag coefficient"),Runtime->CD,F->CD);
    TestEqual(TEXT("Runtime stall angle"),Runtime->stall,F->Stall);
    PowerSource Reactor(F->Power[0].Type,F->Power[0].Output,F->Power[0].Fuel);
    Drive Engine(F->Drive[0].Type,F->Drive[0].Thrust,F->Drive[0].Augmenter,false);
    Reactor.AddClient(&Engine);
    float Output=0;
    for(int32 I=0;I<300;++I){Engine.SetThrottle(100,false,1./60.);Reactor.ExecFrame(1./60.);Output=Engine.GetThrust(1./60.);}
    TestTrue(TEXT("Real reactor supplies positive drive thrust at full throttle"),Output>0.f);
    AddInfo(FString::Printf(TEXT("Falcon full-throttle output %.3f, visual power %.3f"),Output,Engine.GetVisualPower()));
    const float NormalThrust=Output;
    for(int32 I=0;I<120;++I){Engine.SetThrottle(100,true,1./60.);Reactor.ExecFrame(1./60.);Output=Engine.GetThrust(1./60.);}
    TestTrue(TEXT("Held augmenter spools on"),Engine.IsAugmenterOn());
    TestTrue(TEXT("Augmenter increases actual engine thrust"),Output>NormalThrust);
    TestTrue(TEXT("Augmenter increases exhaust power"),Engine.GetVisualPower()>1.f);
    Engine.SetThrottle(100,false,2.);Reactor.ExecFrame(1./60.);
    TestFalse(TEXT("Released augmenter spools off"),Engine.IsAugmenterOn());
    Engine.SetThrottle(0,false,2.);Reactor.ExecFrame(1./60.);
    TestEqual(TEXT("Zero throttle gives zero thrust"),Engine.GetThrust(1./60.),0.f);

    class FArcadeBoostProbe : public Ship
    {
    public:
        explicit FArcadeBoostProbe(ShipDesign* Design) : Ship("Boost fixture", "", Design, 1, 0, nullptr, false) {}
        void LoadQualificationStores() { mass = 18.94f; }
        void SetSpeedComponents(double Linear, double Arcade)
        {
            velocity = GetHeading() * Linear;
            arcade_velocity = GetHeading() * Arcade;
        }
    };

    const int SavedModel = Ship::GetFlightModel();
    ON_SCOPE_EXIT { Ship::SetFlightModel(SavedModel); };
    Ship::SetFlightModel(Ship::FM_ARCADE);
    FArcadeBoostProbe Boosted(Runtime);
    Drive* BoostDrive = Boosted.GetMainDrive();
    if (!TestNotNull(TEXT("Arcade fixture main drive"), BoostDrive)) return false;
    BoostDrive->SetPowerOn();
    Boosted.SetThrottle(100.0);
    Boosted.ExecThrottle(2.0);
    Boosted.SetAugmenter(true);
    BoostDrive->SetThrottle(100.0, true, 2.0);
    TestTrue(TEXT("Arcade fixture starts with an active augmenter"), BoostDrive->IsAugmenterOn());

    const double Limit = SSWBoost::Limit(Boosted);
    TestEqual(TEXT("Falcon boost ceiling matches the original qualification route"), Limit, 500.);
    Boosted.LoadQualificationStores();
    Boosted.SetSpeedComponents(0., 0.);
    for (int32 i=0; i<60*24; ++i)
    {
        for (int32 j=0; j<Boosted.GetReactors().size(); ++j)
            Boosted.GetReactors()[j]->ExecFrame(1./24.);
        Boosted.ExecPhysics(1./24.);
    }
    AddInfo(FString::Printf(TEXT("Falcon boost trial speed %.2f force %.3f mass %.3f drag %.4f"),
        Boosted.GetVelocity().Size(),Boosted.Physical::GetThrust(),Boosted.GetMass(),Boosted.GetDrag()));
    TestTrue(TEXT("Powered Falcon reaches the route speed from rest"),
        FMath::IsNearlyEqual(Boosted.GetVelocity().Size(), Limit, .5));
    Boosted.SetSpeedComponents(Limit * 0.7, Limit * 0.6);
    Boosted.ExecPhysics(0.001);
    TestTrue(TEXT("Augmenter caps combined arcade and linear velocity"), FMath::IsNearlyEqual(Boosted.GetVelocity().Size(), Limit, 0.01));
    Boosted.SetSpeedComponents(Limit * 0.2, Limit * 0.2);
    Boosted.ExecPhysics(0.001);
    TestTrue(TEXT("Below cap, the arcade component is counted once"), FMath::IsNearlyEqual(Boosted.GetVelocity().Size(), Limit * 0.4, 0.2));
    return true;
}
#endif
