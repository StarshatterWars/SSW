#include "FractalVerseSubsystem.h"
#include "EconomyServiceSubsystem.h"
#include "Sim.h"
#include "Ship.h"
#include "Asteroid.h"
#include "RegionalBelt.h"
#include "MiningCrystalEquipment.h"
#include "SimShot.h"
#include "SSWNetworkShipControls.h"
#include "FractalVerseShipProvisioning.h"
#include "SSWRuntimeSubsystem.h"
#include "SSWSessionLobbyGameMode.h"
#include "StarshatterEnvironmentSubsystem.h"
#include "ShipDesignRegistry.h"
#include "ShipDesign.h"
#include "OwnedHullCondition.h"
#include "Mission.h"
#include "StarSystem.h"
#include "JsonObjectConverter.h"
#include "Math/RotationMatrix.h"
#include "FractalVersePilotMigration.h"
#include "FractalVersePilotPromotion.h"
#include "GalaxyTrafficSubsystem.h"
#include "CargoCatalogSubsystem.h"
#include "Engine/GameInstance.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformTime.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/PlayerController.h"
#include "Engine/World.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Containers/Ticker.h"
#include "UObject/UnrealType.h"
#include "Misc/Base64.h"
#include "Kismet/GameplayStatics.h"
#include "FreeversePilotRegistry.inl"
#include "FreeversePilotSync.inl"
#if UE_BUILD_DEVELOPMENT && UE_SERVER
#include "PlayerSaveGame.h"
#include "Kismet/GameplayStatics.h"
#include "ContractLedger.h"
#endif
#if UE_SERVER
#include "Misc/App.h"
#include "FractalServerPacer.inl"
#include "RegionalFleet.inl"
#if UE_BUILD_DEVELOPMENT
#include "Weapon.h"
#include "WeaponGroup.h"
#include "SimRegion.h"
#include "OfflineCombatRange.inl"
#include "OfflineHighland.inl"
#endif
#endif

namespace
{
SimRegion* FindFractalRegion(Sim* Simulation, FName System, FName Name)
{
    if (!Simulation || System.IsNone() || Name.IsNone()) return nullptr;
    const FString RegionName = Name.ToString();
    for (ListIter<SimRegion> Regions=Simulation->GetRegions(); ++Regions;)
    {
        auto* Region = Regions.value();
        if (!Region || !RegionName.Equals(UTF8_TO_TCHAR(Region->GetName()), ESearchCase::IgnoreCase)) continue;
        // CreateShip resolves the region by name, so verify the exact destination it will use.
        if (Region->GetSystem() && System == FName(UTF8_TO_TCHAR(Region->GetSystem()->GetName())) &&
            Simulation->FindRegion(Region->GetName()) == Region) return Region;
    }
    return nullptr;
}
}

class FFractalVerseShipObserver final : public SimObserver
{
public:
    explicit FFractalVerseShipObserver(UFractalVerseSubsystem* InOwner):Owner(InOwner) {}
    bool Update(SimObject* Object) override
    {
        if(Object && Owner.IsValid()) Owner->ForgetShipObject(Object->GetObjID());
        return SimObserver::Update(Object);
    }
private:
    TWeakObjectPtr<UFractalVerseSubsystem> Owner;
};

UFractalVerseSubsystem::~UFractalVerseSubsystem() = default;

EFractalVerseRole UFractalVerseSubsystem::ProcessRole()
{
#if defined(SSW_FRACTALVERSE) && SSW_FRACTALVERSE
    return EFractalVerseRole::Server;
#else
    if (FParse::Param(FCommandLine::Get(), TEXT("SSWFractalVerseServer"))) return EFractalVerseRole::Server;
    if (FParse::Param(FCommandLine::Get(), TEXT("SSWFractalVerseClient"))) return EFractalVerseRole::Client;
    return EFractalVerseRole::Disabled;
#endif
}

bool UFractalVerseSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{ return Super::ShouldCreateSubsystem(Outer) && ProcessRole() != EFractalVerseRole::Disabled; }

void UFractalVerseSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    Role = ProcessRole();
    StartedAt=FPlatformTime::Seconds();
    InstanceId=FGuid::NewGuid().ToString(EGuidFormats::Digits);
    FParse::Value(FCommandLine::Get(),TEXT("FractalVerseInstance="),InstanceId);
    if (Role != EFractalVerseRole::Server) return;
    Collection.InitializeDependency<UCargoCatalogSubsystem>();
    GetGameInstance()->GetSubsystem<UCargoCatalogSubsystem>()->LoadCatalog();
    Collection.InitializeDependency<UGalaxyTrafficSubsystem>();
    Directory = FPaths::ProjectSavedDir() / TEXT("FractalVerse/LocalUniverse");
    FString Override;
    if (FParse::Value(FCommandLine::Get(), TEXT("FractalVerseSaveDir="), Override)) Directory = FPaths::ConvertRelativePathToFull(Override);
#if UE_BUILD_DEVELOPMENT && UE_SERVER
    FString Adapter;
    const bool PairTest = FParse::Param(FCommandLine::Get(),TEXT("SSWOfflinePair")) &&
        FParse::Param(FCommandLine::Get(),TEXT("NullRHI")) &&
        FParse::Value(FCommandLine::Get(),TEXT("MULTIHOME="),Adapter) && Adapter==TEXT("127.0.0.1");
    int32 Seats=2;
    FParse::Value(FCommandLine::Get(),TEXT("SSWOfflineSeats="),Seats);
    Seats=FMath::Clamp(Seats,1,FFractalVerseStatus::ClientLimit);
    const bool Split=FParse::Param(FCommandLine::Get(),TEXT("SSWOfflineSplit"));
    if (PairTest)
    {
        Directory=FPaths::ProjectSavedDir()/TEXT("OfflinePair");
        FGuid Run;
        if (!FGuid::Parse(InstanceId,Run)) Run=FGuid::NewGuid();
        Directory/=Run.ToString();
    }
#endif
    auto& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
    PlatformFile.CreateDirectoryTree(*Directory);
    WriterLock.Reset(PlatformFile.OpenWrite(*(Directory / TEXT("writer.lock")), false, false));
    if (!WriterLock) { UE_LOG(LogTemp, Error, TEXT("[FractalVerse] Universe directory already in use or unwritable.")); return; }
    double TestSeconds=0;
    if (FParse::Value(FCommandLine::Get(), TEXT("FractalVerseTestSeconds="), TestSeconds) && TestSeconds>0)
        TestExitDeadline=FPlatformTime::Seconds()+FMath::Clamp(TestSeconds,10.0,3600.0);
    FString Reason;
    FFractalVerseWorld Restored;
    if (FFractalVerseCheckpointStore::Load(Directory, Restored, Reason))
        bReady = Authority.Restore(Restored, Reason);
    else if (!IFileManager::Get().FileExists(*(Directory / TEXT("head"))) && !IFileManager::Get().FileExists(*(Directory / TEXT("previous"))))
        bReady = true;
    if (!bReady)
    { UE_LOG(LogTemp, Error, TEXT("[FractalVerse] Refusing to replace unreadable universe: %s"), *Reason); return; }
