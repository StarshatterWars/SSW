#if WITH_DEV_AUTOMATION_TESTS && (WITH_EDITOR || UE_BUILD_DEVELOPMENT)
#include "../Actors/JanekStationShipActor.h"
#include "AirfieldATIS.h"
#include "RHIStats.h"
#include "../System/GalaxyTrafficSubsystem.h"
#include "../System/EconomySnapshot.h"
#include "../Sim/SimRegion.h"
#include "../Actors/ShipActor.h"
#include "WorldScapeRoot.h"
#include "Serialization/JsonSerializer.h"
#include "../Display/MenuDlg.h"
#include "../Mission/MissionBriefingDlg.h"
#include "../System/SSWRuntimeSubsystem.h"
#include "../System/StarshatterPlayerSubsystem.h"
#include "WeatherController.h"
#include "Engine/LocalPlayer.h"
#include "../StarshatterWarsCharacter.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
TSharedPtr<SWidget> JanekConditionLayers(ULocalPlayer* Player,int32 Step);
#include "../Util/PerformanceCapture.h"
#include "Camera/CameraActor.h"
#include "Camera/PlayerCameraManager.h"
#include "Camera/CameraComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Containers/Ticker.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "Misc/FileHelper.h"
#include "UnrealClient.h"
#include "RenderTimer.h"
#include "Sim.h"
#include "Ship.h"
#include "FlightDeck.h"
#include "RadioTraffic.h"
#include "RadioMessage.h"
#include "SSWGameInstance.h"
#include "PlayerCharacter.h"
#include "../Mission/FreeFlightAssignment.h"
#include "Stage8MissionWalk.inl"

