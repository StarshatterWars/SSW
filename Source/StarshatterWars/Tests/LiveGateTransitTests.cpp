#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Farcaster.h"
#include "Galaxy.h"
#include "CampaignFleetTransit.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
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
    if (FParse::Param(FCommandLine::Get(),TEXT("SSWLiveGateAudit")))
    {
        if (!TestFalse(TEXT("Authenticated universe catalog received"),CampaignFleetTransit::HasGateVersion(FString()))) return false;
        if (!TestTrue(TEXT("Isolated simulation"),Simulation->GetRegions().size()==0)) return false;
        for (ListIter<StarSystem> Sys=Catalog->GetSystemList(); ++Sys;)
            for (ListIter<OrbitalRegion> Meta=Sys->GetAllRegions(); ++Meta;)
                Simulation->GetRegions().append(new SimRegion(Simulation,Meta.value()));
        CampaignFleetTransit::EnsureUniverseGates(*Simulation);
        TArray<Ship*> Endpoints;
        TSet<SimRegion*> Reached;
        for (ListIter<SimRegion> Sector=Simulation->GetRegions(); ++Sector;)
            for (ListIter<Ship> Gate=Sector->GetShips(); ++Gate;)
                if (Gate->GetFarcaster()) Endpoints.Add(Gate.value());
        ON_SCOPE_EXIT {
            for (Ship* Gate : Endpoints) Gate->GetFarcaster()->SetDest(nullptr);
            Simulation->GetRegions().destroy();
        };
        TestEqual(TEXT("Live endpoint count"),Endpoints.Num(),374);
        Ship* Traveler = nullptr;
        int32 Transfers = 0;
        for (Ship* Entry : Endpoints)
        {
            const Ship* Exit=Entry->GetFarcaster()->GetDest();
            if (!Exit || !QuantumTravel::CanTransfer(Entry->GetRegion(),Exit->GetRegion(),Entry,Exit) ||
                !QuantumTravel::CanTransfer(Exit->GetRegion(),Entry->GetRegion(),Exit,Entry))
            {
                AddError(FString::Printf(TEXT("Invalid gate %hs"),Entry->GetName()));
                continue;
            }
            Reached.Add(Entry->GetRegion());
            if (!Traveler) Traveler = new Ship("Gate audit Falcon","",Design,1,0,nullptr,false);
            auto* Origin = Entry->GetRegion();
            auto* Target = Exit->GetRegion();
            if (Traveler->GetRegion()!=Origin) Origin->TransferObject(Traveler);
            Traveler->MoveTo(Entry->GetLocation());
            Simulation->RequestHyperJump(Traveler,Target,QuantumTravel::FarcasterMapLocation(Exit->GetLocation()),
                0,Entry,const_cast<Ship*>(Exit),false);
            Simulation->ResolveHyperList();
            if (Traveler->GetRegion()==Target && Traveler->GetLocation().Equals(Exit->GetLocation(),1.) &&
                !Origin->GetShips().contains(Traveler) && Target->GetShips().contains(Traveler)) ++Transfers;
            else AddError(FString::Printf(TEXT("Transfer failed: %hs"),Entry->GetName()));
        }
        TestEqual(TEXT("Verified Falcon arrivals"),Transfers,374);
        TestEqual(TEXT("Live connected regions"),Reached.Num(),166);
        AddInfo(FString::Printf(TEXT("Authenticated live gate audit: %d endpoints in %d regions"),Endpoints.Num(),Reached.Num()));
    }
    auto RoundTrip = [&](const char* From, const char* To)
    {
        StarSystem* Source = Catalog->FindSystemByRegion(From);
        StarSystem* Target = Catalog->FindSystemByRegion(To);
        if (!Source || !Target) { AddError(TEXT("Missing gate systems")); return; }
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
            if (Source!=Target) Simulation->RequestHyperJump(Pilot,&Destination,FVector::ZeroVector,0,nullptr,nullptr,false);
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
    RoundTrip("Janek","Alystra");
    RoundTrip("Alystra","Navara");
    RoundTrip("Navara","Trellis");
    RoundTrip("Nero","Lornas");
    RoundTrip("Trellis","Khaital");
    return !HasAnyErrors();
}
#if WITH_EDITOR
#include "FighterActor.h"
#include "Components/ChildActorComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "FarcasterEffectActor.h"
#include "ShipActor.h"
#include "Engine/GameViewportClient.h"
#include "Containers/Ticker.h"
#include "Misc/CoreDelegates.h"
#include "Components/StaticMeshComponent.h"
#include "Components/WidgetComponent.h"