#if UE_BUILD_DEVELOPMENT && UE_SERVER
    if (PairTest && Authority.Read().Pilots.Num()==Seats)
        OfflineSeats=Seats;
    else if (PairTest && Authority.Read().Pilots.IsEmpty())
    {
        for (int32 Slot=1; Slot<=Seats; ++Slot)
        {
            const FName Key(*FString::Printf(TEXT("OfflineSeat%d"),Slot));
            if (!Authority.EnsurePilot(Key,Reason)) return;
            auto& Record=Authority.World.PlayerShips.Add(Key);
            Record.System=TEXT("Janus");
            Record.Region=TEXT("Janek");
            if (Split && Slot%2==0)
            {
                Record.System=TEXT("Solus");
                Record.Region=TEXT("Trellis");
            }
            Record.Hull.HullId=FGuid::NewGuid();
            Record.Hull.Design=TEXT("Falcon");
            Record.Hull.Name=Key.ToString();
            Record.Position=FVector(3000.*(Slot-1),250.*(Slot-1),30000.);
            Record.Heading=FVector(0,0,1);
            Record.Up=FVector(0,1,0);
            if (Seats==4 && !Split && FParse::Param(FCommandLine::Get(),TEXT("SSWOfflineDuel")))
            {
                Record.Heading=FVector(0.,0.,Slot<=2 ? 1. : -1.);
                Record.Position=FVector(Slot%2 ? -600. : 600.,0.,30000.)-Record.Heading*3200.;
                Record.Hull.LoadoutStations={1,2,2,1};
            }
            if (Seats==64 && FParse::Param(FCommandLine::Get(),TEXT("SSWOfflineCombat")))
            {
                const double Angle=2.*PI*(Split ? ((Slot-1)/2)/32. : (Slot-1)/64.);
                Record.Heading=FVector(FMath::Sin(Angle),0,FMath::Cos(Angle));
                const bool Patrol=FParse::Param(FCommandLine::Get(),TEXT("SSWOfflinePatrolRange"));
                if (Patrol)
                {
                    const double Elevation=((Slot-1)%4-1.5)*PI/10.;
                    Record.Heading=Record.Heading*FMath::Cos(Elevation)+FVector(0,FMath::Sin(Elevation),0);
                    Record.Up=(FVector(0,1,0)-Record.Heading*Record.Heading.Y).GetSafeNormal();
                }
                Record.Position=FVector(0,0,30000)-Record.Heading*(Patrol ? 15000. : 4500.);
                Record.Hull.LoadoutStations={1,2,2,1}; // Falcon Ship Strike
            }
        }
        OfflineSeats=Seats;
    }
#endif
    Authority.SynchronizeClock(FDateTime::UtcNow().ToUnixTimestamp());
    bPersistenceReady = Save();
#if UE_BUILD_DEVELOPMENT && UE_SERVER
    // Non-network fixture. Never binds a controller or accepts a supplied account.
    if (FParse::Param(FCommandLine::Get(),TEXT("SSWPilotRegistryFixture")) &&
        FParse::Param(FCommandLine::Get(),TEXT("SSWUniversePilots")) &&
        FParse::Param(FCommandLine::Get(),TEXT("NoEOS")) && FParse::Param(FCommandLine::Get(),TEXT("NullRHI")) &&
        FParse::Value(FCommandLine::Get(),TEXT("MULTIHOME="),Adapter) && Adapter==TEXT("127.0.0.1") &&
        Directory.Contains(TEXT("SSWPilotFixture-")))
    {
        FString User=TEXT("aaaabbbbccccddddeeeeffff00001111");
        FString Epic=TEXT("11112222333344445555666677778888");
        const bool bImportCopy=FParse::Param(FCommandLine::Get(),TEXT("SSWPilotImportCopy"));
        if(bImportCopy)
        {
            TArray<FString> Identity;
            if(!FFileHelper::LoadFileToStringArray(Identity,*(Directory/TEXT("verified-slot.txt"))) || Identity.Num()!=2) return;
            Epic=Identity[0].ToLower(); User=Identity[1].ToLower();
        }
        const FName Key(*(FString(TEXT("EOS:"))+User));
        const FString Slot=FFractalVersePilotMigration::EpicAccountSlot(Epic,User);
        const FString Folder=Directory/TEXT("LegacyImports");
        const FString File=Folder/(Slot+TEXT(".sav"));
        if (bImportCopy && (Slot.IsEmpty() || !IFileManager::Get().FileExists(*File))) return;
        if (FParse::Param(FCommandLine::Get(),TEXT("FractalVerseImportLegacyPilots")) && !IFileManager::Get().FileExists(*File) && !Authority.Read().Pilots.Contains(Key))
        {
            auto* Sample=NewObject<UPlayerSaveGame>(); Sample->SaveVersion=2;
            Sample->PlayerInfo.Callsign=TEXT("Offline Pilot"); Sample->PlayerInfo.LocalStateRevision=1;
            Sample->PlayerInfo.Economy.Wallets.Add(FEconomyLedger::Pilot(),9007199254740993LL);
            Sample->PlayerInfo.Economy.bLegacyWalletMigrated=true;
            TArray<uint8> Bytes;
            if (!UGameplayStatics::SaveGameToMemory(Sample,Bytes) || !IFileManager::Get().MakeDirectory(*Folder,true) ||
                !FFileHelper::SaveArrayToFile(Bytes,*File,&IFileManager::Get(),FILEWRITE_NoReplaceExisting)) return;
        }
        RegisterVerifiedPilot(Key,Slot,[this,Key](bool Registered){
            FFractalVersePilotView View;
            if (Registered && Authority.PilotView(Key,View))
            {
                FFileHelper::SaveStringToFile(LexToString(View.Credits)+TEXT("|")+View.Callsign,*(Directory/TEXT("pilot.view")));
                if (FParse::Param(FCommandLine::Get(),TEXT("SSWPilotFixtureChange")))
                {
                    Authority.World.Economy.Wallets.FindChecked(Key)-=7;
                    Authority.World.Pilots.FindChecked(Key).Callsign=TEXT("After transfer");
                    ++Authority.World.Revision;
                    Save();
                }
                FFileHelper::SaveStringToFile(InstanceId,*(Directory/TEXT("pilot.pass")));
            }
            else FFileHelper::SaveStringToFile(InstanceId,*(Directory/TEXT("pilot.denied")));
        });
    }
#endif
#if UE_SERVER
    if (IsRunningDedicatedServer())
    {
        FractalPacer.Initialize();
        IModularFeatures::Get().RegisterModularFeature(IMaxTickRateHandlerModule::GetModularFeatureName(),&FractalPacer);
    }
#endif
    PreExitHandle = FCoreDelegates::OnEnginePreExit.AddUObject(this, &UFractalVerseSubsystem::SaveBeforeEngineExit);
    UE_LOG(LogTemp, Display, TEXT("[FractalVerse] Server world ready: %s revision %lld. Independent of player saves and loaded missions."),
        *Authority.Read().Universe.ToString(), Authority.Read().Revision);
}

// Clock sampling must not construct the player roster or copy the status arrays.
double UFractalVerseSubsystem::OrbitClockSeconds() const
{
    if (Role == EFractalVerseRole::Server)
    {
        const auto& State = Authority.Read();
        if (State.UniverseBaseUtc<=0) return -1.;
        const auto* Economy=GetGameInstance()->GetSubsystem<UEconomyServiceSubsystem>();
        const double Stamp=Economy?Economy->PreciseWorldUtc():0.;
        // External Freeverse uses the fixed service mapping. Campaign clocks
        // and disconnected legacy worlds retain their own checkpoint epoch.
        if (Stamp>0.) return Stamp+6374505600.-State.UniverseBaseUtc;
        return double(State.UniverseSeconds);
    }
    if (Remote.UniverseBaseUtc<=0) return -1.;
    return double(Remote.UniverseSeconds)+FMath::Max(0.,RemoteClock.Read(FPlatformTime::Seconds())-Remote.ServerUtc);
}

FFractalVerseStatus UFractalVerseSubsystem::Status() const
{
    if (Role!=EFractalVerseRole::Server)
    {
        auto Estimated = Remote;
        if (Remote.UniverseBaseUtc > 0) Estimated.UniverseSeconds = int64(OrbitClockSeconds());
        return Estimated;
    }
    auto State=Authority.Status(bPersistenceReady);
    if (const auto* Economy=GetGameInstance()->GetSubsystem<UEconomyServiceSubsystem>())
    {
        const double Stamp=Economy->PreciseWorldUtc();
        if (Stamp>0. && State.UniverseBaseUtc>0)
        {
            State.PreciseServerUtc=Stamp;
            State.ServerUtc=int64(Stamp);
            State.UniverseSeconds=State.ServerUtc+6374505600LL-State.UniverseBaseUtc;
        }
    }
    State.UptimeSeconds=FMath::Max(0.0,FPlatformTime::Seconds()-StartedAt);
    if (auto* World=GetWorld()) for(auto Iter=World->GetPlayerControllerIterator();Iter;++Iter)
        if(auto* Controller=Iter->Get();Controller && State.Players.Num()<State.MaximumClients)
        {
            FFractalVersePeer Peer;
            const auto* Player=Controller->PlayerState.Get();
            Peer.Name=Player?Player->GetPlayerName().Left(64):TEXT("Connecting pilot");
            Peer.PingMs=Player?Player->GetPingInMilliseconds():0;
            State.Players.Add(MoveTemp(Peer));
        }
    State.ConnectedClients=State.Players.Num();
    return State;
}

