#include "FractalVerseGameMode.h"
#include "Net/UnrealNetwork.h"
#include "MissionUIStyle.h"
#include "PanelCloseIcon.h"
#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "EnhancedPlayerInput.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "StarshatterInputBindings.h"
#include "FractalVerseSubsystem.h"
#include "Sim.h"
#include "Ship.h"
#include "SimRegion.h"
#include "SSWRuntimeSubsystem.h"
#include "EconomyServiceSubsystem.h"
#include "FractalVerseIdentity.h"
#include "FractalVerseStatusWidget.h"
#include "SSWGameInstance.h"
#include "Engine/GameViewportClient.h"
#include "HAL/PlatformMisc.h"
#include "Widgets/SOverlay.h"
#include "OnlineSubsystem.h"
#include "Interfaces/OnlineIdentityInterface.h"
#include "Engine/GameInstance.h"
#include "HAL/PlatformTime.h"
#include "TimerManager.h"
#include "GameFramework/GameSession.h"
#include "GameFramework/PlayerState.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

AFractalVerseController::AFractalVerseController() { bReplicates = true; PrimaryActorTick.bCanEverTick=true; }
void AFractalVerseController::BeginPlay()
{
    APlayerController::BeginPlay();
#if UE_BUILD_DEVELOPMENT && UE_SERVER
    if (auto* TestService=GetGameInstance()->GetSubsystem<UFractalVerseSubsystem>())
    {
        // Disposable loopback-only duplicate-login probe. No ID is accepted from the client.
        FString Host,Folder;
        const TCHAR* Args=FCommandLine::Get();
        if(FParse::Param(Args,TEXT("SSWPilotLoginFixture")) && FParse::Param(Args,TEXT("SSWUniversePilots")) &&
           FParse::Param(Args,TEXT("NoEOS")) && FParse::Param(Args,TEXT("NullRHI")) &&
           FParse::Value(Args,TEXT("MULTIHOME="),Host) && Host==TEXT("127.0.0.1") &&
           FParse::Value(Args,TEXT("FractalVerseSaveDir="),Folder) && Folder.Contains(TEXT("SSWPilotFixture-")))
        {
            const FName Key(TEXT("EOS:aaaabbbbccccddddeeeeffff00001111"));
            TestService->RegisterVerifiedPilot(Key,FString(),[Weak=TWeakObjectPtr<AFractalVerseController>(this),
                Service=TWeakObjectPtr<UFractalVerseSubsystem>(TestService),Key](bool Ok)
            {
                if(!Service.IsValid()) return;
                if(!Weak.IsValid() || Weak->IsActorBeingDestroyed())
                { if(Ok) Service->EndPilot(Key); return; }
                FFractalVersePilotView View;
                if(Ok && Service->ReadPilot(Key,View)) Weak->Session.Bind(Key,FPlatformTime::Seconds());
                UE_LOG(LogTemp,Display,TEXT("[PilotLoginFixture] accepted=%d"),int32(View.bAuthenticated));
                Weak->ClientPilot(View);
            });
            return;
        }
        const FName Seat=TestService->TakeOfflineSeat();
        FFractalVersePilotView Pilot;
        if (!Seat.IsNone() && TestService->BindVerifiedPilot(Seat,FString(),Pilot) &&
            Session.Bind(Seat,FPlatformTime::Seconds()))
        {
            UE_LOG(LogTemp,Display,TEXT("[PairSeat] %s"),*Seat.ToString());
            ClientPilot(Pilot);
        }
    }
#endif
    if (IsLocalController() && GetNetMode() == NM_Client)
    {
        if (FParse::Param(FCommandLine::Get(),TEXT("FractalVerseSignIn")))
        {
            auto* Instance=GetGameInstance();
            if (auto* Viewport=Instance?Instance->GetGameViewportClient():nullptr)
            {
                TWeakObjectPtr<UFractalVerseSubsystem> Service(Instance->GetSubsystem<UFractalVerseSubsystem>());
                ConnectionReview=SNew(SOverlay)
                    +SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
                    [MissionUIStyle::MakeDataPane(SNew(SVerticalBox)
                        +SVerticalBox::Slot().AutoHeight().Padding(0,0,0,12)
                            [SNew(STextBlock).Text(INVTEXT("FRACTALVERSE · CONNECTION REVIEW")).Font(MissionUIStyle::GetHeaderFont(20))]
                        +SVerticalBox::Slot().AutoHeight().Padding(0,0,0,12)
                            [SNew(STextBlock).Font(MissionUIStyle::GetRowFont(14)).Text_Lambda([Service]
                            {
                                if (!Service.IsValid()) return INVTEXT("Server unavailable.");
                                const auto& Pilot=Service->Pilot();
                                return Pilot.bAuthenticated ? FText::FromString(FString::Printf(TEXT("PILOT CONFIRMED: %s\nCREDITS: %lld\nHOME: %s / %s"),
                                    *Pilot.Callsign,Pilot.Credits,*Pilot.HomeSystem.ToString(),*Pilot.HomeRegion.ToString()))
                                    : INVTEXT("Waiting for sign-in and server-confirmed pilot data.");
                            })]
                        +SVerticalBox::Slot().AutoHeight()[SNew(SFractalVerseStatusPanel).GameInstance(Instance)]
                        +SVerticalBox::Slot().AutoHeight().Padding(0,12,0,0)
                            [SNew(STextBlock).Text(INVTEXT("Connection check only. Local career saves are not loaded or written.")).Font(MissionUIStyle::GetRowFont(11))]
                        +SVerticalBox::Slot().AutoHeight().Padding(0,12,0,0)
                            [SNew(SButton).ContentPadding(FMargin(8)).HAlign(HAlign_Center).VAlign(VAlign_Center).ButtonColorAndOpacity(FLinearColor(.55f,.09f,.07f)).ToolTip(MissionUIStyle::MakeToolTip(INVTEXT("Close this connection check")))
                                .OnClicked_Lambda([](){FPlatformMisc::RequestExit(false);return FReply::Handled();})
                                [SNew(SPanelCloseIcon)]])];
                Viewport->AddViewportWidgetContent(ConnectionReview.ToSharedRef(),100);
                bShowMouseCursor=true; SetInputMode(FInputModeUIOnly());
            }
            if (auto* Game=Cast<USSWGameInstance>(GetGameInstance())) Game->ShowMainMenuScreen();
        }
        if (auto* Online=IOnlineSubsystem::Get(TEXT("EOS"))) if (auto Identity=Online->GetIdentityInterface())
            LoginStatusHandle=Identity->AddOnLoginStatusChangedDelegate_Handle(0,FOnLoginStatusChangedDelegate::CreateWeakLambda(this,
                [this](int32,ELoginStatus::Type,ELoginStatus::Type Current,const FUniqueNetId&)
                {
                    if (Current==ELoginStatus::LoggedIn) {bProofSent=false;return;}
                    bProofSent=true; ServerLogout();
                    if (auto* Service=GetGameInstance()->GetSubsystem<UFractalVerseSubsystem>()) Service->ReceivePilot(FFractalVersePilotView());
                    if (FParse::Param(FCommandLine::Get(),TEXT("FractalVerseSignIn")))
                        if (auto* Game=Cast<USSWGameInstance>(GetGameInstance())) Game->ShowMainMenuScreen();
                }));
        if (auto* Service=GetGameInstance()->GetSubsystem<UFractalVerseSubsystem>()) Service->BeginClientConnection();
        RequestStatus();
        if (FParse::Param(FCommandLine::Get(), TEXT("FractalVerseProbeTransfer")))
        {
            ServerAuthenticate(TEXT("not-an-account"),TEXT("not-a-token"));
            FFractalVerseTransfer Probe; Probe.Request=FGuid::NewGuid(); Probe.Source=TEXT("Untrusted hold");
            Probe.Destination=TEXT("Untrusted locker"); Probe.Item=TEXT("Ore"); Probe.Quantity=1;
            ServerTransfer(Probe);
        }
        GetWorldTimerManager().SetTimer(StatusTimer, this, &AFractalVerseController::RequestStatus, 2, true);
    }
}
void AFractalVerseController::EndPlay(const EEndPlayReason::Type Reason)
{
    GetWorldTimerManager().ClearTimer(StatusTimer);
    if (LoginStatusHandle.IsValid())
    {
        if (auto* Online=IOnlineSubsystem::Get(TEXT("EOS"))) if (auto Identity=Online->GetIdentityInterface())
            Identity->ClearOnLoginStatusChangedDelegate_Handle(0,LoginStatusHandle);
        LoginStatusHandle.Reset();
    }
    if (ConnectionReview)
    {
        if (auto* Instance=GetGameInstance()) if (auto* Viewport=Instance->GetGameViewportClient())
            Viewport->RemoveViewportWidgetContent(ConnectionReview.ToSharedRef());
        ConnectionReview.Reset();
    }
    if (IsLocalController() && GetNetMode()==NM_Client)
        if (auto* Instance=GetGameInstance())
            if (auto* Service=Instance->GetSubsystem<UFractalVerseSubsystem>()) Service->ReceivePilot(FFractalVersePilotView());
    if (auto* Instance=GetGameInstance())
        if (auto* Service=Instance->GetSubsystem<UFractalVerseSubsystem>()) Service->EndPilot(ControlledPrincipal.IsNone()?Session.Principal(FPlatformTime::Seconds()):ControlledPrincipal);
    ControlledPrincipal=NAME_None;
    Session.Clear(); ++AuthenticationEpoch;
    Super::EndPlay(Reason);
}
void AFractalVerseController::RequestStatus()
{
    ServerRequestStatus(FPlatformTime::Seconds());
    if (!bProofSent)
    {
        FString User,Token;
        if (FFractalVerseIdentity::CopyLocalProof(User,Token)) { bProofSent=true; ServerAuthenticate(User,Token); }
    }
}
void AFractalVerseController::ServerAuthenticate_Implementation(const FString& ProductUserId,const FString& IdToken)
{
    const double Now=FPlatformTime::Seconds();
    if ((!Session.Principal(Now).IsNone() && !bRefreshRequested) || bVerificationPending || AuthenticationAttempts>=3 || Now-LastAuthentication<1) return;
    LastAuthentication=Now; ++AuthenticationAttempts;
    if (!FFractalVerseIdentity::IsProofWellFormed(ProductUserId,IdToken)) { ClientPilot(FFractalVersePilotView()); return; }
    bVerificationPending=true;
    const uint32 Epoch=AuthenticationEpoch;
    TWeakObjectPtr<AFractalVerseController> WeakThis(this);
    FFractalVerseIdentity::VerifyAccount(ProductUserId,IdToken,[WeakThis,Now,Epoch](FFractalVerseVerifiedIdentity Identity)
    {
        auto* PendingController=WeakThis.Get();
        if (!PendingController || PendingController->IsActorBeingDestroyed() || !PendingController->GetWorld() || !PendingController->GetGameInstance() || PendingController->AuthenticationEpoch!=Epoch) return;
        auto* Registry=PendingController->GetGameInstance()->GetSubsystem<UFractalVerseSubsystem>();
        if (!Registry || Identity.Principal.IsNone() || !PendingController->Session.MayBind(Identity.Principal) || FPlatformTime::Seconds()-Now>20)
        { PendingController->bVerificationPending=false; PendingController->ClientPilot(FFractalVersePilotView()); return; }
        const bool Refresh=PendingController->Session.Principal(FPlatformTime::Seconds())==Identity.Principal && Registry->OwnsPilot(Identity.Principal);
        auto Complete=[WeakThis,Now,Epoch,Identity,WeakRegistry=TWeakObjectPtr<UFractalVerseSubsystem>(Registry),Refresh](bool Registered)
        {
            auto* Controller=WeakThis.Get();
            if (!Controller || Controller->IsActorBeingDestroyed() || !Controller->GetWorld() || !Controller->GetGameInstance() || Controller->AuthenticationEpoch!=Epoch)
            { if(Registered && !Refresh && WeakRegistry.IsValid()) WeakRegistry->EndPilot(Identity.Principal); return; }
            Controller->bVerificationPending=false;
            const FName Principal=Identity.Principal;
            if (!Registered || Principal.IsNone() || FPlatformTime::Seconds()-Now>20 || !Controller->Session.MayBind(Principal))
            { if(Registered && WeakRegistry.IsValid()) WeakRegistry->EndPilot(Principal); Controller->Session.Clear(); Controller->ClientPilot(FFractalVersePilotView()); return; }
            // One active connection owns a pilot; reconnect cannot create concurrent writers.
            for (auto Iter=Controller->GetWorld()->GetPlayerControllerIterator();Iter;++Iter)
                if (auto* Other=Cast<AFractalVerseController>(Iter->Get()); Other && Other!=Controller && !Other->IsActorBeingDestroyed() && Other->Session.Principal(FPlatformTime::Seconds())==Principal)
                { Controller->ClientPilot(FFractalVersePilotView()); return; }
            FFractalVersePilotView View;
            auto* Service=Controller->GetGameInstance()->GetSubsystem<UFractalVerseSubsystem>();
            if (Service && Service->BindVerifiedPilot(Principal,Identity.LegacySlot,View))
            {
                if (!Controller->Session.Bind(Principal,FPlatformTime::Seconds())) {Controller->ClientPilot(FFractalVersePilotView());return;}
                Controller->bRefreshRequested=false; Controller->AuthenticationAttempts=0;
                if (Controller->PlayerState) Controller->PlayerState->SetPlayerName(View.Callsign);
            }
            else if (Service) Service->EndPilot(Principal);
            Controller->ClientPilot(View);
        };
        if(Refresh) Complete(true);
        else Registry->RegisterVerifiedPilot(Identity.Principal,Identity.LegacySlot,MoveTemp(Complete));
    });
}
void AFractalVerseController::ServerLogout_Implementation()
{
    if (auto* Instance=GetGameInstance())
        if (auto* Service=Instance->GetSubsystem<UFractalVerseSubsystem>()) Service->EndPilot(ControlledPrincipal.IsNone()?Session.Principal(FPlatformTime::Seconds()):ControlledPrincipal);
    ControlledPrincipal=NAME_None;
    Session.Clear(); ++AuthenticationEpoch; bVerificationPending=false; bRefreshRequested=false;
    ClientPilot(FFractalVersePilotView());
}
void AFractalVerseController::ClientAuthRequired_Implementation()
{ bProofSent=false; }
void AFractalVerseController::ClientPilot_Implementation(const FFractalVersePilotView& Pilot)
{
    if (auto* Service=GetGameInstance()->GetSubsystem<UFractalVerseSubsystem>()) Service->ReceivePilot(Pilot);
    UE_LOG(LogTemp,Display,TEXT("[FractalVerseClient] Pilot binding confirmed=%d"),Pilot.bAuthenticated);
}
void AFractalVerseController::ServerRequestStatus_Implementation(double SentSeconds)
{
    if (!FMath::IsFinite(SentSeconds)) return;
    const double Now = FPlatformTime::Seconds();
    if (Now - LastRequest < .5) return;
    LastRequest = Now;
    if (auto* Service = GetGameInstance()->GetSubsystem<UFractalVerseSubsystem>())
    {
        ClientStatus(Service->Status(),SentSeconds);
        FFractalVersePilotView View;
        const FName Principal=Session.Principal(Now);
        if (Session.HasBinding() && Principal.IsNone())
        {
            Session.Clear(); bRefreshRequested=true; ClientPilot(FFractalVersePilotView()); ClientAuthRequired();
        }
        else if (Session.NeedsRefresh(Now) && !bRefreshRequested)
        { bRefreshRequested=true; ClientAuthRequired(); }
        if (!Principal.IsNone() && Service->ReadPilot(Principal,View)) ClientPilot(View);
    }
}
void AFractalVerseController::ClientStatus_Implementation(const FFractalVerseStatus& State,double SentSeconds)
{ if (auto* Service = GetGameInstance()->GetSubsystem<UFractalVerseSubsystem>()) { Service->RecordPing(SentSeconds); Service->ReceiveStatus(State); } }
void AFractalVerseController::ServerTransfer_Implementation(const FFractalVerseTransfer& Command)
{
    // No docking or pilot authorization is accepted from the client. Until the
    // server docking and inventory-access binding is migrated, these requests intentionally fail closed.
    const double Now=FPlatformTime::Seconds();
    if (Now-LastTransfer<.1) return;
    LastTransfer=Now;
    FFractalVerseAccess Access;
    Access.Principal=Session.Principal(Now);
    FString Reason;
    auto* Service = GetGameInstance()->GetSubsystem<UFractalVerseSubsystem>();
    const bool Accepted = Service && Service->Submit(Access, Command, Reason);
    ClientTransferResult(Command.Request, Accepted, Service ? Reason : TEXT("Universe server unavailable."));
}
void AFractalVerseController::ClientTransferResult_Implementation(FGuid Request, bool Accepted, const FString& Reason)
{ UE_LOG(LogTemp, Display, TEXT("[FractalVerseClient] Request %s accepted=%d %s"), *Request.ToString(), Accepted, *Reason); }