namespace
{
    // An isolated presentation test. The separate LiveGate test owns the transfer assertions.
    static const FDelegateHandle GateReviewStart = FCoreDelegates::GetOnPostEngineInit().AddLambda([]
    {
        if (GIsEditor || !FParse::Param(FCommandLine::Get(),TEXT("SSWGateCockpitQA"))) return;
        FTSTicker::GetCoreTicker().AddTicker(TEXT("GateCockpitReview"),0.f,
            [Frame=0, Gate=TWeakObjectPtr<AShipActor>(), Portal=TWeakObjectPtr<AFarcasterEffectActor>()](float) mutable
        {
            Sim* Simulation = Sim::GetSim();
            Ship* Pilot = Simulation ? Simulation->GetPlayerShip() : nullptr;
            auto* Hull = Pilot ? Pilot->GetNativePresentation() : nullptr;
            UWorld* World = Hull ? Hull->GetWorld() : nullptr;
            auto* PC = World ? World->GetFirstPlayerController() : nullptr;
            if (!PC || !PC->PlayerCameraManager || World->GetNetMode()!=NM_Standalone ||
                Pilot->GetFlightPhase()!=EOPSMode::ACTIVE) return true;
            if (!Cast<AFighterActor>(Hull) || !Cast<AFighterActor>(Hull)->IsCockpitViewActive()) return true;
            ++Frame;
            if (Frame==1) UE_LOG(LogTemp,Display,TEXT("[GateQA] Pilot %hs craft=%s"),Pilot->GetName(),*Hull->GetName());
            if (Frame<150) return true;
            const int32 Step=(Frame-150)%130;
            const int32 Pass=(Frame-150)/130;
            const TCHAR* Routes[]={TEXT("Nero_Lornas"),TEXT("Lornas_Nero"),TEXT("Trellis_Khaital"),TEXT("Khaital_Trellis")};
            if (Pass>=4) { FPlatformMisc::RequestExit(false); return false; }
            const FVector Eye=PC->PlayerCameraManager->GetCameraLocation();
            const FRotator View=PC->PlayerCameraManager->GetCameraRotation();
            if (Step==0)
            {
                const bool bMarakan=Pass%2!=0;
                UClass* Class=LoadClass<AShipActor>(nullptr,bMarakan ?
                    TEXT("/Game/Models/Farcaster2/BP_Farcaster2.BP_Farcaster2_C") :
                    TEXT("/Game/Models/Farcaster/BP_Farcaster.BP_Farcaster_C"));
                FActorSpawnParameters Params;
                Params.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
                Params.ObjectFlags|=RF_Transient;
                if (Class) Gate=World->SpawnActor<AShipActor>(Class,Eye+View.Vector()*100000.,View,Params);
                if (Gate.IsValid())
                {
                    Gate->SetActorEnableCollision(false);
                    for (auto* Child : TInlineComponentArray<UChildActorComponent*>(Gate.Get()))
                        if (auto* FX=Cast<AFarcasterEffectActor>(Child->GetChildActor())) Portal=FX;
                }
            }
            if (!Gate.IsValid() || !Portal.IsValid())
            {
                UE_LOG(LogTemp,Error,TEXT("[GateQA] Missing gate presentation"));
                FPlatformMisc::RequestExitWithStatus(false,3);
                return false;
            }
            const FTransform Mount=Portal->GetActorTransform().GetRelativeTransform(Gate->GetActorTransform());
            if (Step==0) UE_LOG(LogTemp,Display,TEXT("[GateQA] Mount %s bounds=%s"),*Mount.ToString(),*Gate->GetComponentsBoundingBox(true,true).GetExtent().ToString());
            const float Radius=FMath::Abs(Portal->GetActorScale3D().Y)*3200.f;
            const float Distance=Radius*FMath::Lerp(4.f,1.9f,FMath::Clamp(Step/65.f,0.f,1.f));
            const FQuat Rotation=View.Quaternion()*Mount.GetRotation().Inverse();
            Gate->SetActorLocationAndRotation(Eye+View.Vector()*Distance-Rotation.RotateVector(
                Mount.GetLocation()*Gate->GetActorScale3D()),Rotation);
            if (Step>=36 && Step<59) Portal->SetOpening((Step-35)/23.f);
            if (Step==59) Portal->FlashDeparture();
            if (Step==76) Portal->FlashArrival();
            if (Step>82 && Step<108) Portal->SetOpening((108-Step)/26.f);
            if (Step==108) Portal->ClosePortal();
            if (Step==33 || Step==49 || Step==60 || Step==78 || Step==98 || Step==121)
            {
                auto* MountComponent=CastChecked<AFighterActor>(Hull)->CockpitComponent.Get();
                AActor* Cabin=MountComponent ? MountComponent->GetChildActor() : nullptr;
                UE_LOG(LogTemp,Display,TEXT("[GateQA] cabin=%s hidden=%d visible=%d rendered=%d offset=%.3f near=%.3f"),
                    *GetNameSafe(Cabin),!Cabin || Cabin->IsHidden(),MountComponent && MountComponent->IsVisible(),
                    Cabin && Cabin->WasRecentlyRendered(.25f),MountComponent ? FVector::Dist(Eye,MountComponent->GetComponentLocation()) : -1.,
                    PC->PlayerCameraManager->GetCameraCacheView().PerspectiveNearClipPlane);
                if(Cabin && Step==33)
                {
                    for (auto* Part:TInlineComponentArray<UPrimitiveComponent*>(Cabin))
                        UE_LOG(LogTemp,Display,TEXT("[CabinQA] %s pos=%s scale=%s rot=%s visible=%d hidden=%d recent=%d masked=%d"),
                            *Part->GetName(),*View.UnrotateVector(Part->GetComponentLocation()-Eye).ToString(),
                            *Part->GetComponentScale().ToString(),*(Part->GetComponentRotation()-View).ToString(),
                            Part->IsVisible(),int(Part->bHiddenInGame),Part->WasRecentlyRendered(.25f),PC->HiddenActors.Contains(Cabin));
                }
                FString Name=FString::Printf(TEXT("Cockpit_%d_%s_%03d.png"),Pass,Routes[Pass],Step);
                UE_LOG(LogTemp,Display,TEXT("[GateQA] %s cockpit=%d arrival=%d scale=%s"),*Name,
                    Cast<AFighterActor>(Hull) && Cast<AFighterActor>(Hull)->IsCockpitViewActive(),Portal->IsArrivalEffect(),*Gate->GetActorScale3D().ToString());
                FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/Name),true,false);
            }
            if (Step==129) { Gate->Destroy(); Gate.Reset(); Portal.Reset(); }
            return true;
        });
    });
}
#endif
#endif
