// Included by JanekStationShipActor.cpp. FlightDeck owns the update cadence.
#include "MovieScene.h"
#if WITH_DEV_AUTOMATION_TESTS && (WITH_EDITOR || UE_BUILD_DEVELOPMENT)
#include "UnrealClient.h"
#endif
#include "Tracks/MovieScene3DTransformTrack.h"
#include "Sections/MovieScene3DTransformSection.h"
#include "Channels/MovieSceneDoubleChannel.h"
#include "Channels/MovieSceneChannelProxy.h"
#include "Drive.h"
#include "ShipDesign.h"
using JanekOperations::EGroundPhase;
#include "JanekShutters.inl"

bool AJanekStationShipActor::CanTaxiHome(const Ship& Craft) const
{
    if (!IsInGameThread() || !bGroundAirbaseInstalled || !ApronFrame.IsValid() ||
        GetNetMode()!=NM_Standalone || (!GetRuntimeShip() || Craft.GetIFF()!=GetRuntimeShip()->GetIFF()) || !Sim::GetSim() ||
        Sim::GetSim()->GetPlayerShip()!=&Craft) return false;
    auto* Visual=Craft.GetNativePresentation();
    return IsValid(Visual) && Visual->HullMesh && Visual->HullMesh->GetStaticMesh() &&
        JanekOperations::FDepartureRoute::Select(Visual->HullMesh->GetStaticMesh()->GetBoundingBox()
            .TransformBy(Visual->GetSimulationPartTransform(*Visual->HullMesh)).GetSize()).IsSet();
}

bool AJanekStationShipActor::IsParkedForRecovery(const Ship& Craft) const
{
    return Phase==EGroundPhase::Parked && PhaseTime>=2. && !Tractor.IsValid() &&
        Outbound.IsValid() && Outbound->GetRuntimeShip()==&Craft && Position.Equals(Stand,.01);
}

void AJanekStationShipActor::ChangePhase(EGroundPhase Next)
{
    Phase=Next;
    if (Next==EGroundPhase::Shelter || Next==EGroundPhase::Rollout) SetShutter(true);
    if (Next==EGroundPhase::Hold) SetShutter(false);
    PhaseTime=0.;
    bCommand=false;
    UE_LOG(LogTemp,Display,TEXT("JanekDeparture phase=%d apron=%s"),int32(Next),*Position.ToString());
}

bool AJanekStationShipActor::WaitingForRunway(const Ship& Craft) const
{
    return Phase==EGroundPhase::Hold && Outbound.IsValid() && Outbound->GetRuntimeShip()==&Craft;
}

bool AJanekStationShipActor::HandleLaunchButton(Ship& Craft)
{
    if (!bGroundAirbaseInstalled || (!GetRuntimeShip() || Craft.GetIFF()!=GetRuntimeShip()->GetIFF()) || !Outbound.IsValid() ||
        Outbound->GetRuntimeShip()!=&Craft || WaitingForRunway(Craft)) return false;
    if (Phase==EGroundPhase::Shelter || Phase==EGroundPhase::Board) bCommand=true;
    return true;
}

FString AJanekStationShipActor::DeparturePrompt(const Ship& Craft) const
{
    if (!Outbound.IsValid() || Outbound->GetRuntimeShip()!=&Craft) return {};
    switch (Phase)
    {
    case EGroundPhase::Shelter: return TEXT("SHELTER    [E] Request tow to apron");
    case EGroundPhase::Couple: return TEXT("GROUND CREW    Connecting tow tractor");
    case EGroundPhase::Tow: return TEXT("GROUND CREW    Towing aircraft to apron");
    case EGroundPhase::Withdraw: return TEXT("HOLD    Tractor clearing aircraft");
    case EGroundPhase::Board: return TEXT("APRON    [E] Board aircraft");
    case EGroundPhase::Boarding: return TEXT("BOARDING    Securing aircraft");
    case EGroundPhase::Taxi: return FString::Printf(TEXT("AUTO TAXI    To launch position   %.0f m   %.1f m/s"),Taxi.Total-Taxi.Distance,Taxi.Speed);
    case EGroundPhase::Hold: return TEXT("HOLD SHORT    Select launch for Runway 27");
    case EGroundPhase::Rollout: return TEXT("TAXI IN    Clearing runway");
    case EGroundPhase::Pickup: return TEXT("PICKUP    Waiting for tractor");
    case EGroundPhase::Hitch: return TEXT("HITCH    Securing tow");
    case EGroundPhase::Pushback: return TEXT("PUSHBACK    Returning to shelter");
    case EGroundPhase::Parked: return TEXT("PARKED    Disconnecting tractor");
    default: return {};
    }
}