AFractalVerseGameMode::AFractalVerseGameMode()
{ PlayerControllerClass=AFractalVerseController::StaticClass(); GameStateClass=ASSWSessionGameState::StaticClass(); PlayerStateClass=ASSWSessionPlayerState::StaticClass(); HUDClass=ASSWSessionFlightHUD::StaticClass(); DefaultPawnClass=nullptr; bPauseable=false; bStartPlayersAsSpectators=true; bDelayedStart=true; }
void AFractalVerseGameMode::InitGame(const FString& MapName,const FString& Options,FString& Error)
{
    Super::InitGame(MapName,Options,Error);
    if (GameSession) { GameSession->MaxPlayers=FFractalVerseStatus::ClientLimit; GameSession->MaxSpectators=0; }
    UE_LOG(LogTemp, Display, TEXT("[FractalVerse] Client limit: %d"), FFractalVerseStatus::ClientLimit);
}
void AFractalVerseGameMode::PreLogin(const FString& Options, const FString& Address, const FUniqueNetIdRepl& UniqueId, FString& Error)
{
    Super::PreLogin(Options, Address, UniqueId, Error);
    if (!Error.IsEmpty()) return;
    if (UGameplayStatics::GetIntOption(Options,TEXT("FractalVerseProtocol"),0)!=2)
    { Error=TEXT("FractalVerse client protocol does not match this server."); return; }
    if (GetNumPlayers()+GetNumSpectators()>=FFractalVerseStatus::ClientLimit) { Error=FString::Printf(TEXT("FractalVerse is full (%d clients)."),FFractalVerseStatus::ClientLimit); return; }
    // This first phase is local only; no EOS registration, arena lobby or public listener.
    FString Host, Port;
    const bool HasPort = Address.Split(TEXT(":"), &Host, &Port);
    if (UFractalVerseSubsystem::ProcessRole() != EFractalVerseRole::Server || (HasPort ? Host : Address) != TEXT("127.0.0.1"))
        Error = TEXT("FractalVerse currently accepts local clients only.");
}