bool UFractalVerseSubsystem::IsConnected() const
{
    return Role==EFractalVerseRole::Server ? bReady :
        Remote.Universe.IsValid() && LastReceived>0 && FPlatformTime::Seconds()-LastReceived<8 &&
        GetWorld() && GetWorld()->GetNetMode()==NM_Client;
}
void UFractalVerseSubsystem::RecordPing(double Sent)
{
    const double Elapsed=FPlatformTime::Seconds()-Sent;
    if (FMath::IsFinite(Elapsed) && Elapsed>=0 && Elapsed<30) LastPingMs=Elapsed*1000;
}
void UFractalVerseSubsystem::PublishDiscovery()
{
    const auto State=Status();
    auto Json=MakeShared<FJsonObject>();
    Json->SetNumberField(TEXT("protocol"),State.Protocol); Json->SetBoolField(TEXT("online"),bReady);
    Json->SetBoolField(TEXT("checkpointReady"),bPersistenceReady); Json->SetNumberField(TEXT("lastCheckpointUtc"),LastCheckpointUtc);
    Json->SetNumberField(TEXT("inventories"),State.Inventories); Json->SetNumberField(TEXT("journeys"),State.Journeys); Json->SetNumberField(TEXT("jobs"),State.Jobs);
    Json->SetStringField(TEXT("server"),TEXT("FractalVerse (local)")); Json->SetStringField(TEXT("instance"),InstanceId);
    Json->SetNumberField(TEXT("processId"),FPlatformProcess::GetCurrentProcessId());
    Json->SetNumberField(TEXT("revision"),State.Revision); Json->SetNumberField(TEXT("serverUtc"),FDateTime::UtcNow().ToUnixTimestamp());
    Json->SetNumberField(TEXT("uptimeSeconds"),State.UptimeSeconds); Json->SetNumberField(TEXT("maximumClients"),State.MaximumClients);
    Json->SetNumberField(TEXT("connectedClients"),State.ConnectedClients);
    FString Assigned;
    if (FParse::Value(FCommandLine::Get(), TEXT("FractalVerseRegion="), Assigned))
        Json->SetStringField(TEXT("assignedRegion"), Assigned);
    Json->SetStringField(TEXT("universeUtc"),FDateTime::FromUnixTimestamp(State.UniverseBaseUtc+State.UniverseSeconds).ToIso8601());
    TArray<TSharedPtr<FJsonValue>> Players;
    for(const auto& Peer:State.Players)
    {auto Item=MakeShared<FJsonObject>();Item->SetStringField(TEXT("name"),Peer.Name);Item->SetNumberField(TEXT("pingMs"),Peer.PingMs);Players.Add(MakeShared<FJsonValueObject>(Item));}
    Json->SetArrayField(TEXT("players"),Players);
    FString Text;
    if(FJsonSerializer::Serialize(Json,TJsonWriterFactory<>::Create(&Text)) &&
        FFileHelper::SaveStringToFile(Text,*(Directory/TEXT("status.pending")),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
        IFileManager::Get().Move(*(Directory/TEXT("status.json")),*(Directory/TEXT("status.pending")),true,true);
}

bool UFractalVerseSubsystem::Save()
{
    if(Role==EFractalVerseRole::Server) CapturePlayerShips();
    if (Role != EFractalVerseRole::Server || !bReady) return false;
    FString Reason;
    bPersistenceReady = FFractalVerseCheckpointStore::Save(Directory, Authority.Read(), Reason);
    if (bPersistenceReady) LastCheckpointUtc=FDateTime::UtcNow().ToUnixTimestamp();
    if (!bPersistenceReady) UE_LOG(LogTemp, Error, TEXT("[FractalVerse] Simulation suspended: %s"), *Reason);
    return bPersistenceReady;
}

bool UFractalVerseSubsystem::ReadPilot(FName Principal, FFractalVersePilotView& View) const
{
    return Role==EFractalVerseRole::Server && bReady && bPersistenceReady && Authority.PilotView(Principal,View);
}

#if UE_BUILD_DEVELOPMENT
FName UFractalVerseSubsystem::TakeOfflineSeat()
{
    if (!bReady || !bPersistenceReady || OfflineSeats<=0) return NAME_None;
    return FName(*FString::Printf(TEXT("OfflineSeat%d"),OfflineSeats--));
}
#endif

bool UFractalVerseSubsystem::BindVerifiedPilot(FName Principal,const FString& VerifiedLegacySlot,FFractalVersePilotView& View)
{
    View=FFractalVersePilotView();
    if (Role!=EFractalVerseRole::Server || !bReady || !bPersistenceReady || Principal.IsNone()) return false;
    if (Authority.PilotView(Principal,View)) return true;
    // The source slot comes from verified EOS metadata, never an RPC path/account field.
    if (!VerifiedLegacySlot.IsEmpty() && FParse::Param(FCommandLine::Get(),TEXT("FractalVerseImportLegacyPilots")))
    {
        FString SourceDirectory=Directory/TEXT("LegacyImports");
        FParse::Value(FCommandLine::Get(),TEXT("FractalVerseLegacySaveDir="),SourceDirectory);
        FFractalVersePilotCandidate Prepared; FString Reason,Backup;
        if (!FFractalVersePilotMigration::ReadDirectory(SourceDirectory,VerifiedLegacySlot,Prepared,Reason) ||
            !FFractalVersePilotMigration::Stage(Directory/TEXT("PilotImports"),Principal,Prepared,Backup,Reason))
        { UE_LOG(LogTemp,Warning,TEXT("[FractalVerse] Pilot import blocked: %s"),*Reason); return false; }
        if (!FFractalVersePilotCommit::Commit(Authority,Principal,Prepared,[this](){return Save();},Reason))
        { UE_LOG(LogTemp,Warning,TEXT("[FractalVerse] Pilot import blocked: %s"),*Reason); return false; }
        return Authority.PilotView(Principal,View);
    }
    // Existing careers must be migrated before binding, never replaced by a starter wallet.
    // Explicit new-account creation is a separate, opt-in test path for now.
    if (!FParse::Param(FCommandLine::Get(),TEXT("FractalVerseAllowNewPilot")))
    {
        UE_LOG(LogTemp,Display,TEXT("[FractalVerse] Pilot binding awaits migration or explicit new-career authorization."));
        return false;
    }
    const FFractalVerseWorld Before=Authority.Read(); FString Reason;
    if (!Authority.EnsurePilot(Principal,Reason)) return false;
    if (Save()) return Authority.PilotView(Principal,View);
    Authority.Restore(Before,Reason);
    return false;
}

bool UFractalVerseSubsystem::Submit(const FFractalVerseAccess& Access, const FFractalVerseTransfer& Command, FString& Reason)
{
    if (Role != EFractalVerseRole::Server || !bReady || !bPersistenceReady)
    { Reason = TEXT("Universe server is unavailable."); return false; }
    // Reject unauthenticated requests before copying the world.
    if (Access.Principal.IsNone() || !OwnsPilot(Access.Principal)) { Reason=TEXT("Verified account required."); return false; }
    // Commit receipt and inventory together before acknowledging an operation.
    const FFractalVerseWorld Before = Authority.Read();
    if (!Authority.Transfer(Access, Command, Reason)) return false;
    if (Authority.Read().Revision == Before.Revision) return true;
    if (Save()) return true;
    FString RestoreReason;
    Authority.Restore(Before, RestoreReason);
    Reason = TEXT("Cargo change could not be saved; operation was not acknowledged.");
    return false;
}

#if UE_BUILD_DEVELOPMENT && UE_SERVER
#include "OfflineFleetProbe.inl"
#endif

void UFractalVerseSubsystem::Tick(float DeltaSeconds)
{
    if (!FMath::IsFinite(DeltaSeconds) || DeltaSeconds<=0) return;
    if(!PilotLeases.IsEmpty()) TickPilotMail();
#if UE_SERVER
    if (Role==EFractalVerseRole::Server && bReady && bPersistenceReady &&
        FParse::Param(FCommandLine::Get(),TEXT("SSWManagedFleet")))
    {
        if (!RegionalFleet) RegionalFleet=MakeShared<FRegionalFleet>();
        FString Region;
        if (!FParse::Value(FCommandLine::Get(),TEXT("FractalVerseRegion="),Region) ||
            !RegionalFleet->Sync(Directory,InstanceId,Region,
                [this](FName System,FName Area){return EnsureFlightWorld(System,Area);},
                GetWorld() && GetWorld()->GetNumPlayerControllers()==0 && Status().ConnectedClients==0))
        {
            UE_LOG(LogTemp,Warning,TEXT("[RegionalFleet] Authority or state unavailable. Stopping worker."));
            FPlatformMisc::RequestExit(false);
            return;
        }
    }
#endif
#if UE_BUILD_DEVELOPMENT && UE_SERVER
    static const bool Probe=FParse::Param(FCommandLine::Get(),TEXT("SSWOfflineFleet"));
    if (Probe && Role==EFractalVerseRole::Server && bReady && bPersistenceReady && TestExitDeadline>0.)
    {
        static bool Done=false;
        FString Host,Worker,Dir;
        if (!Done && FParse::Param(FCommandLine::Get(),TEXT("NullRHI")) &&
            FParse::Value(FCommandLine::Get(),TEXT("MULTIHOME="),Host) && Host==TEXT("127.0.0.1") &&
            FParse::Value(FCommandLine::Get(),TEXT("SSWProbeWorker="),Worker) &&
            (Worker==TEXT("primary") || Worker==TEXT("standby")) &&
            FParse::Value(FCommandLine::Get(),TEXT("SSWEconomyStateDir="),Dir) &&
            IFileManager::Get().FileExists(*(Dir/(Worker+TEXT(".go")))))
        {
            Done=true;
            const bool Ready=EnsureFlightWorld(TEXT("Jarnell"),TEXT("Jarnell"));
            const bool OK=Ready && SSWOfflineFleet::Exercise(Dir,Worker,
                FindFractalRegion(Sim::GetSim(),TEXT("Jarnell"),TEXT("Jarnell")));
            UE_LOG(LogTemp,Display,TEXT("[FleetProbe] %s complete=%d world=%d"),*Worker,OK,Ready);
            FFileHelper::SaveStringToFile(OK?TEXT("pass"):TEXT("fail"),*(Dir/(Worker+TEXT(".result"))));
        }
    }
#endif
#if UE_SERVER && UE_BUILD_DEVELOPMENT
    if(bReady && bPersistenceReady && Role==EFractalVerseRole::Server && OfflineHighland::Enabled())
    {
        FString Sector,Star;
        if(!FParse::Value(FCommandLine::Get(),TEXT("FractalVerseRegion="),Sector) ||
           !FParse::Value(FCommandLine::Get(),TEXT("HighlandSystem="),Star) ||
           !EnsureFlightWorld(FName(*Star),FName(*Sector)))
        {
            UE_LOG(LogTemp,Error,TEXT("[Highland] Failed to load authored sortie"));
            FPlatformMisc::RequestExit(false);
            return;
        }
        OfflineHighland::Report(*Sim::GetSim(),Directory);
    }
    // OfflineSeats counts unclaimed seats. Start only after the last binding.
    static const bool CombatRange=[] {
        FString Adapter;
        const auto* Args=FCommandLine::Get();
        return FParse::Param(Args,TEXT("SSWOfflineCombat")) &&
            FParse::Param(Args,TEXT("SSWOfflinePair")) && FParse::Param(Args,TEXT("NullRHI")) &&
            FParse::Value(Args,TEXT("MULTIHOME="),Adapter) && Adapter==TEXT("127.0.0.1");
    }();
    static const bool Duel=[] {
        FString Adapter;
        const auto* Args=FCommandLine::Get();
        return FParse::Param(Args,TEXT("SSWOfflineDuel")) && FParse::Param(Args,TEXT("SSWOfflinePair")) &&
            FParse::Param(Args,TEXT("NullRHI")) && FParse::Value(Args,TEXT("MULTIHOME="),Adapter) &&
            Adapter==TEXT("127.0.0.1");
    }();
    if (Duel && OfflineSeats==0 && ControlledShips.Num()==4)
    {
        static FString LastDuel;
        auto* Simulation=Sim::GetSim();
        if (Simulation && Simulation->HasSimulationAuthority() && LastDuel!=InstanceId)
        {
            Ship* Pilots[4]{};
            bool Ready=true;
            for (int I=0;I<4;++I)
            {
                FName Key(*FString::Printf(TEXT("OfflineSeat%d"),I+1));
                Pilots[I]=Simulation->FindShipByObjID(ControlledShips.FindRef(Key));
                Ready &= Pilots[0] && Pilots[I] && Pilots[I]->GetRegion() && Pilots[I]->GetRegion()==Pilots[0]->GetRegion();
            }
            if (Ready)
            {
                for (int I=0;I<4;++I)
                {
                    const int Side=I<2 ? 1 : 2;
                    if (Pilots[I]->GetIFF()!=Side) Pilots[I]->SetIFF(Side);
                    if (Pilots[I]->GetEMCON()!=3) Pilots[I]->SetEMCON(3);
                }
                for (int I=0;I<4;++I)
                {
                    Ship* Opponent=Pilots[I^2];
                    // The last connected fighter may still be waiting for
                    // its first sensor sweep. Retry through normal lock rules.
                    if (Pilots[I]->GetTarget()!=Opponent) Pilots[I]->LockTarget(Opponent);
                    Ready &= Pilots[I]->GetTarget()==Opponent;
                }
                if (Ready) for (int I=0;I<4;++I)
                {
                    UE_LOG(LogTemp,Display,TEXT("[DuelSeat] hull=%u side=%d target=%u region=%hs"),
                        uint32(Pilots[I]->GetObjID()),Pilots[I]->GetIFF(),Pilots[I]->GetTarget()?uint32(Pilots[I]->GetTarget()->GetObjID()):0u,
                        Pilots[I]->GetRegion()->GetName());
                }
                if (Ready) LastDuel=InstanceId;
            }
        }
    }
    if (CombatRange && OfflineSeats==0 && ControlledShips.Num()==64)
        TickOfflineRange(InstanceId,ControlledShips);
#endif
    FlightElapsed+=DeltaSeconds;
    // Carry fractional time at 30 Hz instead of silently sampling controls at 15 Hz.
    if (FlightElapsed>=.05)
    {
        FlightElapsed=FMath::Fmod(FlightElapsed,.05);
        if (!ControlledShips.IsEmpty()) AdvanceShipControls();
    }
    DiscoveryElapsed+=DeltaSeconds;
    if (DiscoveryElapsed>=2)
    {
        DiscoveryElapsed=0;
        if (IsRunningDedicatedServer() && FParse::Param(FCommandLine::Get(),TEXT("SSWFreeverseWorker")))
            if (auto* Simulation=Sim::GetSim())
                for (const auto& Pair:ControlledShips)
                    if (auto* Vessel=Simulation->FindShipByObjID(Pair.Value))
                    {
                        const auto* Hold=OreHolds.Find(Vessel->GetHullId());
                        if (!Hold || Hold->Version<0) ReadOreHold(Pair.Key,*Vessel);
                    }
        // Recheck occupancy on the game thread. A pilot may have joined
        // since the supervisor read the last discovery heartbeat.
        FString StopInstance;
        const FString Retire = Directory / TEXT("retire.request");
        if (FFileHelper::LoadFileToString(StopInstance, *Retire) && StopInstance.TrimStartAndEnd()==InstanceId)
        {
            IFileManager::Get().Delete(*Retire);
            if (PilotLeases.IsEmpty() && Status().ConnectedClients==0 && GetWorld() && GetWorld()->GetNumPlayerControllers()==0 && Save())
            {
                UE_LOG(LogTemp,Display,TEXT("[FractalVerse] Idle region saved and retired %s"),*InstanceId);
                FPlatformMisc::RequestExit(false);
                return;
            }
        }
        if (FFileHelper::LoadFileToString(StopInstance,*(Directory/TEXT("shutdown.request"))) && StopInstance.TrimStartAndEnd()==InstanceId)
        {
            if(!PilotLeases.IsEmpty())
            {
                TArray<FName> Keys;
                PilotLeases.GetKeys(Keys);
                for(FName Key:Keys) if(!PilotLeases.FindChecked(Key).Closing) EndPilot(Key);
                return;
            }
            IFileManager::Get().Delete(*(Directory/TEXT("shutdown.request")));
            if (Save()) FPlatformMisc::RequestExit(false);
            return;
        }
        PublishDiscovery();
    }
    if (TestExitDeadline>0 && FPlatformTime::Seconds()>=TestExitDeadline)
    { TestExitDeadline=0; Save(); FPlatformMisc::RequestExit(false); return; }
    if (!FMath::IsFinite(DeltaSeconds) || DeltaSeconds <= 0) return;
    if (!bPersistenceReady)
    { SaveElapsed += DeltaSeconds; if (SaveElapsed >= 5) { SaveElapsed = 0; Save(); } return; }
    Accumulator += DeltaSeconds;
    if (Accumulator < 1) return;
    const double Step = FMath::Min(Accumulator, 5.0);
    Accumulator -= Step;
    const auto* Economy = GetGameInstance()->GetSubsystem<UEconomyServiceSubsystem>();
    const int64 ExternalUtc = Economy ? Economy->WorldUtc() : 0;
    // Keep the saved calendar epoch. Once connected, never integrate the host
    // wall clock on top of the service heartbeat.
    const int64 Now = ExternalUtc > 0 ? ExternalUtc : FDateTime::UtcNow().ToUnixTimestamp();
    const int64 PreviousUtc = Authority.Read().LastServerUtc;
    Authority.SynchronizeClock(Now);
    // Pause traffic when the heartbeat expires. Bound catch-up on reconnect.
    const double TrafficStep = ExternalUtc > 0 ? FMath::Clamp(double(Now - PreviousUtc), 0., 5.) : Step;
    if (auto* Traffic = GetGameInstance()->GetSubsystem<UGalaxyTrafficSubsystem>(); Traffic && TrafficStep > 0.)
        Authority.Advance(TrafficStep, [Traffic](FFractalVerseWorld& State, double Seconds) { Traffic->AdvanceServerWorld(State, Seconds); });
    SaveElapsed += Step;
    if (SaveElapsed >= 300) { SaveElapsed = 0; Save(); }
}

void UFractalVerseSubsystem::BeginClientConnection()
{
    if (Role!=EFractalVerseRole::Client) return;
    LastReceived=0; LastPingMs=-1; RemotePilot=FFractalVersePilotView(); RemoteShip=FFractalVerseShipView(); bAcceptRecoveredSnapshot=true;
}

void UFractalVerseSubsystem::ReceiveStatus(const FFractalVerseStatus& State)
{
    if (Role != EFractalVerseRole::Client || State.Protocol != 1 || !State.Universe.IsValid() ||
        !FMath::IsFinite(State.EconomySeconds) || State.EconomySeconds < 0 || State.Revision < 0) return;
    if (State.UniverseBaseUtc<=0 || State.UniverseSeconds<0 || State.ServerUtc<=0) return;
    const bool AdoptClock=Remote.PreciseServerUtc==0. && State.PreciseServerUtc>0.;
    if (!bAcceptRecoveredSnapshot && Remote.Universe == State.Universe &&
        (State.Revision < Remote.Revision || State.UniverseBaseUtc!=Remote.UniverseBaseUtc ||
         (!AdoptClock && (State.ServerUtc < Remote.ServerUtc || State.UniverseSeconds < Remote.UniverseSeconds)) ||
         (Remote.PreciseServerUtc>0. && State.PreciseServerUtc<=0.))) return;
    const double Stamp=State.PreciseServerUtc>0.?State.PreciseServerUtc:double(State.ServerUtc);
    if (!FMath::IsFinite(Stamp) || Stamp<State.ServerUtc || Stamp>=double(State.ServerUtc)+1.) return;
    if (Remote.PreciseServerUtc>0. && Stamp<Remote.PreciseServerUtc && !bAcceptRecoveredSnapshot && Remote.Universe==State.Universe) return;
    if (bAcceptRecoveredSnapshot || Remote.Universe != State.Universe || AdoptClock) RemoteClock = {};
    const double Rtt=FMath::Max(0.,double(LastPingMs)*.001);
    RemoteClock.Feed(Stamp,FPlatformTime::Seconds(),Rtt);
    Remote = State; bAcceptRecoveredSnapshot=false;
    LastReceived=FPlatformTime::Seconds();
    UE_LOG(LogTemp, Display, TEXT("[FractalVerseClient] Confirmed revision %lld clock %.1f inventories %d journeys %d jobs %d saved=%d universe=%lld/%lld"),
        State.Revision, State.EconomySeconds, State.Inventories, State.Journeys, State.Jobs, State.bPersistenceReady, State.UniverseBaseUtc, State.UniverseSeconds);
}

void UFractalVerseSubsystem::SaveBeforeEngineExit()
{
    if (Role == EFractalVerseRole::Server && bReady) Save();
}

void UFractalVerseSubsystem::Deinitialize()
{
#if UE_SERVER
    if (PreExitHandle.IsValid() && IsRunningDedicatedServer())
    {
        IModularFeatures::Get().UnregisterModularFeature(IMaxTickRateHandlerModule::GetModularFeatureName(),&FractalPacer);
        FractalPacer.SetEnabled(false);
    }
#endif
    CapturePlayerShips();
    if(auto* Simulation=Sim::GetSim()) Simulation->OnShipRetired.RemoveAll(this);
    ShipObserver.Reset(); FlightGate.Reset(); ControlledShips.Empty(); ResidentShips.Empty(); ManualActive.Empty();
    FCoreDelegates::OnEnginePreExit.Remove(PreExitHandle);
    PreExitHandle.Reset();
    if (Role == EFractalVerseRole::Server && bReady) Save();
    if (Role==EFractalVerseRole::Server && WriterLock) IFileManager::Get().Delete(*(Directory/TEXT("status.json")));
    WriterLock.Reset();
    Super::Deinitialize();
}

// Resolve IDs on every use; a removed ship cannot leave a dangling pointer.
bool UFractalVerseSubsystem::BindShip(FName Principal,uint32 ObjectId)
{
    if (Role!=EFractalVerseRole::Server || !bReady || !bPersistenceReady || !Authority.Read().Pilots.Contains(Principal)) return false;
    auto* Simulation=Sim::GetSim();
    auto* Vessel=Simulation?Simulation->FindShipByObjID(ObjectId):nullptr;
    if (!Simulation || !Simulation->HasSimulationAuthority() || !Vessel || Vessel->IsDead() || Vessel->IsDying() || !FlightGate.Bind(Principal,ObjectId)) return false;
    if (!ShipObserver) ShipObserver=MakeShared<FFractalVerseShipObserver>(this);
    ShipObserver->Observe(Vessel);
    ResidentShips.Add(Principal,ObjectId);
    if (ControlledShips.FindRef(Principal)!=ObjectId)
        if (auto* Hold=OreHolds.Find(Vessel->GetHullId()))
        {
            Hold->Version=-1;
            Hold->Queued=0.;
        }
    ControlledShips.Add(Principal,ObjectId); Vessel->SetNetworkPilot(true); return true;
}
bool UFractalVerseSubsystem::SubmitFlight(FName Principal,const FFractalVerseFlightInput& Input)
{
    if (Role!=EFractalVerseRole::Server || !bReady || !bPersistenceReady || Principal.IsNone()) return false;
    FFractalVerseShipView View;
    return ReadShip(Principal,View) && FlightGate.Submit(Principal,Input,FPlatformTime::Seconds());
}
bool UFractalVerseSubsystem::ReadShip(FName Principal,FFractalVerseShipView& View) const
{
    View=FFractalVerseShipView();
    if (Role!=EFractalVerseRole::Server || Principal.IsNone()) return false;
    const uint32 Id=FlightGate.Object(Principal);
    auto* Simulation=Sim::GetSim();
    auto* Vessel=Simulation && Id?Simulation->FindShipByObjID(Id):nullptr;
    if (!Vessel || Vessel->IsDead() || Vessel->IsDying()) return false;
    View.ObjectId=Id; View.Position=Vessel->GetLocation(); View.Velocity=Vessel->GetVelocity();
    View.Integrity=Vessel->GetIntegrity(); View.Throttle=Vessel->GetThrottle(); return true;
}
void UFractalVerseSubsystem::ReleaseShip(FName Principal)
{
    CapturePlayerShips();
    if (Role!=EFractalVerseRole::Server) return;
    auto* Simulation=Sim::GetSim(); const uint32 Id=FlightGate.Object(Principal);
    if (auto* Vessel=Simulation && Id?Simulation->FindShipByObjID(Id):nullptr)
    { SSWNetworkShipControls::Clear(*Vessel); Vessel->SetNetworkPilot(false);  }
    FlightGate.Revoke(Principal); ControlledShips.Remove(Principal); ManualActive.Remove(Principal);
}
void UFractalVerseSubsystem::AdvanceShipControls()
{
    auto* Simulation=Sim::GetSim();
    if (!Simulation || !Simulation->HasSimulationAuthority()) { FlightGate.Reset(); ControlledShips.Empty(); return; }
    TArray<FName> Lost;
    for (const auto& Pair:ControlledShips)
    {
        auto* Vessel=Simulation->FindShipByObjID(Pair.Value);
        if (!Vessel || Vessel->IsDead() || Vessel->IsDying()) {Lost.Add(Pair.Key);continue;}
#if !UE_BUILD_SHIPPING
        if(FParse::Param(FCommandLine::Get(),TEXT("FractalVerseFlightProbe")) && FPlatformTime::Seconds()-LastFlightProbeLog>1)
        {
            LastFlightProbeLog=FPlatformTime::Seconds(); const auto* Target=Vessel->GetTarget();
            UE_LOG(LogTemp,Display,TEXT("[FractalVerseFlightProbe] server object=%u speed=%.3f targetIntegrity=%.3f"),
                Vessel->GetObjID(),Vessel->GetVelocity().Size(),Target?Target->GetIntegrity():-1.);
            if(auto* Region=Vessel->GetRegion())
            {
                for(ListIter<Ship> Ships=Region->GetShips();++Ships;)
                    if(auto* Candidate=Ships.value();Candidate && Candidate!=Vessel)
                        UE_LOG(LogTemp,Display,TEXT("[FractalVerseFlightProbe] geometry own=%s heading=%s other=%s radius=%.3f ai=%d contacts=%d"),
                            *Vessel->GetLocation().ToString(),*Vessel->GetHeading().ToString(),*Candidate->GetLocation().ToString(),Candidate->GetRadius(),Vessel->GetAIMode(),Vessel->GetContactList().size());
                const auto Projectiles=Region->GetProjectiles();
                if(!Projectiles.IsEmpty() && Projectiles[0])
                    UE_LOG(LogTemp,Display,TEXT("[FractalVerseFlightProbe] shot origin=%s location=%s velocity=%s"),
                        *Projectiles[0]->GetOrigin().ToString(),*Projectiles[0]->GetLocation().ToString(),*Projectiles[0]->GetVelocity().ToString());
            }
        }
#endif
        const auto Input=bPersistenceReady?FlightGate.Read(Pair.Key,FPlatformTime::Seconds()):FFractalVerseFlightInput();
        if(Input.Sequence==0)
        {
            if(ManualActive.Remove(Pair.Key)) SSWNetworkShipControls::Clear(*Vessel);
            continue;
        }
        ManualActive.Add(Pair.Key);
        SSWNetworkShipControls::Apply(*Vessel,Input.Rotation,Input.Translation,Input.Throttle,Input.bAugmenter,Input.bPrimary);
        FlightGate.MarkApplied(Pair.Key,Input.Sequence);
    }
    for (FName Principal:Lost) ReleaseShip(Principal);
}

void UFractalVerseSubsystem::ForgetShipObject(uint32 ObjectId)
{
    TArray<FName> Removed;
    for(const auto& Pair:ResidentShips) if(Pair.Value==ObjectId) Removed.Add(Pair.Key);
    for(FName Principal:Removed) {FlightGate.Revoke(Principal); ControlledShips.Remove(Principal); ResidentShips.Remove(Principal); ManualActive.Remove(Principal);}
}

bool UFractalVerseSubsystem::ShipCommand(FName Principal,FName Action)
{
    if(Role!=EFractalVerseRole::Server || !bReady || !bPersistenceReady) return false;
    FFractalVerseShipView View; if(!ReadShip(Principal,View)) return false;
    auto* Simulation=Sim::GetSim(); auto* Vessel=Simulation?Simulation->FindShipByObjID(View.ObjectId):nullptr;
    if(!Vessel || !Simulation->HasSimulationAuthority()) return false;
    if(Action==TEXT("IA_FireSecondary")) {Vessel->FireSecondary();return true;}
    static const TSet<FName> Targets={TEXT("SSW_TargetTracking"),TEXT("IA_DropWeaponTarget"),TEXT("IA_TargetNearest"),
        TEXT("IA_TargetHostile"),TEXT("IA_PreviousTarget"),TEXT("IA_NextTarget")};
    static const TSet<FName> Sensors={TEXT("IA_EMCONUp"),TEXT("IA_EMCONDown"),TEXT("IA_SensorRangeUp"),
        TEXT("IA_SensorRangeDown"),TEXT("IA_SensorGroundMode"),TEXT("IA_SensorMode")};
    if(Targets.Contains(Action)) {SSWNetworkShipControls::Target(*Vessel,Action);return true;}
    if(Sensors.Contains(Action)) {SSWNetworkShipControls::SensorCommand(*Vessel,Action);return true;}
    return false;
}

bool UFractalVerseSubsystem::EnsureFlightWorld(FName System,FName RegionName)
{
    FString Assigned;
    if (FParse::Value(FCommandLine::Get(), TEXT("FractalVerseRegion="), Assigned) &&
        (Assigned.IsEmpty() || RegionName != FName(*Assigned))) return false;
    auto* Instance=GetGameInstance(); auto* World=GetWorld();
    if(Role!=EFractalVerseRole::Server || !World || !Instance) return false;
    auto* State=World->GetGameState<ASSWSessionGameState>();
    auto* Runtime=Instance->GetSubsystem<USSWRuntimeSubsystem>();
    auto* Environment=Instance->GetSubsystem<UStarshatterEnvironmentSubsystem>();
    if(!State || !Runtime || !Environment) return false;
    if (FlightWorld)
    {
        auto* Existing = Sim::GetSim();
        return Existing && Existing->GetMission() == FlightWorld.Get() &&
            FindFractalRegion(Existing, System, RegionName) != nullptr;
    }
    Runtime->StartRuntime();
    auto* Simulation=Sim::GetSim(); if(!Simulation || Simulation->GetMission()) return false;
    Environment->BuildSimRegionsForSim(Simulation);
    auto* Region = FindFractalRegion(Simulation, System, RegionName);
    if (!Region) return false;
    FlightWorld=MakeShared<Mission>(); FlightWorld->SetName("FractalVerse Live Universe");
    FlightWorld->SetSystem(TCHAR_TO_UTF8(*System.ToString())); FlightWorld->SetRegion(Region->GetName());
#if UE_SERVER && UE_BUILD_DEVELOPMENT
    if(OfflineHighland::Enabled() && !OfflineHighland::Load(Instance,*FlightWorld,Directory,RegionName))return false;
#endif
    FlightWorld->SetOK(true); Simulation->LoadMission(FlightWorld.Get(),false); Simulation->ActivateRegion(Region);
    Simulation->SetNetworkWorld(World); State->BindSimulation(*Simulation);
#if UE_SERVER && UE_BUILD_DEVELOPMENT
    if(OfflineHighland::Enabled())Simulation->ExecMission();
#endif
    // Each controller receives its own system, sector and origin. The first pilot
    // must never select the map for later arrivals.
    State->ArenaRadius=0;
    Simulation->OnShipRetired.AddUObject(this,&UFractalVerseSubsystem::PlayerShipRetired);
    State->bMissionStartReady=true; State->ForceNetUpdate();
    UE_LOG(LogTemp,Display,TEXT("[FractalVerseShips] Native flight world ready: %s / %s"),*System.ToString(),*RegionName.ToString());
    return true;
}
bool UFractalVerseSubsystem::ProvisionShip(FName Principal,FFractalVerseShipView& View)
{
    View=FFractalVerseShipView();
    if(Role!=EFractalVerseRole::Server || !bReady || !bPersistenceReady || Principal.IsNone()) return false;
    if(!OwnsPilot(Principal)) return false;
    if(ReadShip(Principal,View)) return true;
    if(const auto* Id=ResidentShips.Find(Principal))
        if(BindShip(Principal,*Id)) return ReadShip(Principal,View);
    const auto* Pilot=Authority.Read().Pilots.Find(Principal); if(!Pilot) return false;
    FFractalVersePlayerShip Plan; FString Reason;
    if(const auto* Saved=Authority.Read().PlayerShips.Find(Principal)) Plan=*Saved;
    else if(!FFractalVerseShipProvisioning::Plan(*Pilot,ControlledShips.Num(),Plan,Reason))
    {
        if(ProvisionErrors.FindRef(Principal)!=Reason) {ProvisionErrors.Add(Principal,Reason);UE_LOG(LogTemp,Display,TEXT("[FractalVerseShips] Provisioning deferred: %s"),*Reason);}
        return false;
    }
    if(!FFractalVerseShipProvisioning::Validate(Plan) || Plan.bDestroyed || Plan.Hull.bLost ||
        !EnsureFlightWorld(Plan.System,Plan.Region)) return false;
    auto* Design=ShipDesignRegistry::FindLegacy(Plan.Hull.Design); if(!Design) return false;
    if(!Plan.Hull.LoadoutStations.IsEmpty() && Plan.Hull.LoadoutStations.Num()!=Design->hardpoints.size()) return false;
    auto* Simulation=Sim::GetSim();
    const FFractalVerseWorld Before=Authority.Read();
    auto* NativeRegion=FindFractalRegion(Simulation,Plan.System,Plan.Region); if(!NativeRegion) return false;
    Ship* Vessel=Simulation->CreateShip(TCHAR_TO_UTF8(*Plan.Hull.Name),"",Design,NativeRegion->GetName(),
        Plan.Position,Plan.IFF,0,Plan.Hull.LoadoutStations.IsEmpty()?nullptr:Plan.Hull.LoadoutStations.GetData(),Plan.Hull.HullId);
    if(!Vessel) return false;
    Vessel->SetFlightPhase(EOPSMode::ACTIVE); Vessel->SetNetworkPilot(true); Vessel->SetVelocity(Plan.Velocity);
    Camera Pose; Pose.MoveTo(Plan.Position); Pose.SetOrientation(FVector::CrossProduct(Plan.Up,Plan.Heading),Plan.Up,Plan.Heading); Vessel->CloneCam(Pose);
    if(Plan.Hull.bHasCondition) FOwnedHullCondition::Apply(*Vessel,Plan.Hull);
    else FOwnedHullCondition::ApplyPristine(*Vessel);
    if(!BindShip(Principal,Vessel->GetObjID())) {Simulation->DestroyShip(Vessel);return false;}
    Authority.World.PlayerShips.Add(Principal,Plan); ++Authority.World.Revision;
    if(!Save()) {ReleaseShip(Principal);Simulation->DestroyShip(Vessel);FString RestoreReason;Authority.Restore(Before,RestoreReason);return false;}
    ProvisionErrors.Remove(Principal);
    UE_LOG(LogTemp,Display,TEXT("[FractalVerseShips] Provisioned server hull %s object=%u design=%s"),
        *Plan.Hull.HullId.ToString(),Vessel->GetObjID(),*Plan.Hull.Design.ToString());
#if !UE_BUILD_SHIPPING
    if(FParse::Param(FCommandLine::Get(),TEXT("FractalVerseFlightProbe")))
    {
        if(auto* TargetDesign=ShipDesignRegistry::FindLegacy(FName(TEXT("TargetDrone"))))
            if(auto* Target=Simulation->CreateShip("FractalVerse probe target","",TargetDesign,NativeRegion->GetName(),
                Plan.Position+Plan.Heading*1500.,Plan.IFF==2?1:2,0,nullptr))
            { Target->SetFlightPhase(EOPSMode::ACTIVE); Target->SetNetworkPilot(true); Target->SetManualThrottle(0); Target->MoveTo(Plan.Position+Plan.Heading*1500.); Target->SetVelocity(FVector::ZeroVector); Vessel->LockTarget(Target); }
    }
#endif
    return ReadShip(Principal,View);
}
void UFractalVerseSubsystem::UpdateMiningSurvey(const FJsonObject& Frame)
{
    const FString World=Frame.GetStringField(TEXT("worldId"));
    if (World!=SurveyWorld) { OreHolds.Reset(); SurveyFields.Reset(); }
    SurveyWorld=World;
    SurveyVersion=Frame.GetStringField(TEXT("catalogVersion"));
    SurveyDay=int64(Frame.GetNumberField(TEXT("asteroidDay")));
    for (const auto& Body:Frame.GetObjectField(TEXT("system"))->GetArrayField(TEXT("bodies")))
        for (const auto& Entry:Body->AsObject()->GetArrayField(TEXT("regions")))
        {
            const TSharedPtr<FJsonObject>* Field=nullptr;
            if (Entry->AsObject()->TryGetObjectField(TEXT("asteroidField"),Field))
                SurveyFields.Add(Entry->AsObject()->GetStringField(TEXT("name")),(*Field)->GetStringField(TEXT("id")));
        }
}

void UFractalVerseSubsystem::ReadOreHold(FName Principal,Ship& Vessel)
{
    auto* Economy=GetGameInstance()->GetSubsystem<UEconomyServiceSubsystem>();
    const FGuid Hull=Vessel.GetHullId();
    if (!Economy || !Hull.IsValid() || !Economy->IsReady()) return;
    auto& State=OreHolds.FindOrAdd(Hull);
    if (State.Pending || State.NextRead>FPlatformTime::Seconds()) return;
    State.Pending=true;
    State.NextRead=FPlatformTime::Seconds()+1.;
    const FString World=Economy->Status().WorldId;
    const FString Hold=TEXT("Ship/")+Hull.ToString(EGuidFormats::Digits);
    auto Request=MakeShared<FJsonObject>();
    Request->SetStringField(TEXT("worldId"),World);
    Request->SetStringField(TEXT("action"),TEXT("mining_hold"));
    Request->SetStringField(TEXT("actor"),Principal.ToString());
    Request->SetStringField(TEXT("hold"),Hold);
    FString Error;
    if (!Economy->Command(Request,[Weak=TWeakObjectPtr<UFractalVerseSubsystem>(this),Principal,Hull,Hold,World]
        (bool Ok,TSharedPtr<FJsonObject> Reply,const FString&)
    {
        auto* Self=Weak.Get();
        if (!Self || (!Self->SurveyWorld.IsEmpty() && Self->SurveyWorld!=World)) return;
        auto* Local=Self->OreHolds.Find(Hull);
        if (!Local) return;
        Local->Pending=false;
        if (!Ok || !Reply || Reply->GetStringField(TEXT("worldId"))!=World) return;
        const auto Inv=Reply->GetObjectField(TEXT("inventory"));
        if (!Inv || Inv->GetStringField(TEXT("hold"))!=Hold) return;
        auto* Simulation=Sim::GetSim();
        auto* ShipPtr=Simulation?Simulation->FindShipByObjID(Self->ControlledShips.FindRef(Principal)):nullptr;
        if (!ShipPtr || ShipPtr->GetHullId()!=Hull) return;
        if (!RegionalBelt::RestoreHold(*ShipPtr,*Inv,Hold,Principal.ToString())) return;
        Local->Version=int64(Inv->GetNumberField(TEXT("version")));
    },Error)) State.Pending=false;
}

void UFractalVerseSubsystem::MineContact(Ship& Miner,Asteroid& Rock,double Tonnes,FName Crystal)
{
    if (Role!=EFractalVerseRole::Server || !Miner.GetRegion() || !Miner.GetRegion()->GetSystem() ||
        !Miner.Design() || !FMath::IsFinite(Tonnes) || Tonnes<=0. || Rock.GetOreScale()<=0.) return;
    const auto* Pilot=ControlledShips.FindKey(Miner.GetObjID());
    const FGuid Hull=Miner.GetHullId();
    if (!Pilot || !Hull.IsValid()) return;
    const FName Principal=*Pilot;
    auto* Economy=GetGameInstance()->GetSubsystem<UEconomyServiceSubsystem>();
    const FString Region=UTF8_TO_TCHAR(Miner.GetRegion()->GetName());
    const FString* Field=SurveyFields.Find(Region);
    if (!Field || !Economy || !Economy->IsReady() || SurveyWorld!=Economy->Status().WorldId) return;
    const FString Mineral=Rock.GetResource().GetMineralName().ToString();
    if (Miner.GetCargoManifest() && (Miner.GetCargoManifest()->Item!=Mineral || Miner.GetCargoManifest()->Unit!=TEXT("t"))) return;
    const double Capacity=Miner.Design()->CargoCapacity.Tonnes-(Miner.GetCourierPackage()?Miner.GetCourierPackage()->Tonnes:0.);
    if (Miner.GetMinedOreTonnes()>=Capacity) return;
    auto& State=OreHolds.FindOrAdd(Hull);
    if (State.Version<0) { ReadOreHold(Principal,Miner); return; }
    const int32 Index=Rock.GetContactId();
    const FString Contact=*Field+TEXT("/")+FString::FromInt(Index)+TEXT("/")+Crystal.ToString();
    if (State.Contact!=Contact) { State.Contact=Contact; State.Queued=0; }
    State.Queued=FMath::Min(State.Queued+Tonnes,Rock.GetResource().AmountTonnes);
    if (State.Pending || State.NextRead>FPlatformTime::Seconds()) return;
    const FString Hold=TEXT("Ship/")+Hull.ToString(EGuidFormats::Digits);
    const double Fraction=FMath::Pow(Rock.GetOreScale(),3.);
    auto Request=MakeShared<FJsonObject>();
    Request->SetStringField(TEXT("worldId"),SurveyWorld);
    Request->SetStringField(TEXT("id"),FGuid::NewGuid().ToString());
    Request->SetStringField(TEXT("action"),TEXT("mine_to_hold"));
    Request->SetStringField(TEXT("actor"),Principal.ToString());
    Request->SetStringField(TEXT("hold"),Hold);
    Request->SetNumberField(TEXT("holdVersion"),double(State.Version));
    Request->SetStringField(TEXT("fieldId"),*Field);
    Request->SetNumberField(TEXT("rock"),Index);
    Request->SetStringField(TEXT("catalogVersion"),SurveyVersion);
    Request->SetNumberField(TEXT("asteroidDay"),double(SurveyDay));
    Request->SetStringField(TEXT("region"),Region);
    Request->SetStringField(TEXT("system"),UTF8_TO_TCHAR(Miner.GetRegion()->GetSystem()->GetName()));
    Request->SetStringField(TEXT("mineral"),Mineral);
    Request->SetNumberField(TEXT("capacityTonnes"),Capacity);
    Request->SetNumberField(TEXT("surveyTonnes"),Rock.GetResource().AmountTonnes/Fraction);
    Request->SetNumberField(TEXT("expectedRemaining"),Fraction);
    Request->SetNumberField(TEXT("tonnes"),State.Queued);
    State.Pending=true;
    State.NextRead=FPlatformTime::Seconds()+.5;
    State.Queued=0.;
    FString Error;
    if (!Economy->Command(Request,[Weak=TWeakObjectPtr<UFractalVerseSubsystem>(this),Principal,Hull,Hold,Region,Index,Crystal,Mineral,World=SurveyWorld]
        (bool Ok,TSharedPtr<FJsonObject> Reply,const FString&)
    {
        auto* Self=Weak.Get();
        if (!Self || Self->SurveyWorld!=World) return;
        auto* Local=Self->OreHolds.Find(Hull);
        if (!Local) return;
        Local->Pending=false;
        const int64 Expected=Local->Version+1;
        Local->Version=-1;
        if (!Ok || !Reply || Reply->GetStringField(TEXT("worldId"))!=World) return;
        const auto Inv=Reply->GetObjectField(TEXT("inventory"));
        if (!Inv || Inv->GetStringField(TEXT("hold"))!=Hold || Inv->GetStringField(TEXT("mineral"))!=Mineral || Inv->GetNumberField(TEXT("version"))!=double(Expected)) return;
        auto* Simulation=Sim::GetSim();
        auto* ShipPtr=Simulation?Simulation->FindShipByObjID(Self->ControlledShips.FindRef(Principal)):nullptr;
        if (!ShipPtr || ShipPtr->GetHullId()!=Hull) return;
        const double Accepted=Reply->GetNumberField(TEXT("acceptedTonnes"));
        const double Delta=Inv->GetNumberField(TEXT("tonnes"))-ShipPtr->GetMinedOreTonnes();
        if (!FMath::IsNearlyEqual(Delta,Accepted,1.e-7) || !RegionalBelt::RestoreHold(*ShipPtr,*Inv,Hold,Principal.ToString())) return;
        Local->Version=Expected;
        FMiningCrystalService::RecordExtraction(Simulation->GetEconomy(),ShipPtr->GetCargoInventoryKey(),Crystal,Accepted);
        if (auto* Where=ShipPtr->GetRegion(); Where && Region==UTF8_TO_TCHAR(Where->GetName()))
            for (ListIter<Asteroid> It=Where->GetRoids(); ++It;)
                if (It.value() && It->GetContactId()==Index && It->GetOreScale()>0.)
                {
                    const double Left=Reply->GetNumberField(TEXT("remaining"));
                    const double Ratio=Left/FMath::Pow(It->GetOreScale(),3.);
                    if (Ratio<1.) It->ExtractOre(It->GetResource().AmountTonnes*(1.-Ratio));
                    break;
                }
    },Error)) State.Pending=false;
}

void UFractalVerseSubsystem::CapturePlayerShips()
{
    auto* Simulation=Sim::GetSim(); if(!Simulation || !Simulation->HasSimulationAuthority()) return;
    for(const auto& Pair:ResidentShips)
    {
        auto* Record=Authority.World.PlayerShips.Find(Pair.Key); auto* Vessel=Simulation->FindShipByObjID(Pair.Value);
        if(!Record || !Vessel) continue;
        // During transfer keep the last complete region and its local motion together.
        if (FFractalVerseShipProvisioning::CaptureLocation(*Record, Vessel->GetRegion()))
        {
            Record->Position=Vessel->GetLocation(); Record->Velocity=Vessel->GetVelocity();
            Record->Heading=Vessel->GetHeading(); Record->Up=Vessel->GetCam().vup();
        }
        FOwnedHullCondition::Capture(*Vessel,Record->Hull); Record->bDestroyed=Vessel->IsDead() || Vessel->IsDying();
        if(Record->bDestroyed) Record->Hull.bLost=true;
    }
}

void UFractalVerseSubsystem::PlayerShipRetired(const Ship& Vessel,const SimRegion&)
{
#if UE_SERVER
    if (RegionalFleet) RegionalFleet->Retired(Vessel);
#endif
    CapturePlayerShips();
    // Retirement is not always destruction (unload/transfer). Do not grant replacements.
    for(const auto& Pair:ResidentShips) if(Pair.Value==Vessel.GetObjID())
        if(auto* Record=Authority.World.PlayerShips.Find(Pair.Key))
        {Record->bDestroyed=Vessel.IsDead() || Vessel.IsDying(); if(Record->bDestroyed) Record->Hull.bLost=true;}
    ForgetShipObject(Vessel.GetObjID());
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "OrbitalRegion.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFractalVerseMultiSystemTest,"Starshatter.FractalVerse.Ships.ConcurrentSystems",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFractalVerseMultiSystemTest::RunTest(const FString&)
{
    TUniquePtr<Sim> Owned;
    if (!Sim::GetSim()) Owned = MakeUnique<Sim>(nullptr);
    Sim* Simulation = Sim::GetSim();
    if (!TestNotNull(TEXT("Simulation available"), Simulation)) return false;
    auto* Previous = Simulation->GetActiveRegion();
    StarSystem Janus("Janus", FVector::ZeroVector), Solus("Solus", FVector(1,0,0));
    OrbitalRegion First(&Janus, "FV-Janek", 0,100000,1), Second(&Solus, "FV-Trellis", 0,100000,1);
    SimRegion A(Simulation, &First), B(Simulation, &Second);
    auto& Regions = Simulation->GetRegions();
    Regions.append(&A);
    Regions.append(&B);
    ON_SCOPE_EXIT { Regions.remove(&B); Regions.remove(&A); };
    TestTrue(TEXT("First pilot in Janus"),FindFractalRegion(Simulation,TEXT("Janus"),TEXT("FV-Janek")) == &A);
    TestTrue(TEXT("Second pilot in Solus"),FindFractalRegion(Simulation,TEXT("Solus"),TEXT("FV-Trellis")) == &B);
    TestNull(TEXT("Reject mismatched save fields"),FindFractalRegion(Simulation,TEXT("Janus"),TEXT("FV-Trellis")));
    TestTrue(TEXT("First region still resident"),FindFractalRegion(Simulation,TEXT("Janus"),TEXT("FV-Janek")) == &A);
    TestTrue(TEXT("Lookup never switches the shared camera"),Simulation->GetActiveRegion() == Previous);
    return true;
}
#endif