void AJanekStationShipActor::FinishDeparture()
{
    if (Tractor.IsValid()) Tractor->DestroyComponent();
    Tractor.Reset();
    if (auto* Jet=Cast<AFighterActor>(Outbound.Get()))
    {
        Jet->DeployBoardingLadder(false);
        Jet->SetBoardingCanopy(0.f);
    }
    if (Phase!=EGroundPhase::Idle) SetShutter(false);
    Outbound.Reset();
    Phase=EGroundPhase::Idle;
    bCommand=false;
}

bool AJanekStationShipActor::DepartureCamera(const Ship& Craft,FVector& Eye,FVector& Focus) const
{
    if (!Outbound.IsValid() || Outbound->GetRuntimeShip()!=&Craft) return false;
    const Camera& Frame=Craft.GetCam();
    Focus=Craft.GetLocation();
    const auto Opening=JanekOperations::FHangarOpening::ForLane(Stand.Y);
    if ((Phase==EGroundPhase::Shelter || Phase==EGroundPhase::Couple) && !DoorClear())
    {
        // Until the shutter clears, look out from the rear corner inside the shelter.
        Eye=Focus+Frame.vpn()*(HullCenter.X-HullSize.X*.5-.65)
            +Frame.vrt()*(HullCenter.Y+Opening.Width*.43)+Frame.vup()*(Opening.Height-1.-RideHeight);
        return true;
    }
    // Scrub the camera track in aircraft space. A slow tow or delayed hitch
    // holds its shot and never moves the simulation or signals recovery.
    if (Phase>=EGroundPhase::Rollout && RecoveryShot)
    {
        double Key=0.;
        switch (Phase)
        {
        case EGroundPhase::Rollout: Key=299.*Taxi.Distance/FMath::Max(1.,Taxi.Total); break;
        case EGroundPhase::Pickup: Key=300.+FMath::Min(90.,30.*PhaseTime); break;
        case EGroundPhase::Hitch: Key=390.+FMath::Min(30.,30.*PhaseTime); break;
        case EGroundPhase::Pushback:
            Key=420.+150.*FMath::Clamp((BoardPoint.X-Position.X)/(BoardPoint.X-Stand.X),0.,1.);
            break;
        case EGroundPhase::Parked: Key=570.+FMath::Min(60.,30.*PhaseTime); break;
        default: break;
        }
        const UMovieScene* Scene=RecoveryShot->GetMovieScene();
        if (Scene)
        {
            const FFrameTime Time=FFrameTime::FromDecimal(Key*Scene->GetTickResolution().AsDecimal()/30.);
            for (const auto& Binding:Scene->GetBindings())
                for (auto* Track:Binding.GetTracks())
                    if (auto* Transform=Cast<UMovieScene3DTransformTrack>(Track))
                        for (auto* Section:Transform->GetAllSections())
                        {
                            auto Channels=Section->GetChannelProxy().GetChannels<FMovieSceneDoubleChannel>();
                            FVector Offset;
                            if (Channels.Num()<3 || !Channels[0]->Evaluate(Time,Offset.X) ||
                                !Channels[1]->Evaluate(Time,Offset.Y) || !Channels[2]->Evaluate(Time,Offset.Z)) continue;
                            FVector Shot=Offset*(HullSize.X/2400.);
                            if (Phase>=EGroundPhase::Pickup)
                            {
                                // Follow the hitch at a human scale, then pull back to reveal the stand.
                                const double Wide=FMath::SmoothStep(32.,65.,HullSize.X);
                                const double Close=Wide*(1.-FMath::SmoothStep(435.,566.,Key));
                                const double Nose=HullCenter.X+.39*HullSize.X;
                                const FVector Hitch(Nose, HullCenter.Y,1.5-RideHeight);
                                const FVector NearEye=Hitch+Offset*.01;
                                Shot=FMath::Lerp(Shot,NearEye,Close);
                                Shot=Opening.ConstrainView(Shot,HullCenter,RideHeight);
                                Focus+=Close*(Frame.vpn()*Hitch.X+Frame.vrt()*Hitch.Y+Frame.vup()*Hitch.Z);
                            }
                            Eye=Craft.GetLocation()+Frame.vpn()*Shot.X+Frame.vrt()*Shot.Y+Frame.vup()*Shot.Z;
                            return true;
                        }
        }
    }
    if (Phase<EGroundPhase::Taxi || Phase>=EGroundPhase::Pickup)
    {
        // Look inward from the open door, then follow outside the wingtip.
        const FVector Shot=Opening.ConstrainView(
            FVector(HullSize.X*.76+7.,-HullSize.Y*.42,FMath::Clamp(HullSize.Z*.5,1.,6.)),HullCenter,RideHeight);
        Eye=Focus+Frame.vpn()*Shot.X+Frame.vrt()*Shot.Y+Frame.vup()*Shot.Z;
    }
    else
        Eye=Focus-Frame.vpn()*HullSize.X*1.1+Frame.vup()*(HullSize.Z+6.);
    return true;
}