int64 AFractalVerseController::AppliedFlightId() const
{
    const auto* Service=GetGameInstance()->GetSubsystem<UFractalVerseSubsystem>();
    return Service?Service->AppliedFlight(ControlledPrincipal):0;
}
void AFractalVerseController::ClientShip_Implementation(const FFractalVerseShipView& View,const FSSWPilotFrame& Motion)
{
    // Reject reordered replies even if an older pilot has since left the ship.
    if (Motion.Stamp<=OwnerMotion.Stamp) return;
    OwnerMotion=Motion;
    if (auto* Service=GetGameInstance()->GetSubsystem<UFractalVerseSubsystem>()) Service->ReceiveShip(View);
}
void AFractalVerseController::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(AFractalVerseController, LocalFrame, COND_OwnerOnly);
}

void AFractalVerseController::PublishRegion(FFractalVerseRegionFrame Frame)
{
    if (!HasAuthority() || (Frame.Region.IsEmpty() && LocalFrame.Region.IsEmpty())) return;
    if (Frame.WeatherSample.Stamp!=LocalFrame.WeatherSample.Stamp) Frame.WeatherSample.Trace(TEXT("server"));
    LocalFrame = MoveTemp(Frame);
    ForceNetUpdate();
}

void AFractalVerseController::OnRep_LocalFrame()
{
    auto* State = GetWorld()->GetGameState<ASSWSessionGameState>();
    bAwaitingGameState = !State;
    if (!State) return;
    if (LocalFrame.Ships.Num()!=LocalFrame.Poses.Num()) return;
    for (int32 I=0;I<LocalFrame.Ships.Num();++I)
        if (LocalFrame.Ships[I].ObjectId!=LocalFrame.Poses[I].Id) return;
    if (LastWeatherTrace!=LocalFrame.WeatherSample.Stamp)
    {
        LastWeatherTrace=LocalFrame.WeatherSample.Stamp;
        LocalFrame.WeatherSample.Trace(TEXT("client"));
    }
    State->MissionShips = LocalFrame.Ships;
    for (int32 I=0;I<State->MissionShips.Num();++I)
    {
        auto& Contact=State->MissionShips[I];
        const auto& Pose=LocalFrame.Poses[I];
        Contact.Position=Pose.Position;
        Contact.VisualPosition+=FVector(Pose.Position.Z,Pose.Position.X,Pose.Position.Y);
        Contact.Velocity=Pose.Velocity;
        Contact.Heading=Pose.Heading;
        Contact.Up=Pose.Up;
        Contact.SampleSeconds=LocalFrame.SampleTime;
    }
    State->MissionProjectiles = LocalFrame.Shots;
    State->MissionMap = LocalFrame.System.IsEmpty() ? FString() : TEXT("/Game/Maps/") + LocalFrame.System;
    State->ArenaSector = LocalFrame.Region;
    State->ArenaOrbitalOrigin = LocalFrame.Origin;
}

