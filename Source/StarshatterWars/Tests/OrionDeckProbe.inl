#if WITH_DEV_AUTOMATION_TESTS && (WITH_EDITOR || UE_BUILD_DEVELOPMENT)
#include "CoreMinimal.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Components/LocalLightComponent.h"
#include "Materials/MaterialInterface.h"
#include "../Actors/OrionOfficerQuarters.h"
#include "GameFramework/PlayerController.h"
#include "Engine/World.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "../StarshatterWarsCharacter.h"
#include "../Util/PerformanceCapture.h"
#include "../Hyper/OrionMoverComponent.h"
#include "../Actors/OrionMovingWalkway.h"
#include "../Actors/OrionWatch.h"
#include "../Player/PlayerCharacter.h"
#include "../System/StarshatterPlayerSubsystem.h"
#include "../Actors/OrionLaunchBayComponent.h"
#include "../Display/MenuDlg.h"
#include "PersonnelSlidingDoor.h"
#include "Components/CapsuleComponent.h"
#include "DefaultMovementSet/InstantMovementEffects/BasicInstantMovementEffects.h"
#include "EngineUtils.h"
#include "Engine/GameViewportClient.h"
#include "InputKeyEventArgs.h"
#include "UnrealClient.h"
#include "Containers/Ticker.h"
#include "OrionQualificationProbe.inl"
#include "OrionCommandReview.inl"
#include "../Actors/OrionDeckGuide.h"