// Isolated launcher QA. Follow the live station coordinate frame even if the
// terrain origin shifts. Keep captures and travel between stops out of timing.
static FAutoConsoleCommand JanekWalkCommand(TEXT("Janek.ApronWalk"),TEXT("Janek apron survey"),
    FConsoleCommandDelegate::CreateLambda([]
    {
        FString User;
        if (!FParse::Param(FCommandLine::Get(),TEXT("JanekApronProbe")) ||
            !FParse::Value(FCommandLine::Get(),TEXT("UserDir="),User) || !User.EndsWith(TEXT("IsolatedUser"))) return;
        FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
            [Walker=TWeakObjectPtr<AStarshatterWarsCharacter>{}, LastLog=0., LastCircuitFrame=0., Hold=0., Panel=TSharedPtr<SWidget>{}, Condition=0, Menu=0., Start=0., Previous=0., Ramp=0., Transition=FString(TEXT("ms\n")), Leg=0, NextRadio=0., Returning=false, Shot=false, Frame=TWeakObjectPtr<UInstancedStaticMeshComponent>{},
             Camera=TWeakObjectPtr<ACameraActor>{}, Samples=FString(TEXT("stop,ms,game_ms,render_ms,gpu_ms,render_wait_ms,rhi_ms,present_ms,draw_calls,primitives\n"))](float) mutable
        {
            UWorld* W=GWorld;
            if (!W || W->WorldType!=EWorldType::Game || W->GetNetMode()!=NM_Standalone) return true;
            auto* PC=W->GetFirstPlayerController();
            if (!PC || !W->GetGameViewport() || !W->GetGameViewport()->Viewport) return true;
            const double Now=FPlatformTime::Seconds();
            if (Menu>=0.)
            {
                for (TObjectIterator<UMenuDlg> It;It;++It)
                {
                    if (It->GetWorld()!=W || !It->IsInViewport() || !It->IsVisible()) continue;
                    if (!Menu) Menu=Now;
                    if (Now-Menu<3.) break;
                    auto* Players=W->GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();
                    if (!Players) break;
                    auto& Pilot=Players->GetMutablePlayerInfo();
                    Pilot.Campaign=1;
                    Pilot.Empire=int32(EEMPIRE_NAME::Terellian);
                    Pilot.MarkMissionCompleted(1,103);
                    Menu=-1.;
                    UE_LOG(LogTemp,Display,TEXT("JanekWalk entering surface free flight"));
                    It->ProcessEvent(It->FindFunctionChecked(TEXT("OnStart")),nullptr);
                    break;
                }
                return true;
            }
            // Keep the selected airfield, but let a settlement walk own the camera instead of the taxi probe.
            if (JanekOperations::ProbeDesign() && !(FApp::IsUnattended() && FPlatformMisc::GetEnvironmentVariable(TEXT("SSW_TOWN_WALK"))==TEXT("1")))
            {
                auto* S=Sim::GetSim();
                auto* Player=S ? S->GetPlayerShip() : nullptr;
                if (!Previous) Previous=Now;
                // Slow cold loads can consume the entire taxi budget. Give asset
                // loading its own deadline, then bound each observed phase.
                if (Now-Previous>(Leg==0 ? 300. : Start>0. ? 660. : 155.))
                {
                    UE_LOG(LogTemp,Error,TEXT("JanekDeparture timed out"));
                    FPlatformMisc::RequestExit(false);
                    return false;
                }
                if (!Player) return true;
#if WITH_EDITOR
                // Survey only. One route per isolated editor process.
                if (FApp::IsUnattended() && Player->GetCarrier() && Player->GetCarrier()->IsGroundUnit())
                {
                    static const FString Mode=FPlatformMisc::GetEnvironmentVariable(TEXT("SSW_STAGE8_WALK"));
                    if (Mode==TEXT("history") || Mode==TEXT("capture"))
                    {
                        if (!Hold) Hold=Now;
                        if (Now-Hold<10. || FScreenshotRequest::IsScreenshotRequested()) return true;
                        if (!Ramp)
                        {
                            const bool Ok=Mode==TEXT("history") ? FStage8MissionWalk::ShowJournal(W)
                                : FStage8MissionWalk::Airfield(*Player->GetCarrier(),Leg);
                            if (!Ok)
                            {
                                UE_LOG(LogTemp,Error,TEXT("Stage8Walk failed %s step=%d"),*Mode,Leg);
                                FPlatformMisc::RequestExit(false);
                                return false;
                            }
                            Ramp=Now;
                        }
                        if (!Shot && Now-Ramp>1.0)
                        {
                            FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(
                                FPaths::ProjectLogDir()/FString::Printf(TEXT("Stage8_%s_%02d.png"),*Mode,Leg)),true,false);
                            Shot=true;
                        }
                        if (Now-Ramp>3.5)
                        {
                            ++Leg;
                            Ramp=0.;
                            Shot=false;
                            if (Leg==(Mode==TEXT("history") ? 1 : 10))
                            {
                                UE_LOG(LogTemp,Display,TEXT("Stage8Walk complete %s"),*Mode);
                                FPlatformMisc::RequestExit(false);
                                return false;
                            }
                        }
                        return true;
                    }
                }
#endif
                // Wall time between ticks from first shelter prompt through parking.
                // Retain stalls and screenshot frames. Flush only after the circuit.
                if (Leg>0)
                {
                    if (LastCircuitFrame>0.)
                    {
                        const auto Timing=SSWPerformanceCapture::ReadFrameTimings();
                        const int32 Segment=Leg==5 && Start>0. ? (Returning ? 11 : 10) : Leg;
                        Samples+=FString::Printf(TEXT("%d,%.6f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%d,%d\n"),
                            Segment,(Now-LastCircuitFrame)*1000.,Timing.GameMs,Timing.RenderMs,Timing.GpuMs,
                            FPlatformTime::ToMilliseconds(GRenderThreadWaitTime),FPlatformTime::ToMilliseconds(GRHIThreadTime),
                            FPlatformTime::ToMilliseconds(GSwapBufferTime),GNumDrawCallsRHI[0],GNumPrimitivesDrawnRHI[0]);
                    }
                    LastCircuitFrame=Now;
                }
                if (Start>0. && Now-LastLog>=5.)
                {
                    LastLog=Now;
                    auto* Arrival=Player->GetInbound();
                    UE_LOG(LogTemp,Display,TEXT("SurfaceCircuit track elapsed=%.1f phase=%d approach=%d cleared=%d pos=%s speed=%.1f"),
                        Now-Start,int32(Player->GetFlightPhase()),Arrival ? Arrival->Approach() : -1,
                        Arrival && Arrival->Cleared(),*Player->GetLocation().ToString(),Player->GetVelocity().Size());
                }
                if (auto* Base=Player->GetCarrier() ? Cast<AJanekStationShipActor>(Player->GetCarrier()->GetNativePresentation()) : nullptr)
                {
                    if (Leg==0)
                    {
                        if (auto* Character=PlayerCharacter::GetCurrentPlayer())
                        {
                            auto& State=W->GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>()->GetMutablePlayerInfo();
                            for (int Lesson=101;Lesson<=104;++Lesson) State.MarkMissionCompleted(1,Lesson);
                            Character->CompleteFlightTraining();
                            auto& Journal=CastChecked<USSWGameInstance>(W->GetGameInstance())->GetTrainingAgent();
                            const auto Key=AgentAI::PilotKey(*Character);
                            Journal.QueueFreeFlight(Key,FName(TEXT("Janek")));
                            Journal.Start(Key,FreeFlightAssignment::Id);
                            UE_LOG(LogTemp,Display,TEXT("JanekDeparture pilot clearance=%d"),S->CanRequestPlayerCarrierLaunch());
                        }
                    }
                    static TWeakObjectPtr<AJanekStationShipActor> BoundaryChecked;
                    if (BoundaryChecked.Get()!=Base && Now-Start>3.)
                    {
                        const auto Rails=Base->GetComponentsByTag(UBoxComponent::StaticClass(),TEXT("AirfieldPedestrianBoundary"));
                        int32 Blocked=0;
                        for (auto* Component : Rails)
                        {
                            const auto* Rail=CastChecked<UBoxComponent>(Component);
                            const FVector C=Rail->GetComponentLocation(), D=Rail->GetRightVector()*3.;
                            FHitResult Hit;
                            if (W->SweepSingleByChannel(Hit,C-D,C+D,Rail->GetComponentQuat(),ECC_Pawn,
                                FCollisionShape::MakeCapsule(.35f,.9f)) && Hit.GetComponent()==Rail && !Hit.bStartPenetrating)
                                ++Blocked;
                        }
                        UE_LOG(LogTemp,Display,TEXT("PerimeterQA sides=%d pawnBlocked=%d"),Rails.Num(),Blocked);
                        BoundaryChecked=Base;
                    }
                    const FString Prompt=Base->DeparturePrompt(*Player);
                    const int32 Step=Prompt.StartsWith(TEXT("SHELTER")) ? 1 : Prompt.Contains(TEXT("Towing")) ? 2 :
                        Prompt.StartsWith(TEXT("APRON")) ? 3 : Prompt.StartsWith(TEXT("AUTO TAXI")) ? 4 :
                        Prompt.StartsWith(TEXT("HOLD SHORT")) ? 5 : Prompt.StartsWith(TEXT("TAXI IN")) ? 6 :
                        Prompt.StartsWith(TEXT("PICKUP")) ? 7 : Prompt.StartsWith(TEXT("PUSHBACK")) ? 8 :
                        Prompt.StartsWith(TEXT("PARKED")) ? 9 : 0;
                    if (Step>Leg)
                    {
                        Previous=Now;
                        if ((Step==1 || Step==5 || Step==9) && Player->GetRegion() && Player->GetRegion()->GetTerrain())
                        {
                            const auto Report=AirfieldATIS::Observe(*Player->GetRegion()->GetTerrain(),Player->GetCarrier()->GetLocation());
                            UE_LOG(LogTemp,Display,TEXT("[AirfieldATIS] %hs phase=%d %s"),Player->GetCarrier()->GetName(),Step,*FString::Join(Report,TEXT(" | ")));
                        }
                        Leg=Step;
                        Ramp=Now;
                    }
                    if (Step && Ramp>0. && Now-Ramp>(Step==6 ? 3. : .55) && !FScreenshotRequest::IsScreenshotRequested())
                    {
                        FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectLogDir()/
                            FString::Printf(TEXT("Departure_%d.png"),Step)),true,false);
                        Ramp=0.;
                    }
                }
                if (Player->GetFlightPhase()==EOPSMode::TAKEOFF || Player->GetFlightPhase()==EOPSMode::LAUNCH)
                {
                    if (!Start) { Start=Now; Previous=Now; }
                }
                if (Start>0. && Now-Start>5.)
                {
                    if (!Returning && Player->CanAutoLand())
                    {
                        Returning=Player->SetAutoLand(true);
                        UE_LOG(LogTemp,Display,TEXT("SurfaceCircuit autoland accepted=%d"),Returning);
                    }
                    else if (!Returning && Now>=NextRadio && Player->GetFlightPhase()==EOPSMode::ACTIVE)
                    {
                        NextRadio=Now+10.;
                        auto* Arrival=Player->GetInbound();
                        auto* Home=Player->GetController();
                        if (!Home) Home=Player->GetCarrier();
                        if (Home && Home->IsGroundUnit())
                        {
                            const auto Call=Arrival ? RadioMessageAction::REQUEST_LANDING_CLEARANCE : RadioMessageAction::CALL_INBOUND;
                            UE_LOG(LogTemp,Display,TEXT("SurfaceCircuit station=%hs inbound=%d cleared=%d"),Home->GetName(),Arrival!=nullptr,Arrival && Arrival->Cleared());
                            RadioTraffic::Transmit(new RadioMessage(Home,Player,Call));
                        }
                        else UE_LOG(LogTemp,Warning,TEXT("SurfaceCircuit no ground controller"));
                    }
                    if (Returning && Leg>=6) Start=-1.;
                }
                // Free Flight can restage in the same simulation tick as NotifyPlayerDocked.
                if (Start<0. && (Player->GetFlightPhase()==EOPSMode::DOCKED || Player->GetFlightPhase()==EOPSMode::ALERT))
                {
                    if (!FFileHelper::SaveStringToFile(Samples,*(FPaths::ProjectLogDir()/TEXT("Circuit.csv")),
                        FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
                    {
                        UE_LOG(LogTemp,Error,TEXT("JanekDeparture timing export failed"));
                    }
                    if (Leg!=9) { UE_LOG(LogTemp,Error,TEXT("JanekDeparture premature recovery step=%d"),Leg); }
                    else { UE_LOG(LogTemp,Display,TEXT("JanekDeparture verified parked design=%hs"),Player->DesignName()); }
                    FPlatformMisc::RequestExit(false);
                    return false;
                }
                return true;
            }
            if (!Frame.IsValid())
            {
                for (TActorIterator<AJanekStationShipActor> It(W);It;++It)
                {
                    auto Parts=It->GetComponentsByTag(UInstancedStaticMeshComponent::StaticClass(),TEXT("JanekAirbaseBuildings"));
                    if (Parts.IsEmpty()) continue;
                    Frame=Cast<UInstancedStaticMeshComponent>(Parts[0]);
                    UE_LOG(LogTemp,Display,TEXT("JanekWalk groups=%d viewport=%s"),Parts.Num(),*W->GetGameViewport()->Viewport->GetSizeXY().ToString());
                    break;
                }
                if (!Frame.IsValid()) return true;
            }
            if (!Camera.IsValid())
            {
                // The survey overrides the camera cache. Wait for normal flight
                // camera stabilisation and the loading fade before doing so.
                for (TObjectIterator<UMissionBriefingDlg> It; It; ++It)
                    if (It->GetWorld()==W && It->IsMissionSceneCovered()) return true;
                auto* Runtime=W->GetGameInstance()->GetSubsystem<USSWRuntimeSubsystem>();
                if (!Runtime) return true;
                Runtime->SetPaused(false);
                Camera=W->SpawnActor<ACameraActor>();
                if (!Camera.IsValid()) return true;
                Camera->GetCameraComponent()->SetFieldOfView(78.f);
                // Mission flight updates its own view target during actor tick.
                W->GetGameViewport()->OnBeginDraw().AddWeakLambda(Camera.Get(),[View=Camera]()
                {
                    if (!View.IsValid() || !View->GetWorld()) return;
                    auto* Controller=View->GetWorld()->GetFirstPlayerController();
                    if (!Controller || !Controller->PlayerCameraManager) return;
                    FMinimalViewInfo POV;
                    View->GetCameraComponent()->GetCameraView(0.f,POV);
                    POV.PerspectiveNearClipPlane=.05f;
                    Controller->PlayerCameraManager->SetCameraCachePOV(POV);
                });
            }
            if (FApp::IsUnattended() && FPlatformMisc::GetEnvironmentVariable(TEXT("SSW_TOWN_WALK"))==TEXT("1"))
            {
                // Inspect actual generated outlying lots rather than the named city centre.
                if (!Start) Start=Now;
                for (TActorIterator<AWorldScapeRoot> It(W);It;++It)
                {
                    auto* Globe=*It;
                    if (Globe->IsHidden()) continue;
                    auto Town=Globe->GetComponentsByTag(UInstancedStaticMeshComponent::StaticClass(),TEXT("SatelliteTown"));
                    if (!Town.Num()) continue;
                    auto* Group=CastChecked<UInstancedStaticMeshComponent>(Town[0]);
                    FTransform Pose;
                    if (!Group->GetInstanceTransform(0,Pose,true)) continue;
                    const auto Origin=Group->GetStaticMesh()->GetBounds().Origin;
                    const FVector Centre=Pose.TransformPosition(FVector(Origin.X,Origin.Y,0.));
                    const FVector Up=Pose.GetUnitAxis(EAxis::Z),Along=Pose.GetUnitAxis(EAxis::X),Side=Pose.GetUnitAxis(EAxis::Y);
                    if (!Hold)
                    {
                        Hold=Now;
                        // Sweep a full-size pedestrian along a road and into a frontage on each tile.
                        // A convex hull around a whole district would fail the open-road test.
                        for (auto* Item : Town)
                        {
                            auto* Tile=CastChecked<UInstancedStaticMeshComponent>(Item);
                            for (int32 Instance=0;Instance<Tile->GetInstanceCount();++Instance)
                            {
                                FTransform Tiled;
                                if (!Tile->GetInstanceTransform(Instance,Tiled,true))
                                {
                                    UE_LOG(LogTemp,Error,TEXT("TownCollision missing instance %d"),Instance);
                                    continue;
                                }
                                const FVector O=Tile->GetStaticMesh()->GetBounds().Origin;
                                const auto Point=[&](double X,double Y,double Z)
                                {
                                    return Tiled.TransformPosition(FVector(O.X+X,O.Y+Y,Z));
                                };
                                FHitResult Hit;
                                FCollisionQueryParams Params;
                                const auto Shape=FCollisionShape::MakeCapsule(.35f,.9f);
                                const bool Floor=W->LineTraceSingleByChannel(Hit,Point(0,30,4),Point(0,30,-1),ECC_Pawn,Params)
                                    && Hit.GetComponent()==Tile;
                                const bool Road=!W->SweepSingleByChannel(Hit,Point(0,-70,2.2),Point(0,70,2.2),
                                    Tiled.GetRotation(),ECC_Pawn,Shape,Params);
                                bool Wall=false;
                                for(const double Y : {130.5,142.5,154.5})
                                {
                                    if (W->SweepSingleByChannel(Hit,Point(0,Y,3.),Point(54,Y,3.),
                                        Tiled.GetRotation(),ECC_Pawn,Shape,Params) && Hit.GetComponent()==Tile &&
                                        !Hit.bStartPenetrating && Hit.Time>0 && Hit.Time<1)
                                    {
                                        Wall=true;
                                        break;
                                    }
                                }
                                UE_LOG(LogTemp,Display,TEXT("TownCollision %s floor=%d road=%d wall=%d instance=%d"),
                                    *Tile->GetStaticMesh()->GetName(),Floor,Road,Wall,Instance);
                                if (!Floor || !Road || !Wall)
                                    UE_LOG(LogTemp,Error,TEXT("TownCollision failed on %s"),*Tile->GetStaticMesh()->GetName());
                            }
                        }
                        UE_LOG(LogTemp,Display,TEXT("TownWalk %s %s centre=%s baseDistance=%.1f groups=%d"),
                            *Globe->GetName(),*Group->GetStaticMesh()->GetName(),*Centre.ToString(),
                            FVector::Distance(Centre,Frame->GetComponentLocation()),Town.Num());
                    }
                    const double T=FMath::Clamp((Now-Hold-9.)/16.,0.,1.);
                    const FVector Eye=Leg==0 ? Centre-Along*320.+Up*185. : Centre+Side*198.+Along*(T*26.-13.)+Up*1.7;
                    Globe->Tags.AddUnique(TEXT("IsolatedTownSurvey"));
                    Globe->OverridedPlayerPosition=Eye;
                    const FVector Look=Leg==0 ? Centre-Eye : Along-Side*.45;
                    Camera->SetActorLocationAndRotation(Eye,FRotationMatrix::MakeFromXZ(Look,Up).Rotator());
                    if (FScreenshotRequest::IsScreenshotRequested()) return true;
                    if (Leg>=4) { UE_LOG(LogTemp,Display,TEXT("TownWalk complete")); PC->ConsoleCommand(TEXT("quit")); return false; }
                    if (Now-Hold>7.+Leg*6.)
                    {
                        FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectLogDir()/
                            FString::Printf(TEXT("Town%d.png"),Leg)),false,false);
                        ++Leg;
                    }
                    return true;
                }
                if (Now-Start<15.) return true;
                for (TActorIterator<AWorldScapeRoot> It(W);It;++It)
                    UE_LOG(LogTemp,Display,TEXT("TownWalk %s hidden=%d settlements=%d climate=%d"),*It->GetName(),It->IsHidden(),
                        It->GetComponentsByTag(UInstancedStaticMeshComponent::StaticClass(),TEXT("SurfaceSettlements")).Num(),It->SurfaceClimateTable.IsValid());
                UE_LOG(LogTemp,Error,TEXT("TownWalk no generated town"));
                PC->ConsoleCommand(TEXT("quit")); return false;
            }
            // Replay independent local service captures in isolated, unattended launcher clients.
            if (FApp::IsUnattended() && FPlatformMisc::GetEnvironmentVariable(TEXT("SSW_FREIGHT_REPLAY"))==TEXT("1"))
            {
                auto* S=Sim::GetSim();
                auto* Players=W->GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();
                auto* Traffic=W->GetGameInstance()->GetSubsystem<UGalaxyTrafficSubsystem>();
                auto Fail=[PC,Leg](const FString& Why)
                {
                    UE_LOG(LogTemp,Error,TEXT("FreightReplay step=%d %s"),Leg,*Why);
                    PC->ConsoleCommand(TEXT("quit")); return false;
                };
                if (!S || !Players || !Traffic || !Players->HasLoaded()) return Fail(TEXT("Missing traffic context"));
                if (Shot)
                {
                    if (FScreenshotRequest::IsScreenshotRequested()) return true;
                    Hold=0.; Shot=false;
                    if (++Leg==4)
                    {
                        UE_LOG(LogTemp,Display,TEXT("FreightReplay complete"));
                        PC->ConsoleCommand(TEXT("quit")); return false;
                    }
                }
                if (!Hold)
                {
                    FString Json,Reason;
                    TSharedPtr<FJsonObject> Wire;
                    FEconomyState State;
                    FGalaxyTrafficState Trips;
                    TMap<FGuid,FString> Ids;
                    const FString File=FPaths::ProjectLogDir()/FString::Printf(TEXT("Freight%d.json"),Leg);
                    if (!FFileHelper::LoadFileToString(Json,*File) ||
                        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json),Wire) ||
                        !SSWEconomySnapshot::Decode(Wire,State,Trips,Ids,Reason) || Trips.Journeys.Num()!=1)
                        return Fail(TEXT("Invalid local projection ")+Reason);
                    const auto& Trip=Trips.Journeys[0];
                    if (Trip.ServerRoute.Num()!=2 || !Trip.HullId.IsValid()) return Fail(TEXT("Missing route or hull"));
                    FString Sector=Trip.ServerRoute[Leg%2].ToString();
                    Sector.RemoveFromEnd(TEXT(" Orbital Warehouse"));
                    FString System,Name;
                    if (!Sector.Split(TEXT("/"),&System,&Name)) return Fail(Sector);
                    auto* Region=S->FindRegion(Name);
                    if (!Region) return Fail(TEXT("Absent region ")+Sector);
                    S->ActivateRegion(Region);
                    if (S->GetActiveRegion()!=Region) return Fail(TEXT("Failed to activate ")+Sector);
                    UE_LOG(LogTemp,Display,TEXT("FreightReplay input %d %s %s %s"),Leg,*Sector,*Trip.HullId.ToString(),*Trip.ShipName);
                    Players->GetEconomy()=MoveTemp(State);
                    auto Repeat=Trips;
                    Traffic->ApplyExternalTraffic(MoveTemp(Trips));
                    Traffic->ApplyExternalTraffic(MoveTemp(Repeat));
                    Hold=Now;
                }
                const auto& Jobs=Players->GetPlayerInfo().Traffic.Journeys;
                const auto* Trip=Jobs.FindByPredicate([](const FGalaxyTrafficJourney& J){return !J.bPatrol && J.IsCargo();});
                if (!Trip) return Fail(TEXT("Lost journey"));
                Ship* Craft=S->FindShipByHullId(Trip->HullId);
                auto* Model=Craft ? Craft->GetNativePresentation() : nullptr;
                if (!IsValid(Model) || Model->IsHidden() || Craft->GetRegion()!=S->GetActiveRegion())
                    return Now-Hold<12. ? true : Fail(TEXT("No visible freighter in ")+Trip->CurrentSector.ToString());
                const auto* Hull=Model->HullMesh;
                if (!IsValid(Hull) || !Hull->GetStaticMesh() || !Hull->IsVisible())
                    return Now-Hold<12. ? true : Fail(TEXT("No rendered hull"));
                const FBoxSphereBounds Bounds=Hull->CalcBounds(Hull->GetComponentTransform());
                const FVector Target=Bounds.Origin;
                const FVector Offset=FVector(1.,-1.,.45).GetSafeNormal()*FMath::Max(5.,double(Bounds.SphereRadius)*2.3);
                Camera->SetActorLocationAndRotation(Target+Offset,(-Offset).Rotation());
                if (Now-Hold<4.) return true;
                UE_LOG(LogTemp,Display,TEXT("FreightReplay camera center=%s radius=%.2f"),*Target.ToString(),Bounds.SphereRadius);
                if (!Leg)
                    for (TObjectIterator<UStaticMeshComponent> It;It;++It)
                        if (It->GetWorld()==W && It->IsRegistered() && It->GetStaticMesh() && It->bAffectDistanceFieldLighting &&
                            (It->Bounds.Origin-It->GetComponentLocation()).GetAbsMax()>2000000.)
                            UE_LOG(LogTemp,Display,TEXT("FreightReplay distant bounds %s %s"),*It->GetPathName(),*It->GetStaticMesh()->GetName());
                int32 Matches=0;
                for (ListIter<SimRegion> R=S->GetRegions();++R;)
                    for (ListIter<Ship> V=R->GetShips();++V;)
                        if (V->GetHullId()==Trip->HullId || Trip->ShipName==UTF8_TO_TCHAR(V->GetName())) ++Matches;
                UE_LOG(LogTemp,Display,TEXT("FreightReplay observed step=%d matches=%d %s %s %hs %hs"),
                    Leg,Matches,*Trip->CurrentSector.ToString(),*Craft->GetHullId().ToString(),Craft->GetName(),Craft->DesignName());
                if (Matches!=1 || Trip->ShipName!=UTF8_TO_TCHAR(Craft->GetName())) return Fail(TEXT("Identity mismatch"));
                Shot=true;
                FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectLogDir()/
                    FString::Printf(TEXT("Freight%d.png"),Leg)),false,false);
                return true;
            }
            static const bool RainWalk=FPlatformMisc::GetEnvironmentVariable(TEXT("SSW_JANEK_RAIN_WALK"))==TEXT("1");
            if (RainWalk)
            {
                auto* Weather=W->GetSubsystem<UWeatherController>();
                auto* Runtime=W->GetGameInstance()->GetSubsystem<USSWRuntimeSubsystem>();
                if (!Weather || !Runtime) return true;
                const FTransform Basis=Frame->GetComponentTransform();
                const double Units=Basis.GetScale3D().GetAbsMax()*100.;
                const FVector Forward=-Basis.GetUnitAxis(EAxis::X);
                if (!Start)
                {
                    PC->ConsoleCommand(TEXT("t.MaxFPS 24"));
                    Start=Now;
                    auto* Class=LoadClass<AStarshatterWarsCharacter>(nullptr,TEXT("/Game/ThirdPerson/Blueprints/BP_ThirdPersonCharacter.BP_ThirdPersonCharacter_C"));
                    if (!Class) { PC->ConsoleCommand(TEXT("quit")); return false; }
                    FActorSpawnParameters Params;
                    Params.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
                    const FTransform Pose(Forward.Rotation(),Basis.TransformPosition(FVector(-16500,-21200,320)),FVector(Units/100.));
                    Walker=W->SpawnActor<AStarshatterWarsCharacter>(Class,Pose,Params);
                    if (!Walker.IsValid()) { PC->ConsoleCommand(TEXT("quit")); return false; }
                    PC->Possess(Walker.Get());
                    PC->SetControlRotation(Forward.Rotation());
                    auto* Motion=Walker->GetCharacterMovement();
                    Motion->MaxStepHeight=.35*Units;
                    Motion->GravityScale=Units/100.;
                    Motion->SetMovementMode(MOVE_Walking);
                    UE_LOG(LogTemp,Display,TEXT("RainWalk spawned %s units %.3f"),*Walker->GetName(),Units);
                }
                if (!Walker.IsValid() || PC->GetPawn()!=Walker.Get() || Now-Start>55.)
                {
                    UE_LOG(LogTemp,Warning,TEXT("RainWalk failed at step %d"),Leg);
                    PC->ConsoleCommand(TEXT("quit")); return false;
                }
                auto* Pilot=Walker.Get();
                auto* Motion=Pilot->GetCharacterMovement();
                const FVector Pos=Pilot->GetActorLocation();
                const FVector Feet=Basis.InverseTransformPosition(Pos)/100.;
                const FVector Eye=Pos-Forward*2.8*Units+FVector::UpVector*.82*Units;
                Camera->SetActorLocationAndRotation(Eye,(Forward-FVector::UpVector*.12).Rotation());
                Weather->ProbeEye=Eye;
                const auto Zone=Weather->At(Pos);
                const auto* Climate=Runtime->GetActiveGroundClimate();
                const float Wet=Climate ? Climate->RainExposure() : -1.f;
                const bool Walking=Motion->IsMovingOnGround();
                if (Now-LastLog>.5)
                {
                    LastLog=Now;
                    UE_LOG(LogTemp,Display,TEXT("RainWalk step=%d local=%s ground=%d base=%s area=%s cover=%d eye=%d rain=%.2f"),
                        Leg,*Feet.ToString(),Walking,*GetNameSafe(Pilot->GetMovementBaseObject()),*Zone.Area.ToString(),Zone.bSheltered,Weather->At(Eye).bSheltered,Wet);
                }
                if (Shot)
                {
                    if (FScreenshotRequest::IsScreenshotRequested()) return true;
                    Shot=false; Hold=0.;
                    if (++Leg==3)
                    {
                        UE_LOG(LogTemp,Display,TEXT("RainWalk complete"));
                        PC->ConsoleCommand(TEXT("quit")); return false;
                    }
                }
                // Exercise the same door and collision as a large aircraft. Start
                // outside and hold for the motor before entering the shelter.
                auto* Station=Cast<AJanekStationShipActor>(Frame->GetOwner());
                if (!Station)
                {
                    UE_LOG(LogTemp,Error,TEXT("RainWalk missing airfield owner"));
                    PC->ConsoleCommand(TEXT("quit"));
                    return false;
                }
                if (Leg==1 && !Station->RequestLargeBayForWalk(true)) return true;
                if (Leg==2 && Feet.X>=-166. && !Station->RequestLargeBayForWalk(false)) return true;
                const bool Inside=Leg==1;
                const bool AtMark=Leg==0 || (Inside ? Feet.X<=-179. : Feet.X>=-166.);
                if (!AtMark)
                {
                    Motion->MinAnalogWalkSpeed=0.f;
                    const float Input=FMath::Min(1.f,float(1.6*Units)/FMath::Max(Motion->GetMaxSpeed(),.1f));
                    Pilot->AddMovementInput(Inside ? Forward : -Forward,Input,true);
                    Hold=0.;
                }
                else if (Walking && Zone.bSheltered==Inside && Weather->At(Eye).bSheltered==Inside &&
                         (Inside ? Wet==0.f : Wet>0.f))
                {
                    if (!Hold) Hold=Now;
                    if (Now-Hold>3.)
                    {
                        Shot=true;
                        FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectLogDir()/
                            FString::Printf(TEXT("RainWalk_%d.png"),Leg)),true,false);
                    }
                }
                else Hold=0.;
                return true;
            }
            struct FStop {const TCHAR* Name; FVector From,To,Look;};
            static const FStop Stops[]={
                {TEXT("Tower"),{-4,34,1.72},{6,34,1.72},{3,66,11}},
                {TEXT("Generators"),{28,10,1.72},{39,10,1.72},{40,6,1.45}},
                {TEXT("Control"),{51,10,1.72},{62,10,1.72},{65,10,1.35}},
                {TEXT("Exit"),{62,10,1.72},{51,10,1.72},{36,10,1.6}},
                {TEXT("Freight"),{38,-83,1.72},{38,-71,1.72},{44,-72,1.2}},
                {TEXT("Apron"),{18,29,1.72},{28,29,1.72},{40,10,2}},
                {TEXT("HeavyHangar"),{-4,-73,1.72},{-16,-73,1.72},{-31,-75,3}},
                {TEXT("LightHangar"),{-4,-22,1.72},{-16,-22,1.72},{-28,-22,3}},
                {TEXT("LargeShelter"),{-166,-212,1.72},{-182,-212,1.72},{-250,-212,9}},
                {TEXT("ReadyRoom"),{-194,-168,1.72},{-194,-159,1.72},{-197,-153,1.35}},
                {TEXT("RepairBay"),{-224,-170,1.72},{-224,-155,1.72},{-224,-125,2.5}},
                {TEXT("GroundCrew"),{-177,-176,1.72},{-171,-170,1.72},{-167,-166,1.25}}
            };
            // Keep the full walking distance at a single stop, including shelter transitions.
            static const int32 SingleStop=[]()
            {
                int32 Index=-1;
                FParse::Value(FCommandLine::Get(),TEXT("JanekStop="),Index);
                return Index>=0 && Index<int32(UE_ARRAY_COUNT(Stops)) ? Index : -1;
            }();
            if (!Start)
            {
                if (SingleStop>=0) Leg=SingleStop;
                Start=Now;
            }
            const auto& Stop=Stops[Leg];
            const double T=Now-Start-(Leg==0 || SingleStop>=0 ? 6. : 2.);
            // Bring the limiter up during the stationary pre-roll. Keep the
            // transition for diagnosis without changing the timed walk.
            if (SingleStop>=0 && T>=-.75 && !Previous)
            {
                if (!Ramp) PC->ConsoleCommand(TEXT("t.MaxFPS 72"));
                else Transition+=FString::Printf(TEXT("%.5f\n"),(Now-Ramp)*1000.);
                Ramp=Now;
            }
            if (SingleStop>=0 && T>=0. && !Previous)
            {
                Previous=Now;
                return true;
            }
            static const bool Conditions=FPlatformMisc::GetEnvironmentVariable(TEXT("SSW_JANEK_CONDITIONS"))==TEXT("1");
            constexpr double WalkSeconds=7.;
            const FVector Eye=Conditions ? Stop.To : FMath::Lerp(Stop.From,Stop.To,FMath::Clamp(T/WalkSeconds,0.,1.));
            const auto& Basis=Frame->GetComponentTransform();
            Camera->SetActorLocationAndRotation(Basis.TransformPosition(Eye*100.),FRotationMatrix::MakeFromXZ(
                Basis.TransformVectorNoScale(Stop.Look-Eye),Basis.GetUnitAxis(EAxis::Z)).Rotator());
            if (auto* WeatherSystem=W->GetSubsystem<UWeatherController>())
                WeatherSystem->ProbeEye=Camera->GetActorLocation();

            if (Conditions)
            {
                auto* Local=PC->GetLocalPlayer();
                if (!Local || !Local->ViewportClient || T<0.) return true;
                static const TCHAR* Names[]={TEXT("Clear"),TEXT("Rain"),TEXT("Sheltered"),TEXT("Cold"),TEXT("Heat"),TEXT("Illness")};
                if (!Panel)
                {
                    Panel=JanekConditionLayers(Local,Condition);
                    if (!Panel) { PC->ConsoleCommand(TEXT("quit")); return false; }
                    Previous=Now;
                }
                if (!Shot && Now-Previous>=2.)
                {
                    Shot=true;
                    FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectLogDir()/
                        FString::Printf(TEXT("Janek_%s.png"),Names[Condition])),true,false);
                }
                else if (Shot && !FScreenshotRequest::IsScreenshotRequested())
                {
                    Local->ViewportClient->RemoveViewportWidgetForPlayer(Local,Panel.ToSharedRef());
                    Panel.Reset();
                    Shot=false;
                    if (++Condition==UE_ARRAY_COUNT(Names))
                    {
                        UE_LOG(LogTemp,Display,TEXT("Janek conditions complete"));
                        PC->ConsoleCommand(TEXT("quit"));
                        return false;
                    }
                }
                return true;
            }
            if (T>=0. && !Shot)
            {
                if (Previous)
                {
                    const auto Timings=SSWPerformanceCapture::ReadFrameTimings();
                    Samples+=FString::Printf(TEXT("%s,%.5f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%d,%d\n"),Stop.Name,(Now-Previous)*1000.,
                        Timings.GameMs,Timings.RenderMs,Timings.GpuMs,
                        FPlatformTime::ToMilliseconds(GRenderThreadWaitTime),FPlatformTime::ToMilliseconds(GRHIThreadTime),
                        FPlatformTime::ToMilliseconds(GSwapBufferTime),GNumDrawCallsRHI[0],GNumPrimitivesDrawnRHI[0]);
                }
                Previous=Now;
                if (T>=WalkSeconds)
                {
                    Shot=true;
                    if (SingleStop>=0)
                        FFileHelper::SaveStringToFile(Transition,*(FPaths::ProjectLogDir()/TEXT("JanekRamp.csv")),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
                    if (SingleStop>=0) PC->ConsoleCommand(TEXT("t.MaxFPS 15"));
                    FFileHelper::SaveStringToFile(Samples,*(FPaths::ProjectLogDir()/TEXT("JanekWalk.csv")),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
                    UE_LOG(LogTemp,Display,TEXT("JanekWalk measured %s at %s"),Stop.Name,*Camera->GetActorLocation().ToString());
                    FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectLogDir()/
                        FString::Printf(TEXT("Janek_%s.png"),Stop.Name)),false,false);
                }
            }
            if (T>=WalkSeconds+1. && Shot && !FScreenshotRequest::IsScreenshotRequested())
            {
                Shot=false;
                Previous=Start=0.;
                if (SingleStop>=0 || ++Leg==UE_ARRAY_COUNT(Stops))
                {
                    if (FFileHelper::SaveStringToFile(Samples,*(FPaths::ProjectLogDir()/TEXT("JanekWalk.csv")),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
                        UE_LOG(LogTemp,Display,TEXT("JanekWalk complete"));
                    PC->ConsoleCommand(TEXT("quit"));
                    return false;
                }
            }
            return true;
        }));
    }));
#endif