void AFractalVerseController::Tick(float DeltaSeconds)
{
    if (bAwaitingGameState) OnRep_LocalFrame();
    Super::Tick(DeltaSeconds);
#if WITH_EDITOR
    // A read-only flight fixture. Never issue a pilot identity, controls or a simulation ship.
    if (FParse::Param(FCommandLine::Get(), TEXT("SSWSpectatorTrace")))
    {
        auto* State = GetWorld()->GetGameState<ASSWSessionGameState>();
        if (!State) return;
        if (HasAuthority())
        {
            const auto* Economy = GetGameInstance()->GetSubsystem<UEconomyServiceSubsystem>();
            const int64 Utc = Economy ? Economy->WorldUtc() : 0;
            const double T = GetWorld()->GetTimeSeconds();
            if (Utc <= 0 || (!State->MissionShips.IsEmpty() && T-State->MissionShips[0].SampleSeconds < .099)) return;
            FSSWReplicatedShipState Sample;
            Sample.ObjectId = 910001;
            Sample.Design = TEXT("Falcon");
            Sample.Region = TEXT("Borova");
            Sample.SampleSeconds = T;
            Sample.VisualPosition = FVector(100.*T, 120.*FMath::Sin(T*.4), 0.);
            Sample.Velocity = FVector(48.*FMath::Cos(T*.4),0.,100.);
            Sample.Heading = Sample.Velocity.GetSafeNormal();
            Sample.Up = FVector(0.,1.,0.);
            State->MissionShips = {Sample};
            State->ForceNetUpdate();
            UE_LOG(LogTemp, Display, TEXT("[TraceSource] %lld %.6f"), Utc, T);
        }
        else if (IsLocalController() && !State->MissionShips.IsEmpty() && State->MissionShips[0].ObjectId == 910001)
        {
            if (ConnectionReview && GetGameInstance()->GetGameViewportClient())
            {
                GetGameInstance()->GetGameViewportClient()->RemoveViewportWidgetContent(ConnectionReview.ToSharedRef());
                ConnectionReview.Reset();
            }
            UpdateFlightView(*State, State->MissionShips[0], DeltaSeconds);
        }
        return;
    }
#endif
    if (!HasAuthority())
    {
        TickFlightProbe();
        if(GetAssignedShipState() && ConnectionReview)
        { if(auto* Instance=GetGameInstance()) if(auto* Viewport=Instance->GetGameViewportClient()) Viewport->RemoveViewportWidgetContent(ConnectionReview.ToSharedRef()); ConnectionReview.Reset(); }
        return;
    }
    auto* Instance=GetGameInstance(); auto* Service=Instance?Instance->GetSubsystem<UFractalVerseSubsystem>():nullptr;
    if (!Service) return;
    const double Now=FPlatformTime::Seconds(); const FName Principal=Session.Principal(Now);
    if (!Principal.IsNone() && !Service->OwnsPilot(Principal))
    {
        ServerLogout_Implementation();
        UE_LOG(LogTemp,Display,TEXT("[PilotRegistry] Login revoked or expired. Disconnecting."));
        if (auto* Mode=GetWorld()->GetAuthGameMode())
            if (Mode->GameSession && Mode->GameSession->KickPlayer(this,INVTEXT("Freeverse session is no longer authorized."))) return;
        Destroy();
        return;
    }
    if (ControlledPrincipal!=Principal)
    { Service->EndPilot(ControlledPrincipal); AssignMissionShip(0); ControlledPrincipal=Principal;
      FSSWPilotFrame Reset;
      Reset.Stamp=GetWorld()->GetTimeSeconds();
      ClientShip(FFractalVerseShipView(),Reset); }
    if (Principal.IsNone()) return;
    // Send applied controls on the first available server tick. Repeat the full
    // owner state after 50 ms of silence so a lost update needs no retransmit.
    const int64 Applied=Service->AppliedFlight(Principal);
    if (Applied==LastSentFlightAck && Now-LastShipSnapshot<.05) return;
    LastSentFlightAck=Applied;
    LastShipSnapshot=Now;
    FFractalVerseShipView View;
    if(!Service->ReadShip(Principal,View)) Service->ProvisionShip(Principal,View);
    if(View.ObjectId && uint32(GetMissionShipId())!=View.ObjectId) AssignMissionShip(View.ObjectId);
    // Keep acknowledgements and native motion on the small, independent ship
    // update. Losing a fragmented contact list no longer stalls control replay.
    FSSWPilotFrame Motion;
    Motion.Stamp=GetWorld()->GetTimeSeconds();
    auto* Simulation=Sim::GetSim();
    auto* Vessel=View.ObjectId && Simulation ? Simulation->FindShipByObjID(View.ObjectId) : nullptr;
    if (Vessel && Vessel->GetRegion())
    {
        if (const auto* Runtime=Instance->GetSubsystem<USSWRuntimeSubsystem>())
            Motion.Capture(*Vessel,Runtime->GetVisualLocationForRegion(Vessel->GetRegion(),View.Position),
                UTF8_TO_TCHAR(Vessel->GetRegion()->GetName()),Motion.Stamp,Applied);
    }
    ClientShip(View,Motion);
}