bool AJanekStationShipActor::CoupleTractor(AShipActor& Visual)
{
    auto* Mesh=LoadObject<UStaticMesh>(nullptr,TEXT("/Game/Models/Orion/Tow/TugFrame.TugFrame"));
    if (!Mesh || !ApronFrame.IsValid()) return false;
    USceneComponent* Anchor=Visual.GetRootComponent();
    FVector Axle=Visual.GetActorLocation()+Visual.GetActorForwardVector()*(HullSize.X*.39*GetPresentationUnitsPerMeter());
    TArray<UStaticMeshComponent*> Gear;
    if (auto* Jet=Cast<AFighterActor>(&Visual); Jet && Jet->LandingGearActors.Num() && IsValid(Jet->LandingGearActors[0]))
    {
        Anchor=Jet->LandingGearActors[0].Get();
        Axle=Anchor->GetComponentLocation();
        for (UFighterLandingGearComponent* Assembly : Jet->LandingGearActors)
            if (IsValid(Assembly) && Assembly->GetChildActor())
                for (auto* Part:TInlineComponentArray<UStaticMeshComponent*>(Assembly->GetChildActor()))
                    if (Part->IsVisible() && Part->GetStaticMesh()) Gear.Add(Part);
    }
    const FVector Up=ApronFrame->GetUpVector(), Ahead=Visual.GetActorForwardVector();
    const double Scale=GetPresentationUnitsPerMeter()/100.;
    Axle=FVector::PointPlaneProject(Axle,ApronFrame->GetComponentLocation(),Up);
    auto* Tug=NewObject<UOrionTowComponent>(this,NAME_None,RF_Transient);
    Tug->SetMobility(EComponentMobility::Movable);
    Tug->SetStaticMesh(Mesh);
    Tug->SetupAttachment(Anchor);
    Tug->SetAbsolute(false,false,true);
    Tug->RegisterComponent();
    Tug->SetWorldTransform(FTransform(FRotationMatrix::MakeFromXZ(-Ahead,Up).ToQuat(),Axle+Ahead*(302.*Scale),FVector(Scale)));
    Tug->Couple(ApronFrame.Get(),Gear);
    Tractor=Tug;
    UE_LOG(LogTemp,Display,TEXT("JanekDeparture tractor gearParts=%d anchor=%s"),Gear.Num(),*Anchor->GetName());
    return Tractor.IsValid();
}

