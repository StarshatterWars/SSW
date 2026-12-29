#include "Game.h"
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "TrafficThreat.h"
#include "Misc/AutomationTest.h"
#include "SimContact.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWOpsTracking,"Starshatter.Operations.Tracking",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSSWOpsTracking::RunTest(const FString&)
{
    TestTrue(TEXT("Before expiry"), SimContact::Freshness(9999,0,10.) > 0.);
    TestEqual(TEXT("At expiry"), SimContact::Freshness(10000,0,10.),0.);
    TestEqual(TEXT("After expiry"), SimContact::Freshness(10001,0,10.),0.);
    TestEqual(TEXT("Clock rollover"), SimContact::Freshness(250,0xffffff06u,1.),.5);
    SimContact Source, Shared;
    Source.sampled = Source.pending = true;
    Source.time = 100;
    Source.loc = FVector(10,20,30);
    TestTrue(TEXT("New report"),Source.ConsumeObservation());
    Shared.Merge(&Source);
    TestFalse(TEXT("No republishing"),Source.ConsumeObservation());
    Source.time = 90;
    Source.loc = FVector::ZeroVector;
    Shared.Merge(&Source);
    TestEqual(TEXT("No backwards time"),uint32(Shared.time),100u);
    TestTrue(TEXT("Preserve observed position"),Shared.Location().Equals(FVector(10,20,30)));
    return true;
}
#endif
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "MissionEvent.h"
#include "SimRegion.h"
#include "Sensor.h"
#include "Ship.h"
#include "ShipDesign.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWOpsUncertainty,"Starshatter.Operations.Uncertainty",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSSWOpsUncertainty::RunTest(const FString&)
{
    const FVector Origin(100,100,100);
    const auto A = SimContact::BearingEstimate(Origin,Origin+FVector(27000,0,0));
    const auto B = SimContact::BearingEstimate(Origin,Origin+FVector(47000,0,0));
    TestTrue(TEXT("Same bin reveals no exact range"), A.Equals(B));
    TestTrue(TEXT("Bearing retained"), (A-Origin).GetSafeNormal().Equals(FVector::ForwardVector));
    TestEqual(TEXT("No decoys"),SimContact::MaskReturn(.4,24000.,0),.4);
    TestEqual(TEXT("Burn through"),SimContact::MaskReturn(.4,1000.,2),.4);
    TestTrue(TEXT("Countermeasure breaks weak lock"),SimContact::MaskReturn(.4,24000.,1)<.25);
    TestTrue(TEXT("Uncertainty grows"),SimContact::ErrorRadius(0.,5.)>SimContact::ErrorRadius(0.,1.));
    SimContact Radar,Passive,First,Second;
    Radar.sampled=Passive.sampled=true;
    Radar.time=Passive.time=100;
    Radar.loc=FVector(27000,0,0);
    Radar.d_act=.8f;
    Passive.loc=A;
    Passive.error=12500.;
    Passive.d_pas=.9f;
    First.Merge(&Radar); First.Merge(&Passive);
    Second.Merge(&Passive); Second.Merge(&Radar);
    TestTrue(TEXT("Precision wins either order"), First.loc.Equals(Radar.loc) && Second.loc.Equals(Radar.loc));
    Passive.time=200;
    First.Merge(&Passive);
    TestEqual(TEXT("No radar refresh from passive"),First.activeTime,100u);
    TestEqual(TEXT("Passive updated"),First.passiveTime,200u);
    ShipDesign Hull;
    Hull.type=static_cast<int>(CLASSIFICATION::FIGHTER);
    Hull.radius=10.;
    Ship Blue("Observer","",&Hull,1,0,nullptr,false);
    Ship Red("Contact","",&Hull,2,0,nullptr,false);
    struct FObservedRegion : SimRegion {
        using SimRegion::SimRegion;
        using SimRegion::UpdateTracking;
    };
    FObservedRegion Region(nullptr,"Observation test",SimRegion::REAL_SPACE);
    Blue.SetRegion(&Region);
    Red.SetRegion(&Region);
    SimContact Disconnected(&Red,0.f,1.f);
    Disconnected.UpdateTrack();
    Disconnected.time -= 2000;
    List<SimContact> Network;
    TestFalse(TEXT("Do not publish in silence"),Sensor::PublishReport(Disconnected,Network,1));
    TestEqual(TEXT("No remote sighting"),int(Network.size()),0);
    TestTrue(TEXT("Reconnect delivers pending report"),Sensor::PublishReport(Disconnected,Network,2));
    if (Network.size()!=1) return false;
    TestFalse(TEXT("Reconnect cannot grant a firing fix"),Network.at(0)->HasFix());
    TestEqual(TEXT("Observation timestamp preserved"),Network.at(0)->time,Disconnected.time);
    TestFalse(TEXT("No duplicate delivery"),Sensor::PublishReport(Disconnected,Network,3));
    Disconnected.UpdateTrack();
    TestTrue(TEXT("New scan updates original track"),Sensor::PublishReport(Disconnected,Network,3));
    TestEqual(TEXT("Only one network track"),int(Network.size()),1);
    TestTrue(TEXT("New scan restores firing fix"),Network.at(0)->HasFix());
    SimContact* Report=Network.at(0);
    Report->time=Game::GetGameTime()-1000u;
    TestTrue(TEXT("Fix boundary"),MissionEvent::MatchesDetection(Report,MissionEvent::TRIGGER_CONFIRMED_FIX));
    --Report->time;
    TestFalse(TEXT("Old fix"),MissionEvent::MatchesDetection(Report,MissionEvent::TRIGGER_CONFIRMED_FIX));
    Report->time=Game::GetGameTime();
    Report->error=12500.;
    TestTrue(TEXT("Bearing warning"),MissionEvent::MatchesDetection(Report,MissionEvent::TRIGGER_DETECT));
    TestFalse(TEXT("Bearing cannot confirm"),MissionEvent::MatchesDetection(Report,MissionEvent::TRIGGER_CONFIRMED_FIX));
    Report->time-=600000u;
    TestFalse(TEXT("Expired warning"),MissionEvent::MatchesDetection(Report,MissionEvent::TRIGGER_DETECT));
    Network.destroy();
    auto* SelfReport = new SimContact(&Red,2.f,2.f);
    SelfReport->UpdateTrack();
    Region.GetTrackList(2).append(SelfReport);
    TestNull(TEXT("Enemy self-report invisible to observer"),Blue.FindContact(&Red));
    auto* LocalReport = new SimContact(&Red,0.f,1.f);
    LocalReport->UpdateTrack();
    Region.GetTrackList(1).append(LocalReport);
    TestTrue(TEXT("Own picture accessible"),Blue.FindContact(&Red)==LocalReport);
    Blue.SetEMCON(1);
    TestFalse(TEXT("Silent ship does not share reports"), Sensor::SharesPicture(Blue.GetEMCON()));
    TestNull(TEXT("Shared track unavailable in radio silence"),Blue.FindContact(&Red));
    Blue.SetEMCON(2);
    TestTrue(TEXT("Network picture restored"),Blue.FindContact(&Red)==LocalReport);
    LocalReport->time -= 11000;
    Region.UpdateTracking(.1);
    TestNull(TEXT("Region removes expired target"),Blue.FindContact(&Red));
    Region.GetTrackList(1).destroy();
    Region.GetTrackList(2).destroy();
    Blue.SetRegion(nullptr);
    Red.SetRegion(nullptr);
    return true;
}
#endif
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWOpsEmissionControl,"Starshatter.Operations.EmissionControl",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSSWOpsEmissionControl::RunTest(const FString&)
{
    Sensor Radar;
    Radar.SetEMCONPower(1,0);
    Radar.SetEMCONPower(2,50);
    Radar.SetEMCONPower(3,100);
    Radar.DoEMCON(1);
    TestFalse(TEXT("Authored silence powers down"),Radar.IsPowerOn());
    Radar.DoEMCON(2);
    TestTrue(TEXT("EMCON2 passive"),Radar.IsPowerOn() && Radar.GetMode()==ESensorMode::PAS);
    TestTrue(TEXT("Half power"),FMath::IsNearlyEqual(Radar.GetPowerLevel(),50.));
    Radar.DoEMCON(3);
    TestTrue(TEXT("EMCON3 restores search"),Radar.GetMode()==ESensorMode::STD && Sensor::SharesPicture(3));
    TestTrue(TEXT("Full power restored"),FMath::IsNearlyEqual(Radar.GetPowerLevel(),100.));
    Radar.SetMode(ESensorMode::ACM);
    Radar.DoEMCON(3);
    TestTrue(TEXT("Manual mode persists"),Radar.GetMode()==ESensorMode::ACM);
    Radar.SetMode(ESensorMode::CST);
    Radar.DoEMCON(2);
    TestTrue(TEXT("Silent track"),Radar.GetMode()==ESensorMode::PST);
    Radar.DoEMCON(3);
    TestTrue(TEXT("Combat scan restored"),Radar.GetMode()==ESensorMode::CST);
    Radar.DoEMCON(1);
    Radar.DoEMCON(3);
    TestTrue(TEXT("Direct 1 to 3 restores power and tracking"),Radar.IsPowerOn() && Radar.GetMode()==ESensorMode::CST);
    return true;
}
#endif
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "EscortTactics.h"
#include "GunneryReport.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSixShieldFaces,"Starshatter.Operations.ShieldFacings",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSixShieldFaces::RunTest(const FString&)
{
    using Face=EShieldFacing;
    ShipDesign Hull;
    Hull.type=static_cast<int>(CLASSIFICATION::FIGHTER);
    Hull.radius=10.;
    Ship Vessel("Turning ship","",&Hull,1,0,nullptr,false);
    Camera Frame;
    Vessel.CloneCam(Frame);
    const FVector FixedSource=Vessel.GetLocation()+Frame.vpn()*1000.;
    TestTrue(TEXT("Threat initially faces bow"),Shield::Incoming(Vessel,nullptr,FixedSource)==Face::Bow);
    Frame.Yaw(PI);
    Vessel.CloneCam(Frame);
    TestTrue(TEXT("Half turn brings stern to same threat"),Shield::Incoming(Vessel,nullptr,FixedSource)==Face::Stern);
    const FVector Directions[]={{0,0,1},{0,0,-1},{-1,0,0},{1,0,0},{0,1,0},{0,-1,0}};
    for (int I=0;I<6;++I)
        TestTrue(TEXT("Local facing"),Shield::Facing(Directions[I])==Face(I));
    Shield ReserveTest(EShieldType::GRAV_SHIELD);
    ReserveTest.SetShieldCapacitor(true);
    ReserveTest.SetNetShieldLevel(100);
    for (int I=0;I<3;++I) {
        ReserveTest.DeflectDamage(nullptr,5000.,Face::Bow);
        const double Before=ReserveTest.GetEnergy();
        ReserveTest.Distribute(0.,1.);
        TestTrue(TEXT("Transfer conserves power"),FMath::IsNearlyEqual(Before,double(ReserveTest.GetEnergy()),.01));
        TestTrue(TEXT("Breach reinforced"),ReserveTest.FacingLevel(Face::Bow)>=74.99);
        TestTrue(TEXT("Opposite charge protected"),ReserveTest.FacingLevel(Face::Stern)>99.99);
    }
    TestTrue(TEXT("Reserve exhausted before drawing from sides"),ReserveTest.ReservePercent()<.01);
    TestTrue(TEXT("Adjacent donor has a protected floor"),ReserveTest.FacingLevel(Face::Port)>=74.99 && ReserveTest.FacingLevel(Face::Port)<99.);
    for (bool Capacitor : {false,true}) {
        Shield Screen(EShieldType::GRAV_SHIELD);
        Screen.SetShieldCapacitor(Capacitor);
        Screen.SetNetShieldLevel(100);
        const double Leak=Screen.DeflectDamage(nullptr,12000.,Face::Bow);
        const double Expected=Capacitor ? Screen.GetCapacity()/8. : 12000.*(1.-5.*Screen.GetShieldFactor());
        TestTrue(TEXT("Fresh emitter versus finite capacitor"),FMath::IsNearlyEqual(12000.-Leak,Expected,.01));
        TestEqual(TEXT("Breach passes damage"),Screen.DeflectDamage(nullptr,100.,Face::Bow),100.);
        TestTrue(TEXT("Turn protects bow"),Screen.DeflectDamage(nullptr,100.,Face::Stern)<100.);
        TestEqual(TEXT("Side remains at full level"),Screen.FacingLevel(Face::Port),100.);
        Shield Restored(EShieldType::GRAV_SHIELD);
        Restored.SetShieldCapacitor(Capacitor);
        Restored.SetNetShieldLevel(100);
        Restored.RestoreFacings(Screen.SaveFacings());
        TestTrue(TEXT("All six faces round trip"),Restored.SaveFacings()==Screen.SaveFacings());
        Restored.RestoreFacings({.5f});
        TestTrue(TEXT("Ignore malformed save"),Restored.SaveFacings()==Screen.SaveFacings());
    }
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStrikeContention,"Starshatter.Operations.StrikeContention",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FStrikeContention::RunTest(const FString&)
{
    int First=1, Second=2, Pair=3, Returned=0;
    int *A=&First, *B=&Second, *Free=&Pair, *CoverA=nullptr, *CoverB=nullptr;
    auto Take=[&]() { auto* Result=Free; Free=nullptr; return Result; };
    auto Cancel=[&](int* Held) { Returned=*Held; };
    TestTrue(TEXT("First gets last pair"),SSWEscort::CompletePackage(A,true,CoverA,Take,Cancel) && CoverA==&Pair);
    TestFalse(TEXT("Second cannot double book"),SSWEscort::CompletePackage(B,true,CoverB,Take,Cancel));
    TestTrue(TEXT("Only second released"),A && !B && !CoverB && Returned==2);
    Free=CoverA; CoverA=nullptr; B=&Second;
    TestTrue(TEXT("Retry after cancellation"),SSWEscort::CompletePackage(B,true,CoverB,Take,Cancel) && CoverB==&Pair);
    TestTrue(TEXT("Optional cover does not block"),SSWEscort::CompletePackage(A,false,CoverA,Take,Cancel) && !CoverA);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FScreenSectors,"Starshatter.Operations.ScreenSectors",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FScreenSectors::RunTest(const FString&)
{
    using namespace SSWEscort;
    TestEqual(TEXT("Covered screen holds formation"),GapForSlot(0xffff,0),-1);
    const uint16 Mask=uint16(0xffffu ^ (1u<<2) ^ (1u<<6));
    TestEqual(TEXT("Starboard opening"),GapForSlot(Mask,0),2);
    TestEqual(TEXT("Port opening"),GapForSlot(Mask,1),6);
    TestEqual(TEXT("No duplicate assignment"),GapForSlot(Mask,2),-1);
    TestTrue(TEXT("Ventral bow"),SectorInArc(Sector(0),-10.,-1.,1.,-.5,.5));
    TestFalse(TEXT("Opposite deck"),SectorInArc(Sector(0),10.,-1.,1.,-.5,.5));
    TestFalse(TEXT("Broadside gap"),SectorInArc(Sector(2),-10.,-1.,1.,-.5,.5));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPatrolLimits,"Starshatter.Operations.PatrolLimits",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FPatrolLimits::RunTest(const FString&)
{
    using namespace SSWEscort;
    TestTrue(TEXT("Neutral crossing"), PatrolDecision(true,false,100.,false,false,true)==EPatrolDecision::Monitor);
    TestTrue(TEXT("Stale track"), PatrolDecision(false,true,100.,true,false,true)==EPatrolDecision::HostileHold);
    TestTrue(TEXT("Outside patrol"), PatrolDecision(true,true,2600.e6,false,false,true)==EPatrolDecision::HostileHold);
    TestTrue(TEXT("Hold fire"), PatrolDecision(true,true,100.,true,false,false)==EPatrolDecision::HostileHold);
    TestTrue(TEXT("Boundary"), PatrolDecision(true,true,2500.e6,false,false,true)==EPatrolDecision::Engage);
    TestTrue(TEXT("Return to patrol"), PatrolDecision(true,true,100.,false,true,true)==EPatrolDecision::HostileHold);
    TestTrue(TEXT("Immediate defence"), PatrolDecision(true,true,2600.e6,true,true,true)==EPatrolDecision::Engage);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWOpsEscortPairs,"Starshatter.Operations.EscortPairs",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSSWOpsEscortPairs::RunTest(const FString&)
{
    using namespace SSWEscort;
    TestFalse(TEXT("Single survivor screens"), MayInvestigate(0,1));
    TestTrue(TEXT("First fighter investigates"), MayInvestigate(0,2));
    TestFalse(TEXT("Second fighter screens"), MayInvestigate(1,2));
    TestTrue(TEXT("Pair investigates in four ship"), MayInvestigate(1,4));
    TestFalse(TEXT("Second pair stays"), MayInvestigate(2,4));
    TestFalse(TEXT("Abort pursuit"), MayPursue(true,false,9000,10000,false));
    TestFalse(TEXT("Avoid boundary oscillation"), MayPursue(true,true,6500,10000,false));
    TestTrue(TEXT("Rejoined"), MayPursue(true,true,3000,10000,false));
    TestTrue(TEXT("Close defence override"), MayPursue(false,true,2000,10000,true));
    return true;
}
#endif
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "SimElement.h"
#include "Instruction.h"
#include "FlightPlanner.h"
#include "ShipAI.h"
#include "FighterTacticalAI.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPatrolRelease,"Starshatter.Operations.PatrolRelease",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FPatrolRelease::RunTest(const FString&)
{
    ShipDesign Hull;
    Hull.type=static_cast<int>(CLASSIFICATION::FIGHTER); Hull.radius=10.; Hull.integrity=100.;
    SimRegion Area(nullptr,"CAP release",SimRegion::REAL_SPACE);
    Ship Home("Home","",&Hull,1,0,nullptr,false), Pilot("Pilot","",&Hull,1,0,nullptr,false), Bandit("Bandit","",&Hull,2,0,nullptr,false);
    Home.SetRegion(&Area); Pilot.SetRegion(&Area); Bandit.SetRegion(&Area);
    SimElement Flight("CAP",1,static_cast<int>(EMissionType::PATROL));
    Flight.SetCarrier(&Home);
    FlightPlanner Planner(&Home);
    Planner.CreatePatrolRoute(&Flight,0);
    Pilot.SetElement(&Flight);
    TestFalse(TEXT("CAP tracks but cannot shoot first"),Area.AllowsPatrolFire(Pilot,&Bandit));
    Area.NoteOffensiveRelease(Bandit,nullptr);
    TestFalse(TEXT("Untargeted release is not an attack on the Alliance"),Area.AllowsPatrolFire(Pilot,&Bandit));
    Area.NoteOffensiveRelease(Bandit,&Home);
    TestTrue(TEXT("Attack on carrier permits return fire"),Area.AllowsPatrolFire(Pilot,&Bandit));
    Ship Silent("Silent","",&Hull,2,0,nullptr,false);
    Silent.SetRegion(&Area);
    TestFalse(TEXT("A second hostile has not fired"),Area.AllowsPatrolFire(Pilot,&Silent));
    TestTrue(TEXT("Opposing side keeps its own orders"),Area.AllowsPatrolFire(Silent,&Pilot));
    Silent.SetRegion(nullptr);
    ShipAI Brain(&Pilot);
    FighterTacticalAI Controller(&Brain);
    SimContact Plot(&Bandit,1.e9f,1.e9f);
    Bandit.MoveTo(FVector(1000,0,0)); Plot.UpdateTrack();
    TestTrue(TEXT("Confirmed hostile inside patrol"),Controller.PermitsShipEngagement(&Bandit,&Plot));
    Bandit.MoveTo(FVector(60000,0,0)); Plot.UpdateTrack();
    TestFalse(TEXT("Crossing boundary before release cancels attack"),Controller.PermitsShipEngagement(&Bandit,&Plot));
    Pilot.SetElement(nullptr);
    Pilot.SetRegion(nullptr); Bandit.SetRegion(nullptr); Home.SetRegion(nullptr);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWOpsCarrierPatrol,"Starshatter.Operations.CarrierPatrol",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSSWOpsCarrierPatrol::RunTest(const FString&)
{
    ShipDesign Hull;
    Hull.type=static_cast<int>(CLASSIFICATION::CARRIER); Hull.radius=200.; Hull.integrity=1000.;
    SimRegion Region(nullptr,"Carrier patrol",SimRegion::REAL_SPACE);
    Ship Home("Carrier","",&Hull,1,0,nullptr,false);
    Home.SetRegion(&Region);
    FlightPlanner Planner(&Home);
    FVector Stations[4];
    for (int32 Index=0;Index<4;++Index) {
        SimElement Flight("CAP",1,static_cast<int>(EMissionType::PATROL));
        Flight.SetCarrier(&Home);
        Planner.CreatePatrolRoute(&Flight,Index);
        auto& Route=Flight.GetFlightPlan();
        if (!TestEqual(TEXT("Four patrol points then recovery"),int32(Route.size()),5)) return false;
        auto* Point=Route.at(0);
        TestTrue(TEXT("Carrier anchor"),Point->GetRouteAnchor()==&Home);
        TestTrue(TEXT("Recovery leg"),Route.at(4)->GetAction()==EInstruction::RTB);
        Stations[Index]=Point->GetLocation();
        Home.MoveTo(FVector(3333,0,0));
        TestTrue(TEXT("Patrol moves with carrier"),FMath::IsNearlyEqual(FVector::Distance(Stations[Index],Point->GetLocation()),3333.,1.));
        Home.MoveTo(FVector::ZeroVector);
        for (int32 Prev=0;Prev<Index;++Prev)
            TestTrue(TEXT("Different sectors"),FVector::Distance(Stations[Index],Stations[Prev])>10000.);
    }
    Home.SetRegion(nullptr);
    return true;
}
#endif
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "SalvoPolicy.h"
#include "SimShot.h"
#include "WeaponDesign.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWOpsMissileAllocation,"Starshatter.Operations.MissileAllocation",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSSWOpsMissileAllocation::RunTest(const FString&)
{
    using namespace SSWSalvo;
    TestTrue(TEXT("Uncovered target"), HasSalvoCapacity(100,0,0,false,false));
    TestFalse(TEXT("Existing killing shot"), HasSalvoCapacity(100,100,1,false,false));
    TestTrue(TEXT("Emergency followup"), HasSalvoCapacity(100,100,1,false,true));
    TestFalse(TEXT("Hard limit on fighter"), HasSalvoCapacity(100,20,2,false,true));
    TestTrue(TEXT("Capital salvo"), HasSalvoCapacity(1000,200,2,true,false));
    TestFalse(TEXT("Stop capital salvo"), HasSalvoCapacity(1000,900,8,true,false));
    TestFalse(TEXT("Dead target"), HasSalvoCapacity(0,0,0,true,true));
    ShipDesign Hull;
    Hull.type=static_cast<int>(CLASSIFICATION::FIGHTER); Hull.radius=10.;
    Hull.integrity=100.;
    Ship Shooter("Blue","",&Hull,1,0,nullptr,false);
    Ship Target("Red","",&Hull,2,0,nullptr,false);
    SimRegion Region(nullptr,"Salvo test",SimRegion::REAL_SPACE);
    Shooter.SetRegion(&Region);
    Target.SetRegion(&Region);
    WeaponDesign Round;
    Round.name="Salvo test missile"; Round.life=30.f; Round.damage=10000.f;
    Round.guided=1; Round.primary=false; Round.probe=false;
    TestFalse(TEXT("No blind launch"),AuthorizeAISalvo(&Shooter,&Target,&Round));
    auto* Track = new SimContact(&Target,0.f,1.f);
    Track->UpdateTrack();
    Region.GetTrackList(1).append(Track);
    TestTrue(TEXT("Initial shot cleared"),AuthorizeAISalvo(&Shooter,&Target,&Round));
    Shooter.CheckFire(true);
    TestFalse(TEXT("Hold fire blocks seeker reassignment"),AuthorizeAISalvo(&Shooter,&Target,&Round,true));
    Shooter.CheckFire(false);
    TestTrue(TEXT("Release restored after hold"),AuthorizeAISalvo(&Shooter,&Target,&Round,true));
    SimShot Shot(FVector::ZeroVector,Camera(),&Round,&Shooter);
    Shot.SeekTarget(&Target);
    TestFalse(TEXT("Inbound covers target"),AuthorizeAISalvo(&Shooter,&Target,&Round));
    Shot.SeekTarget(nullptr);
    TestTrue(TEXT("Retarget frees allocation"),AuthorizeAISalvo(&Shooter,&Target,&Round));
    Region.GetTrackList(1).destroy();
    Shooter.SetRegion(nullptr);
    Target.SetRegion(nullptr);
    return true;
}
#endif
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "PackageTiming.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWOpsPackageTiming,"Starshatter.Operations.PackageTiming",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSSWOpsPackageTiming::RunTest(const FString&)
{
    using namespace SSWPackage;
    FShipDesign Design;
    Design.ShipName=TEXT("Falcon"); Design.Vlimit=290.; Design.ShipType=static_cast<int32>(CLASSIFICATION::FIGHTER);
    Mission Assignment(Mission::FreeFlightId);
    Assignment.SetSource(EMissionSource::Template);
    auto Add=[&](const char* Name,int32 Side,double Range) {
        auto* E=new MissionElement();
        E->SetName(Name); E->SetIFF(Side); E->SetCount(2); E->SetShipDesign(&Design);
        E->SetLocation(FVector::ZeroVector);
        auto* Strike=new Instruction("Janek",FVector(Range,0,0),EInstruction::Strike);
        Strike->SetSpeed(500); Strike->SetTarget("Relay");
        E->NavList().append(Strike);
        Assignment.GetElements().append(E);
        return E;
    };
    auto* Lead=Add("Lead",1,50000.);
    auto* Wing=Add("Wing",1,35000.);
    Add("Hostile",2,40000.);
    auto* Guard=Add("Guard",1,5000.);
    Guard->NavList().at(0)->SetAction(EInstruction::Escort);
    Guard->NavList().at(0)->SetTarget("Lead");
    auto Plan=Build(Assignment,*Lead,30);
    if (!TestEqual(TEXT("Friendly package"),Plan.Flights.Num(),3)) return false;
    TestEqual(TEXT("Arrival deadline"),Plan.TimeOnTarget,130.);
    TestTrue(TEXT("Augmenter required"),Plan.Flights[0].Boost);
    TestEqual(TEXT("Short flight held"),Plan.Flights[1].Delay,60);
    TestEqual(TEXT("Escort departs with lead"),Plan.Flights[2].Delay,30);
    TestTrue(TEXT("Apply package"),Apply(Assignment,Plan));
    TestEqual(TEXT("Lead hold"),Lead->HoldTime(),30);
    TestEqual(TEXT("Wing hold"),Wing->HoldTime(),60);
    TestFalse(TEXT("Stale plan rejected"),Apply(Assignment,Plan));
    Wing->SetMaintCount(2);
    TestFalse(TEXT("Maintenance blocks dispatch"),Build(Assignment,*Lead,0).Ready);
    Wing->SetMaintCount(0);
    Plan=Build(Assignment,*Lead,0);
    for (auto& F:Plan.Flights) F.Hulls.Add(TEXT("CV6-001"));
    Plan.Schedule();
    TestFalse(TEXT("Duplicate allocation blocked"),Plan.Ready);
    Plan=Build(Assignment,*Lead,0);
    Plan.Flights[0].Hours=.04;
    Plan.Schedule(30);
    TestFalse(TEXT("Low return reserve"),Plan.Ready);
    Wing->NavList().at(0)->SetSpeed(750);
    TestFalse(TEXT("Infeasible speed"),Build(Assignment,*Lead,0).Ready);
    Wing->NavList().at(0)->SetSpeed(500);
    Assignment.SetStoryMission(10);
    TestFalse(TEXT("Story mission protected"),CanApply(Assignment,Build(Assignment,*Lead,0)));
    return true;
}
#endif
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWOpsTimingUI,"Starshatter.Operations.TimingUI",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSSWOpsTimingUI::RunTest(const FString&)
{
    using namespace SSWPackage;
    TestEqual(TEXT("Clock rollover"),Clock(3599.6),FString(TEXT("T+01:00:00")));
    TestEqual(TEXT("Unavailable ETA"),Clock(-1.),FString(TEXT("--")));
    FPlan Plan;
    FFlight Lead;
    Lead.Name=TEXT("Alpha"); Lead.Attack=90; Lead.Ready=2; Lead.Arrival.Add(90.);
    Plan.Flights.Add(Lead);
    Plan.Schedule(30);
    const FString Preview=DescribePlan(Plan,false,false);
    TestTrue(TEXT("Preview includes rank restriction"),Preview.Contains(TEXT("qualified flight lead")));
    TestTrue(TEXT("Timed ETA includes hold"),Preview.Contains(TEXT("T+00:02:00")));
    TestTrue(TEXT("Preview pending"),DescribePlan(Plan,true,true).Contains(TEXT("SYNC")));
    TestTrue(TEXT("Read only"),DescribePlan(Plan,true,false).Contains(TEXT("locked")));
    Plan.Flights[0].Ready=0;
    Plan.Schedule();
    TestTrue(TEXT("Blocking reason shown"),DescribePlan(Plan,true,false).Contains(TEXT("Insufficient ready")));
    return true;
}
#endif
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "SeekerAI.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWOpsRetarget,"Starshatter.Operations.Retarget",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSSWOpsRetarget::RunTest(const FString&)
{
    struct FTestShip : Ship {
        using Ship::Ship;
        void DestroyForTest() { life=0.; Notify(); }
    };
    ShipDesign Hull;
    Hull.type=static_cast<int>(CLASSIFICATION::FIGHTER); Hull.radius=10.; Hull.integrity=100.;
    SimRegion Region(nullptr,"Retarget",SimRegion::REAL_SPACE);
    FTestShip Launcher("Blue","",&Hull,1,0,nullptr,false);
    FTestShip Red("Red","",&Hull,2,0,nullptr,false);
    FTestShip Red2("Second","",&Hull,2,0,nullptr,false);
    FTestShip Friend("Friend","",&Hull,1,0,nullptr,false);
    FTestShip Behind("Behind","",&Hull,2,0,nullptr,false);
    Launcher.SetRegion(&Region);
    Red.SetRegion(&Region);
    WeaponDesign Round;
    Round.name="Smart"; Round.life=30.f; Round.damage=10000.f; Round.speed=5000.f;
    Round.guided=2; Round.primary=false; Round.probe=false; Round.drone=false;
    SimShot Smart(FVector::ZeroVector,Camera(),&Round,&Launcher);
    WeaponDesign Dumb;
    Dumb.name="Simple"; Dumb.life=30.f; Dumb.guided=1; Dumb.primary=false;
    SimShot Simple(FVector::ZeroVector,Camera(),&Dumb,&Launcher);
    auto Mark=[&](Ship& Contact,double Range) {
        Contact.SetRegion(&Region);
        Contact.MoveTo(Smart.GetLocation()+Smart.GetCam().vpn()*Range);
        auto* Track=new SimContact(&Contact,0.f,1.f);
        Track->UpdateTrack();
        Region.GetTrackList(1).append(Track);
    };
    Mark(Friend,500.); Mark(Behind,-650.); Mark(Red2,2000.);
    Smart.SetRegion(&Region); Simple.SetRegion(&Region);
    Smart.SeekTarget(&Red); Simple.SeekTarget(&Red);
    TestTrue(TEXT("Existing seeker assignment"),Smart.HasSeekerAssignment(&Red));
    TestTrue(TEXT("Contact eligible"),SSWSalvo::AuthorizeAISalvo(&Launcher,&Red2,&Round,true));
    TestTrue(TEXT("Visible hostile"),Launcher.FindContact(&Red2) && Launcher.FindContact(&Red2)->GetIFF(&Launcher)==2);
    TestTrue(TEXT("Ship measurement is at target"),Launcher.FindContact(&Red2) &&
        Launcher.FindContact(&Red2)->Location().Equals(Red2.GetLocation(),.01));
    SimContact Bearing(&Red2,1.f,0.f);
    Bearing.error=12500.;
    Bearing.loc=SimContact::BearingEstimate(Launcher.GetLocation(),Red2.GetLocation());
    const FVector Bin=Bearing.loc;
    Bearing.UpdateTrack();
    TestTrue(TEXT("Passive track stays in range bin"),Bearing.Location().Equals(Bin) && !Bearing.HasFix());
    Red.DestroyForTest();
    static_cast<SeekerAI*>(Smart.GetDirector())->FindObjective();
    static_cast<SeekerAI*>(Simple.GetDirector())->FindObjective();
    TestTrue(TEXT("Replacement ahead, hostile and identified"),Smart.HasSeekerAssignment(&Red2));
    TestFalse(TEXT("Simple pursuit cannot switch"),Simple.HasSeekerAssignment(&Red2));
    TestTrue(TEXT("Threat list updated"),Red2.GetThreatList().contains(&Smart));
    TestTrue(TEXT("Region keeps collision steps"),SSWTrafficThreat::ActiveSeeker(Smart,&Region));
    TestTrue(TEXT("Retargeted transport stays simulated"),SSWTrafficThreat::NeedsSimulation(Red2));
    Smart.SeekTarget(nullptr); Simple.SeekTarget(nullptr);
    TestFalse(TEXT("Region may return to scheduled simulation"),SSWTrafficThreat::ActiveSeeker(Smart,&Region));
    TestFalse(TEXT("Cleared transport may return to scheduled travel"),SSWTrafficThreat::NeedsSimulation(Red2));
    Region.GetTrackList(1).destroy();
    return true;
}
#endif
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWOpsMovingReport,"Starshatter.Operations.MovingReport",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSSWOpsMovingReport::RunTest(const FString&)
{
    WeaponDesign Design;
    Design.name="Moving test"; Design.life=30.f; Design.speed=5000.f;
    SimShot Missile(FVector(500,700,900),Camera(),&Design,nullptr);
    Missile.SetVelocity(FVector(4500,25,0));
    SimContact Local(&Missile,0.f,1.f), Shared(&Missile,0.f,0.f);
    Local.UpdateTrack();
    Shared.Merge(&Local);
    TestTrue(TEXT("Position captured at scan"),Shared.Location().Equals(Missile.GetLocation(),.1));
    TestTrue(TEXT("Velocity sent to shared picture"),Shared.EstimatedVelocity().Equals(Missile.GetVelocity()));
    Missile.MoveTo(FVector(99999,0,0));
    Missile.SetVelocity(FVector(0,0,-1000));
    TestFalse(TEXT("Unobserved turn stays hidden"),Shared.EstimatedVelocity().Equals(Missile.GetVelocity()));
    TestFalse(TEXT("No live position leak"),Shared.Location().Equals(Missile.GetLocation(),.1));
    Local.UpdateTrack();
    TestTrue(TEXT("Next scan corrects position"),Local.Location().Equals(Missile.GetLocation(),.1));
    TestTrue(TEXT("Next scan corrects velocity"),Local.EstimatedVelocity().Equals(Missile.GetVelocity()));
    return true;
}
#endif
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWOpsCarrierPriority,"Starshatter.Operations.CarrierPriority",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSSWOpsCarrierPriority::RunTest(const FString&)
{
    using SSWEscort::DispatchPriority;
    const FVector Range(20000,0,0), Inbound(-500,0,0), Still=FVector::ZeroVector;
    const double Closing=DispatchPriority(Range,Inbound,false,false);
    const double Strike=DispatchPriority(Range,Still,false,true);
    TestTrue(TEXT("Defend carrier before distant strike"),Closing>Strike);
    TestTrue(TEXT("Confirmed attacker first"),DispatchPriority(Range,Still,true,false)>Closing);
    TestTrue(TEXT("Passing aircraft is lower priority"),DispatchPriority(Range,FVector(-500,500,0),false,false)<Strike);
    TestTrue(TEXT("Receding aircraft is lower priority"),DispatchPriority(Range,-Inbound,false,false)<Strike);
    return true;
}
#endif
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWOpsSensorScheduling,"Starshatter.Operations.SensorScheduling",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSSWOpsSensorScheduling::RunTest(const FString&)
{
    Sensor A,B;
    TestTrue(TEXT("Initial scan"),A.SweepDue(0,0,false));
    TestTrue(TEXT("Initial wing scan"),B.SweepDue(0,1,false));
    TestFalse(TEXT("Skip repeat scan"),A.SweepDue(70,0,false));
    TestTrue(TEXT("Stagger wingman"),B.SweepDue(70,1,false));
    TestTrue(TEXT("Next window"),A.SweepDue(100,0,false));
    TestFalse(TEXT("Wingman already scanned"),B.SweepDue(100,1,false));
    TestTrue(TEXT("Immediate combat scan"),B.SweepDue(101,1,true));
    TestTrue(TEXT("Time acceleration"),A.SweepDue(10000,0,false));
    TestTrue(TEXT("Before rollover"),A.SweepDue(MAX_uint32,0,false));
    TestTrue(TEXT("Clock rollover"),A.SweepDue(0,0,false));
    return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Computer.h"
#include "Weapon.h"
using EOpsCombatKind=SimRegion::ECombatKind;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWCombatEvents,"Starshatter.Operations.Combat.Events",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSSWCombatEvents::RunTest(const FString&)
{
    ShipDesign Hull; Hull.type=int(CLASSIFICATION::FIGHTER); Hull.radius=10.; Hull.integrity=100.;
    Ship Shooter("Shooter","",&Hull,1,0,nullptr,false);
    WeaponDesign Bolt; Bolt.name="Test gun"; Bolt.life=2; Bolt.primary=true; Bolt.damage=5;
    Bolt.charge=1; Bolt.capacity=10; Bolt.ammo=10; Bolt.speed=100;
    SimRegion Area(nullptr,"Events",SimRegion::REAL_SPACE);
    struct FTestGun : Weapon { using Weapon::Weapon; using Weapon::FireBarrel; };
    FVector Muzzle=FVector::ZeroVector;
    FTestGun Gun(&Bolt,1,&Muzzle);
    Gun.SetOwner(&Shooter);
    TestNull(TEXT("Cannot launch outside region"),Gun.FireBarrel(0));
    TestEqual(TEXT("No false release"),Area.LastCombatSequence(),uint64(0));
    Shooter.SetRegion(&Area);
    Area.RecordCombat(EOpsCombatKind::Order,1,2);
    TestEqual(TEXT("Intent alone is one record"),Area.LastCombatSequence(),uint64(1));
    Area.RecordCombat(EOpsCombatKind::Release,1,3,42);
    Area.RecordCombat(EOpsCombatKind::Impact,1,4,42);
    const auto* Order=Area.CombatRecord(1);
    const auto* Release=Area.CombatRecord(2);
    const auto* Hit=Area.CombatRecord(3);
    TestTrue(TEXT("Targets are independent but round identity survives diversion"),
        Order && Release && Hit && Order->TargetId==2 && Release->TargetId==3 &&
        Hit->TargetId==4 && Hit->ProjectileId==Release->ProjectileId && !Order->ProjectileId);
    SimShot* Fired=Gun.FireBarrel(0);
    const auto* Actual=Area.CombatRecord(4);
    TestTrue(TEXT("Real barrel release records the inserted shot"),Fired && Area.ContainsProjectile(Fired) &&
        Actual && Actual->Kind==EOpsCombatKind::Release && Actual->SourceId==Shooter.GetIdentity() &&
        Actual->ProjectileId==Fired->GetIdentity());
    for (int i=0;i<1024;++i) Area.RecordCombat(EOpsCombatKind::Release,1,2,i);
    TestNull(TEXT("Evicted handle never resolves to a different record"),Area.CombatRecord(1));
    TestTrue(TEXT("Latest preserved"),Area.CombatRecord(Area.LastCombatSequence()) && Area.CombatRecord(Area.LastCombatSequence())->ProjectileId==1023);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWObserveAttack,"Starshatter.Operations.Combat.ObservedAggression",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSSWObserveAttack::RunTest(const FString&)
{
    ShipDesign Hull; Hull.type=int(CLASSIFICATION::FIGHTER); Hull.radius=10.; Hull.integrity=100.;
    SimRegion Area(nullptr,"Posture",SimRegion::REAL_SPACE);
    Ship Blue("Blue","",&Hull,1,0,nullptr,false), Wing("Wing","",&Hull,1,0,nullptr,false);
    Ship Unknown("Aggressor","",&Hull,0,0,nullptr,false), Other("Bystander","",&Hull,0,0,nullptr,false);
    for (Ship* S : {&Blue,&Wing,&Unknown,&Other}) S->SetRegion(&Area);
    WeaponDesign Round; Round.name="Inbound"; Round.life=30; Round.guided=2; Round.damage=20; Round.primary=false;
    SimShot Missile(FVector::ZeroVector,Camera(),&Round,&Unknown);
    Missile.SetRegion(&Area);
    Missile.SeekTarget(&Blue);
    TestFalse(TEXT("No omniscient escalation"),Area.ObserveAttack(Blue,Missile));
    auto* Track=new SimContact(&Unknown,0.f,1.f);
    Track->UpdateTrack();
    Area.GetTrackList(1).append(Track);
    TestFalse(TEXT("Not aimed at observer"),Area.ObserveAttack(Wing,Missile));
    TestTrue(TEXT("Identified attack"),Area.ObserveAttack(Blue,Missile));
    TestFalse(TEXT("Repeated observation does not repeat event"),Area.ObserveAttack(Blue,Missile));
    TestTrue(TEXT("Wing recognizes aggressor"),Wing.IsHostileTo(&Unknown));
    TestFalse(TEXT("Neutral bystander protected"),Wing.IsHostileTo(&Other));
    TestFalse(TEXT("Other sides independent"),Area.IsKnownAggressor(2,Unknown.GetIdentity()));
    Missile.SeekTarget(nullptr);
    Area.GetTrackList(1).destroy();
    return true;
}

#include "LiveNavigationData.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChartHistory,"Starshatter.Operations.ChartHistory",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FChartHistory::RunTest(const FString&)
{
    FSSWChartMemory Memory;
    Memory.Begin(42);
    FLiveNavigationContact Row;
    Row.Id=8;
    Row.Type=EMissionNavObjectType::Fighter;
    Memory.Observe(Row,1000,FVector(100,0,0));
    Memory.Observe(Row,1000,FVector(200,0,0));
    TArray<FLiveNavigationContact> Chart{Row};
    Memory.Append(12000,Chart);
    TestEqual(TEXT("Live suppresses ghost"),Chart.Num(),1);
    Chart.Reset();
    Memory.Append(12000,Chart);
    TestTrue(TEXT("Frozen observation"),Chart.Num()==1 && Chart[0].bLastKnown && Chart[0].Location.X==100);
    Chart.Reset();
    Memory.Append(31000,Chart);
    TestTrue(TEXT("Exact expiry"),Chart.IsEmpty() && Memory.History.IsEmpty());
    Memory.Observe(Row,31000,FVector::ZeroVector);
    Memory.Begin(43);
    TestTrue(TEXT("Observer change clears plots"),Memory.History.IsEmpty());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWTrackLoss,"Starshatter.Operations.Combat.TrackLoss",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSSWTrackLoss::RunTest(const FString&)
{
    struct FArea : SimRegion { using SimRegion::SimRegion; using SimRegion::UpdateTracking; };
    FArea Area(nullptr,"Loss",SimRegion::REAL_SPACE);
    ShipDesign Hull; Hull.type=int(CLASSIFICATION::FIGHTER); Hull.radius=10.; Hull.integrity=100.;
    Ship Moving("Transfer","",&Hull,2,0,nullptr,false);
    Moving.SetRegion(&Area);
    auto* Track=new SimContact(&Moving,0.f,1.f);
    Track->UpdateTrack();
    Area.GetTrackList(1).append(Track);
    Moving.SetRegion(nullptr);
    Area.UpdateTracking(.1);
    Area.UpdateTracking(.1);
    const auto* Lost=Area.CombatRecord(1);
    TestTrue(TEXT("Transfer produces one loss and no kill"),Lost && Lost->Kind==EOpsCombatKind::LostTrack &&
        Lost->ObserverIFF==1 && Lost->TargetId==Moving.GetIdentity() && Area.LastCombatSequence()==1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWPointDefense,"Starshatter.Operations.Combat.Intercept",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSSWPointDefense::RunTest(const FString&)
{
    ShipDesign Hull; Hull.type=int(CLASSIFICATION::FIGHTER); Hull.radius=10.; Hull.integrity=100.;
    Ship Blue("Blue","",&Hull,1,0,nullptr,false), Red("Red","",&Hull,2,0,nullptr,false);
    WeaponDesign Round; Round.name="Inbound"; Round.life=30; Round.guided=2; Round.damage=20; Round.primary=false;
    WeaponDesign PD; PD.name="Defense"; PD.primary=true; PD.damage=5; PD.life=2; PD.target_type=uint32(CLASSIFICATION::DRONE);
    SimRegion Area(nullptr,"Point defense",SimRegion::REAL_SPACE);
    Blue.SetRegion(&Area); Red.SetRegion(&Area);
    auto* Incoming=new SimShot(FVector::ZeroVector,Camera(),&Round,&Red);
    Area.InsertObject(Incoming);
    Incoming->SeekTarget(&Blue);
    auto* Guard=new SimShot(FVector(-100,0,0),Camera(),&PD,&Blue);
    Area.InsertObject(Guard);
    FVector Muzzle=FVector::ZeroVector;
    Weapon Turret(&PD,1,&Muzzle);
    Turret.SetOwner(&Blue);
    Turret.SetTarget(Incoming,nullptr);
    TestTrue(TEXT("Point defense can actually designate missile"),Turret.GetTarget()==Incoming);
    Guard->AssignInterceptor(Incoming);
    TestTrue(TEXT("Another mount on the same side sees covering fire"),Incoming->HasDefenseCover(1));
    TestFalse(TEXT("Enemy does not inherit the reservation"),Incoming->HasDefenseCover(2));
    Incoming->ExecFrame(.3);
    TestFalse(TEXT("A stale defensive assignment expires"),Incoming->HasDefenseCover(1));
    Turret.SetTarget(Guard,nullptr);
    TestTrue(TEXT("No lock on friendly bolt"),Turret.GetTarget()==Incoming);
    ShipDesign EscortHull;
    EscortHull.type=int(CLASSIFICATION::DESTROYER);
    EscortHull.radius=20.; EscortHull.integrity=100.;
    FCStringAnsi::Strcpy(EscortHull.name,"Aegis");
    Ship Escort("Guard","",&EscortHull,1,0,nullptr,false);
    Escort.SetRegion(&Area);
    Escort.SetEMCON(3);
    static_cast<SeekerAI*>(Incoming->GetDirector())->SetDelay(0.);
    SimContact Inbound(Incoming,0.f,1.f);
    Inbound.UpdateTrack();
    TestTrue(TEXT("Aegis recognizes threat to another friendly ship"),Inbound.Threat(&Escort));
    Escort.SetEMCON(1);
    TestFalse(TEXT("Radio silence blocks cooperative engagement"),Inbound.Threat(&Escort));
    Escort.SetEMCON(3);
    SimContact Unconfirmed(Incoming,0.f,0.f);
    TestFalse(TEXT("No cooperative engagement without a fix"),Unconfirmed.Threat(&Escort));
    TestFalse(TEXT("Separated projectiles miss"),Guard->TryIntercept());
    PD.graphic_type=Graphic::BOLT;
    Guard->SetVelocity(FVector(6000,0,0));
    Guard->ExecFrame(1./30.);
    TestTrue(TEXT("Defensive bolt advances in the firing frame at 30 FPS"),Guard->GetLocation().X>90.);
    Area.DamageShips();
    TestTrue(TEXT("Swept intercept terminates both"),Incoming->GetLife()==0 && Guard->GetLife()==0);
    TestFalse(TEXT("Reservation released"),Blue.GetThreatList().contains(Incoming));
    Incoming->SeekTarget(&Blue);
    TestFalse(TEXT("Terminal missile cannot reacquire"),Incoming->HasSeekerAssignment(&Blue));
    Area.DamageShips();
    TestTrue(TEXT("Single terminal event"),Area.LastCombatSequence()==1 && Area.CombatRecord(1) &&
        Area.CombatRecord(1)->Kind==EOpsCombatKind::Intercept);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWMk7Fuse,"Starshatter.Operations.Combat.Mk7Fuse",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSSWMk7Fuse::RunTest(const FString&)
{
    ShipDesign Hull; Hull.type=int(CLASSIFICATION::DESTROYER); Hull.radius=10.; Hull.integrity=100.;
    Ship Blue("Blue","",&Hull,1,0,nullptr,false), Red("Red","",&Hull,2,0,nullptr,false);
    WeaponDesign Round; Round.name="Inbound"; Round.life=30; Round.guided=2; Round.damage=20; Round.primary=false;
    WeaponDesign Mk; Mk.name="Mk7 Interceptor"; Mk.life=10; Mk.guided=2; Mk.primary=false;
    Mk.damage=10; Mk.mass=.5; Mk.lethal_radius=500; Mk.target_type=uint32(CLASSIFICATION::DRONE);
    SimRegion Area(nullptr,"Interceptor fuse",SimRegion::REAL_SPACE);
    Blue.SetRegion(&Area); Red.SetRegion(&Area);
    for (int Range : {550,75})
    {
        auto* Inbound=new SimShot(Camera().vpn()*double(Range),Camera(),&Round,&Red);
        auto* Interceptor=new SimShot(FVector::ZeroVector,Camera(),&Mk,&Blue);
        Area.InsertObject(Inbound);
        Area.InsertObject(Interceptor);
        Inbound->NoteScreen(1,4);
        Inbound->NoteScreen(1,2);
        TestEqual(TEXT("Debrief keeps furthest stage"),FString(Inbound->ScreenOutcome(1)),FString("Outside arc"));
        TestEqual(TEXT("Separate side history"),FString(Inbound->ScreenOutcome(2)),FString("No defensive track"));
        Inbound->TrackForDefense(1,10,3);
        TestTrue(TEXT("Different station sees pending traverse"),Inbound->OtherStationTracking(1,10,4));
        TestFalse(TEXT("Own track stays preferred"),Inbound->OtherStationTracking(1,10,3));
        TestFalse(TEXT("Tracking alone never blocks fire"),Inbound->HasDefenseCover(1));
        Inbound->ExecFrame(.11);
        TestFalse(TEXT("Dropped track expires"),Inbound->OtherStationTracking(1,10,4));
        Interceptor->AssignInterceptor(Inbound);
        Interceptor->SeekTarget(Inbound);
        TestFalse(TEXT("No detonation during launch delay"),Interceptor->TryIntercept());
        static_cast<SeekerAI*>(Interceptor->GetDirector())->SetDelay(0.);
        Interceptor->ExecFrame(.001);
        TestTrue(TEXT("Fuse armed"),Interceptor->IsArmed());
        TestEqual(TEXT("Proximity kill only inside configured radius"),Interceptor->TryIntercept(),Range<500);
        TestFalse(TEXT("No duplicate credit"),Interceptor->TryIntercept());
        if (Range == 550) {
            Inbound->SetLife(0);
            Interceptor->Update(Inbound);
            TestFalse(TEXT("Lost target leaves no armed Mk7"),Interceptor->IsArmed());
            TestTrue(TEXT("Redundant Mk7 expires before crossing the formation"),Interceptor->GetLife() <= 0);
        }
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWLinkDamage,"Starshatter.Operations.Combat.Communications",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSSWLinkDamage::RunTest(const FString&)
{
    struct FLink : Computer {
        explicit FLink(EComputerType Kind=EComputerType::TACTICAL):Computer(Kind,"Test link") {}
        void SetState(SYSTEM_STATUS S) { Status=S; }
    };
    struct FObserver : Ship { using Ship::Ship; void Use(Sensor* Radar) { sensor=Radar; } };
    ShipDesign Hull; Hull.type=int(CLASSIFICATION::FIGHTER); Hull.radius=10.; Hull.integrity=100.;
    FObserver Blue("Blue","",&Hull,1,0,nullptr,false);
    Sensor Radar;
    FLink MainLink, Spare, Avionics(EComputerType::AVIONICS), Flight(EComputerType::FLIGHT);
    SimRegion Area(nullptr,"Comms",SimRegion::REAL_SPACE);
    Blue.SetRegion(&Area);
    Blue.SetEMCON(3);
    Blue.Use(&Radar);
    Blue.GetComputers().append(&Avionics);
    Blue.GetComputers().append(&Flight);
    Flight.SetState(SYSTEM_STATUS::DESTROYED);
    TestTrue(TEXT("Flight control damage leaves avionics online"),Blue.CanShareTracks());
    Avionics.SetState(SYSTEM_STATUS::CRITICAL);
    TestFalse(TEXT("Falcon and Orion lose shared tracks on critical avionics damage"),Blue.CanShareTracks());
    Avionics.SetState(SYSTEM_STATUS::NOMINAL);
    TestTrue(TEXT("Avionics restoration"),Blue.CanShareTracks());
    Blue.GetComputers().append(&MainLink);
    Blue.GetComputers().append(&Spare);
    MainLink.SetState(SYSTEM_STATUS::DESTROYED);
    TestTrue(TEXT("Redundant computer"),Blue.CanShareTracks());
    Spare.SetState(SYSTEM_STATUS::CRITICAL);
    TestTrue(TEXT("Isolated sensor still local"),!Blue.CanShareTracks() && &Blue.GetContactList()==&Radar.LocalPicture());
    Spare.SetState(SYSTEM_STATUS::DEGRADED);
    TestTrue(TEXT("Repair reconnects"),&Blue.GetContactList()==&Area.GetTrackList(1));
    Spare.SetPowerOff();
    TestFalse(TEXT("Power cut"),Blue.CanShareTracks());
    FLink Radio(EComputerType::COMMUNICATIONS), Backup(EComputerType::COMMUNICATIONS);
    Blue.GetComputers().append(&Radio);
    TestTrue(TEXT("Dedicated link survives tactical outage"),Blue.CanShareTracks());
    Spare.SetPowerOn();
    Radio.SetState(SYSTEM_STATUS::DESTROYED);
    TestTrue(TEXT("Tactical and avionics cannot bypass destroyed radio"),
        !Blue.CanShareTracks() && &Blue.GetContactList()==&Radar.LocalPicture());
    Blue.GetComputers().append(&Backup);
    TestTrue(TEXT("Backup radio carries fleet reports"),Blue.CanShareTracks());
    Backup.SetPowerOff();
    TestFalse(TEXT("All radios offline"),Blue.CanShareTracks());
    Radio.SetState(SYSTEM_STATUS::DEGRADED);
    TestTrue(TEXT("Repair restores fleet picture"),&Blue.GetContactList()==&Area.GetTrackList(1));
    Blue.SetEMCON(1);
    TestFalse(TEXT("Dedicated radio respects silence"),Blue.CanShareTracks());
    Blue.SetEMCON(3);
    TestTrue(TEXT("Radio resumes after silence"),Blue.CanShareTracks());
    TestEqual(TEXT("Reflected type available to ship data"),
        StaticEnum<EComputerType>()->GetValueByNameString(TEXT("COMMUNICATIONS")),int64(4));
    Blue.GetComputers().clear();
    Blue.Use(nullptr);
    Blue.SetRegion(nullptr);
    return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR && !UE_BUILD_SHIPPING
#include "OrionDefenseExercise.h"
#include "Engine/DataTable.h"
#include "Game.h"
#include "GameStructs.h"
#include "GameStructs_System.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "ShipDesignRegistry.h"
#include "ShipDesign.h"
#include "WeaponDesignRegistry.h"
#include "WeaponGroup.h"
#include "Weapon.h"
#include "SimContact.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOrionMissileScreen, "Starshatter.Operations.Combat.OrionSalvo",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

#include "PhalanxCannonTurretActor.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOrionSingleWave, "Starshatter.Operations.Combat.OrionSingleWave",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOrionMultiBearing, "Starshatter.Operations.Combat.OrionMultiBearing",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
static bool RunOrionSalvo(FAutomationTestBase& Test, int Waves, bool MultiBearing=false);
bool FOrionMultiBearing::RunTest(const FString&)
{
    return RunOrionSalvo(*this,OrionExercise::Waves,true);
}
bool FOrionMissileScreen::RunTest(const FString&)
{
    return RunOrionSalvo(*this,OrionExercise::Waves);
}
bool FOrionSingleWave::RunTest(const FString&)
{
    return RunOrionSalvo(*this,1);
}

static bool RunOrionSalvo(FAutomationTestBase& Test, int Waves, bool MultiBearing)
{
    Test.TestEqual(TEXT("Slide at rest"),APhalanxCannonTurretActor::Stroke(0.),0.);
    Test.TestEqual(TEXT("Slide recoils"),APhalanxCannonTurretActor::Stroke(.033),12.);
    Test.TestEqual(TEXT("Slide returns"),APhalanxCannonTurretActor::Stroke(.18),0.);
    const auto* Hulls = LoadObject<UDataTable>(nullptr,TEXT("/Game/Game/DT_ShipDesign.DT_ShipDesign"));
    const auto* Arms = LoadObject<UDataTable>(nullptr,TEXT("/Game/Game/DT_WeaponDesign.DT_WeaponDesign"));
    const auto* OOB = LoadObject<UDataTable>(nullptr,TEXT("/Game/Game/DT_CombatGroup.DT_CombatGroup"));
    if (!Hulls || !Arms || !OOB) return false;
    const auto* Group=OOB->FindRow<FS_CombatGroup>(TEXT("4th CVBG [Orion]"),TEXT("Salvo"));
    if (!Group || !Test.TestEqual(TEXT("Orion and four escorts"),Group->Unit.Num(),5)) return false;
    const auto Previous = ShipDesignRegistry::GetAll();
    const auto PreviousArms = WeaponDesignRegistry::GetAll();
    ON_SCOPE_EXIT {
        ShipDesignRegistry::Clear();
        WeaponDesignRegistry::Clear();
        for (const auto& Pair : PreviousArms) WeaponDesignRegistry::RegisterDesign(Pair.Key,Pair.Value);
        for (const auto& Pair : Previous) ShipDesignRegistry::RegisterDesign(Pair.Key,Pair.Value);
    };
    for (const auto& Pair:Arms->GetRowMap())
        WeaponDesignRegistry::RegisterDesign(Pair.Key,*reinterpret_cast<const FWeaponDesign*>(Pair.Value));
    auto* Round = WeaponDesignRegistry::FindLegacy("Hammer");
    if (!Test.TestNotNull(TEXT("Inbound Hammer"),Round)) return false;
    ShipDesign Hostile; Hostile.type=int(CLASSIFICATION::DESTROYER); Hostile.radius=50.; Hostile.integrity=500.;
    Ship Attacker("Raid","",&Hostile,2,0,nullptr,false);
    struct FRange : SimRegion { using SimRegion::SimRegion; using SimRegion::UpdateShots; };
    FRange Area(nullptr,"Orion range",SimRegion::REAL_SPACE);
    Attacker.SetRegion(&Area);
    Attacker.MoveTo(FVector(0.,0.,30000.));
    Ship* Carrier=nullptr;
    TArray<TPair<Ship*,Weapon*>> Batteries;
    const FVector Offsets[]={{0,0,0},{3000,0,0},{-3000,0,0},{0,0,-3500},{0,0,3500}};
    for (int I=0; I<Group->Unit.Num(); ++I)
    {
        const auto& Unit=Group->Unit[I];
        const FName Key(*Unit.UnitDesign);
        const auto* Row=Hulls->FindRow<FShipDesign>(Key,TEXT("Orion exercise"));
        if (!Row) return false;
        ShipDesignRegistry::RegisterDesign(Key,*Row);
        auto* Hull=ShipDesignRegistry::FindLegacy(Key);
        if (!Hull) return false;
        auto* Vessel=new Ship(TCHAR_TO_UTF8(*Unit.UnitName),TCHAR_TO_UTF8(*Unit.UnitRegnum),Hull,1,0,nullptr,false);
        Area.InsertObject(Vessel);
        Vessel->MoveTo(Offsets[I]);
        Vessel->SetEMCON(3);
        if (Unit.UnitName==TEXT("Orion")) Carrier=Vessel;
        ListIter<WeaponGroup> Groups=Vessel->GetWeapons();
        while (++Groups)
        {
            ListIter<Weapon> Guns=Groups->GetWeapons();
            while (++Guns)
            {
                Weapon* Gun=Guns.value();
                if (!Gun->CanTarget(uint32(CLASSIFICATION::DRONE))) continue;
                Gun->SetPowerOn();
                Gun->SetFiringOrders(WeaponsOrders::POINT_DEFENSE);
                Batteries.Emplace(Vessel,Gun);
            }
        }
    }
    if (!Test.TestNotNull(TEXT("Orion"), Carrier)) return false;
    Area.SetPlayerShip(Carrier);
    for (const FVector Share : {FVector(1,0,0), FVector(0,1,0), FVector(0,0,1)}) {
        Carrier->SetCombatAllocation(Share);
        Test.TestTrue(TEXT("Exclusive combat allocation"),Carrier->GetCombatAllocation().Equals(Share));
    }
    Area.SetPlayerShip(nullptr);
    Test.TestFalse(TEXT("Handing over command restores auto"),Carrier->HasManualCombatAllocation());
    auto* Cannon=WeaponDesignRegistry::FindLegacy("Phalanx Cannon");
    if (!Test.TestNotNull(TEXT("Phalanx design"),Cannon)) return false;
    {
        struct FTestBattery : Weapon
        {
            using Weapon::Weapon;
            using Weapon::CanLockPoint;
            using Weapon::ZeroAim;
            using Weapon::FireBarrel;
        };
        FVector Port=FVector::ZeroVector;
        FTestBattery Battery(Cannon,1,&Port);
        Battery.SetOwner(Carrier);
        Battery.SetFiringOrders(WeaponsOrders::POINT_DEFENSE);
        Battery.Orient(Carrier);
        Battery.ZeroAim();
        double Az=0., El=0.;
        const FVector Forward=Carrier->GetCam().vpn()*4000.;
        Test.TestTrue(TEXT("Forward vector in arc"),Battery.CanLockPoint(Forward,Az,El));
        Test.TestFalse(TEXT("Stern vector out of arc"),Battery.CanLockPoint(-Forward,Az,El));
        Test.TestFalse(TEXT("Broadside seam out of arc"),Battery.CanLockPoint(Carrier->GetCam().vrt()*4000.,Az,El));
        SimShot Threat(Forward,Carrier->GetCam(),Round,&Attacker);
        Threat.SetRegion(&Area);
        Battery.SetTarget(&Threat,nullptr);
        Battery.Track(&Threat,nullptr);
        Battery.SetPowerOff();
        Test.TestNull(TEXT("Unpowered Phalanx cannot fire"),Battery.FireBarrel(0));
        Test.TestEqual(TEXT("Suppressed fire creates no heat"),Battery.GetDefenseHeat(),0.f);
        Battery.SetPowerOn();
        Battery.SetTarget(&Attacker,nullptr);
        Attacker.MoveTo(Forward);
        Test.TestNull(TEXT("Point defence saves belts for ordnance"),Battery.FireBarrel(0));
        Attacker.MoveTo(FVector(0.,0.,30000.));
        Battery.SetTarget(nullptr,nullptr);
    }
    Test.TestTrue(TEXT("Phalanx effective flight distance"),FMath::IsNearlyEqual(
        double(Cannon->speed)*Cannon->life,5000.,.01));
    int Intercepts=0, Pulses=0, Releases=0, CoolingFrames=0, Penetrations=0, Phalanx=0, Mk7=0;
    int CoveredFrames=0;
    TMap<FString,int32> ScreenKills;
    TArray<FVector> StrikePoints;
    Test.TestTrue(TEXT("Fast traverse"), FMath::IsNearlyEqual(double(Cannon->slew_rate),FMath::DegreesToRadians(240.),.001));
    {
        FVector Mount=FVector::ZeroVector;
        Weapon TestMount(Cannon,1,&Mount);
        TestMount.SetOwner(Carrier);
        TestMount.Orient(Carrier);
        TestMount.SetPowerOn();
        TestMount.SetFiringOrders(WeaponsOrders::POINT_DEFENSE);
        auto* Missile=new SimShot(FVector::ZeroVector,Carrier->GetCam(),Round,&Attacker);
        Area.InsertObject(Missile);
        Missile->SeekTarget(Carrier);
        static_cast<SeekerAI*>(Missile->GetDirector())->SetDelay(0.);
        auto* Track=new SimContact(Missile,0.f,1.f);
        Area.GetTrackList(1).append(Track);
        auto Acquires=[&](double Meters)
        {
            Missile->MoveTo(Carrier->GetCam().vpn()*Meters);
            Track->UpdateTrack();
            TestMount.SelectTarget();
            return TestMount.GetTarget()==Missile;
        };
        Test.TestFalse(TEXT("Phalanx holds distant missiles for outer defences"),Acquires(5100));
        Test.TestTrue(TEXT("Phalanx acquires within five kilometres"),Acquires(4800));
        Missile->MoveTo(Carrier->GetCam().vpn()*3500. + Carrier->GetCam().vrt()*1800.);
        Track->UpdateTrack();
        TestMount.ExecFrame(.05);
        const float Bearing = TestMount.GetTurretAzimuthOffset();
        Test.TestTrue(TEXT("Slew toward an off-axis threat"), FMath::Abs(Bearing)>.05f);
        Test.TestFalse(TEXT("Track leaves range"),Acquires(7000));
        for (int Step=0; Step<29; ++Step) TestMount.ExecFrame(.1);
        Test.TestTrue(TEXT("Hold bearing through a short track gap"),
            FMath::IsNearlyEqual(Bearing,TestMount.GetTurretAzimuthOffset(),.001f));
        TestMount.ExecFrame(.2);
        Test.TestTrue(TEXT("Resume return after three seconds"),
            FMath::Abs(TestMount.GetTurretAzimuthOffset())<FMath::Abs(Bearing));
        TestMount.Mount(FVector(0.,0.,900.),1.,1.);
        TestMount.Orient(Carrier);
        Test.TestTrue(TEXT("Forward turret measures from its mount without a legacy mesh"),Acquires(5600));
        Test.TestFalse(TEXT("Phalanx observes muzzle safety margin"),Acquires(100));
        Missile->SetLife(0);
        Area.UpdateShots(.01);
    }
    int Ready=0,Reserve=0;
    for (ListIter<WeaponGroup> Groups=Carrier->GetWeapons(); ++Groups;)
    {
        Reserve+=Groups->GetPhalanxReserve();
        for (ListIter<Weapon> Gun=Groups->GetWeapons(); ++Gun;)
            if (Gun->Design()==Cannon) Ready+=Gun->Ammo();
    }
    Test.TestEqual(TEXT("Orion ready rounds"),Ready,1200);
    Test.TestEqual(TEXT("Orion armory rounds"),Reserve,10800);
    {
        WeaponGroup Armory("Phalanx test");
        auto* A=new Weapon(Cannon,0,nullptr);
        auto* B=new Weapon(Cannon,0,nullptr);
        Armory.AddWeapon(A);
        Armory.AddWeapon(B);
        Test.TestEqual(TEXT("Two mounts pool eighteen spare belts"),Armory.GetPhalanxReserve(),5400);
        Test.TestEqual(TEXT("Cannot overfill a ready belt"),Armory.LoadPhalanxBelt(*A),0);
        for (int Belt=0; Belt<18; ++Belt)
        {
            A->SetAmmo(0);
            Test.TestEqual(TEXT("Hot sector can draw from shared pool"),Armory.LoadPhalanxBelt(*A),300);
        }
        B->SetAmmo(0);
        Test.TestEqual(TEXT("No phantom replenishment"),Armory.LoadPhalanxBelt(*B),0);
        Test.TestEqual(TEXT("Spent magazine"),Armory.GetPhalanxReserve(),0);
    }
    auto FleetBelts=[&]()
    {
        int Rounds=0;
        for (const auto& Pair:Batteries)
            if (Pair.Value->Design()==Cannon) Rounds+=Pair.Value->Ammo();
        return Rounds;
    };
    const int InitialBelts=FleetBelts();
    int Mk7Start=0;
    for (const auto& Pair:Batteries)
        if (Pair.Value->Design()->name=="Mk7 Interceptor") Mk7Start+=Pair.Value->Ammo();
    Test.TestEqual(TEXT("Six full Mk7 rails"),Mk7Start,120);
    constexpr double Step=1./60.;
    TArray<double> Ms;
    for (int Frame=0; Frame<600; ++Frame)
    {
        const double Start=FPlatformTime::Seconds();
        const auto First=Area.LastCombatSequence();
        if (Frame%45==0 && Frame/45<Waves)
        {
            OrionExercise::Launch(Area,Attacker,*Carrier,*Round,Frame/45,MultiBearing);
            for (auto* Shot:Area.GetProjectiles())
            {
                if (Shot->Owner()!=&Attacker || Shot->GetLife()<=0 || Carrier->FindContact(Shot)) continue;
                if (const auto* Seeker=static_cast<SeekerAI*>(Shot->GetDirector()))
                    if (const auto* Part=Seeker->GetSubTarget())
                        StrikePoints.AddUnique(Part->GetMountRelativeLocation());
                auto* Fix=new SimContact(Shot,0.f,1.f);
                Fix->UpdateTrack();
                Area.GetTrackList(1).append(Fix);
            }
        }
        for (const auto& Pair:Batteries)
        {
            auto* Gun=Pair.Value;
            Gun->Orient(Pair.Key);
            Gun->Distribute(Gun->Design()->recharge_rate*Step,Step);
            Gun->ExecFrame(Step);
            if (Gun->IsDefenseCooling()) ++CoolingFrames;
        }
        Area.UpdateShots(Step);
        for (auto* Shot:Area.GetProjectiles())
        {
            if (Shot->GetLife()<=0) continue;
            if (Shot->Owner()==&Attacker)
            {
                if (Shot->HasDefenseCover(1)) ++CoveredFrames;
                if (FVector::DistSquared(Shot->GetLocation(),Carrier->GetLocation()) < 1100.*1100.)
                {
                    ++Penetrations;
                    Shot->SetLife(0);
                }
            }
            else if (Shot->TryIntercept())
            {
                ++Intercepts;
                if (Shot->Owner()) ++ScreenKills.FindOrAdd(ANSI_TO_TCHAR(Shot->Owner()->GetName()));
                if (Shot->IsBeam()) ++Pulses;
                if (Shot->GetDesign()->name=="Phalanx Cannon") ++Phalanx;
                if (Shot->GetDesign()->name=="Mk7 Interceptor") ++Mk7;
            }
        }
        for (uint64 N=First+1; N<=Area.LastCombatSequence(); ++N)
            if (const auto* Event=Area.CombatRecord(N); Event && Event->Kind==SimRegion::ECombatKind::Release) ++Releases;
        Ms.Add((FPlatformTime::Seconds()-Start)*1000.);
    }
    int32 Credits=0;
    for (const auto& Pair:Batteries) Credits+=Pair.Value->GetInterceptCount();
    Test.TestEqual(TEXT("Gunnery mount credits match confirmed interceptions"),Credits,Intercepts);
    Test.TestTrue(TEXT("Ordnance screen shows Phalanx reserve"),SSWGunnery::Vessel(*Carrier).Contains(TEXT("Phalanx reserve")));
    int Mk7End=0;
    for (const auto& Pair:Batteries)
        if (Pair.Value->Design()->name=="Mk7 Interceptor") Mk7End+=Pair.Value->Ammo();
    Test.AddInfo(FString::Printf(TEXT("Defensive kills Phalanx=%d Mk7=%d (%d launched)"),Phalanx,Mk7,Mk7Start-Mk7End));
    for (const auto& Credit : ScreenKills)
        Test.AddInfo(FString::Printf(TEXT("Screen credit %s %d"),*Credit.Key,Credit.Value));
    if (MultiBearing)
        Test.TestTrue(TEXT("An ordinary escort assists on shared tracks"),
            ScreenKills.Contains(TEXT("Asher")) || ScreenKills.Contains(TEXT("Shaw")) ||
            ScreenKills.Contains(TEXT("Courageous")));
    Ms.Sort();
    Test.AddInfo(FString::Printf(TEXT("Orion screen: %d inbound, %d batteries, %d releases, %d intercepted (%d laser), %d crossed 1100 m, %d cooling battery frames, simulation CPU p95 %.3f ms max %.3f ms"),
        Waves*OrionExercise::PerWave,Batteries.Num(),Releases,Intercepts,Pulses,Penetrations,CoolingFrames,Ms[569],Ms.Last()));
    Test.TestTrue(TEXT("Interceptor reservations recorded"),CoveredFrames>0);
    Test.TestTrue(TEXT("Fleet fires"),Releases>0);
    Test.AddInfo(FString::Printf(TEXT("Distinct strike stations: %d"),StrikePoints.Num()));
    Test.TestTrue(TEXT("Spread inbound guided rounds across real stations"),StrikePoints.Num()>=4);
    Test.TestTrue(TEXT("Phalanx intercepts inside the screen"),Phalanx>0);
    if (MultiBearing)
        Test.TestTrue(TEXT("Mk7 scores a confirmed interception against crossing tracks"),Mk7>0 && Mk7<=Mk7Start-Mk7End);
    // At 60 Hz the last wave can still be closing at the ten-second cutoff.
    // Count confirmed kills only, leaving margin for spread and update order.
    if (MultiBearing)
        Test.TestTrue(TEXT("Defend at least three quarters of the multi-bearing salvo"),
            Intercepts * 4 >= 3 * Waves * OrionExercise::PerWave);

    int Live=0, ReadyAfter=0;
    for (auto* Shot : Area.GetProjectiles())
        if (Shot->GetLife()>0 && Shot->Owner()==&Attacker) ++Live;
    for (ListIter<WeaponGroup> Groups=Carrier->GetWeapons(); ++Groups;)
        for (ListIter<Weapon> Gun=Groups->GetWeapons(); ++Gun;)
            if (Gun->Design()==Cannon) ReadyAfter+=Gun->Ammo();
    Test.AddInfo(FString::Printf(TEXT("Tracking: %d live inbound rounds at cutoff. Orion fired %d Phalanx rounds."),Live,Ready-ReadyAfter));
    // Escorts can clear a single wave before the carrier needs its own belts.
    Test.TestTrue(TEXT("Fleet spent at least one round per Phalanx kill"),InitialBelts-FleetBelts()>=Phalanx);
    if (Waves>1) Test.TestTrue(TEXT("Orion spent ready ammunition"), ReadyAfter<Ready);
    Test.TestEqual(TEXT("Account for every round"),Intercepts+Penetrations+Live,Waves*OrionExercise::PerWave);
    bool TestedFeed=false;
    for (ListIter<WeaponGroup> Groups=Carrier->GetWeapons(); ++Groups && !TestedFeed;)
    {
        for (ListIter<Weapon> Gun=Groups->GetWeapons(); ++Gun;)
        {
            if (Gun->Design()!=Cannon) continue;
            Gun->SetTarget(nullptr,nullptr);
            Gun->SetFiringOrders(WeaponsOrders::MANUAL);
            Gun->SetAmmo(1);
            const int Before=Groups->GetPhalanxReserve();
            Gun->ExecFrame(5.);
            Test.TestNotNull(TEXT("Release final belt round"),Gun->NetFirePrimary(nullptr,nullptr,2));
            Test.TestEqual(TEXT("Batched fire stops at belt change"),Gun->Ammo(),300);
            Test.TestEqual(TEXT("Debit one belt"),Groups->GetPhalanxReserve(),Before-300);
            Test.TestNull(TEXT("Feeding blocks another release"),Gun->NetFirePrimary(nullptr,nullptr,1));
            Gun->ExecFrame(3.9);
            Test.TestNull(TEXT("Still feeding before four seconds"),Gun->NetFirePrimary(nullptr,nullptr,1));
            Gun->ExecFrame(.11);
            Test.TestNotNull(TEXT("Release resumes after feed"),Gun->NetFirePrimary(nullptr,nullptr,1));
            Test.TestEqual(TEXT("Resumed release costs one round"),Gun->Ammo(),299);
            TestedFeed=true;
            break;
        }
    }
    Test.TestTrue(TEXT("Exercised a carrier mount"),TestedFeed);
    if (Waves>1 && !MultiBearing)
    {
        // A distributed strike may never saturate one battery. Drive one real
        // mount to its thermal limit with fresh tracks, then verify recovery.
        struct FHeatBattery : Weapon { using Weapon::Weapon; using Weapon::FireBarrel; };
        FVector Origin=FVector::ZeroVector;
        FHeatBattery Battery(Cannon,1,&Origin);
        Battery.SetOwner(Carrier);
        Battery.SetPowerOn();
        Battery.SetAmmo(40);
        Battery.SetFiringOrders(WeaponsOrders::POINT_DEFENSE);
        Battery.Orient(Carrier);
        for (int I=0; I<15; ++I)
        {
            auto* Threat=new SimShot(Carrier->GetLocation()+Carrier->GetCam().vpn()*4000.,Carrier->GetCam(),Round,&Attacker);
            Area.InsertObject(Threat);
            Threat->SetVelocity(FVector::ZeroVector);
            Battery.SetTarget(Threat,nullptr);
            auto* Bolt=Battery.FireBarrel(0);
            if (I<14) Test.TestNotNull(TEXT("Release before thermal limit"),Bolt);
            else Test.TestNull(TEXT("Overheated battery holds fire"),Bolt);
            if (Bolt) { Bolt->SetSourceWeapon(nullptr); Bolt->SetLife(0); }
            Threat->SetLife(0);
            Battery.SetTarget(nullptr,nullptr);
        }
        Test.TestTrue(TEXT("Sustained fire triggers thermal shutdown"),Battery.IsDefenseCooling());
        Battery.ExecFrame(3.);
        Test.TestFalse(TEXT("Mount cools after ceasing fire"),Battery.IsDefenseCooling());
    }
    return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "MissionShip.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWStoresTest,"Starshatter.Operations.Stores",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSSWStoresTest::RunTest(const FString&)
{
    MissionShip First,Second;
    int Ammo[MissionShip::MAX_AMMO], Fuel[MissionShip::MAX_FUEL];
    for (auto& N:Ammo) N=-10;
    for (auto& N:Fuel) N=-10;
    Ammo[15]=0;
    Fuel[3]=25;
    First.SetAmmo(Ammo);
    First.SetFuel(Fuel);
    int Seen=0;
    auto A=[&](int Index,int N){++Seen; TestEqual(TEXT("Last mount"),Index,16); TestEqual(TEXT("Empty"),N,0);};
    auto F=[&](int Index,int N){++Seen; TestEqual(TEXT("Last reactor"),Index,3); TestEqual(TEXT("Partial fuel"),N,25);};
    First.ForEachStoreOverride(A,F);
    Second.ForEachStoreOverride(A,F);
    TestEqual(TEXT("Sparse overrides do not affect a second vessel"),Seen,2);
    return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "SSWElementDoctrine.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWElementPolicyTest,"Starshatter.Operations.Doctrine",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSSWElementPolicyTest::RunTest(const FString&)
{
    FSSWElementDoctrine D;
    TestFalse(TEXT("Empty manifest"),D.AllowsCargoAmount(0,12,12));
    D.CargoTonnes=12;
    TestTrue(TEXT("At capacity"),D.AllowsCargoAmount(1,12,12));
    TestFalse(TEXT("Over capacity"),D.AllowsCargoAmount(1,12,11));
    TestFalse(TEXT("Above item limit"),D.AllowsCargoAmount(1,11,12));
    TestFalse(TEXT("Below minimum load"),D.AllowsCargoAmount(13,20,20));
    TestEqual(TEXT("Inherit difficulty"),D.Delay(D.DetectionMs,3000),3000u);
    D.EvasionMs=50;
    TestEqual(TEXT("Independent evasion"),D.Delay(D.EvasionMs,3000),50u);
    TestEqual(TEXT("Preserve selection"),D.Delay(D.TargetingMs,3000),3000u);
    D.FighterReleasePercent=50;
    TestTrue(TEXT("Release boundary"),D.AllowsRelease(false,2500.,100.));
    TestFalse(TEXT("Outside"),D.AllowsRelease(false,2501.,100.));
    TestTrue(TEXT("Different category"),D.AllowsRelease(true,2501.,100.));
    D.CapitalReleasePercent=0;
    TestFalse(TEXT("Hold"),D.AllowsRelease(true,0.,100.));
    D.CapitalReleasePercent=200;
    TestFalse(TEXT("Cannot extend design range"),D.AllowsRelease(true,10001.,100.));
    return true;
}
#endif