void AFractalVerseController::ServerShipCommand_Implementation(FName Action)
{
    const double Now=FPlatformTime::Seconds(); if(Now-LastShipCommand<.05) return;
    const FName Principal=Session.Principal(Now); if(Principal.IsNone()) return;
    LastShipCommand=Now;
    if(auto* Service=GetGameInstance()->GetSubsystem<UFractalVerseSubsystem>()) Service->ShipCommand(Principal,Action);
}

bool AFractalVerseController::CanSendNetworkCommand() const
{
    const auto Principal=Session.Principal(FPlatformTime::Seconds());
    if(!HasAuthority() || Principal.IsNone() || !GetGameInstance()) return false;
    const auto* Service=GetGameInstance()->GetSubsystem<UFractalVerseSubsystem>();
    return Service && Service->OwnsPilot(Principal);
}
bool AFractalVerseController::CanUseNetworkFlight() const
{
    if(HasAuthority()) return CanSendNetworkCommand();
    const auto* Instance=GetGameInstance(); const auto* Service=Instance?Instance->GetSubsystem<UFractalVerseSubsystem>():nullptr;
    return Service && Service->IsConnected() && Service->Pilot().bAuthenticated;
}
void AFractalVerseController::ServerFlightInput_Implementation(uint64 Packed,uint8 Throttle,int64 Sequence,int64 HullId)
{
    if(!CanSendNetworkCommand() || (Packed>>62)!=0 || Sequence<=0 || !HullId || HullId!=GetMissionShipId()) return;
    FFractalVerseFlightInput Input; Input.Sequence=Sequence; Input.Throttle=Throttle*(100.f/255.f);
    for(int32 Axis=0;Axis<3;++Axis)
    {Input.Rotation[Axis]=FMath::Clamp((int32((Packed>>(Axis*10))&1023)-511)/511.,-1.,1.);
     Input.Translation[Axis]=FMath::Clamp((int32((Packed>>((Axis+3)*10))&1023)-511)/511.,-1.,1.);}
    Input.bAugmenter=(Packed&(1ull<<60))!=0; Input.bPrimary=(Packed&(1ull<<61))!=0;
    const FName Principal=Session.Principal(FPlatformTime::Seconds());
    if (!Principal.IsNone() && Principal==ControlledPrincipal)
        if (auto* Service=GetGameInstance()->GetSubsystem<UFractalVerseSubsystem>()) Service->SubmitFlight(Principal,Input);
}
void AFractalVerseController::ServerFireSecondary_Implementation() {ServerShipCommand_Implementation(TEXT("IA_FireSecondary"));}
void AFractalVerseController::ServerTargetCommand_Implementation(FName Action) {ServerShipCommand_Implementation(Action);}
void AFractalVerseController::ServerSensorCommand_Implementation(FName Action) {ServerShipCommand_Implementation(Action);}
void AFractalVerseController::ServerSelfDestruct_Implementation()
{
    // Destruction/insurance settlement must migrate before exposing this arena action.
}