bool AJanekStationShipActor::UpdateDeparture(Ship& Craft,const FVector& Spot,double Seconds,double& Clearance,bool bReturning)
{
    auto* Visual=Craft.GetNativePresentation();
    auto* Base=GetRuntimeShip();
    if (!Base || !ApronFrame.IsValid() || !IsValid(Visual) || !Visual->HullMesh ||
        !Visual->HullMesh->GetStaticMesh() || Craft.GetIFF()!=Base->GetIFF() || Craft.IsDead() || GetNetMode()!=NM_Standalone) return false;
    if (!IsInGameThread()) return false;
    const auto* Probe=JanekOperations::ProbeDesign();
    auto* PC=GetWorld()->GetFirstPlayerController();
    const Camera& Basis=Base->GetCam();
    const FTransform Site=GetSimulationPartTransform(*ApronFrame);
    if (Outbound.Get()!=Visual)
    {
        FinishDeparture();
        const FBox Hull=Visual->HullMesh->GetStaticMesh()->GetBoundingBox().TransformBy(Visual->GetSimulationPartTransform(*Visual->HullMesh));
        HullSize=Hull.GetSize();
        auto Route=JanekOperations::FDepartureRoute::Select(HullSize);
        if (!Route) return false;
        Outbound=Visual;
        HullCenter=Hull.GetCenter();
        Stand=Position=Route->Stand;
        BoardPoint=Route->Boarding;
        Heading=FVector::ForwardVector;
        RideHeight=FMath::Max(-Clearance*Craft.Design()->scale,-Hull.Min.Z+.06);
        TowSeconds=FVector::Distance(Stand,BoardPoint)/4.5;
        const FVector Delta=Spot-Base->GetLocation();
        const FVector Strip(Delta.Dot(Basis.vpn()),Delta.Dot(Basis.vrt()),Delta.Dot(Basis.vup()));
        FVector Goal=Site.InverseTransformPosition(Strip)/100.;
        const FVector Axis=Site.InverseTransformVectorNoScale(FVector::ForwardVector).GetSafeNormal2D();
        Goal-=Site.InverseTransformVectorNoScale(FVector(-HullCenter.X,-HullCenter.Y,0.));
        // The simulation design and the native gear can use different authoring scales.
        // Resolve deployed wheel contact in the same metre frame as the visible hull.
        if (auto* Fighter=Cast<AFighterActor>(Visual))
            for (UFighterLandingGearComponent* GearActor : Fighter->LandingGearActors)
                if (IsValid(GearActor) && GearActor->GetAttachParent() && GearActor->bAnimateTranslation)
                {
                    const auto Parent=Visual->GetSimulationPartTransform(*GearActor->GetAttachParent());
                    const double Depth=-Parent.TransformPosition(GearActor->ExtendedPosition).Z;
                    if (Depth>0. && Depth<HullSize.Z*1.5) RideHeight=FMath::Max(RideHeight,Depth);
                }
        Clearance=RideHeight;
        if (bReturning)
        {
            Position=Site.InverseTransformPosition(Strip)/100.;
            Position.Z=0.;
            Taxi.BuildReturn(Position,BoardPoint);
        }
        else Taxi.Build(BoardPoint,Goal,Axis);
        UE_LOG(LogTemp,Display,TEXT("JanekDeparture design=%hs size=%s site=%s goal=%s axis=%s clearance=%.2f height=%.2f"),
            Craft.DesignName(),*HullSize.ToString(),*Site.ToString(),*Goal.ToString(),*Axis.ToString(),Clearance,RideHeight);
        ChangePhase(bReturning ? EGroundPhase::Rollout : EGroundPhase::Shelter);
    }
    const double Dt=FMath::Clamp(Seconds,0.,.25);
    PhaseTime+=Dt;
    auto* Jet=Cast<AFighterActor>(Visual);
    auto* Shuttle=Cast<AZodiacShipActor>(Visual);
    const bool Use=bCommand || (PC && PC->WasInputKeyJustPressed(EKeys::E)) || (Probe && PhaseTime>1.5);
#if WITH_DEV_AUTOMATION_TESTS && (WITH_EDITOR || UE_BUILD_DEVELOPMENT)
    const double BeforeX=Position.X;
#endif
    switch (Phase)
    {
    case EGroundPhase::Shelter:
        if (Use && PhaseTime>.1 && CoupleTractor(*Visual)) ChangePhase(EGroundPhase::Couple);
        break;
    case EGroundPhase::Couple:
        if (!Tractor.IsValid()) ChangePhase(EGroundPhase::Shelter);
        else if (Tractor->IsCoupled() && DoorClear()) ChangePhase(EGroundPhase::Tow);
        break;
    case EGroundPhase::Tow:
    {
        const double T=FMath::Min(1.,PhaseTime*(Probe?5.:1.)/TowSeconds);
        Position=FMath::Lerp(Stand,BoardPoint,T*T*(3.-2.*T));
        if (T>=1. && PhaseTime>.4)
        {
            if (Tractor.IsValid()) Tractor->Release();
            ChangePhase(EGroundPhase::Withdraw);
        }
        break;
    }
    case EGroundPhase::Withdraw:
        if (!Tractor.IsValid())
        {
            if (Shuttle && Shuttle->HasRearBoarding()) Shuttle->RequestRearRamp(true);
            else if (Jet) { Jet->SetBoardingCanopy(1.f); Jet->DeployBoardingLadder(true); }
            ChangePhase(EGroundPhase::Board);
        }
        break;
    case EGroundPhase::Board:
        if (Use)
        {
            if (Shuttle && Shuttle->HasRearBoarding()) Shuttle->RequestRearRamp(false);
            if (Jet) Jet->DeployBoardingLadder(false);
            ChangePhase(EGroundPhase::Boarding);
        }
        break;
    case EGroundPhase::Boarding:
        if (Jet && !Shuttle) Jet->SetBoardingCanopy(float(FMath::Max(0.,1.-PhaseTime/2.)));
        if (PhaseTime>=2.) ChangePhase(EGroundPhase::Taxi);
        break;
    case EGroundPhase::Taxi:
    {
        if (Taxi.Advance(Dt*(Probe?12.:1.),Position,Heading)) ChangePhase(EGroundPhase::Hold);
        break;
    }
    case EGroundPhase::Hold:
        if (Probe && PhaseTime>1.) Sim::GetSim()->RequestPlayerCarrierLaunch();
        break;
    case EGroundPhase::Rollout:
        if (Taxi.Advance(Dt*(Probe?12.:1.),Position,Heading))
        {
            if (Craft.GetMainDrive()) Craft.GetMainDrive()->SetPowerOff();
            ChangePhase(EGroundPhase::Pickup);
        }
        break;
    case EGroundPhase::Pickup:
        Heading=FMath::VInterpNormalRotationTo(Heading,FVector::ForwardVector,Dt,35.f);
        if (PhaseTime>3. && !Tractor.IsValid() && CoupleTractor(*Visual)) ChangePhase(EGroundPhase::Hitch);
        break;
    case EGroundPhase::Hitch:
        if (!Tractor.IsValid()) ChangePhase(EGroundPhase::Pickup);
        else if (Tractor->IsCoupled() && DoorClear()) ChangePhase(EGroundPhase::Pushback);
        break;
    case EGroundPhase::Pushback:
    {
        if (!Tractor.IsValid()) { ChangePhase(EGroundPhase::Pickup); break; }
        const double T=FMath::Min(1.,PhaseTime*(Probe?5.:1.)/TowSeconds);
        Position=FMath::Lerp(BoardPoint,Stand,T*T*(3.-2.*T));
        if (T>=1.)
        {
            Tractor->Release();
            ChangePhase(EGroundPhase::Parked);
        }
        break;
    }
    case EGroundPhase::Parked:
        // FlightDeck checks the stand and hitch before it can stow this aircraft.
        break;
    default: return false;
    }
#if WITH_DEV_AUTOMATION_TESTS && (WITH_EDITOR || UE_BUILD_DEVELOPMENT)
    if (Probe && (Phase==EGroundPhase::Tow || Phase==EGroundPhase::Pushback))
    {
        const auto Opening=JanekOperations::FHangarOpening::ForLane(Stand.Y);
        const double Direction=Phase==EGroundPhase::Tow ? 1. : -1.;
        for (int32 Mark=-1;Mark<=1;++Mark)
        {
            const double X=Opening.X+Direction*Mark*.4*HullSize.X;
            if ((BeforeX-X)*Direction>=0. || (Position.X-X)*Direction<0.) continue;
            const FString Label=FString::Printf(TEXT("Door_%s_%d"),Direction>0.?TEXT("Out"):TEXT("In"),Mark+2);
            UE_LOG(LogTemp,Display,TEXT("Janek %s clear=%d x=%.2f"),*Label,int32(DoorClear()),Position.X);
            if (!FScreenshotRequest::IsScreenshotRequested())
                FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(
                    FPaths::ProjectLogDir()/(Label+TEXT(".png"))),true,false);
        }
    }
#endif
    const FVector F=Site.TransformVectorNoScale(Heading).GetSafeNormal2D();
    const FVector R(-F.Y,F.X,0.);
    const FVector Local=Site.TransformPosition(Position*100.)-F*HullCenter.X-R*HullCenter.Y;
    const FVector Forward=Basis.vpn()*F.X+Basis.vrt()*F.Y;
    const FVector Right=Basis.vpn()*R.X+Basis.vrt()*R.Y;
    Camera Orientation;
    Orientation.Clone(Basis);
    Orientation.SetOrientation(Right,Basis.vup(),Forward);
    Craft.CloneCam(Orientation);
    Craft.MoveTo(Base->GetLocation()+Basis.vpn()*Local.X+Basis.vrt()*Local.Y+Basis.vup()*(Local.Z+RideHeight));
    Craft.SetVelocity(Base->GetVelocity());
    return true;
}