// The profiling launcher supplies an isolated user directory and this flag.
// Keep this route out of shipping clients, PIE, network sessions and normal saves.
static FAutoConsoleCommand OrionDeckProbe(TEXT("Orion.DeckProbe"), TEXT("Orion isolated walkthrough"),
    FConsoleCommandDelegate::CreateLambda([] {
        FString User;
        if (!FParse::Param(FCommandLine::Get(), TEXT("OrionDeckProbe")) ||
            !FParse::Value(FCommandLine::Get(), TEXT("UserDir="), User) || !User.EndsWith(TEXT("IsolatedUser"))) return;
        if (FParse::Param(FCommandLine::Get(),TEXT("OrionQualification"))) { RunOrionQualification(); return; }
        int32 Deck = 0;
        if (FParse::Value(FCommandLine::Get(), TEXT("OrionWalkDeck="), Deck) && (Deck < 1 || Deck > 14)) return;
        const bool SurveyRooms=FParse::Param(FCommandLine::Get(),TEXT("OrionSurvey"));
        if (SurveyRooms && (Deck<1 || (Deck>5 && (Deck<9 || Deck>11)))) return;
        int32 OnlyLeg = INDEX_NONE;
        FParse::Value(FCommandLine::Get(), TEXT("OrionSingleLeg="), OnlyLeg);
        const bool WindowsOnly = Deck == 2 && FParse::Param(FCommandLine::Get(), TEXT("OrionWindowsOnly"));
        const bool Bays = Deck == 12 || Deck == 14 || (Deck == 13 && FParse::Param(FCommandLine::Get(), TEXT("OrionBaysOnly")));
        FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
            [Deck, SurveyRooms, Bays, WindowsOnly, OnlyLeg, MessCamera=TWeakObjectPtr<ACameraActor>{}, CommandCamera=FOrionCommandReview{}, Menu=0., WaitStart=0., Start=0., Last=-1, Previous=0., Miss=0, Work=FVector::ZeroVector, Samples=TArray<double>()](float) mutable {
            UWorld* W = GWorld;
            if (!W || W->WorldType!=EWorldType::Game || W->GetNetMode()!=NM_Standalone) return true;
            const double Now = FPlatformTime::Seconds();
            auto* PC = W->GetFirstPlayerController();
            auto* P = PC ? Cast<AStarshatterWarsCharacter>(PC->GetPawn()) : nullptr;
            if (!P && !Start)
            {
                for (TObjectIterator<UMenuDlg> It; It; ++It)
                {
                    if (It->GetWorld()!=W || !It->IsInViewport() || !It->IsVisible()) continue;
                    if (!Menu) Menu=Now;
                    if (Now-Menu>3.)
                    {
                        Menu=1.e20;
                        It->ProcessEvent(It->FindFunctionChecked(TEXT("OnStart")),nullptr);
                    }
                    break;
                }
                return true;
            }
            if (!P) return false;
            auto* M = P->FindComponentByClass<UOrionMoverComponent>();
            if (!M) return true;
            static TWeakObjectPtr<UOrionLaunchBayComponent> Bay;
            if (!Bay.IsValid())
            {
                for (TActorIterator<AOrionMovingWalkway> It(W); It; ++It)
                    if (auto* A=Cast<UOrionLaunchBayComponent>(It->GetRootComponent()->GetAttachParent()))
                    { Bay=A; break; }
                if (!Bay.IsValid()) return true;
            }
            // A foreground capture needs time to acquire focus after the loading screen.
            // Bound the wait on laptops. Never discard a slow or unfocused measured frame.
            if (!Start && Deck && !FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen")) &&
                !FApp::HasFocus())
            {
                if (!WaitStart)
                {
                    WaitStart = Now;
                    UE_LOG(LogTemp, Display, TEXT("OrionProbe waiting for foreground focus"));
                }
                if (Now - WaitStart < 30.) return true;
                UE_LOG(LogTemp, Warning, TEXT("OrionProbe timed out before foreground capture"));
                PC->ConsoleCommand(TEXT("quit"));
                return false;
            }
            if (!Start) Start=Now;
            const int Elapsed=int(Now-Start);
            auto B=Bay->GetComponentTransform();
            const auto Pos=B.InverseTransformPosition(P->GetActorLocation());

            auto Key=[&](FKey K,bool Down) {
                PC->InputKey(FInputKeyEventArgs(nullptr,FInputDeviceId::CreateFromInternalId(0),K,
                    Down?IE_Pressed:IE_Released,Down?1.f:0.f,false,FPlatformTime::Cycles64()));
            };
            auto Look=[&](double Yaw) { PC->SetControlRotation(B.TransformRotation(FRotator(-6.,Yaw,0.).Quaternion()).Rotator()); };
            auto Place=[&](double X,double Y,double Z,double Yaw) {
                auto E=MakeShared<FTeleportEffect>();
                E->TargetLocation=B.TransformPosition(FVector(X,Y,Z+P->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()+5.));
                E->bUseActorRotation=false;
                E->TargetRotation=B.TransformRotation(FRotator(0.,Yaw,0.).Quaternion()).Rotator();
                Look(Yaw);
                M->QueueInstantMovementEffect(E);
            };
#include "OrionEngineeringWalk.inl"
            // Isolated launcher survey only. Inspect the actual streamed room,
            // its runtime animation clocks and the meshes owned by each diner.
            if (SurveyRooms && Deck>=9 && Deck<=11)
            {
                if (Elapsed==Last) return true;
                Last=Elapsed;
                if (Elapsed<6) return true;
                const FVector Stop = Deck==9 ? FVector(-52100,-525,1830) :
                    Deck==10 ? FVector(38300,-525,185.825) : FVector(-44500,1330,-234.175);
                if (Elapsed==6 || (Elapsed==7 && FVector::Dist2D(Pos,Stop)>160.))
                    Place(Stop.X,Stop.Y,Stop.Z,Deck==11 ? 180. : -90.);
                if (Elapsed>=24)
                {
                    UE_LOG(LogTemp,Display,TEXT("OrionMess end deck=%d"),Deck);
                    PC->ConsoleCommand(TEXT("quit"));
                    return false;
                }
                if (Elapsed<10) return true;
                AOrionOfficerQuarters* Mess=nullptr;
                double Nearest=2000.;
                for (TActorIterator<AOrionOfficerQuarters> It(W);It;++It)
                {
                    if (It->IsHidden() || It->DutySeats.Num()<4) continue;
                    const double Dist=FVector::Dist(It->GetActorLocation(),P->GetActorLocation());
                    if (Dist<Nearest) { Nearest=Dist; Mess=*It; }
                }
                if (!Mess) { UE_LOG(LogTemp,Display,TEXT("OrionMess waiting %s"),*Pos.ToString()); return true; }
                TArray<AActor*> Staff;
                Mess->GetAttachedActors(Staff);
                int32 Trays=0,Food=0;
                for (auto* Person : Staff)
                {
                    auto* Driver=FindObjectFast<USkeletalMeshComponent>(Person,TEXT("OrionLocomotionDriver"));
                    if (!Driver || Driver->GetAnimationMode()!=EAnimationMode::AnimationSingleNode) continue;
                    auto* Node=Driver->GetSingleNodeInstance();
                    if (Node && Node->GetCurrentAsset())
                        UE_LOG(LogTemp,Display,TEXT("OrionMess t=%d actor=%s clip=%s time=%.3f"),
                            Elapsed,*Person->GetName(),*Node->GetCurrentAsset()->GetName(),Node->GetCurrentTime());
                    for (auto* Item : TInlineComponentArray<UStaticMeshComponent*>(Person))
                    {
                        if (!Item->IsRegistered() || !Item->IsVisible() || !Item->GetStaticMesh()) continue;
                        const FName Model=Item->GetStaticMesh()->GetFName();
                        if (Item->GetAttachSocketName()==TEXT("hand_r")) continue; // Prep fruit is not a plated meal.
                        if (Model==TEXT("SM_FoodTray")) ++Trays;
                        if (Model==TEXT("SM_Meat_Steak_Grilled") || Model==TEXT("SM_Bread") ||
                            Model==TEXT("SM_Apple") || Model==TEXT("SM_Orange")) ++Food;
                    }
                }
                UE_LOG(LogTemp,Display,TEXT("OrionMess deck=%d t=%d trays=%d food=%d room=%s"),
                    Deck,Elapsed,Trays,Food,*Mess->GetName());
                if (!MessCamera.IsValid()) MessCamera=W->SpawnActor<ACameraActor>();
                if (!MessCamera.IsValid()) return true;
                const bool Kitchen=Elapsed<18;
                const double Back=Deck==9 ? 1090. : Deck==10 ? 1040. : 945.;
                const FVector Seat=Mess->DutySeats[0];
                const FVector Aim=Kitchen ? FVector(-134.,Back-145.,118.) : FVector(Seat.X,Seat.Y+86.,90.);
                const FVector From=Kitchen ? FVector(Elapsed<15 ? 87. : -332.,Back-252.,181.) :
                    Aim+FVector(Elapsed<21 ? -152. : 120.,20.,89.);
                const auto& Mount=Mess->GetActorTransform();
                MessCamera->SetActorLocationAndRotation(Mount.TransformPosition(From),
                    Mount.TransformVectorNoScale(Aim-From).Rotation());
                MessCamera->GetCameraComponent()->SetFieldOfView(76.f);
                PC->SetViewTarget(MessCamera.Get());
                if (Elapsed!=10 && Elapsed!=15 && Elapsed!=18 && Elapsed!=21)
                    FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectLogDir()/
                        FString::Printf(TEXT("Mess%d_%02d.png"),Deck,Elapsed)),true,false);
                return true;
            }
            // Leave teleport, room streaming and screenshots outside the walking samples.
            const int Duration = Deck == 2 ? 13 : 5;
            const int SlotLength = Duration + 8;
            const int T = Elapsed + (Elapsed >= 7 ? (WindowsOnly ? 2 : FMath::Max(0,OnlyLeg))*SlotLength : 0);
            const int Leg = (T-7) / SlotLength;
            const int Phase = (T-7) % SlotLength;
            const int ReviewTime = T-7-2*SlotLength;
            const bool Survey = Deck==1 || (Deck>=4 && Deck<=11);
            const int Legs = Deck==11 ? 3 : (Survey || Bays || Deck==2) ? 2 : 6;
            const bool TimedLeg = Leg < Legs && (Deck!=3 || Leg>=4);
            const bool Moving = SurveyRooms ? false : Deck ?
                ((TimedLeg && Phase >= 4 && Phase < Duration + 3) ||
                 (Deck==2 && ReviewTime>=14 && ReviewTime<20)) :
                ((T>=16 && T<30) || (T>=41 && T<55) || (T>=66 && T<80));
#if WITH_EDITOR
            SSWPerformanceCapture::bMeasureDeckSim = Moving;
#endif
            if (Moving)
            {
#if WITH_EDITOR
                if (!Previous) SSWPerformanceCapture::DeckSimSeconds = 0.;
#endif
                if (!FApp::HasFocus()) ++Miss;
                if (Previous>0.)
                {
                    Samples.Add(1000.*(Now-Previous));
                    const auto Timing = SSWPerformanceCapture::ReadFrameTimings();
                    Work += FVector(Timing.GameMs, Timing.RenderMs, Timing.GpuMs);
                    if (Samples.Last() >= 25.)
                        UE_LOG(LogTemp, Display, TEXT("OrionHitch t=%.3f frame=%.2f game=%.2f render=%.2f GPU=%.2f ms"),
                            Now-Start, Samples.Last(), Timing.GameMs, Timing.RenderMs, Timing.GpuMs);
                }
                Previous=Now;
            }
            else if (Samples.Num())
            {
                Samples.Sort();
                double Total=0.;
                int Good=0;
                for (double Ms:Samples) { Total+=Ms; Good+=Ms<=1000./60.; }
                UE_LOG(LogTemp,Display,TEXT("OrionBudget t=%d frames=%d fps=%.2f p95=%.2f max=%.2f good=%d unfocused=%d"),
                    T,Samples.Num(),1000.*Samples.Num()/Total,Samples[FMath::CeilToInt(.95*Samples.Num())-1],Samples.Last(),Good,Miss);
#if WITH_EDITOR
                UE_LOG(LogTemp,Display,TEXT("OrionSim normal ExecFrame mean=%.3f ms per measured frame"),
                    1000.*SSWPerformanceCapture::DeckSimSeconds/(Samples.Num()+1));
#endif
                Work /= Samples.Num();
                UE_LOG(LogTemp,Display,TEXT("OrionWork mean game=%.2f render=%.2f GPU=%.2f ms"),Work.X,Work.Y,Work.Z);
                Work = FVector::ZeroVector;
                Previous=0.; Miss=0; Samples.Reset();
                // Snapshot after timing, never inside the sample interval.
                if (FParse::Param(FCommandLine::Get(), TEXT("OrionDeckProbe")))
                {
                    FVector Eye;
                    FRotator Facing;
                    PC->GetPlayerViewPoint(Eye, Facing);
                    TMap<FName, FIntVector> Inventory;
                    for (TActorIterator<AActor> Actor(W); Actor; ++Actor)
                    {
                        if (Actor->IsHidden()) continue;
                        auto& Counts = Inventory.FindOrAdd(Actor->GetClass()->GetFName(), FIntVector::ZeroValue);
                        for (auto* Part : TInlineComponentArray<USceneComponent*>(*Actor))
                        {
                            if (!Part->IsRegistered() || Part->bHiddenInGame || !Part->IsVisible()) continue;
                            if (auto* Lamp = Cast<ULocalLightComponent>(Part))
                            {
                                if (Lamp->Intensity > 0.) ++Counts.X;
                            }
                            else if (auto* Mesh = Cast<UPrimitiveComponent>(Part))
                            {
                                if (Mesh->Bounds.GetBox().ComputeSquaredDistanceToPoint(Eye) < 12000.*12000.) ++Counts.Y;
                                if (W->GetTimeSeconds()-Mesh->GetLastRenderTimeOnScreen() < .2) ++Counts.Z;
                            }
                        }
                    }
                    for (const auto& Pair : Inventory)
                        if (Pair.Value.X || Pair.Value.Y > 30 || Pair.Value.Z > 8)
                            UE_LOG(LogTemp, Display, TEXT("OrionDraw %s lights=%d near=%d recent=%d"),
                                *Pair.Key.ToString(), Pair.Value.X, Pair.Value.Y, Pair.Value.Z);
                }
            }
            if (OnlyLeg>=0 && Elapsed>=7+SlotLength+(Deck==2 && OnlyLeg==2 ? 2 : 0)) { PC->ConsoleCommand(TEXT("quit")); return false; }
            if (Last==T) return true;
            Last=T;
            if (Deck==3 && OnlyLeg==INDEX_NONE)
            {
                static const FString Review=FPlatformMisc::GetEnvironmentVariable(TEXT("SSW_COMMAND_REVIEW"));
                if (Review==TEXT("Alliance") || Review==TEXT("Marakan"))
                {
                    if (Elapsed>=5 && (Pos-FVector(1710.,135.,14640.)).Size2D()>500.) Place(1710.,135.,14545.,62.);
                    if (Elapsed>=7) return CommandCamera.Step(*Bay.Get(),*PC,Elapsed-7,Review);
                    return true;
                }
            }
            UE_LOG(LogTemp,Display,TEXT("OrionProbe t=%d p=%s floor=%d focus=%d"),T,*Pos.ToString(),M->IsOnGround(),FApp::HasFocus());
            if (FPlatformMisc::GetEnvironmentVariable(TEXT("SSW_ORION_REVIEW"))==TEXT("watch") &&
                FParse::Param(FCommandLine::Get(), TEXT("OrionDeckProbe")) &&
                FPaths::ProjectSavedDir().Contains(TEXT("IsolatedUser")))
            {
                // Only the launcher's disposable standalone profile may change postings.
                auto* Career = W->GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();
                auto* Pilot = PlayerCharacter::GetCurrentPlayer();
                auto Shot = [&](const TCHAR* Name) {
                    FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(
                        FPaths::ProjectLogDir()/FString::Printf(TEXT("%s%d.png"),Name,T)),true,false);
                };
                if (T==2)
                {
                    PC->bShowMouseCursor=false;
                    P->ToggleOrionRadialMenu(false);
                }
                if (T==3 || T==5) Shot(TEXT("Wheel"));
                if (T==4 || T==6) P->ToggleOrionRadialMenu(true);
                if (T<7) return true;
                const int Station = (T-7)/22;
                const int Step = (T-7)%22;
                if (Station>=3)
                {
                    if (Station>=4) { PC->ConsoleCommand(TEXT("quit")); return false; }
                    if (!Step) Place(70850.,5800.,-2034.1747,148.);
                    if (Step==7) Place(82350.,5480.,-2034.1747,9.);
                    if (Step==14) Place(83850.,5260.,-2034.1747,16.);
                    if (Step%7==2)
                        PC->SetControlRotation(B.TransformRotation(FRotator(-23., Step<7 ? 148. : Step<14 ? 9. : 16.,0.).Quaternion()).Rotator());
                    if (Step%7==5) Shot(TEXT("LaunchDeck"));
                    return true;
                }
                if (!Step)
                {
                    if (Station==0) Place(-68850,-800,3800,90);
                    if (Station==1) Place(4900,380,16560,90);
                    if (Station==2) Place(-69145,2040,19700,90);
                }
                if (Step==3 && Career && Pilot)
                {
                    int32 Post=INDEX_NONE;
                    auto* Ship=UOrionWatch::Locate(*P,Post);
                    auto& Profile=Career->GetMutablePlayerInfo();
                    Pilot->SetRank(3);
                    Profile.OrionDutyDepartment=TEXT("Flight");
                    const bool Denied=!UOrionWatch::Authorized(*P,Station);
                    Profile.OrionDutyDepartment=Station ? TEXT("Command") : TEXT("Security");
                    UE_LOG(LogTemp,Display,TEXT("OrionRoom watch=%d located=%d deny=%d grant=%d"),
                        Station,Post,Denied,UOrionWatch::Authorized(*P,Station));
                    if (Ship && Post==Station)
                        if (auto* Panel=CreateWidget<UOrionWatch>(PC)) Panel->Open(*Ship,Post);
                }
                if (Step==10 || Step==18) Shot(TEXT("Watch"));
                if (Step==19 && Career) Career->GetMutablePlayerInfo().OrionDutyDepartment=TEXT("Flight");
                if (Step==21) UE_LOG(LogTemp,Display,TEXT("OrionRoom watch exit move=%d look=%d camera=%d"),
                    !PC->IsMoveInputIgnored(),!PC->IsLookInputIgnored(),Bay->WatchEye.IsSet());
                return true;
            }
            if (T==6)
            {
                FVector2D Size;
                W->GetGameViewport()->GetViewportSize(Size);
                UE_LOG(LogTemp,Display,TEXT("OrionResolution %s"),*Size.ToString());
                PC->ConsoleCommand(TEXT("r.ScreenPercentage"));
                PC->ConsoleCommand(TEXT("r.DynamicRes.OperationMode"));
            }
            if (SurveyRooms && T>=7)
            {
                // Ship-local centimetres. Keep the observer just inside the
                // threshold, looking into the room before checking both corners.
                struct FRoomStop { const TCHAR* Name; double X,Y,Z,Yaw; };
                static constexpr FRoomStop Rooms[][7] = {
                    {
                        {TEXT("Airlock"),-59000,-4120,10900,-90},
                        {TEXT("Duty"),-52100,-475,7200,-90},
                        {TEXT("Heads"),-39900,-475,7200,-90},
                        {TEXT("Triage"),-72450,-620,5100,-115},
                        {TEXT("Research"),-61400,-475,5100,-90},
                        {TEXT("Services"),-57700,-475,3800,-90},
                        {TEXT("AftWatch"),-70450,1920,19700,142}
                    },{
                        {TEXT("Lounge"),-72700,-475,2825,-90},
                        {TEXT("Medbay"),-52100,-475,2825,-90},
                        {TEXT("CrewMess"),-52100,-475,1830,-90},
                        {TEXT("OfficersMess"),38300,-475,185.825,-90},
                        {TEXT("CrewServices"),9700,-475,185.825,-90},
                        {TEXT("Medical"),26000,-475,-234.175,-90},
                        {TEXT("DutyOffice"),6184,-1040,-234.175,-90}
                    },{
                        {TEXT("Power"),34800,-6670,-654.175,-90},
                        {TEXT("Environmental"),44000,-6670,-654.175,-90},
                        {TEXT("LowerMess"),60700,-12360,-2034.175,-90},
                        {TEXT("Engineering"),-77300,-5070,-5500,-90},
                        {TEXT("DamageControl"),-73300,-5070,-5500,-90},
                        {TEXT("CargoInspection"),75900,-5070,-5500,-90},
                        {TEXT("FlightLine"),-53800,-15500,-5500,-90}
                    },{
                        {TEXT("Spine11"),-52100,187,-234.175,0},
                        {TEXT("Spine05"),-52100,0,7200,0},
                        {TEXT("Spine06"),-52100,0,5100,0},
                        {TEXT("ReadyZodiac"),64000,8070,-2034.175,30},
                        {TEXT("Spine10"),-52100,0,185.825,0},
                        {TEXT("Fighter"),-53800,-15500,-5500,-90},
                        {TEXT("Gallery"),3400,3020,17360,0}
                    },{
                        {TEXT("GalleryAccess"),-82500,1250,185.825,180},
                        {TEXT("CrewRest"),-82840,1250,185.825,180},
                        {TEXT("CrewCoffee"),-83000,1250,185.825,0},
                        {TEXT("BlueLounge"),-72700,-650,2825,-90},
                        {TEXT("SeatBanks"),-52100,-620,1830,-90},
                        {TEXT("OfficerBanks"),38300,-620,185.825,-90},
                        {TEXT("Welder"),-47850,-16900,-5500,-175}
                    }
                };
                const int Index=(T-7)/9, Step=(T-7)%9;
                if (Index==7 && (Deck<=2 || Deck==4))
                {
                    if (!Step) Place(3400.,3020.,Deck!=2 ? 17360. : 16560.,0.);
                    if (Step==2 || Step==5)
                    {
                        const FRotator View=Step==2 ? FRotator(40.,Deck!=2 ? -22. : -50.,0.) : FRotator(-40.,12.,0.);
                        PC->SetControlRotation(B.TransformRotation(View.Quaternion()).Rotator());
                    }
                    if (Step==4 || Step==7)
                        FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectLogDir()/
                            FString::Printf(TEXT("Bridge%d_%d.png"),Deck,Step)),true,false);
                    return true;
                }
                if (Index>=7) { PC->ConsoleCommand(TEXT("quit")); return false; }
                const FRoomStop& R=Rooms[Deck-1][Index];
                const double Offset=FVector::Dist(Pos,FVector(R.X,R.Y,R.Z+92.));
                if (!Step || (Step==1 && Offset>150.)) Place(R.X,R.Y,R.Z,R.Yaw);
                if (Step==3 && Offset>150.)
                {
                    UE_LOG(LogTemp,Warning,TEXT("OrionSurvey unreachable %s offset=%.1f"),R.Name,Offset);
                    PC->ConsoleCommand(TEXT("quit"));
                    return false;
                }
                if (Step==5) Look(R.Yaw+46.);
                if (Step==7) Look(R.Yaw-46.);
                if (Step==4 || Step==6 || Step==8)
                {
                    UE_LOG(LogTemp,Display,TEXT("OrionRoom %s step=%d floor=%d offset=%.1f focused=%d"),
                        R.Name,Step,M->IsOnGround(),Offset,FApp::HasFocus());
                    FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectLogDir()/
                        FString::Printf(TEXT("Room%d_%s_%d.png"),Index,R.Name,Step)),true,false);
                }
                return true;
            }
            if (Deck && T>=7)
            {
                if (Deck==3 && Leg<4)
                {
                    // Inspect both faces of the flight coordination and signal banks.
                    const double Side=Leg<2?1.:-1.;
                    // Stay outside the seat and desk collision at the station anchors.
                    const double BankX = Leg%2 ? 5600. : 2200.;
                    if (Phase==0) Place(BankX-490.,Side*135.,14545.,Side*62.);
                    if (Phase==5) Place(BankX+490.,Side*1900.,14545.,-Side*122.);
                    // Inspect a real workstation from beside the seated operator.
                    // Only change view during the untimed bank survey.
                    static TWeakObjectPtr<ACameraActor> SurveyCamera;
                    if (Phase==10)
                    {
                        for (TActorIterator<AOrionOfficerQuarters> It(W); It; ++It)
                        {
                            const FVector Anchor = B.InverseTransformPosition(It->GetActorLocation());
                            if (!Anchor.Equals(FVector(BankX,Side*1100.,14545.),2.)) continue;
                            auto Center = [&](FName MeshName, FVector& Out)
                            {
                                for (const auto* C : TInlineComponentArray<UStaticMeshComponent*>(*It))
                                {
                                    const UStaticMesh* Mesh = C->GetStaticMesh();
                                    if (!Mesh || Mesh->GetFName()!=MeshName) continue;
                                    FTransform Transform = C->GetComponentTransform();
                                    if (const auto* Instances=Cast<UInstancedStaticMeshComponent>(C))
                                        if (!Instances->GetInstanceTransform(0,Transform,true)) continue;
                                    Out = Transform.TransformPosition(Mesh->GetBounds().Origin);
                                    UE_LOG(LogTemp,Display,TEXT("OrionStation %s %s %s"), *MeshName.ToString(),
                                        *B.InverseTransformPosition(Out).ToString(),*GetNameSafe(C->GetMaterial(0)));
                                    return true;
                                }
                                return false;
                            };
                            FVector Seat, Glass;
                            if (Center(TEXT("Fenris_Bridge_Prop_Seat01_01"),Seat) &&
                                Center(TEXT("Fenris_Bridge_Prop_Monitor03_Screen_001"),Glass))
                            {
                                const FVector Eye=Seat+B.TransformVector(FVector(50.,0.,61.));
                                SurveyCamera = W->SpawnActor<ACameraActor>(Eye,(Glass-Eye).Rotation());
                                if (SurveyCamera.IsValid()) PC->SetViewTarget(SurveyCamera.Get());
                            }
                            break;
                        }
                    }
                    if (Phase==12 && SurveyCamera.IsValid())
                    {
                        PC->SetViewTarget(P);
                        SurveyCamera->Destroy();
                        SurveyCamera.Reset();
                    }
                    if (Phase==4 || Phase==9 || (Phase==11 && SurveyCamera.IsValid()))
                        FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectLogDir()/FString::Printf(TEXT("Deck3_Bank%d_%d.png"),Leg,Phase)),true,false);
                    return true;
                }
                if (Deck==2 && Leg>=2)
                {
                    const int Review = ReviewTime;
                    if (Review==0) Place(-70430.,5400.,19700.,90.);
                    if (Review==5) Place(3600.,3150.,16560.,90.);
                    if (Review==10) Place(3100.,3200.,16560.,0.);
                    if (Review==13)
                    {
                        PC->ConsoleCommand(TEXT("r.Lumen.DiffuseIndirect.Allow"));
                        PC->ConsoleCommand(TEXT("r.Lumen.Reflections.Allow"));
                        Key(EKeys::W,true);
                    }
                    if (Review==20) Key(EKeys::W,false);
                    if (Review==1 || Review==6)
                        PC->SetControlRotation(B.TransformRotation(FRotator(9.,90.,0.).Quaternion()).Rotator());
                    if (Review==4 || Review==9 || Review==21)
                        FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectLogDir()/FString::Printf(TEXT("Deck2_Window%d.png"), Review)),true,false);
                    if (Review>=22) { PC->ConsoleCommand(TEXT("quit")); return false; }
                    return true;
                }
                if (Leg >= Legs)
                {
                    PC->ConsoleCommand(TEXT("quit"));
                    return false;
                }
                const int Side = (Deck==2 ? Leg==0 : Leg<3) ? 1 : -1;
                if (Phase==0)
                {
                    // Deck-local centimetres and heading, in directory order.
                    if (Survey || Deck==3)
                    {
                        struct FWalk { double X,Y,Z,Yaw; };
                        static constexpr FWalk Routes[][2] = {
                            {{3400,3020,17360,0},{5200,-3020,17360,180}},
                            {}, // Deck 2 has a dedicated promenade route.
                            {{2200,135,14545,0},{2200,-135,14545,0}},
                            {{-56300,2000,10900,0},{-35700,-100,10900,0}},
                            {{-72700,0,7200,0},{-53500,0,7200,0}},
                            {{-72700,0,5100,0},{-69100,220,5100,0}},
                            {{-69100,220,3800,0},{-61400,0,3800,0}},
                            {{46600,18600,2825,0},{46600,-18600,2825,0}},
                            {{53000,18600,1830,0},{53000,-18600,1830,0}},
                            {{55000,0,185.825,0},{60600,0,185.825,180}},
                            {{-78800,-6700,-234.1747,0},{-70400,3100,-234.1747,90}}
                        };
                        const FWalk R = Leg==2 ? FWalk{-65500,6700,-234.1747,180} : Routes[Deck-1][Leg%2];
                        Place(R.X,R.Y,R.Z,R.Yaw);
                    }
                    else if (Deck==12) Place(57000.,Leg==0 ? 7200. : -8200.,-654.1747,Leg==0 ? -90. : 90.);
                    else if (Deck==14) Place(Leg==0 ? -53800. : -49400.,-14950.,-5500.,-90.);
                    else if (Bays) Place(57000.,Leg==0 ? 7540. : -7540.,-2034.1747,Leg==0 ? 90. : -90.);
                    else if (Deck==2) Place(-70100., Side*2640.,19700.,-Side*90.);
                    else
                    {
                        constexpr double Centers[] = {57500.,60700.,64000.};
                        Place(Centers[Leg%3],Side*13090.,-2034.1747,-Side*90.);
                    }
                }
                if (Phase==3)
                {
                    for (const TCHAR* Name : {TEXT("r.Lumen.DiffuseIndirect.Allow"), TEXT("r.Lumen.Reflections.Allow"),
                        TEXT("r.Shadow.Virtual.Enable"), TEXT("r.Shadow.Virtual.NonNanite.Batch"),
                        TEXT("r.AntiAliasingMethod"), TEXT("r.TSR.History.ScreenPercentage"),
                        TEXT("r.Lumen.Reflections.DownsampleFactor"), TEXT("r.Lumen.ScreenProbeGather.DownsampleFactor")})
                        if (const auto* Setting = IConsoleManager::Get().FindConsoleVariable(Name))
                            UE_LOG(LogTemp, Display, TEXT("OrionWalkSetting %s=%d"), Name, Setting->GetInt());
                    Key(EKeys::W,true);
                }
                if (Phase==Duration+3) Key(EKeys::W,false);
                if (Phase==Duration+4 && Bays) Look(Deck==14 ? -30. : Leg==0 ? 21. : -21.);
                if (Phase==Duration+4 && !Bays)
                {
                    if (Deck==2 && Leg<2)
                        Place(-70550.,Side*1760.,19700.,Side*130.);
                    else Look(Deck==2 ? 0. : Side*62.);
                }
                if (Phase==Duration+3 || Phase==Duration+6)
                    FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectLogDir()/FString::Printf(TEXT("Deck%d_Leg%d_%d.png"),Deck,Leg,Phase)),true,false);
                return true;
            }
            if (T==7) Place(-78800,-6700,-234.1747,0);
            if (T==32) Place(-70400,3100,-234.1747,90);
            if (T==57) Place(-65500,6700,-234.1747,180);
            if (T==15 || T==40 || T==65) Key(EKeys::W,true);
            if (T==30 || T==55 || T==80) Key(EKeys::W,false);
            if (T>=82 && T<130 && (T-82)%8==0)
            {
                int Slot=(T-82)/8;
                double Side=Slot<3 ? 1. : -1.;
                const double Shop[]={57500.,60700.,64000.};
                Place(Shop[Slot%3],Side*12090.,-2034.1747,Side*90.);
            }
            if (T==130 || T==149) Place(-52100.,180.,7200.,90.);
            if (T==138) { Key(EKeys::LeftShift,true); Key(EKeys::X,true); }
            if (T==139) { Key(EKeys::X,false); Key(EKeys::LeftShift,false); }
            if (T==141) Key(EKeys::W,true);
            if (T==143) Key(EKeys::W,false);
            if (T==145) Place(-52100.,-100.,7200.,90.);
            if (T>=136)
            {
                for (TActorIterator<APersonnelSlidingDoor> It(W);It;++It)
                {
                    const FVector Sill=B.InverseTransformPosition(It->GetActorLocation());
                    if (FVector::Dist(Sill,FVector(-52100.,300.,7200.))>10.) continue;
                    UE_LOG(LogTemp,Display,TEXT("OrionDoor t=%d open=%d reason=%s"),T,It->IsOpeningOrOpen(),*It->EntryFeedback(*P).ToString());
                }
            }
            if (T==30 || T==55 || T==80 || (T>=82 && T<130 && (T-82)%8==7) || T==137 || T==140 || T==154)
                FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectLogDir()/FString::Printf(TEXT("OrionReview%d.png"),T)),true,false);
            if (T==156) Place(-70900.,-2200.,19700.,-30.);
            if (T==165) Look(210.);
            if (T==172) Place(2200.,1100.,14545.,26.);
            if (T==181) Look(150.);
            if (T==188) Place(-56300.,2000.,10900.,5.);
            if (T==197) Place(-35200.,-2000.,10900.,-90.);
            if (T==164 || T==171 || T==180 || T==187 || T==196 || T==205)
                FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectLogDir()/FString::Printf(TEXT("OrionReview%d.png"),T)),true,false);
            if (T>=207) { PC->ConsoleCommand(TEXT("quit")); return false; }
            return true;
        }));
    }));
#endif