bool AFractalVerseController::ShouldPollFlightInput() const
{
#if !UE_BUILD_SHIPPING
    if(!bProbeComplete && FParse::Param(FCommandLine::Get(),TEXT("FractalVerseFlightProbe"))) return false;
#endif
    return true;
}
void AFractalVerseController::TickFlightProbe()
{
#if !UE_BUILD_SHIPPING
    if(!FParse::Param(FCommandLine::Get(),TEXT("FractalVerseFlightProbe")) || !CanUseNetworkFlight()) return;
    const auto* Fighter=GetAssignedShipState(); const auto* Contacts=GetFlightContacts(); if(!Fighter || !Contacts) return;
    if(!HasFlightPresentation()) return;
    const double Now=FPlatformTime::Seconds(); if(ProbeStart==0) ProbeStart=Now;
    const double Elapsed=Now-ProbeStart;
    if (bProbeComplete)
    {
        // Inject axis events through the normal Enhanced Input path after returning control.
        if (!FParse::Param(FCommandLine::Get(),TEXT("FractalVerseMouseProbe")) || MouseTestStart < 0) return;
        if (MouseTestStart == 0) { MouseTestStart=Now; MouseStartHeading=Fighter->Heading; }
        const double T=Now-MouseTestStart;
        if (T >= 2 && MouseYawHeading.IsNearlyZero()) MouseYawHeading=Fighter->Heading;
        if (T < .6 || (T >= 2 && T < 2.6))
            InputKey(FInputKeyEventArgs(nullptr,FInputDeviceId::CreateFromInternalId(0),
                T < 2 ? EKeys::MouseX : EKeys::MouseY, 2.f, GetWorld()->GetDeltaSeconds(), 1, FPlatformTime::Cycles64()));
        if (T >= 4)
        {
            const double YawChange=FVector::Distance(MouseStartHeading,MouseYawHeading);
            const double PitchChange=FVector::Distance(MouseYawHeading,Fighter->Heading);
            UE_LOG(LogTemp,Display,TEXT("[FractalVerseMouseProbe] horizontal=%.6f vertical=%.6f start=%s yaw=%s final=%s"),
                YawChange,PitchChange,*MouseStartHeading.ToString(),*MouseYawHeading.ToString(),*Fighter->Heading.ToString());
            MouseTestStart=-1;
        }
        return;
    }
    const auto* Target=Contacts->FindByPredicate([](const auto& Entry){return Entry.Name==TEXT("FractalVerse probe target");});
    bProbeMovement|=Fighter->Velocity.Size()>1;
    bProbeDamage|=Target && Target->DamageEvents>0 && Target->HullPercent<100;
    if(Now-ProbeLastInput>=.05)
    {
        ProbeLastInput=Now;
        // Use the same RPC and sequence counter as the pilot during handoff.
        SendFlightControls(FVector::ZeroVector,FVector::ZeroVector,Elapsed<6?30.f:0.f,false,Elapsed>10 && !bProbeDamage);
    }
    if(Now-ProbeLastLog>=1)
    {
        ProbeLastLog=Now;
        if(Elapsed>4 && !bProbeDamage) ServerShipCommand(TEXT("IA_TargetHostile"));
        UE_LOG(LogTemp,Display,TEXT("[FractalVerseFlightProbe] client object=%lld speed=%.3f shots=%d targetHull=%.3f damage=%d scene=%d"),
            Fighter->ObjectId,Fighter->Velocity.Size(),Fighter->ShotsFired,Target?Target->HullPercent:-1.f,Target?Target->DamageEvents:0,HasFlightPresentation());
    }
    if(!bProbeComplete && bProbeMovement && bProbeDamage && HasFlightPresentation())
    {bProbeComplete=true;UE_LOG(LogTemp,Display,TEXT("[FractalVerseFlightProbe] PASSED movement, rendered ship, HUD and replicated native damage."));}
#endif
}
