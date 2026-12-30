#include "GalaxyTrafficSubsystem.h"
#include "TrafficThreat.h"
#include "EconomyAuthority.h"
#include "EconomyOwnership.h"
#include "EconomyServiceSubsystem.h"
#include "HAL/PlatformProcess.h"
#include "GeneratedShipNames.h"
#include "FractalVerseSubsystem.h"
#include "Galaxy.h"
#include "ProductionCatalog.h"
#include "DynamicMissionAI.h"
#include "AgentAI.h"
#include "PlayerCharacter.h"
#include "SSWGameInstance.h"
#include "CargoCatalogSubsystem.h"
#include "JsonObjectConverter.h"
#include "StarshatterPlayerSubsystem.h"
#include "SSWRuntimeSubsystem.h"
#include "OfflineCutsceneExport.h"
#include "EconomyRuntime.h"
#include "SimDataEvents.h"
#include "ManufacturingAI.h"
#include "Async/Async.h"
#include "Sim.h"
#include "Ship.h"
#include "ShipDesign.h"
#include "Terrain.h"
#include "../../../EconomyServer/include/ssw/freight_identity.hpp"
#include "ShipDesignRegistry.h"
#include "SimRegion.h"
#include "StarSystem.h"
#include "OrbitalRegion.h"
#include "CombatGroupRegistry.h"
#include "CombatGroup.h"
#include "CombatUnit.h"
#include "Campaign.h"
#include "RepairAI.h"
#include "StationServices.h"
#include "Misc/SecureHash.h"
#include "Asteroid.h"
#include "Instruction.h"
#include "Weapon.h"
#include "WeaponGroup.h"
#include "WaypointArrival.h"
#include "TransportAI.h"
#include "Starshatter.h"
#include "Mission.h"
#include "Game.h"
#include "Engine/World.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
FString RepairHaulProfile(UStarshatterPlayerSubsystem& Players)
{
    return Players.GetSlotName()+TEXT("/")+Players.GetActiveSavedPlayerSlot()+
        FString::Printf(TEXT("/%d/%lld"),Players.GetUserIndex(),Players.GetPlayerInfo().CreateTime);
}
bool IsRepairHaulOffer(const FGalaxyTrafficJourney& Trip,const FS_PlayerGameInfo& Info,
    const FCampaignFleetState& Fleet,int32 Faction)
{
    if (!Trip.IsCargo() || Trip.bReturning ||
        (Trip.Phase!=EGalaxyTrafficPhase::Waiting && Trip.Phase!=EGalaxyTrafficPhase::Loading) ||
        (Info.RepairEscort.IsActive() && Info.RepairEscort.JourneyId==Trip.Id))
        return false;
    const auto* Depot=Info.Economy.Inventories.Find(Trip.DestinationInventory);
    return Depot && Trip.DestinationInventory==RepairAI::Depot(Fleet,Faction,Depot->System);
}
FName NodeKey(FName System,FName Region){return FName(*(System.ToString()+TEXT("/")+Region.ToString()));}
bool LocalFreightLeg(const FGalaxyTrafficJourney& Job)
{
    return !Job.bPatrol && Job.IsCargo() && Job.ServerRoute.Num()==2 &&
        Job.ServerRoute[0].ToString().Contains(TEXT("/")) && Job.ServerRoute[1].ToString().Contains(TEXT("/"));
}

void ApplyFreightIdentity(FGalaxyTrafficJourney& Job)
{
    if (!Job.Id.IsValid() || Job.bPatrol || !Job.IsCargo()) return;
    if (Job.HullId.IsValid() && !Job.ShipName.IsEmpty()) return;
    const auto Identity=ssw::freight::for_journey(TCHAR_TO_UTF8(*Job.Id.ToString(EGuidFormats::Digits)));
    FGuid::ParseExact(UTF8_TO_TCHAR(Identity.hull.c_str()),EGuidFormats::Digits,Job.HullId);
    Job.ShipName=UTF8_TO_TCHAR(Identity.name.c_str());
}

// Map the two local mining legs to their physical sectors. Warehouse names
// denote a planet's orbital region, not an additional jump-gate destination.
bool BindLocalFreight(FGalaxyTrafficJourney& Job,const TMap<FName,FGalaxyTrafficSector>& Graph)
{
    if (!LocalFreightLeg(Job)) return false;
    FString A=Job.ServerRoute[0].ToString(),B=Job.ServerRoute[1].ToString();
    B.RemoveFromEnd(TEXT(" Orbital Warehouse"));
    const auto* From=Graph.Find(FName(*A));
    const auto* To=Graph.Find(FName(*B));
    if (!From || !To || From->System!=To->System || To->bSurface) return false;
    Job.Route={From->Id,To->Id};
    // The universe service uses 120 seconds for surface lift and 180 for transfer.
    Job.RouteIndex=Job.Phase==EGalaxyTrafficPhase::Traveling && Job.Remaining<=(From->bSurface?60.:90.) ? 1 : 0;
    Job.CurrentSector=Job.Route[Job.RouteIndex];
    Job.Origin=FName(*(Job.CurrentSector.ToString()+TEXT("/TransitA")));
    Job.Destination=FName(*(Job.CurrentSector.ToString()+TEXT("/TransitB")));
    return true;
}

// Both the scene graph and the headless graph must enter a neighboring
// system through its actual destination region. Preserve local travel.
void ConnectTrafficSectors(TMap<FName,FGalaxyTrafficSector>& Sectors, const TMap<FName,StarSystem*>& Systems)
{
    TMap<FName,TArray<FName>> Local;
    TMap<FName,FName> Regions;
    for (const auto& Pair : Sectors)
    {
        const auto& Node = Pair.Value;
        Local.FindOrAdd(Node.System).Add(Pair.Key);
        if (Node.bSurface) continue;
        if (Regions.Contains(Node.Region)) Regions[Node.Region] = NAME_None;
        else Regions.Add(Node.Region, Pair.Key);
    }
    for (auto& Pair : Sectors)
    {
        auto& Node = Pair.Value;
        Node.Neighbors = Local.FindChecked(Node.System);
        Node.Neighbors.Remove(Pair.Key);
        StarSystem* System = Systems.FindRef(Node.System);
        if (!System || Node.bSurface || Regions.FindRef(Node.Region) != Pair.Key) continue;
        OrbitalRegion* Origin = System->FindRegion(TCHAR_TO_UTF8(*Node.Region.ToString()));
        if (!Origin) continue;
        for (ListIter<Text> Link = Origin->GetLinks(); ++Link;)
        {
            const FName Target = Regions.FindRef(FName(UTF8_TO_TCHAR(Link.value()->data())));
            if (!Target.IsNone() && Target != Pair.Key) Node.Neighbors.AddUnique(Target);
        }
    }
}
// Only a short, uninterrupted ballistic handoff. Never advance through an obstacle.
FVector PatrolWakePoint(const FVector& Start,const FVector& Velocity,uint32 ElapsedMs,
    double Radius,const TArray<TPair<FVector,double>>& Obstacles)
{
    if (!ElapsedMs || ElapsedMs>5000 || Start.ContainsNaN() || Velocity.ContainsNaN()) return Start;
    const FVector End=Start+Velocity*(ElapsedMs*.001);
    if (End.ContainsNaN() || FVector::DistSquared(End,Start)>25.e6) return Start;
    for (const auto& Obstacle:Obstacles)
        if (Obstacle.Key.ContainsNaN() || !FMath::IsFinite(Obstacle.Value) || Obstacle.Value<0. ||
            FMath::PointDistToSegmentSquared(Obstacle.Key,Start,End)<FMath::Square(Radius+Obstacle.Value+500.))
            return Start;
    return End;
}

bool Observed(Sim& Simulation,Ship& Craft)
{
    if(Craft.GetRegion()==Simulation.GetActiveRegion())return true;
    // Keep an active interception simulated even after the observer jumps.
    // Never use camera visibility to settle a journey or remove a live target.
    if (SSWTrafficThreat::NeedsSimulation(Craft)) return true;
    if(auto* Region=Craft.GetRegion())for(ListIter<Ship> Ships=Region->GetShips();++Ships;)
        if(Ships->HasNetworkPilot() || Ships.value()==Simulation.GetPlayerShip())return true;
    return false;
}
// Packaged FNames can retain the casing of a texture ("dante") rather
// than that of its region ("Dante"). Compare identities before spawning.
SimRegion* TrafficRegion(Sim& Simulation, FName System, FName Region)
{
    const auto Matches=[System,Region](SimRegion* Candidate)
    {
        return Candidate && Candidate->GetSystem() &&
            FName(UTF8_TO_TCHAR(Candidate->GetName()))==Region &&
            FName(UTF8_TO_TCHAR(Candidate->GetSystem()->GetName()))==System;
    };
    if (auto* Active=Simulation.GetActiveRegion(); Matches(Active)) return Active;
    for (ListIter<SimRegion> It=Simulation.GetRegions(); ++It;)
        if (Matches(It.value())) return It.value();
    return nullptr;
}

Ship* StationAt(Sim& Simulation,const FGalaxyTrafficEndpoint& Endpoint)
{
    if(Endpoint.Station.IsNone())return nullptr;
    auto* Region=TrafficRegion(Simulation,Endpoint.System,Endpoint.Region);
    if (!Region) return nullptr;
    auto* Station=Region->FindShip(TCHAR_TO_UTF8(*Endpoint.Station.ToString()));
    return Station && !Station->IsDead() && !Station->IsDying()?Station:nullptr;
}

CombatGroup* FleetOf(const Ship& Craft)
{
    auto* Unit = Craft.GetCombatUnit();
    auto* Group = Unit ? Unit->GetCombatGroup() : nullptr;
    while (Group && Group->GetType() != ECOMBATGROUP_TYPE::FLEET)
        Group = Group->GetParent();
    return Group;
}
}
bool UGalaxyTrafficSubsystem::LoadEconomyCatalogs()
{
    TMap<FName,FSSWProductionFacility> NewFacilities;TMap<FName,FSSWProductionRecipe> NewRecipes;TArray<FBackgroundMine> NewMines;
    const auto Load=[](const TCHAR* File,TArray<TSharedPtr<FJsonValue>>& Rows)
    {FString Text;return FFileHelper::LoadFileToString(Text,*(FPaths::ProjectContentDir()/File)) && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Rows);};
    FString CatalogError;if(!SSWProductionCatalog::Reload(CatalogError)){UE_LOG(LogTemp,Error,TEXT("%s"),*CatalogError);return false;}
    NewFacilities=SSWProductionCatalog::Facilities();NewRecipes=SSWProductionCatalog::Recipes();TArray<TSharedPtr<FJsonValue>> Rows;
    Rows.Reset();if(!Load(TEXT("GameData/Cargo/background_mining.json"),Rows))return false;
    for(const auto& Value:Rows){const auto O=Value->AsObject();if(!O)return false;FBackgroundMine Mine;FString Id,System,Region,Item;
        if(!O->TryGetStringField(TEXT("Id"),Id) || !O->TryGetStringField(TEXT("System"),System) || !O->TryGetStringField(TEXT("Region"),Region) || !O->TryGetStringField(TEXT("Item"),Item) ||
            !O->TryGetNumberField(TEXT("ReserveTonnes"),Mine.Reserve) || !O->TryGetNumberField(TEXT("RateTonnesPerSecond"),Mine.Rate) || !O->TryGetNumberField(TEXT("StorageTonnes"),Mine.Capacity))return false;
        if(Id.IsEmpty() || System.IsEmpty() || Region.IsEmpty() || Item.IsEmpty() || !FMath::IsFinite(Mine.Reserve) || Mine.Reserve<=0 || !FMath::IsFinite(Mine.Rate) || Mine.Rate<=0 || !FMath::IsFinite(Mine.Capacity) || Mine.Capacity<=0)return false;
        Mine.Id=FName(*Id);Mine.System=FName(*System);Mine.Region=FName(*Region);Mine.Item=DataTableUtils::MakeValidName(Item);FString SurfaceRegion;if(O->TryGetStringField(TEXT("SurfaceRegion"),SurfaceRegion))Mine.SurfaceRegion=FName(*SurfaceRegion);NewMines.Add(Mine);}
    for(const auto& Pair:NewFacilities)if(!NewRecipes.Contains(Pair.Value.Recipe))return false;
    Facilities=MoveTemp(NewFacilities);Recipes=MoveTemp(NewRecipes);Mines=MoveTemp(NewMines);bCatalogsLoaded=true;
    UE_LOG(LogTemp,Display,TEXT("[Economy] Native catalogs: %d facilities, %d recipes, %d background mining crews. No level actors required."),Facilities.Num(),Recipes.Num(),Mines.Num());return true;
}
void UGalaxyTrafficSubsystem::TickEconomy(FEconomyState& State,double Seconds,int64 Now)
{
    if(!SSWEconomyAuthority::MayAdvanceLocally())return;
    auto* Catalog=GetGameInstance()->GetSubsystem<UCargoCatalogSubsystem>();
    if(Catalog)FEconomyRuntime::InitializeMarkets(State,*Catalog);
    if(!bCatalogsLoaded || !FMath::IsFinite(Seconds) || Seconds<=0)return;
    State.EconomyClockSeconds+=Seconds;const double NowClock=State.EconomyClockSeconds;
    if(IsTransactionPending()){PumpEconomyRequests();return;}
    bool GroundChanged=BoundEconomy!=&State || GroundFactoryCount!=State.GroundFactories.Num();
    if(!GroundChanged && bEconomyChanged)for(const auto& Pair:State.GroundFactories)if(!Facilities.Contains(Pair.Key)){GroundChanged=true;break;}
    if(GroundChanged)
    {
        BoundEconomy=&State;GroundFactoryCount=State.GroundFactories.Num();SSWProductionCatalog::RestoreGround(State);
        for(const auto& Pair:State.GroundFactories)
        {FSSWProductionFacility Site;if(SSWProductionCatalog::ResolveGround(Pair.Value,Site))Facilities.Add(Pair.Key,MoveTemp(Site));}
        for(auto It=Facilities.CreateIterator();It;++It)
            if(It.Key().ToString().StartsWith(TEXT("Ground/")) && !State.GroundFactories.Contains(It.Key()))It.RemoveCurrent();
        EconomyController.WakeProduction();
    }
    const auto* ActivePlayers=GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();
    const bool LocalWorker=!IsRunningCommandlet() && GetWorld() && ActivePlayers && ActivePlayers->HasLoaded() &&
        &ActivePlayers->GetPlayerInfo().Economy==&State && UFractalVerseSubsystem::ProcessRole()==EFractalVerseRole::Disabled;
    const auto Due=[NowClock](double At){return At>0 && NowClock>=At;};
    if(LocalWorker && bWorkerInitialized && !bEconomyChanged && !Due(State.NextBackgroundMineAt) && !Due(State.NextRegionalPriceAt) && !Due(WorkerProductionAt))return;
    if(LocalWorker && EconomyWorker && EconomyWorker->IsBusy())return;
    FNativeEconomyInput Input;Input.State=State;Input.Facilities=Facilities;Input.Recipes=Recipes;Input.NowUtc=Now;
    Input.Revision=EconomyMutationRevision;Input.Profile=LocalWorker?EconomyProfileToken():TEXT("Native authority");Input.bInventoryChanged=bEconomyChanged;
    for(auto& Pair:Input.Recipes)Pair.Value.NativeMineralKeys=ManufacturingAI::MineralKeys(Pair.Value);
    for(const auto& Mine:Mines)Input.Mines.Add({Mine.Id,Mine.System,Mine.Region,Mine.Item,Mine.Reserve,Mine.Rate,Mine.Capacity});
    if(Catalog)Catalog->ForEachDefinition([&](FName Id,const FS_CargoCatalogRow& Row){Input.Goods.Add(Id,Row);});
    if(LocalWorker)
    {
        if(!EconomyWorker)EconomyWorker=MakeUnique<FNativeEconomyWorker>();
        const TWeakObjectPtr<UGalaxyTrafficSubsystem> Weak(this);
        EconomyWorker->Submit(MoveTemp(Input),[Weak](){AsyncTask(ENamedThreads::GameThread,[Weak](){if(auto* Owner=Weak.Get())Owner->EconomyWorkerCompleted();});});
    }
    else
    {
        auto Result=FNativeEconomyWorker::Calculate(MoveTemp(Input));WorkerProductionAt=Result.NextProductionAt;
        FNativeEconomyWorker::Commit(MoveTemp(Result),State,EconomyMutationRevision,TEXT("Native authority"));
    }
}
void UGalaxyTrafficSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
    Collection.InitializeDependency<UStarshatterPlayerSubsystem>();
    GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>()->OnPlayerSaveLoaded.AddDynamic(this,&UGalaxyTrafficSubsystem::ProfileLoaded);
    ProductionChangeHandle=FSimDataEvents::Changed().AddWeakLambda(this,[this](const FEconomyState& Changed){
        if(BoundEconomy && BoundEconomy!=&Changed)return;
        ++EconomyMutationRevision;if(bApplyingWorkerResult)return;
        EconomyController.WakeProduction();bEconomyChanged=true;ScheduleManagement();});
    Super::Initialize(Collection);bCatalogsLoaded=LoadEconomyCatalogs();FString Json;TSharedPtr<FJsonObject> Config;
    FString PatrolText;TArray<TSharedPtr<FJsonValue>> PatrolRows;
    if(FFileHelper::LoadFileToString(PatrolText,*(FPaths::ProjectContentDir()/TEXT("GameData/Traffic/patrols.json"))) && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(PatrolText),PatrolRows))
        for(const auto& Value:PatrolRows)if(auto O=Value->AsObject())
        {FString Design;int32 IFF=0;if(O->TryGetStringField(TEXT("Design"),Design) && !Design.IsEmpty() && O->TryGetNumberField(TEXT("IFF"),IFF) && (IFF==1 || IFF==2 || IFF==3))PatrolHulls.Add({FName(*Design),IFF});}

    if(FFileHelper::LoadFileToString(Json,*(FPaths::ProjectContentDir()/TEXT("GameData/Traffic/traffic.json"))) && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json),Config) && Config)
    {
        int32 Number=0;double Seconds=0;
        if(Config->TryGetNumberField(TEXT("ActiveShipBudget"),Number))ActiveBudget=FMath::Clamp(Number,0,8);
        if(Config->TryGetNumberField(TEXT("MaximumJourneys"),Number))MaxJourneys=FMath::Clamp(Number,8,256);
        if(Config->TryGetNumberField(TEXT("ScheduleSeconds"),Seconds) && FMath::IsFinite(Seconds))ScheduleSeconds=FMath::Clamp(Seconds,2.0,120.0);
        if(Config->TryGetNumberField(TEXT("AbstractHopSeconds"),Seconds) && FMath::IsFinite(Seconds))HopSeconds=FMath::Clamp(Seconds,10.0,1800.0);
        if(Config->TryGetNumberField(TEXT("TransferTonnesPerSecond"),Seconds) && FMath::IsFinite(Seconds))TransferTonnesPerSecond=FMath::Clamp(Seconds,.01,100.0);
    }
}
void UGalaxyTrafficSubsystem::Deinitialize()
{
    FlushCriticalOwned();bShuttingDown=true;
    if(auto* Players=GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>())Players->OnPlayerSaveLoaded.RemoveDynamic(this,&UGalaxyTrafficSubsystem::ProfileLoaded);
    const auto Cancel=[](TOptional<FQueuedEconomyRequest>& Request){if(Request.IsSet()){auto Cancelled=MoveTemp(Request.GetValue());Request.Reset();Cancelled.Complete(false,INVTEXT("Economy request cancelled during shutdown. Nothing exchanged."));}};
    while(!PendingCommands.IsEmpty()){const FGuid Id=PendingCommands.CreateConstIterator().Key();CancelQueuedTransaction(Id);}
    if(ActiveCommand.IsSet())RequestQueue.Finish(ActiveCommand->Receipt,false,INVTEXT("Cancelled during shutdown."));
    Cancel(ActiveCommand);
    if(auto* Simulation=Sim::GetSim()){TArray<FGuid> Ids;LiveShips.GetKeys(Ids);for(FGuid Id:Ids)Despawn(*Simulation,Id);}
    if(auto* Simulation=Sim::GetSim()){Simulation->OnMissionUnloading.RemoveAll(this);Simulation->OnShipRetired.RemoveAll(this);}
    EconomyWorker.Reset();
    if(GetWorld())GetWorld()->GetTimerManager().ClearTimer(ManagementTimer);
    FSimDataEvents::Changed().Remove(ProductionChangeHandle);
    LiveShips.Reset();LiveGoals.Reset();PatrolSleep.Reset();Sectors.Reset();Endpoints.Reset();Super::Deinitialize();
}
FName UGalaxyTrafficSubsystem::SectorKey(SimRegion* Region)const
{return Region && Region->GetSystem()?NodeKey(FName(UTF8_TO_TCHAR(Region->GetSystem()->GetName())),FName(UTF8_TO_TCHAR(Region->GetName()))):NAME_None;}
void UGalaxyTrafficSubsystem::DetachLive()
{
    ++EconomySessionEpoch;bWorkerInitialized=false;bEconomyChanged=true;
    if(auto* Simulation=Sim::GetSim()){TArray<FGuid> Ids;LiveShips.GetKeys(Ids);for(FGuid Id:Ids)Despawn(*Simulation,Id);}
    LiveGoals.Reset();PatrolSleep.Reset();LastMission=nullptr;
}
void UGalaxyTrafficSubsystem::BuildGraph(Sim& Simulation)
{
    Simulation.OnShipRetired.RemoveAll(this);
    Simulation.OnShipRetired.AddUObject(this,&UGalaxyTrafficSubsystem::GroundBuildingRetired);
    Simulation.OnMissionUnloading.RemoveAll(this);
    Simulation.OnMissionUnloading.AddUObject(this,&UGalaxyTrafficSubsystem::DetachLive);
    Sectors.Reset();Endpoints.Reset();TMap<FName,StarSystem*> Systems;
    for(ListIter<StarSystem> Iter=Simulation.GetSystemList();++Iter;)
    {
        auto* System=Iter.value();if(!System)continue;const FName SystemId(UTF8_TO_TCHAR(System->GetName()));Systems.Add(SystemId,System);
        for(ListIter<OrbitalRegion> Regions=System->GetAllRegions();++Regions;)
        {
            auto* Region=Regions.value();if(!Region)continue;
            FGalaxyTrafficSector Node;Node.System=SystemId;Node.Region=FName(UTF8_TO_TCHAR(Region->GetName()));Node.Id=NodeKey(Node.System,Node.Region);Node.bSurface=Region->GetType()==Orbital::TERRAIN;Node.Affiliation=System->GetAffiliation();Sectors.Add(Node.Id,Node);
        }
    }
    // Include instantiated regions too: authored surface/mission sectors may not
    // appear in the all-orbits table. Only registered lift routes use airspace.
    for(ListIter<SimRegion> Iter=Simulation.GetRegions();++Iter;)
        if(auto* Region=Iter.value();Region && Region->GetSystem())
        {FGalaxyTrafficSector Node;Node.Id=SectorKey(Region);Node.System=FName(UTF8_TO_TCHAR(Region->GetSystem()->GetName()));Node.Region=FName(UTF8_TO_TCHAR(Region->GetName()));Node.bSurface=Region->IsAirSpace();Node.Affiliation=Region->GetSystem()->GetAffiliation();Sectors.FindOrAdd(Node.Id)=Node;}
    for(const auto& Pair:CombatGroupRegistry::GetAll())
    {
        const auto& Group=Pair.Value;if(Group.System.IsEmpty() || Group.Region.IsEmpty() || !Systems.Contains(FName(*Group.System)))continue;
        const FName Id=NodeKey(FName(*Group.System),FName(*Group.Region));
        if(!Sectors.Contains(Id))
        {FGalaxyTrafficSector Node;Node.Id=Id;Node.System=FName(*Group.System);Node.Region=FName(*Group.Region);
            for(const auto& Unit:Group.Unit)Node.bSurface|=Unit.UnitDesign.Contains(TEXT("Airbase"),ESearchCase::IgnoreCase);
            Node.Affiliation=Systems.FindRef(FName(*Group.System))->GetAffiliation();Sectors.Add(Id,Node);}
    }
    ConnectTrafficSectors(Sectors, Systems);
    for(auto& Pair:Sectors)
    {
        for(int32 Side=0;Side<2;++Side)
        {
            FGalaxyTrafficEndpoint Endpoint;Endpoint.Sector=Pair.Key;Endpoint.System=Pair.Value.System;Endpoint.Region=Pair.Value.Region;Endpoint.bSurface=Pair.Value.bSurface;
            Endpoint.Id=FName(*(Pair.Key.ToString()+(Side?TEXT("/TransitB"):TEXT("/TransitA"))));Endpoint.Location=FVector(Side?28000:-28000,8000,Side?9000:-9000);
            Endpoints.Add(Endpoint.Id,Endpoint);
        }
    }
    for(const auto& Pair:CombatGroupRegistry::GetAll())
    {
        const auto& Group=Pair.Value;const FName Sector=NodeKey(FName(*Group.System),FName(*Group.Region));const auto* Node=Sectors.Find(Sector);if(!Node)continue;
        bool Station=Ship::IsTransferStationName(Group.Name);
        for(const auto& Unit:Group.Unit)
            Station|=Unit.UnitDesign.Contains(TEXT("Station"),ESearchCase::IgnoreCase) || Unit.UnitDesign.Contains(TEXT("Airbase"),ESearchCase::IgnoreCase) || Unit.UnitDesign.Contains(TEXT("Processing"),ESearchCase::IgnoreCase);
        if(!Station)continue;
        FGalaxyTrafficEndpoint Endpoint;Endpoint.Id=FName(*(Sector.ToString()+TEXT("/")+Group.Name));Endpoint.Sector=Sector;Endpoint.System=Node->System;Endpoint.Region=Node->Region;
        Endpoint.Station=FName(*Group.Name);Endpoint.Location=OtherHand(Group.Location);Endpoint.bSurface=Node->bSurface;Endpoint.bPhysical=true;Endpoints.Add(Endpoint.Id,Endpoint);
    }
    for(const auto& Mine:Mines)
    {
        const FName Sector=NodeKey(Mine.System,Mine.Region);
        if(!Sectors.Contains(Sector))continue;
        FGalaxyTrafficEndpoint E;E.Id=FName(*(Sector.ToString()+TEXT("/")+Mine.Region.ToString()));E.Sector=Sector;E.System=Mine.System;E.Region=Mine.Region;E.Station=Mine.Region;
        E.Location=FVector::ZeroVector;E.bPhysical=false;Endpoints.Add(E.Id,E);
    }
    // Discover live stations even if authored only in this mission's element list.
    for(ListIter<SimRegion> Regions=Simulation.GetRegions();++Regions;)
        if(auto* Region=Regions.value())for(ListIter<Ship> Ships=Region->GetShips();++Ships;)
        {
            auto* Station=Ships.value();if(!Station || !Station->IsStatic() || Station->GetFarcaster())continue;
            const FName Sector=SectorKey(Region);const auto* Node=Sectors.Find(Sector);if(!Node)continue;
            FGalaxyTrafficEndpoint Endpoint;Endpoint.Sector=Sector;Endpoint.System=Node->System;Endpoint.Region=Node->Region;Endpoint.Station=FName(UTF8_TO_TCHAR(Station->GetName()));
            Endpoint.Id=FName(*(Sector.ToString()+TEXT("/")+Endpoint.Station.ToString()));Endpoint.Location=Station->GetLocation();Endpoint.bSurface=Node->bSurface;Endpoint.bPhysical=true;Endpoints.Add(Endpoint.Id,Endpoint);
        }
    if(auto* Players=GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();Players && Players->HasLoaded() && Simulation.HasSimulationAuthority() && !Simulation.IsNetworked())
    {
        auto& Economy=Players->GetEconomy();
        for(ListIter<SimRegion> Regions=Simulation.GetRegions();++Regions;)
        {
            auto* Ground=Regions.value();if(!Ground || !Ground->GetSystem() || !Ground->IsAirSpace())continue;
            for(ListIter<Ship> Buildings=Ground->GetShips();++Buildings;)
            {
                const auto* Building=Buildings.value();if(!Building || !Building->Design())continue;
                // Authored moon mining sites already produce through the NPC mine scheduler.
                if (Ground->GetOrbitalRegion() && !Ground->GetOrbitalRegion()->MiningInstallationDesign().IsEmpty() &&
                    FCStringAnsi::Stricmp(Building->GetName(), Ground->GetName()) == 0) continue;
                FGroundFactorySite Site;Site.BuildingDesign=FName(UTF8_TO_TCHAR(Building->Design()->name));
                Site.Facility=UTF8_TO_TCHAR(Building->GetName());Site.System=UTF8_TO_TCHAR(Ground->GetSystem()->GetName());
                Site.Region=UTF8_TO_TCHAR(Ground->GetName());Site.Planet=Site.Region;
                Site.Empire=Building->GetIFF()==1?TEXT("Terellian Alliance"):Building->GetIFF()==2?TEXT("Marakan Hegemony"):Building->GetIFF()==3?TEXT("Dantari"):TEXT("Neutral");
                SSWProductionCatalog::RegisterGround(Economy,Site);
            }
        }
        SSWProductionCatalog::RestoreGround(Economy);
    }
    UE_LOG(LogTemp,Display,TEXT("[GalaxyTraffic] Coverage: %d systems, %d sectors, %d endpoints; active ship budget %d. Surface traffic remains abstract."),Systems.Num(),Sectors.Num(),Endpoints.Num(),ActiveBudget);
}
FVector UGalaxyTrafficSubsystem::Goal(Sim& Simulation,const FGalaxyTrafficEndpoint& Endpoint,Ship& Craft)const
{
    if(!Endpoint.Station.IsNone())
        if(auto* Station=StationAt(Simulation,Endpoint))
        {FVector Berth;if(Station->GetTransferBerth(0,Craft.GetNavigationHullRadius(),Berth))return Berth;}
    return Endpoint.Location;
}
void UGalaxyTrafficSubsystem::ScheduleFleetSupport(Sim& Simulation, FGalaxyTrafficState& Traffic,
    const FGalaxyTrafficSector& Sector)
{
    auto* Region = Simulation.GetActiveRegion();
    if (!Region || Sector.bSurface || Sector.Id != SectorKey(Region))
        return;

    const int64 Now = FDateTime::UtcNow().ToUnixTimestamp();
    for (auto Cooldown = Traffic.MedicalPickupCooldownUtc.CreateIterator(); Cooldown; ++Cooldown)
        if (Cooldown.Value() <= Now)
            Cooldown.RemoveCurrent();

    for (const int32 Faction : {1, 2})
    {
        TArray<Ship*> FleetShips;
        TArray<Ship*> Hospitals;
        for (ListIter<Ship> Ships = Region->GetShips(); ++Ships;)
        {
            auto* Craft = Ships.value();
            if (!Craft || !Craft->Design() || Craft->GetIFF() != Faction || Craft->IsDead() ||
                Craft->IsDying() || !Craft->IsStarship() || Craft->IsStatic())
                continue;
            FleetShips.Add(Craft);
            const ANSICHAR* Medical = Faction == 1 ? "BerentsMedical" : "BaikalMedical";
            if (FCStringAnsi::Stricmp(Craft->Design()->name, Medical) == 0)
                Hospitals.Add(Craft);
        }
        for (const auto* Hospital : Hospitals)
        {
            const auto* Fleet = FleetOf(*Hospital);
            if (!Fleet)
                continue;
            const Ship* Pickup = nullptr;
            double LowestIntegrity = .8;
            for (const auto* Craft : FleetShips)
            {
                if (Craft == Hospital || FleetOf(*Craft) != Fleet || Craft->Design()->integrity <= 0. ||
                    Traffic.MedicalPickupCooldownUtc.Contains(Craft->GetHullId()))
                    continue;
                const double Integrity = Craft->GetIntegrity() / Craft->Design()->integrity;
                if (Integrity < LowestIntegrity)
                {
                    Pickup = Craft;
                    LowestIntegrity = Integrity;
                }
            }
            if (Pickup && TrafficAI::ScheduleSupportMission(Traffic, Sector, EGalaxySupportMission::MedicalEvacuation,
                Faction, MaximumPatrols, Pickup->GetHullId(), Hospital->GetHullId()).IsValid())
                break;
        }
        if (!FleetShips.IsEmpty())
            TrafficAI::ScheduleSupportMission(Traffic, Sector, EGalaxySupportMission::AirborneWarning, Faction, MaximumPatrols);
    }
}

void UGalaxyTrafficSubsystem::Despawn(Sim& Simulation,FGuid Id)
{
    if(const auto* Name=LiveShips.Find(Id))if(auto* Craft=Simulation.FindShip(TCHAR_TO_UTF8(**Name)))
    {
        auto* Players=GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();
        if(Players&&!SSWEconomyAuthority::RequiresService())for(auto& Journey:Players->GetMutablePlayerInfo().Traffic.Journeys)
            if(Journey.Id==Id && Journey.IsCargo() && !Journey.IsFinished())
            {
                const FName System=Craft->GetRegion() && Craft->GetRegion()->GetSystem()?FName(UTF8_TO_TCHAR(Craft->GetRegion()->GetSystem()->GetName())):NAME_None;
                if(!TrafficAI::AbstractCargo(Journey,Simulation.GetEconomy(),System))return;
                break;
            }
        if(Players)for(auto& Journey:Players->GetMutablePlayerInfo().Traffic.Journeys)if(Journey.Id==Id && Journey.bPatrol)
        {
            Journey.PatrolPosition=Craft->GetLocation();Journey.PatrolVelocity=Craft->GetVelocity();Journey.bHasPatrolPosition=true;
            Journey.HullFraction=Craft->Design() && Craft->Design()->integrity>0?FMath::Clamp(Craft->GetIntegrity()/Craft->Design()->integrity,0.0,1.0):0;
            Journey.PatrolAmmo.Reset();for(ListIter<WeaponGroup> G=Craft->GetWeapons();++G;)for(ListIter<Weapon> W=G->GetWeapons();++W;)Journey.PatrolAmmo.Add(W->Ammo());
        }
        Simulation.DestroyShip(Craft);
    }
    LiveShips.Remove(Id);LiveGoals.Remove(Id);LiveArrivals.Remove(Id);
}
void UGalaxyTrafficSubsystem::Realize(Sim& Simulation,FGalaxyTrafficJourney& Job,FEconomyState& Economy)
{
    const bool LocalLeg=LocalFreightLeg(Job);
    if (LocalLeg && (!Simulation.HasSimulationAuthority() || !Job.HullId.IsValid() || Job.ShipName.IsEmpty())) return;
    auto* Players=GetGameInstance()?GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>():nullptr;if(!Players)return;
    const auto& Haul=Players->GetPlayerInfo().RepairHaul;
    if (Haul.IsActive() && Haul.JourneyId==Job.Id && (Haul.ServiceJourney.IsEmpty() || Haul.bPickupConfirmed))
        return;
    int32 Existing=0;for(const auto& Pair:LiveShips)for(const auto& Row:Players->GetPlayerInfo().Traffic.Journeys)if(Row.Id==Pair.Key && Row.bPatrol==Job.bPatrol)++Existing;
    if(Existing>=(Job.bPatrol?PatrolBudget:ActiveBudget) || LiveShips.Contains(Job.Id) || Job.IsFinished())return;
    if(Job.bPatrol && (!Simulation.GetMission() || !TrafficAI::PatrolAllowed(Simulation.GetMission()->IsFreeFlight(),Cast<USSWGameInstance>(GetGameInstance())->IsTrainingTestSession(),Simulation.IsNetworked(),false)))return;
    const auto* Node=Sectors.Find(Job.CurrentSector);if(!Node || (Node->bSurface && !LocalLeg))return;
    auto* Region=TrafficRegion(Simulation,Node->System,Node->Region);if(!Region || Region->IsAirSpace()!=Node->bSurface || SectorKey(Region)!=Node->Id)return;
    bool Visible=Region==Simulation.GetActiveRegion();
    for(ListIter<Ship> Ships=Region->GetShips();++Ships;)Visible|=Ships->HasNetworkPilot();
    if(!Visible)return;
    FName DesignId = Job.bPatrol ? Job.ShipDesign : FName(Job.IsCargo() ? TEXT("IM3500") : TEXT("Courier"));
    if (!Job.bPatrol && Job.DestinationInventory.ToString().StartsWith(TEXT("Fleet Supply/")))
    {
        const auto* Source = Economy.Inventories.Find(Job.SourceInventory);
        const auto* Destination = Economy.Inventories.Find(Job.DestinationInventory);
        if (Job.Item == TEXT("water")) DesignId = TEXT("IM1906");
        else if (Source && Destination && Source->System == Destination->System && Job.Quantity * Job.UnitTonnes <= 48.0)
            DesignId = TEXT("ZodiacCargo");
    }
    if (LocalLeg) DesignId=TEXT("ZodiacCargo");
    ShipDesign* Design = ShipDesignRegistry::FindLegacy(DesignId);
    if (!Design) return;
    const FString LegacyName=(Job.bPatrol?TEXT("Patrol ")+Job.PilotName+TEXT(" "):FString(TEXT("Traffic ")))+Job.Id.ToString(EGuidFormats::Digits).Left(12);
    if(!Job.HullId.IsValid())Job.HullId=FHullRegistry::Allocate();
    if(Job.ShipName.IsEmpty() && !GeneratedNames)
    {
        GeneratedNames=MakeUnique<FGeneratedShipNames>();FString Error;
        if(!GeneratedNames->Load(FPaths::ProjectContentDir()/TEXT("GameData/Ships/generated_ship_names.json"),Error))
        {GeneratedNames.Reset();UE_LOG(LogTemp,Error,TEXT("[Traffic] %s"),*Error);return;}
    }
    if(Job.ShipName.IsEmpty())
    {
        Job.ShipName=GeneratedNames->ForHull(Job.HullId);
        if(Simulation.FindShip(TCHAR_TO_UTF8(*Job.ShipName)))Job.ShipName+=TEXT("-")+Job.HullId.ToString(EGuidFormats::Digits).Left(8);
    }
    const FString Name=Job.ShipName;
    auto* ExistingHull=Simulation.FindShipByHullId(Job.HullId);
    const bool Shared=SSWEconomyAuthority::RequiresService() && Job.IsCargo() && !Job.bPatrol;
    if(!ExistingHull && !Shared)ExistingHull=Simulation.FindShip(TCHAR_TO_UTF8(*LegacyName));
    if(!ExistingHull)ExistingHull=Simulation.FindShip(TCHAR_TO_UTF8(*Name));
    if(Shared && ExistingHull && ExistingHull->GetHullId()!=Job.HullId)return;
    if(auto* Restored=ExistingHull)
    {
        if(Restored!=Simulation.GetPlayerShip() && !Restored->HasNetworkPilot() && Restored->Design()==Design && Restored->GetRegion()==Region && !Restored->IsDead() && !Restored->IsDying())
        {Job.HullId=Restored->GetHullId();Restored->SetName(TCHAR_TO_UTF8(*Name));PatrolSleep.Remove(Job.Id);LiveShips.Add(Job.Id,Name);}
        return; // A checkpoint-owned ship is never duplicated or reset to spawn condition.
    }
    const auto* From=Endpoints.Find(Job.Origin);if(!From)return;
    const auto* VisibleGoal=Endpoints.Find(Job.Phase==EGalaxyTrafficPhase::Waiting || Job.Phase==EGalaxyTrafficPhase::Loading?Job.Origin:Job.Destination);
    if(!VisibleGoal || (VisibleGoal->bPhysical && !StationAt(Simulation,*VisibleGoal)))return;
    FVector Center=Job.CurrentSector==From->Sector?From->Location:FVector(30000,8000,0);
    if(LocalLeg) Center=FVector::ZeroVector;
    TArray<TPair<FVector,double>> Obstacles;
    for(ListIter<Ship> Ships=Region->GetShips();++Ships;)if(Ships.value())Obstacles.Emplace(Ships->GetLocation(),Ships->GetNavigationHullRadius());
    for(ListIter<Asteroid> Rocks=Region->GetRoids();++Rocks;)if(Rocks.value())Obstacles.Emplace(Rocks->GetLocation(),Rocks->GetRadius());
    FVector Point;bool Safe=false;
    if (Job.bPatrol && Job.bHasPatrolPosition)
    {
        const double Radius=FMath::Max(1000.0,double(Design->radius));
        const auto* Sleep=PatrolSleep.Find(Job.Id);
        const bool Local=Sleep && Sleep->Key==Job.CurrentSector && !SSWEconomyAuthority::RequiresService() &&
            SSWEconomyAuthority::MayAdvanceLocally() && Job.SupportMission==EGalaxySupportMission::None;
        Point=Local ? PatrolWakePoint(Job.PatrolPosition,Job.PatrolVelocity,
            uint32(Game::GetGameTime()-Sleep->Value),Radius,Obstacles) : Job.PatrolPosition;
        Safe=TrafficAI::SafeAnchor(Point,Radius,Obstacles);
    }
    for(int32 Attempt=0;Attempt<12 && !Safe;++Attempt)
    {
        const double Angle=(Attempt+Job.Id.A%12)*PI/6;
        Point=Center+FVector(FMath::Cos(Angle)*18000,5000,FMath::Sin(Angle)*18000);
        if (Node->bSurface)
        {
            auto* Ground=Region->GetTerrain();
            if (!Ground) return;
            const double Floor=Ground->Height(Point.X,Point.Z);
            if (!FMath::IsFinite(Floor)) continue;
            Point.Y=Floor+5000.;
        }
        if(TrafficAI::SafeAnchor(Point,FMath::Max(1000.0,double(Design->radius)),Obstacles) &&
            (!Simulation.GetPlayerShip() || FVector::DistSquared(Point,Simulation.GetPlayerShip()->GetLocation())>FMath::Square(12000.0))) {Safe=true;break;}
    }
    if(!Safe)return;
    auto* Craft=Simulation.CreateShip(TCHAR_TO_UTF8(*Name),TCHAR_TO_UTF8(*FHullRegistry::Number(Job.HullId)),Design,Region->GetName(),OtherHand(Point),Job.bPatrol?Job.PatrolIFF:0,0,nullptr,Job.HullId);
    if(!Craft)return;
    if(Job.bPatrol)
    {
        Craft->SetIntegrity(Design->integrity*Job.HullFraction);if(Job.bHasPatrolPosition)Craft->SetVelocity(Job.PatrolVelocity);
        int32 Index=0;for(ListIter<WeaponGroup> G=Craft->GetWeapons();++G;)for(ListIter<Weapon> W=G->GetWeapons();++W;)if(Job.PatrolAmmo.IsValidIndex(Index))W->SetAmmo(Job.PatrolAmmo[Index++]);
    }

    if(SSWEconomyAuthority::RequiresService())
    {
        SSWFreightManifest::FLoad Load;Load.Item=Job.Item.ToString();Load.Unit=Job.UnitTonnes==1?TEXT("t"):TEXT("units");
        Craft->SetNpcCargoProjection(Job.Hold,MoveTemp(Load));PatrolSleep.Remove(Job.Id);LiveShips.Add(Job.Id,Name);return;
    }
    // Constructor defaults may describe random civilian freight; ambient jobs
    // start empty and only load stock reserved by TrafficAI.
    SSWFreightManifest::FLoad Empty;Craft->SetSimulatedCargo(Empty);
    if(auto* Hold=Economy.Inventories.Find(Craft->GetCargoInventoryKey()))
    {Hold->Items.Reset();Hold->ManifestItems.Reset();Hold->ReservedOutputTonnes=0;}
    if(Job.IsCargo())
    {
        SSWFreightManifest::FLoad Load;Load.Item=Job.Item.ToString();Load.Unit=Job.UnitTonnes==1?TEXT("t"):TEXT("units");
        if(From)Load.Origin=SSWFreightManifest::FEndpoint{From->System.ToString(),From->Region.ToString(),From->Station.ToString(),From->Location};
        if(const auto* To=Endpoints.Find(Job.Destination))Load.Destination=SSWFreightManifest::FEndpoint{To->System.ToString(),To->Region.ToString(),To->Station.ToString(),To->Location};
        Craft->SetSimulatedCargo(Load);const FName NativeHold=Craft->GetCargoInventoryKey();
        if(Job.Hold!=NativeHold)
        {
            const double Aboard=FEconomyLedger::Quantity(Economy,Job.Hold,Job.Item);
            if(Aboard>0 && !FEconomyLedger::Transfer(Economy,FEconomyRuntime::IndustryOwner(),Job.Hold,NativeHold,Job.Item,Aboard)) {Economy.Inventories.Remove(NativeHold);Simulation.DestroyShip(Craft);return;}
            Economy.Inventories.Remove(Job.Hold);Job.Hold=NativeHold;Craft->ApplyCargoInventoryToManifest();
        }
    }
    PatrolSleep.Remove(Job.Id);LiveShips.Add(Job.Id,Name);UE_LOG(LogTemp,Display,TEXT("[GalaxyTraffic] Realized %s in %s (%s)."),*Name,*Job.CurrentSector.ToString(),Job.IsCargo()?TEXT("reserved cargo"):TEXT("local transit"));
}
void UGalaxyTrafficSubsystem::UpdateLive(Sim& Simulation,FGalaxyTrafficState& Traffic,FEconomyState& Economy,double Seconds)
{
    for(auto& Job:Traffic.Journeys)
    {
        const auto* Name=LiveShips.Find(Job.Id);if(!Name)continue;
        auto* Craft=Simulation.FindShip(TCHAR_TO_UTF8(**Name));
        if(!Craft || Craft->IsDead() || Craft->IsDying()) {if(Job.bPatrol){Job.Phase=EGalaxyTrafficPhase::Lost;LiveShips.Remove(Job.Id);}else if(SSWEconomyAuthority::MayAdvanceLocally()){TrafficAI::Lose(Job,Economy);LiveShips.Remove(Job.Id);}LiveGoals.Remove(Job.Id);continue;}
        Job.CurrentSector=SectorKey(Craft->GetRegion());const int32 Actual=Job.Route.IndexOfByKey(Job.CurrentSector);if(Actual!=INDEX_NONE)Job.RouteIndex=Actual;

        if(!Observed(Simulation,*Craft))
        {
            if (Job.bPatrol && !Job.IsFinished() && SSWEconomyAuthority::MayAdvanceLocally() &&
                !SSWEconomyAuthority::RequiresService() && Job.SupportMission==EGalaxySupportMission::None)
            {
                if (PatrolSleep.Num()>=256)
                {
                    for (auto It=PatrolSleep.CreateIterator();It;++It)
                        if (uint32(Game::GetGameTime()-It.Value().Value)>5000) It.RemoveCurrent();
                }
                if (PatrolSleep.Num()<256) PatrolSleep.Add(Job.Id,TPair<FName,uint32>(Job.CurrentSector,Game::GetGameTime()));
            }
            if(Job.bPatrol || LocalFreightLeg(Job) || SSWEconomyAuthority::MayAdvanceLocally())Despawn(Simulation,Job.Id);
            else{Craft->SetAutoNav(false);Craft->StopScriptedMotion();}
            continue;
        }
        const bool Pickup=Job.Phase==EGalaxyTrafficPhase::Waiting || Job.Phase==EGalaxyTrafficPhase::Loading;
        const auto* Endpoint=Endpoints.Find(Pickup?Job.Origin:Job.Destination);if(!Endpoint){Craft->SetAutoNav(false);Craft->StopScriptedMotion();continue;}
        if(Endpoint->bPhysical && !StationAt(Simulation,*Endpoint)){Craft->SetAutoNav(false);Craft->StopScriptedMotion();continue;}
        auto* Region=TrafficRegion(Simulation,Endpoint->System,Endpoint->Region);
        if(!Region || SectorKey(Region)!=Endpoint->Sector){Craft->SetAutoNav(false);Craft->StopScriptedMotion();continue;}
        if(Craft->GetRegion()!=Region)
        {Craft->SetAutoNav(false);TransportAI::FlyToRegion(*Craft,*Region,Seconds);continue;}
        const bool bMedical = Job.SupportMission == EGalaxySupportMission::MedicalEvacuation;
        FVector Destination = Goal(Simulation, *Endpoint, *Craft);
        if (LocalFreightLeg(Job))
        {
            // Keep the surface shuttle clear of the installation. Hand off to
            // the orbital segment on the next server snapshot, never by warp.
            Destination=FVector(2500.,Pickup?2500.:12000.,-2500.);
            if (auto* Ground=Region->GetTerrain())
            {
                const double Floor=Ground->Height(Destination.X,Destination.Z);
                if (!FMath::IsFinite(Floor)) continue;
                Destination.Y+=Floor;
            }
        }
        if (bMedical)
        {
            const FGuid TargetId = Job.bSupportPickupReached ? Job.SupportRecoveryHull : Job.SupportPickupHull;
            const auto* Target = Simulation.FindShipByHullId(TargetId);
            if (!Target || Target->GetRegion() != Region || Target->GetIFF() != Job.PatrolIFF ||
                Target->IsDead() || Target->IsDying())
            {
                Job.Phase = EGalaxyTrafficPhase::Lost;
                Despawn(Simulation, Job.Id);
                continue;
            }
            const double Clearance = FMath::Max(2000., Target->GetNavigationHullRadius() + Craft->GetNavigationHullRadius() + 500.);
            Destination = Target->GetLocation() + Target->GetCam().vrt().GetSafeNormal() * Clearance;
        }
        const bool Arrived=FVector::DistSquared(Craft->GetLocation(),Destination)<FMath::Square(FMath::Max(800.0,LegacyWaypointArrival::Radius(Craft->GetNavigationHullRadius())));
        if(Arrived && !LiveArrivals.Contains(Job.Id)){LiveArrivals.Add(Job.Id);ScheduleManagement();}
        if(!Arrived)LiveArrivals.Remove(Job.Id);
        if (Arrived && bMedical)
        {
            if (TrafficAI::ReachMedicalRendezvous(Job))
            {
                Traffic.MedicalPickupCooldownUtc.Add(Job.SupportPickupHull, FDateTime::UtcNow().ToUnixTimestamp() + 900);
                Despawn(Simulation, Job.Id);
            }
            else
            {
                LiveArrivals.Remove(Job.Id);
                LiveGoals.Remove(Job.Id);
                Craft->SetAutoNav(false);
            }
            continue;
        }
        if(Arrived && Job.bPatrol){Swap(Job.Origin,Job.Destination);LiveGoals.Remove(Job.Id);Craft->SetAutoNav(false);continue;}
        if(Arrived){Craft->SetAutoNav(false);Craft->StopScriptedMotion();}
        else if(!LiveGoals.Contains(Job.Id) || !LiveGoals.FindChecked(Job.Id).Equals(Destination,100))
        {
            Craft->SetAutoNav(false);Craft->ClearFlightPlan();auto* Waypoint=new Instruction(Region,OtherHand(Destination));Waypoint->SetSpeed(250);Waypoint->SetWeaponsFree(Job.bPatrol && Job.SupportMission == EGalaxySupportMission::None ? 1 : 0);Craft->AddNavPoint(Waypoint);Craft->SetAutoNav(true);LiveGoals.Add(Job.Id,Destination);
        }
    }
}
void UGalaxyTrafficSubsystem::AdvanceManagement(float DeltaSeconds)
{
    if(!SSWEconomyAuthority::MayAdvanceLocally())return;
    if (UFractalVerseSubsystem::ProcessRole() != EFractalVerseRole::Disabled) return;
    auto* Simulation=Sim::GetSim();auto* Runtime=GetGameInstance()->GetSubsystem<USSWRuntimeSubsystem>();auto* Players=GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();
    const auto* Director=Starshatter::GetInstance();
    const bool Playing=Simulation && Simulation->GetMission() && Runtime && Runtime->GetGameMode()==EGameMode::PLAY;
    const auto* Instance=Cast<USSWGameInstance>(GetGameInstance());
    if(IsRunningCommandlet() || !Players || !Players->HasLoaded() || !GetWorld() || GetWorld()->IsPaused() ||
        (Instance && Instance->IsTrainingTestSession()) || (Director && Director->InCutscene()) || OfflineCutsceneExport::IsRequested() ||
        (Simulation && (!Simulation->HasSimulationAuthority() || Simulation->IsNetworked())))return;
    auto& Pilot=Players->GetMutablePlayerInfo();auto& Traffic=Pilot.Traffic;auto& Economy=Players->GetEconomy();
    if(!Playing && Economy.EconomyClockSeconds<=0)return;
    const double Seconds=FMath::Max(0.0,double(DeltaSeconds))*(Playing && Runtime?FMath::Max(1u,Runtime->GetTimeCompression()):1u);
    if(Sectors.IsEmpty() && Simulation)BuildGraph(*Simulation);
    if(bPersistenceBlocked)
    {
        for(const auto& Pair:LiveShips)if(auto* Craft=Simulation?Simulation->FindShip(TCHAR_TO_UTF8(*Pair.Value)):nullptr)
        {Craft->SetAutoNav(false);Craft->StopScriptedMotion();}
        PersistenceRetry+=DeltaSeconds;if(PersistenceRetry<2)return;PersistenceRetry=0;
        if(!Players->SaveActivePlayerProgress())return;
        bPersistenceBlocked=false;LiveGoals.Reset();PatrolSleep.Reset();CheckpointElapsed=0;
    }
    TickEconomy(Economy,Seconds,FDateTime::UtcNow().ToUnixTimestamp());
    if(Sectors.IsEmpty())return;
    if(auto* Player=Simulation?Simulation->GetPlayerShip():nullptr;Player && Player->Design() && FCStringAnsi::Stricmp(Player->Design()->name,"CameraPod")==0)return;

    if(Simulation && LastMission!=Simulation->GetMission())
    {TArray<FGuid> Old;LiveShips.GetKeys(Old);for(FGuid Id:Old)Despawn(*Simulation,Id);LiveShips.Reset();LiveGoals.Reset();PatrolSleep.Reset();LastMission=Simulation->GetMission();BuildGraph(*Simulation);}
    ScheduleElapsed+=Seconds;const double Step=Seconds;Traffic.Clock+=Step;CheckpointElapsed+=Step;
    const bool InventoryChanged=bEconomyChanged;bEconomyChanged=false;
    bool RecoveryDue=false;
    for(auto& Job:Traffic.Journeys)if(Job.Phase==EGalaxyTrafficPhase::Blocked && Job.TransitionAt>0 && Traffic.Clock>=Job.TransitionAt)
    {Job.BlockedSeconds+=FMath::Max(0.0,Traffic.Clock-Job.LastTransitionAt);Job.LastTransitionAt=Traffic.Clock;Job.TransitionAt=0;RecoveryDue=true;}
    bool Changed=(InventoryChanged || RecoveryDue) && TrafficAI::RecoverBlocked(Traffic,Economy,Sectors,Endpoints)>0;
    if(Playing && Instance)if(auto* Character=PlayerCharacter::GetCurrentPlayer())Changed|=DynamicMissionAI::Advance(*Simulation,Pilot,const_cast<USSWGameInstance*>(Instance)->GetTrainingAgent(),AgentAI::PilotKey(*Character),Step);

    for(auto& Job:Traffic.Journeys)
    {
        if(Job.IsFinished()){Job.Age+=Step;continue;}
        if(Pilot.RepairHaul.IsActive() && Pilot.RepairHaul.JourneyId==Job.Id)
        {
            const auto* Carrier=Simulation?Simulation->GetPlayerShip():nullptr;
            if (!Economy.Inventories.Contains(Pilot.RepairHaul.PlayerHold) ||
                (Carrier && Carrier->GetCargoInventoryKey()==Pilot.RepairHaul.PlayerHold &&
                    (Carrier->IsDead() || Carrier->IsDying())))
            {
                TrafficAI::LoseRepairHaul(Job,Economy,Pilot.RepairHaul);
                Changed=true;
            }
            continue;
        }
        bool Realized=Simulation && LiveShips.Contains(Job.Id),Arrived=false;
        if(Realized)
        {
            auto* Craft=Simulation->FindShip(TCHAR_TO_UTF8(*LiveShips.FindChecked(Job.Id)));
            const auto* Endpoint=Endpoints.Find(Job.Phase==EGalaxyTrafficPhase::Waiting || Job.Phase==EGalaxyTrafficPhase::Loading?Job.Origin:Job.Destination);
            if(Craft && Endpoint && (!Endpoint->bPhysical || StationAt(*Simulation,*Endpoint)) && SectorKey(Craft->GetRegion())==Endpoint->Sector)
            {const FVector Destination=Goal(*Simulation,*Endpoint,*Craft);Arrived=FVector::DistSquared(Craft->GetLocation(),Destination)<FMath::Square(FMath::Max(800.0,LegacyWaypointArrival::Radius(Craft->GetNavigationHullRadius())));}
        }
        const auto PreviousPhase=Job.Phase;const int32 PreviousLeg=Job.RouteIndex;const FName PreviousHold=Job.Hold;
        TrafficAI::AdvanceScheduled(Job,Economy,Traffic.Clock,Realized,Arrived,InventoryChanged,HopSeconds,TransferTonnesPerSecond);
        if(Simulation && Realized && Job.IsFinished())Despawn(*Simulation,Job.Id);
        else if(Simulation && !Realized && !Job.IsFinished())Realize(*Simulation,Job,Economy);
        if(Simulation && Realized && PreviousPhase!=Job.Phase)
            if(auto* Craft=Simulation->FindShip(TCHAR_TO_UTF8(*LiveShips.FindRef(Job.Id))))Craft->ApplyCargoInventoryToManifest();
        Changed|=PreviousPhase!=Job.Phase || PreviousLeg!=Job.RouteIndex || PreviousHold!=Job.Hold;
    }
    for (const auto& Job : Traffic.Journeys)
        Changed |= Players->GetMutablePlayerInfo().RepairEscort.Observe(Job);
    Traffic.Journeys.RemoveAll([](const auto& Job){return Job.IsFinished() && Job.Age>120;});
    if(ScheduleElapsed>=ScheduleSeconds && Traffic.Journeys.Num()<MaxJourneys)
    {
        ScheduleElapsed=0;const int32 Count=Traffic.Journeys.Num();
        if(Playing && Instance && Simulation->GetMission() && TrafficAI::PatrolAllowed(Simulation->GetMission()->IsFreeFlight(),Instance->IsTrainingTestSession(),Simulation->IsNetworked(),false))
        {
            if (const auto* Active = Sectors.Find(SectorKey(Simulation->GetActiveRegion())))
            {
                ScheduleFleetSupport(*Simulation, Traffic, *Active);
                TrafficAI::SchedulePatrol(Traffic, *Active, PatrolHulls, MaximumPatrols);
            }
            TArray<FName> Keys;Sectors.GetKeys(Keys);Keys.Sort([](FName A,FName B){return A.LexicalLess(B);});
            if(!Keys.IsEmpty())TrafficAI::SchedulePatrol(Traffic,Sectors.FindChecked(Keys[Traffic.Sequence%Keys.Num()]),PatrolHulls,MaximumPatrols);
        }

        TrafficAI::Dispatch(Traffic,Economy,Sectors,Endpoints,SectorKey(Simulation?Simulation->GetActiveRegion():nullptr),MaxJourneys);
        Changed|=Count!=Traffic.Journeys.Num();
    }
    // Keep cargo and journey position in the same existing atomic player save.
    // A failed checkpoint suspends further traffic decisions instead of replaying
    // an already completed delivery. Dedicated world persistence is a separate service.
    if(Changed || CheckpointElapsed>=300)
    {
        if(!Players->SaveActivePlayerProgress())
        {bPersistenceBlocked=true;PersistenceRetry=0;LiveGoals.Reset();PatrolSleep.Reset();UE_LOG(LogTemp,Error,TEXT("[GalaxyTraffic] Checkpoint failed; traffic suspended pending atomic save retry."));}
        else CheckpointElapsed=0;
    }
}

TArray<FRepairHaulOffer> UGalaxyTrafficSubsystem::GetRepairHaulOffers() const
{
    TArray<FRepairHaulOffer> Offers;
    auto* Players=GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();
    auto* Story=Campaign::GetCampaign();
    auto* Simulation=Sim::GetSim();
    const auto* Craft=Simulation?Simulation->GetPlayerShip():nullptr;
    if (!Players || !Players->HasLoaded() || !Story || !Craft)
        return Offers;

    const auto& Info=Players->GetPlayerInfo();
    if (Info.RepairHaul.IsActive())
        return Offers;
    const auto& Fleet=Story->GetPersistentFleet();
    for (const auto& Journey : Info.Traffic.Journeys)
    {
        const auto* Pickup=Endpoints.Find(Journey.Origin);
        const auto* Delivery=Endpoints.Find(Journey.Destination);
        if (!Pickup || !Delivery || !IsRepairHaulOffer(Journey,Info,Fleet,Craft->GetIFF()))
            continue;
        Offers.Add({Journey.Id,Journey.Item,Pickup->Station,Pickup->System,Delivery->Station,Delivery->System,
            Journey.Quantity*Journey.UnitTonnes,Pickup->Region,Delivery->Region});
    }
    return Offers;
}

FText UGalaxyTrafficSubsystem::HandleRepairHaul(bool bDeliver,FGuid Selected)
{
    const bool bService=SSWEconomyAuthority::RequiresService();
    if (!bService && !SSWEconomyAuthority::MayAdvanceLocally())
        return INVTEXT("Repair hauling requires economy authority.");
    auto* Simulation=Sim::GetSim();
    auto* Players=GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();
    auto* Story=Campaign::GetCampaign();
    if (!Simulation || !Simulation->HasSimulationAuthority() || Simulation->IsNetworked() ||
        !Players || !Players->HasLoaded() || !Story || !FStationServices::IsDocked())
        return INVTEXT("Dock at the shipment station to handle repair freight.");
    if (IsTransactionPending() || bPersistenceBlocked)
        return INVTEXT("Wait for the current economy transaction to finish.");

    Ship* Craft=Simulation->GetPlayerShip();
    const FName ShipHold=Craft->GetCargoInventoryKey();
    const FName Sector=SectorKey(Craft->GetRegion());
    auto& Info=Players->GetMutablePlayerInfo();
    auto& Economy=Players->GetEconomy();
    auto& Haul=Info.RepairHaul;
    if (bService && Haul.HasPendingServiceRequest())
        return ReconcileServiceRepairHaul();
    if (bDeliver && (!Haul.IsActive() || Haul.PlayerHold!=ShipHold))
        return INVTEXT("Return in the ship that carries the repair freight.");
    if (!bDeliver && Haul.IsActive())
        return INVTEXT("Deliver your current repair shipment first.");

    const auto DockMatches=[&](FName Id)
    {
        const auto* Endpoint=Endpoints.Find(Id);
        return Endpoint && Endpoint->Sector==Sector && StationAt(*Simulation,*Endpoint)==Craft->GetCarrier();
    };
    auto* Service=bService?GetGameInstance()->GetSubsystem<UEconomyServiceSubsystem>():nullptr;
    if (bService && (!Service || !Service->IsReady() || Economy.NpcAuthorityWorldId!=Service->Status().WorldId))
        return INVTEXT("Waiting for the economy service.");
    if (bService && bDeliver)
    {
        if (Haul.ServiceWorld!=Service->Status().WorldId || !DockMatches(Haul.DeliveryEndpoint))
            return INVTEXT("Dock at the destination shown in Contracts.");
        Haul.DeliveryReceipt=FGuid::NewGuid();
        if (!Players->SaveActivePlayerProgress())
        {
            Haul.DeliveryReceipt.Invalidate();
            return INVTEXT("Could not save the delivery request.");
        }
        return ReconcileServiceRepairHaul();
    }
    auto* Journey=Info.Traffic.Journeys.FindByPredicate([&](const auto& Trip)
    {
        if (bDeliver)
            return Trip.Id==Haul.JourneyId && DockMatches(Haul.DeliveryEndpoint.IsNone()?Trip.Destination:Haul.DeliveryEndpoint);
        return (!Selected.IsValid() || Trip.Id==Selected) && DockMatches(Trip.Origin) &&
            Endpoints.Contains(Trip.Destination) && IsRepairHaulOffer(Trip,Info,Story->GetPersistentFleet(),Craft->GetIFF());
    });
    if (!Journey)
        return bDeliver ? INVTEXT("Dock at the destination shown in Contracts.") :
            INVTEXT("The repair booking is unavailable here. Check its pickup station in Contracts.");

    FEconomyState BeforeEconomy=Economy;
    const auto BeforeJob=*Journey;
    const auto BeforeHaul=Haul;
    if (bService)
    {
        const FString NativeId=Service->NativeJourneyId(Journey->Id);
        const double Mass=Journey->Quantity*Journey->UnitTonnes;
        auto* Hold=Economy.Inventories.Find(ShipHold);
        if (NativeId.IsEmpty() || !Hold || !Hold->bOperational || Hold->Owner!=FEconomyLedger::Pilot() ||
            !FMath::IsFinite(Mass) || Mass<=0 || FEconomyLedger::Used(*Hold)+Mass>Hold->CapacityTonnes)
            return INVTEXT("The booking or required cargo capacity is unavailable.");
        Hold->ReservedOutputTonnes+=Mass;
        Haul=FRepairHaulAssignment{};
        Haul.JourneyId=Journey->Id;
        Haul.PlayerHold=ShipHold;
        Haul.Item=Journey->Item;
        Haul.DeliveryEndpoint=Journey->Destination;
        Haul.DeliveryStation=Endpoints.FindChecked(Journey->Destination).Station;
        Haul.ServiceWorld=Service->Status().WorldId;
        Haul.ServiceJourney=NativeId;
        Haul.PickupReceipt=FGuid::NewGuid();
        Haul.ReservedMass=Mass;
        Haul.Reward=TrafficAI::RepairHaulReward;
        if (!Players->SaveActivePlayerProgress())
        {
            Economy=MoveTemp(BeforeEconomy);
            Haul=BeforeHaul;
            return INVTEXT("Could not save the pickup request.");
        }
        FSimDataEvents::Publish(Economy);
        return ReconcileServiceRepairHaul();
    }
    const bool bChanged=bDeliver ? TrafficAI::DeliverRepairHaul(*Journey,Economy,Haul) :
        TrafficAI::ClaimRepairHaul(*Journey,Economy,Haul,ShipHold,Endpoints.FindChecked(Journey->Destination).Station);
    if (!bChanged)
        return bDeliver ? INVTEXT("Delivery could not be settled. Freight and payment are still reserved.") :
            INVTEXT("Pickup failed. Check cargo capacity and shipment funding.");
    const bool bSaved = bDeliver ? Players->SaveActivePlayerProgressWithGuildExperience(EGuildCareer::Hauler, 2500)
        : Players->SaveActivePlayerProgress();
    if (!bSaved)
    {
        Economy=MoveTemp(BeforeEconomy);
        *Journey=BeforeJob;
        Haul=BeforeHaul;
        return INVTEXT("Could not save the shipment transaction. Try again.");
    }

    if (!bDeliver)
        Despawn(*Simulation,Journey->Id);
    FSimDataEvents::Publish(Economy);
    return bDeliver ? FText::Format(INVTEXT("Repair supplies delivered. Paid {0} CR."),FText::AsNumber(Haul.Reward)) :
        INVTEXT("Repair freight loaded. Deliver it at the station shown in Contracts.");
}

FText UGalaxyTrafficSubsystem::DivertRepairHaul()
{
    Sim* Simulation = Sim::GetSim();
    auto* Players = GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();
    Ship* Craft = Simulation ? Simulation->GetPlayerShip() : nullptr;
    if (!Simulation || !Simulation->HasSimulationAuthority() || Simulation->IsNetworked() ||
        !Craft || !Players || !Players->HasLoaded() || IsTransactionPending() || bPersistenceBlocked ||
        bRepairHaulRequestInFlight)
        return INVTEXT("Repair freight diversion is unavailable during the current transaction.");

    auto& Info = Players->GetMutablePlayerInfo();
    auto& Haul = Info.RepairHaul;
    if (!Haul.IsActive() || Haul.HasPendingServiceRequest() || Haul.PlayerHold != Craft->GetCargoInventoryKey())
        return INVTEXT("Use the ship carrying the booked repair freight, after any pending request settles.");
    if (SSWEconomyAuthority::RequiresService() && Haul.ServiceWorld != Players->GetEconomy().NpcAuthorityWorldId)
        return INVTEXT("This booking belongs to a different economy world.");

    FName Endpoint = Haul.DeliveryEndpoint;
    if (Endpoint.IsNone())
        if (const auto* Trip = Info.Traffic.Journeys.FindByPredicate([&](const auto& Row) { return Row.Id == Haul.JourneyId; }))
            Endpoint = Trip->Destination;
    const auto* Original = Endpoints.Find(Endpoint);
    if (!Original)
        return INVTEXT("The booked destination is not charted in this session.");
    const Ship* Station = Simulation->FindShip(TCHAR_TO_UTF8(*Original->Station.ToString()),
        TCHAR_TO_UTF8(*Original->Region.ToString()));
    const auto* Inventory = Players->GetEconomy().Inventories.Find(Original->Id);
    const bool bConfirmedClosed = (Station && (Station->IsDead() || Station->IsDying())) ||
        (Inventory && !Inventory->bOperational);
    if (!bConfirmedClosed)
        return INVTEXT("Diversion requires confirmed loss or closure of the booked destination.");

    const FGalaxyTrafficEndpoint* Alternate = nullptr;
    for (const auto& Pair : Endpoints)
    {
        const auto& Candidate = Pair.Value;
        if (!Candidate.bPhysical || Candidate.Id == Original->Id || Candidate.System != Original->System)
            continue;
        Ship* Berth = StationAt(*Simulation, Candidate);
        const auto* BerthInventory = Players->GetEconomy().Inventories.Find(Candidate.Id);
        if (!Berth || !Berth->GetHangar() || (Berth->GetIFF() != 0 && Berth->GetIFF() != Craft->GetIFF()) ||
            (BerthInventory && !BerthInventory->bOperational))
            continue;
        if (!Alternate || Candidate.Id.LexicalLess(Alternate->Id))
            Alternate = &Candidate;
    }
    if (!Alternate)
        return INVTEXT("No operational allied or neutral alternate berth was found in the destination system.");
    const auto Previous = Haul;
    if (!TrafficAI::DivertRepairHaul(Haul, *Original, *Alternate))
        return INVTEXT("This booking cannot be diverted.");
    if (!Players->SaveActivePlayerProgress())
    {
        Haul = Previous;
        return INVTEXT("Could not save the diversion. The original booking is intact.");
    }
    return FText::Format(INVTEXT("Repair freight diverted to {0}. Use Set Route for the new berth."),
        FText::FromName(Alternate->Station));
}

FText UGalaxyTrafficSubsystem::ReconcileServiceRepairHaul()
{
    auto* Players=GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();
    auto* Service=GetGameInstance()->GetSubsystem<UEconomyServiceSubsystem>();
    if (!Players || !Players->HasLoaded() || !Service || !Service->IsReady() || bRepairHaulRequestInFlight)
        return INVTEXT("Repair freight request is waiting for the economy service.");
    const auto& Haul=Players->GetPlayerInfo().RepairHaul;
    if (!Haul.HasPendingServiceRequest() || Haul.ServiceWorld!=Service->Status().WorldId ||
        Haul.ServiceWorld!=Players->GetEconomy().NpcAuthorityWorldId)
        return INVTEXT("No repair freight request for this economy world.");

    const bool bDelivery=Haul.bPickupConfirmed;
    const FGuid Receipt=bDelivery?Haul.DeliveryReceipt:Haul.PickupReceipt;
    const FString Profile=RepairHaulProfile(*Players);
    const FString World=Haul.ServiceWorld;
    auto Request=MakeShared<FJsonObject>();
    Request->SetStringField(TEXT("action"),bDelivery?TEXT("deliver_repair_haul"):TEXT("claim_repair_haul"));
    Request->SetStringField(TEXT("id"),Receipt.ToString(EGuidFormats::Digits));
    Request->SetStringField(TEXT("worldId"),World);
    Request->SetStringField(TEXT("actor"),TEXT("Pilot/")+FMD5::HashAnsiString(*Profile));
    Request->SetStringField(TEXT("journey"),Haul.ServiceJourney);
    if (bDelivery)
        Request->SetStringField(TEXT("claim"),Haul.PickupReceipt.ToString(EGuidFormats::Digits));
    else
        Request->SetNumberField(TEXT("mass"),Haul.ReservedMass);

    const TWeakObjectPtr<UGalaxyTrafficSubsystem> Weak(this);
    FString Error;
    bRepairHaulRequestInFlight=true;
    if (!Service->Command(Request,[Weak,Receipt,Profile,World,bDelivery](bool bOk,TSharedPtr<FJsonObject> Reply,const FString&)
    {
        auto* Self=Weak.Get();
        if (!Self)
            return;
        Self->bRepairHaulRequestInFlight=false;
        auto* Pilot=Self->GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();
        FString State,ReplyWorld,ReplyId;
        if (!bOk || !Reply || !Reply->TryGetStringField(TEXT("state"),State) ||
            !Reply->TryGetStringField(TEXT("worldId"),ReplyWorld) || ReplyWorld!=World ||
            !Reply->TryGetStringField(TEXT("id"),ReplyId) || ReplyId!=Receipt.ToString(EGuidFormats::Digits) ||
            !Pilot || !Pilot->HasLoaded() || RepairHaulProfile(*Pilot)!=Profile)
            return;
        auto& Active=Pilot->GetMutablePlayerInfo().RepairHaul;
        if (!Active.HasPendingServiceRequest() || Active.ServiceWorld!=World ||
            (bDelivery?Active.DeliveryReceipt:Active.PickupReceipt)!=Receipt)
            return;

        auto& Economy=Pilot->GetEconomy();
        auto Candidate=Economy;
        auto Updated=Active;
        const bool bSuccess=State==(bDelivery?TEXT("Delivered"):TEXT("Claimed"));
        if (bSuccess)
        {
            double Reward=0;
            if (!Reply->TryGetNumberField(TEXT("reward"),Reward) || Reward!=Active.Reward)
                return;
        }
        else if (State!=TEXT("Rejected") || bDelivery)
            return;
        if (!TrafficAI::ApplyServiceRepairHaulReply(Candidate,Updated,Receipt,bDelivery,bSuccess))
            return;
        auto Before=MoveTemp(Economy);
        const auto Previous=Active;
        Economy=MoveTemp(Candidate);
        Active=MoveTemp(Updated);
        const bool bSaved = bSuccess && bDelivery
            ? Pilot->SaveActivePlayerProgressWithGuildExperience(EGuildCareer::Hauler, 2500) : Pilot->SaveActivePlayerProgress();
        if (!bSaved)
        {
            Economy=MoveTemp(Before);
            Active=Previous;
            return;
        }
        if (bSuccess && !bDelivery)
            if (auto* Simulation=Sim::GetSim())Self->Despawn(*Simulation,Active.JourneyId);
        FSimDataEvents::Publish(Economy);
    },Error))
    {
        bRepairHaulRequestInFlight=false;
        return FText::FromString(Error);
    }
    return INVTEXT("Repair freight request saved. Waiting for service confirmation.");
}

// Dedicated economy: no Sim, player save, actor or loaded mission is required.
void UGalaxyTrafficSubsystem::AdvanceServerWorld(FFractalVerseWorld& World, double Seconds)
{
    if(!SSWEconomyAuthority::MayAdvanceLocally())return;
    TickEconomy(World.Economy, Seconds, FDateTime::UtcNow().ToUnixTimestamp());
    if (!bAuthorityGraphReady)
    {
        auto* NativeGalaxy = Galaxy::GetInstance();
        if (!NativeGalaxy || NativeGalaxy->GetSystemList().isEmpty()) return;
        TMap<FName, StarSystem*> Systems;
        for (ListIter<StarSystem> Iter = NativeGalaxy->GetSystemList(); ++Iter;)
        {
            auto* System = Iter.value(); if (!System) continue;
            const FName Id(UTF8_TO_TCHAR(System->GetName())); Systems.Add(Id, System);
            for (ListIter<OrbitalRegion> Regions = System->GetAllRegions(); ++Regions;)
            {
                auto* Region = Regions.value(); if (!Region) continue;
                FGalaxyTrafficSector Node; Node.System=Id; Node.Region=FName(UTF8_TO_TCHAR(Region->GetName()));
                Node.Id=NodeKey(Id,Node.Region); Node.bSurface=Region->GetType()==Orbital::TERRAIN;
                Node.Affiliation=System->GetAffiliation(); Sectors.Add(Node.Id,Node);
            }
        }
        const auto AddEndpoint = [this, &Systems](FName System, FName Region, FName Station)
        {
            if (!Systems.Contains(System)) return;
            const FName Sector=NodeKey(System,Region);
            if (!Sectors.Contains(Sector))
            { FGalaxyTrafficSector Node; Node.Id=Sector; Node.System=System; Node.Region=Region; Node.Affiliation=Systems.FindChecked(System)->GetAffiliation(); Sectors.Add(Sector,Node); }
            FGalaxyTrafficEndpoint Endpoint; Endpoint.Id=FName(*(Sector.ToString()+TEXT("/")+Station.ToString()));
            Endpoint.Sector=Sector; Endpoint.System=System; Endpoint.Region=Region; Endpoint.Station=Station;
            Endpoints.Add(Endpoint.Id,Endpoint);
        };
        for (const auto& Mine : Mines) AddEndpoint(Mine.System,Mine.Region,Mine.Region);
        for (const auto& Pair : Facilities)
            AddEndpoint(FName(*Pair.Value.System),FName(*Pair.Value.Region),FName(*Pair.Value.Facility));
        for (const auto& Pair : CombatGroupRegistry::GetAll())
        {
            const auto& Group=Pair.Value;
            bool Station=Ship::IsTransferStationName(Group.Name);
            for (const auto& Unit : Group.Unit)
                Station |= Unit.UnitDesign.Contains(TEXT("Station"),ESearchCase::IgnoreCase) || Unit.UnitDesign.Contains(TEXT("Processing"),ESearchCase::IgnoreCase);
            if (Station) AddEndpoint(FName(*Group.System),FName(*Group.Region),FName(*Group.Name));
        }
        ConnectTrafficSectors(Sectors, Systems);
        bAuthorityGraphReady=true;
        UE_LOG(LogTemp,Display,TEXT("[FractalVerse] Native freight graph: %d systems, %d sectors, %d endpoints; no scene ships."),Systems.Num(),Sectors.Num(),Endpoints.Num());
    }
    auto& Traffic=World.Traffic; auto& Economy=World.Economy;
    Traffic.Clock+=Seconds;
    const bool InventoryChanged=bEconomyChanged;bEconomyChanged=false;bool RecoveryDue=false;
    for(auto& Job:Traffic.Journeys)if(Job.Phase==EGalaxyTrafficPhase::Blocked && Job.TransitionAt>0 && Traffic.Clock>=Job.TransitionAt)
    {Job.BlockedSeconds+=FMath::Max(0.0,Traffic.Clock-Job.LastTransitionAt);Job.LastTransitionAt=Traffic.Clock;Job.TransitionAt=0;RecoveryDue=true;}
    if(InventoryChanged || RecoveryDue)TrafficAI::RecoverBlocked(Traffic,Economy,Sectors,Endpoints);
    for (auto& Journey : Traffic.Journeys)
    {
        if (Journey.IsFinished()) { Journey.Age+=Seconds; continue; }
        TrafficAI::AdvanceScheduled(Journey,Economy,Traffic.Clock,false,false,InventoryChanged,HopSeconds,TransferTonnesPerSecond);
    }
    Traffic.Journeys.RemoveAll([](const auto& Journey){return Journey.IsFinished() && Journey.Age>120;});
    ScheduleElapsed+=Seconds;
    if (ScheduleElapsed>=ScheduleSeconds)
    {
        ScheduleElapsed=0;
        TrafficAI::Dispatch(Traffic,Economy,Sectors,Endpoints,NAME_None,MaxJourneys);
    }
}

void UGalaxyTrafficSubsystem::GroundBuildingRetired(const Ship& Building,const SimRegion& Ground)
{
    auto* Simulation=Sim::GetSim();
    if(!Simulation || !Simulation->HasSimulationAuthority() || Simulation->IsNetworked() || !Building.IsDead())return;
    auto* Players=GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();if(!Players || !Players->HasLoaded())return;
    if ((FCStringAnsi::Strncmp(Building.GetName(), "Job", 3) == 0 ||
         FCStringAnsi::Strncmp(Building.GetName(), "Meridian Relief ", 16) == 0) &&
        DynamicMissionAI::RecordLoss(Players->GetMutablePlayerInfo(), UTF8_TO_TCHAR(Building.GetName())))
    {
        bEconomyChanged = true;
        return;
    }
    if (!Building.GetRegion() || !Building.GetRegion()->GetSystem() || !Building.Design()) return;
    FGroundFactorySite Site;Site.BuildingDesign=FName(UTF8_TO_TCHAR(Building.Design()->name));
    Site.Facility=UTF8_TO_TCHAR(Building.GetName());Site.System=UTF8_TO_TCHAR(Building.GetRegion()->GetSystem()->GetName());Site.Region=UTF8_TO_TCHAR(Ground.GetName());Site.Planet=Site.Region;
    auto& Economy=Players->GetEconomy();
    for(const auto& Pair:Facilities)if(Pair.Value.System==Site.System && Pair.Value.Region==Site.Region && Pair.Value.Facility==Site.Facility)
    {Economy.OfflineFacilities.Add(Pair.Key);FSimDataEvents::Publish(Economy);}
    if(SSWProductionCatalog::RegisterGround(Economy,Site))
    {
        Economy.OfflineFacilities.Add(SSWProductionCatalog::GroundKey(Site));
        FSimDataEvents::Publish(Economy);
        UE_LOG(LogTemp,Display,TEXT("[Industry] Ground facility destroyed: %s / %s / %s; production offline."),*Site.System,*Site.Region,*Site.Facility);
    }
}

void UGalaxyTrafficSubsystem::ScheduleManagement(double Delay)
{
    if(bManagementRunning){bManagementWake=true;return;}
    auto* World=GetWorld();if(!World || IsRunningCommandlet() || UFractalVerseSubsystem::ProcessRole()!=EFractalVerseRole::Disabled)return;
    World->GetTimerManager().ClearTimer(ManagementTimer);
    World->GetTimerManager().SetTimer(ManagementTimer,this,&UGalaxyTrafficSubsystem::RunManagement,float(FMath::Max(.01,Delay)),false);
}
void UGalaxyTrafficSubsystem::RunManagement()
{
    if (SSWEconomyAuthority::RequiresService())
    {
        // Patrols belong to gameplay. This branch never dispatches freight or advances NPC stock.
        const double Now = FPlatformTime::Seconds();
        const double Elapsed = LastManagementTime > 0 ? FMath::Clamp(Now - LastManagementTime, 0.0, 2.0) : 0.0;
        LastManagementTime = Now;
        auto* Simulation = Sim::GetSim();
        auto* Players = GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();
        auto* Instance = Cast<USSWGameInstance>(GetGameInstance());
        const auto* Director = Starshatter::GetInstance();
        auto* Runtime = GetGameInstance()->GetSubsystem<USSWRuntimeSubsystem>();
        if (Simulation && Simulation->GetMission() && Simulation->HasSimulationAuthority() &&
            Players && Players->HasLoaded() && Instance && Runtime && Runtime->GetGameMode() == EGameMode::PLAY &&
            !OfflineCutsceneExport::IsRequested() && GetWorld() && !GetWorld()->IsPaused() &&
            TrafficAI::PatrolAllowed(Simulation->GetMission()->IsFreeFlight(), Instance->IsTrainingTestSession(),
                Simulation->IsNetworked(), Director && Director->InCutscene()))
        {
            if (Sectors.IsEmpty() || LastMission != Simulation->GetMission())
            {
                BuildGraph(*Simulation);
                // Acknowledge the local mission immediately. Otherwise Tick wakes
                // management every frame until the remote traffic snapshot arrives.
                LastMission = Simulation->GetMission();
            }
            auto& Profile = Players->GetMutablePlayerInfo();
            // Run personal objectives before iterating patrols. A resolved job
            // can destroy participants and synchronously notify this subsystem.
            if (!Profile.DynamicAssignmentsJson.IsEmpty() && !IsTransactionPending())
            {
                if (bPersistenceBlocked)
                {
                    if (Players->SaveActivePlayerProgress())
                    {
                        bPersistenceBlocked=false;
                        CheckpointElapsed=0.;
                    }
                }
                else if (auto* Pilot=PlayerCharacter::GetCurrentPlayer())
                {
                    const auto Key=AgentAI::PilotKey(*Pilot);
                    auto& Journal=Instance->GetTrainingAgent();
                    const auto* Current=Journal.Find(Key);
                    const bool Running=Current && DynamicMissionAI::IsDynamic(Current->MissionId) &&
                        Current->State==AgentAI::EState::InProgress;
                    if (Running) CheckpointElapsed+=Elapsed;
                    const bool Critical=DynamicMissionAI::Advance(*Simulation,Profile,Journal,Key,Elapsed,true);
                    if (Critical || (Running && CheckpointElapsed>=60.))
                    {
                        ++EconomyMutationRevision;
                        bPersistenceBlocked=!Players->SaveActivePlayerProgress();
                        if (!bPersistenceBlocked) CheckpointElapsed=0.;
                        else UE_LOG(LogTemp,Warning,TEXT("[Agent] Save pending. Suspending mission progress until retry."));
                    }
                }
            }
            auto& Traffic = Profile.Traffic;
            for (auto& Journey : Traffic.Journeys)
            {
                if (!Journey.bPatrol || Journey.IsFinished()) continue;
                Journey.Remaining -= Elapsed;
                if (Journey.Remaining <= 0)
                {
                    Journey.Phase = Journey.SupportMission == EGalaxySupportMission::MedicalEvacuation
                        ? EGalaxyTrafficPhase::Lost : EGalaxyTrafficPhase::Completed;
                    Despawn(*Simulation, Journey.Id);
                }
                else Realize(*Simulation, Journey, Players->GetEconomy());
            }
            Traffic.Journeys.RemoveAll([](const auto& Journey) { return Journey.bPatrol && Journey.IsFinished(); });
            ScheduleElapsed += Elapsed;
            if (ScheduleElapsed >= ScheduleSeconds)
            {
                ScheduleElapsed = 0;
                if (const auto* Active = Sectors.Find(SectorKey(Simulation->GetActiveRegion())))
                {
                    ScheduleFleetSupport(*Simulation, Traffic, *Active);
                    TrafficAI::SchedulePatrol(Traffic, *Active, PatrolHulls, MaximumPatrols);
                }
            }
        }
        bManagementWake = false;
        ScheduleManagement(2.0);
        return;
    }
    const double Wall=FPlatformTime::Seconds();const double Elapsed=LastManagementTime>0?FMath::Max(UE_SMALL_NUMBER,Wall-LastManagementTime):UE_SMALL_NUMBER;LastManagementTime=Wall;
    bManagementRunning=true;bManagementWake=false;AdvanceManagement(float(Elapsed));bManagementRunning=false;
    double Delay=60;
    if(auto* Simulation=Sim::GetSim();Simulation && Simulation->GetMission())
    if(auto* Players=GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();Players && Players->HasLoaded())
    {
        const auto& State=Players->GetMutablePlayerInfo();const double Clock=State.Economy.EconomyClockSeconds;
        const auto Earlier=[&](double At){if(At>0)Delay=FMath::Min(Delay,FMath::Max(.01,At-Clock));};
        Earlier(State.Economy.NextBackgroundMineAt);Earlier(State.Economy.NextRegionalPriceAt);Earlier(WorkerProductionAt);
        Delay=FMath::Min(Delay,FMath::Max(.01,ScheduleSeconds-ScheduleElapsed));
        if(bPersistenceBlocked)Delay=FMath::Min(Delay,2.0);
        for(const auto& Job:State.Traffic.Journeys)
            if(Job.TransitionAt>State.Traffic.Clock)Delay=FMath::Min(Delay,Job.TransitionAt-State.Traffic.Clock);
    }
    ScheduleManagement(bManagementWake?.01:Delay);
}
void UGalaxyTrafficSubsystem::Tick(float DeltaSeconds)
{
    if(IsRunningCommandlet() || !GetWorld())return;
    const auto Role=UFractalVerseSubsystem::ProcessRole();
    if (Role!=EFractalVerseRole::Disabled)
    {
        // Only the authoritative simulation moves projected hulls. Never start
        // the local economy scheduler or run traffic on replicated clients.
        if (Role!=EFractalVerseRole::Server || LiveShips.IsEmpty() || GetWorld()->IsPaused()) return;
        auto* ServerSim=Sim::GetSim();
        auto* Pilot=GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();
        if (ServerSim && ServerSim->HasSimulationAuthority() && ServerSim->GetMission() && Pilot && Pilot->HasLoaded())
            UpdateLive(*ServerSim,Pilot->GetMutablePlayerInfo().Traffic,Pilot->GetEconomy(),DeltaSeconds);
        return;
    }
    if(!GetWorld()->GetTimerManager().IsTimerActive(ManagementTimer) && !bManagementRunning)ScheduleManagement();
    auto* Simulation=Sim::GetSim();const auto* Director=Starshatter::GetInstance();
    auto* Players=GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();
    if(!Simulation || !Simulation->GetMission() || !Players || !Players->HasLoaded() || !Simulation->HasSimulationAuthority() || Simulation->IsNetworked() || GetWorld()->IsPaused() || (Director && Director->InCutscene()) || OfflineCutsceneExport::IsRequested())return;
    if(LastMission!=Simulation->GetMission() && !bManagementWake){bManagementWake=true;ScheduleManagement();}
    // The only frame-driven work here is the movement/presentation of realized ships.
    UpdateLive(*Simulation,Players->GetMutablePlayerInfo().Traffic,Players->GetEconomy(),DeltaSeconds);
}

FString UGalaxyTrafficSubsystem::EconomyProfileToken(bool IncludeSaveRevision)const
{
    const auto* Players=GetGameInstance()?GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>():nullptr;
    return Players?Players->GetSlotName()+TEXT("/")+Players->GetActiveSavedPlayerSlot()+FString::Printf(TEXT("/%d/%lld/%llu/%lld"),Players->GetUserIndex(),IncludeSaveRevision?Players->GetPlayerInfo().LocalStateRevision:0,EconomySessionEpoch,Players->GetPlayerInfo().CreateTime):FString();
}
void UGalaxyTrafficSubsystem::ProfileLoaded(bool)
{
    while(!PendingCommands.IsEmpty()){const FGuid Id=PendingCommands.CreateConstIterator().Key();CancelQueuedTransaction(Id);}
    RequestQueue.Reset();OnTransactionQueueChanged.Broadcast();
    ++EconomySessionEpoch;BoundEconomy=nullptr;GroundFactoryCount=-1;bWorkerInitialized=false;bEconomyChanged=true;
    ScheduleManagement();
}
void UGalaxyTrafficSubsystem::EconomyWorkerCompleted()
{
    check(IsInGameThread());if(!EconomyWorker)return;auto Result=EconomyWorker->TakeResult();if(!Result)return;
    auto* Players=GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();
    if((Result->Purchase || Result->Market || Result->Repair || Result->Ledger || Result->Owned || Result->Skill) && (!Players || !Players->HasLoaded() || bShuttingDown || UFractalVerseSubsystem::ProcessRole()!=EFractalVerseRole::Disabled ||
        (Sim::GetSim() && (!Sim::GetSim()->HasSimulationAuthority() || Sim::GetSim()->IsNetworked()))))
    {
        if(ActiveCommand.IsSet()){auto Cancelled=MoveTemp(ActiveCommand.GetValue());ActiveCommand.Reset();RequestQueue.Finish(Cancelled.Receipt,false,INVTEXT("Authority or profile changed."));OnTransactionQueueChanged.Broadcast();Cancelled.Complete(false,INVTEXT("Economy request cancelled after an authority or profile change. Nothing exchanged."));}
        return;
    }
    if(!Players || !Players->HasLoaded() || UFractalVerseSubsystem::ProcessRole()!=EFractalVerseRole::Disabled)return;
    if(const auto* Simulation=Sim::GetSim();Simulation && (!Simulation->HasSimulationAuthority() || Simulation->IsNetworked()))return;
    if (Result->Repair && ActiveCommand && SSWEconomyAuthority::RequiresService())
    {
        auto Request=MoveTemp(ActiveCommand.GetValue());
        ActiveCommand.Reset();
        FText Reason;
        auto Step=Result->Repair->Step;
        bool bSaved=false;
        if (!bShuttingDown && Request.Repair && Request.LiveFleet && Request.Validate && Request.Validate(Reason) &&
            Result->Revision==EconomyMutationRevision && Result->Profile==EconomyProfileToken())
        {
            const auto& Context=Request.Repair->Context;
            auto* Fleet=Request.LiveFleet();
            auto* Service=GetGameInstance()->GetSubsystem<UEconomyServiceSubsystem>();
            if (Fleet && Service && Result->Repair->bOrdersOnly)
            {
                TGuardValue<bool> Applying(bApplyingWorkerResult,true);
                bSaved=FNativeEconomyWorker::CommitRepair(MoveTemp(*Result),Players->GetEconomy(),*Fleet,
                    EconomyMutationRevision,EconomyProfileToken(),[Players](){return Players->SaveActivePlayerProgress();},Reason);
                if (bSaved)
                {
                    TMap<FName,TMap<FName,double>> Supplies;
                    for (const auto& Pair : Fleet->Hulls)
                    {
                        const auto& Hull = Pair.Value;
                        const auto* Design = ShipDesignRegistry::FindLegacy(Hull.Design);
                        if (Hull.bDestroyed || Hull.bStatic || Hull.System.IsEmpty() || Hull.Faction != Context.AlliedFaction ||
                            !Design || (uint32(Design->type) & uint32(CLASSIFICATION::STARSHIPS)) == 0)
                            continue;
                        auto& Stock = Supplies.FindOrAdd(FName(*Hull.System));
                        Stock.FindOrAdd(TEXT("water")) += 32.0;
                        Stock.FindOrAdd(TEXT("military rations")) += 8.0;
                        Stock.FindOrAdd(TEXT("fleet ammunition")) += 4.0;
                        Stock.FindOrAdd(TEXT("military spare parts")) += 4.0;
                        Stock.FindOrAdd(TEXT("field medical supplies")) += 1.0;
                    }
                    const bool bPublished=Service->PublishRepairDemand(Fleet->FleetId,Context.AlliedFaction,
                        RepairAI::SupplyTargets(Players->GetEconomy(),*Fleet,Context),Supplies);
                    Service->RecoverFleetRepairDebits();
                    const double RefreshAt=Context.Now+(bPublished?30:2);
                    Step.NextAt=Step.NextAt>0?FMath::Min(Step.NextAt,RefreshAt):RefreshAt;
                }
            }
        }
        if (Reason.IsEmpty())
            Reason=bSaved?INVTEXT("Fleet repair orders saved."):INVTEXT("Fleet repair changed and will be reassessed.");
        RequestQueue.Finish(Request.Receipt,bSaved,Reason);
        OnTransactionQueueChanged.Broadcast();
        if (Request.RepairCompleted)
            Request.RepairCompleted(bSaved,bSaved?Step:FFleetRepairStep{},Reason);
        PumpEconomyRequests();
        return;
    }
    if(!SSWEconomyAuthority::MayAdvanceLocally()&&!SSWEconomyOwnership::MatchesNpc(Result->State,Players->GetEconomy()))
    {
        // A typed player transaction must not smuggle a write to projected NPC stock.
        // Until its remote adapter exists, reject it before any local commit or save.
        if(ActiveCommand.IsSet())
        {
            auto Rejected=MoveTemp(ActiveCommand.GetValue());ActiveCommand.Reset();
            const FText Why=INVTEXT("This action requires an NPC economy service adapter. No local NPC stock or budget was changed.");
            RequestQueue.Finish(Rejected.Receipt,false,Why);OnTransactionQueueChanged.Broadcast();Rejected.Complete(false,Why);
        }
        PumpEconomyRequests();return;
    }
    if(Result->Skill)
    {
        if(!ActiveCommand.IsSet())return;
        auto Request=MoveTemp(ActiveCommand.GetValue());ActiveCommand.Reset();FText Reason;bool Accepted=false;
        if(!bShuttingDown && Request.Validate && Request.Validate(Reason) && Request.Persist)
        {
            TGuardValue<bool> Applying(bApplyingWorkerResult,true);
            Accepted=FNativeEconomyWorker::CommitSkill(MoveTemp(*Result),Players->GetMutablePlayerInfo(),EconomyMutationRevision,EconomyProfileToken(),[&Request](){return Request.Persist();},Reason);
        }
        bEconomyChanged=true;EconomyController.WakeProduction();RequestQueue.Finish(Request.Receipt,Accepted,Reason);OnTransactionQueueChanged.Broadcast();Request.Complete(Accepted,Reason);PumpEconomyRequests();ScheduleManagement();return;
    }
    if(Result->Owned)
    {
        if(!ActiveCommand.IsSet())return;
        auto Request=MoveTemp(ActiveCommand.GetValue());ActiveCommand.Reset();FText Reason;bool Accepted=false;
        const FGuid Object=Request.Owned?Request.Owned->Hull:FGuid();
        if(!bShuttingDown && Request.Validate && Request.Validate(Reason) && Request.Persist)
        {
            TGuardValue<bool> Applying(bApplyingWorkerResult,true);
            Accepted=FNativeEconomyWorker::CommitOwned(MoveTemp(*Result),Players->GetMutablePlayerInfo(),EconomyMutationRevision,EconomyProfileToken(),[&Request](){return Request.Persist();},Reason);
        }
        bEconomyChanged=true;EconomyController.WakeProduction();RequestQueue.Finish(Request.Receipt,Accepted,Reason);OnTransactionQueueChanged.Broadcast();Request.Complete(Accepted,Reason,Object);PumpEconomyRequests();ScheduleManagement();return;
    }
    if(Result->Ledger)
    {
        if(!ActiveCommand.IsSet())return;
        auto Request=MoveTemp(ActiveCommand.GetValue());ActiveCommand.Reset();FText Reason;bool Accepted=false;const FGuid Object=Result->Ledger->Object;
        if(!bShuttingDown && Request.Validate && Request.Validate(Reason) && Request.Persist)
        {
            TGuardValue<bool> Applying(bApplyingWorkerResult,true);
            Accepted=FNativeEconomyWorker::CommitLedger(MoveTemp(*Result),Players->GetEconomy(),EconomyMutationRevision,EconomyProfileToken(),[&Request](){return Request.Persist();},Reason);
        }
        bEconomyChanged=true;EconomyController.WakeProduction();RequestQueue.Finish(Request.Receipt,Accepted,Reason);OnTransactionQueueChanged.Broadcast();Request.Complete(Accepted,Reason,Object);PumpEconomyRequests();ScheduleManagement();return;
    }
    if(Result->Repair)
    {
        if(!ActiveCommand.IsSet())return;
        auto Request=MoveTemp(ActiveCommand.GetValue());ActiveCommand.Reset();FText Reason;bool Accepted=false;
        const auto Step=Result->Repair->Step;
        if(!bShuttingDown && Request.Validate && Request.Validate(Reason) && Request.LiveFleet)
            if(auto* Fleet=Request.LiveFleet())
            {
                TGuardValue<bool> Applying(bApplyingWorkerResult,true);
                Accepted=FNativeEconomyWorker::CommitRepair(MoveTemp(*Result),Players->GetEconomy(),*Fleet,EconomyMutationRevision,EconomyProfileToken(),[Players](){return Players->SaveActivePlayerProgress();},Reason);
            }
        bEconomyChanged=true;EconomyController.WakeProduction();RequestQueue.Finish(Request.Receipt,Accepted,Reason);OnTransactionQueueChanged.Broadcast();
        if(Request.RepairCompleted)Request.RepairCompleted(Accepted,Accepted?Step:FFleetRepairStep{},Reason);
        PumpEconomyRequests();ScheduleManagement();return;
    }
    if(Result->Market)
    {
        if(!ActiveCommand.IsSet())return;
        auto Request=MoveTemp(ActiveCommand.GetValue());ActiveCommand.Reset();FText Reason;bool Accepted=false;
        const FGuid Order=Result->Market->Order;
        if(!bShuttingDown && Request.Market && Request.Validate && Request.Persist && Request.Validate(Reason))
        {
            TGuardValue<bool> Applying(bApplyingWorkerResult,true);
            Accepted=FNativeEconomyWorker::CommitMarket(MoveTemp(*Result),Players->GetEconomy(),EconomyMutationRevision,EconomyProfileToken(),[&Request](){return Request.Persist();},Reason);
        }
        if(Reason.IsEmpty())Reason=INVTEXT("Market request cancelled after a dock or authority change. Nothing exchanged.");
        bEconomyChanged=true;EconomyController.WakeProduction();RequestQueue.Finish(Request.Receipt,Accepted,Reason);OnTransactionQueueChanged.Broadcast();Request.Complete(Accepted,Reason,Order);PumpEconomyRequests();ScheduleManagement();return;
    }
    if(Result->Purchase)
    {
        if(!ActiveCommand.IsSet())return;
        auto Request=MoveTemp(ActiveCommand.GetValue());ActiveCommand.Reset();FText Reason;
        bool Accepted=false;
        if(!bShuttingDown && Request.Validate && Request.Validate(Reason))
        {
            TGuardValue<bool> Applying(bApplyingWorkerResult,true);
            Accepted=FNativeEconomyWorker::CommitPurchase(MoveTemp(*Result),Players->GetMutablePlayerInfo(),EconomyMutationRevision,EconomyProfileToken(),[Players](){return Players->SaveActivePlayerProgress();},Reason);
        }
        if(Reason.IsEmpty())Reason=INVTEXT("Purchase cancelled because its dock or authority changed. No credits were charged.");
        bEconomyChanged=true;EconomyController.WakeProduction();RequestQueue.Finish(Request.Receipt,Accepted,Reason);OnTransactionQueueChanged.Broadcast();Request.Complete(Accepted,Reason);PumpEconomyRequests();ScheduleManagement();return;
    }
    if(!SSWEconomyAuthority::MayAdvanceLocally())return; // Discard a result calculated before cutover.
    bApplyingWorkerResult=true;
    const double Next=Result->NextProductionAt;
    const bool Accepted=FNativeEconomyWorker::Commit(MoveTemp(*Result),Players->GetEconomy(),EconomyMutationRevision,EconomyProfileToken());
    bApplyingWorkerResult=false;
    if(Accepted){WorkerProductionAt=Next;bWorkerInitialized=true;Players->MarkDirty();}
    else{bEconomyChanged=true;EconomyController.WakeProduction();}
    ScheduleManagement();
    PumpEconomyRequests();
}

bool UGalaxyTrafficSubsystem::QueueStorePurchase(FNativeStorePurchase&& Command,TFunction<bool(FText&)>&& Validate,TFunction<void(bool,const FText&)>&& Completed,FText& Reason)
{
    FQueuedEconomyRequest Request;Request.Receipt=Command.Receipt;Request.Label=FText::Format(INVTEXT("PURCHASE {0} x {1}"),FText::FromName(Command.Offer.Id),FText::AsNumber(Command.Quantity));Request.Command=MoveTemp(Command);Request.Validate=MoveTemp(Validate);Request.Completed=MoveTemp(Completed);
    return EnqueueEconomyRequest(MoveTemp(Request),Reason);
}
bool UGalaxyTrafficSubsystem::QueueSkillCommand(FNativeSkillCommand&& Command,TFunction<bool(FText&)>&& Validate,TFunction<bool()>&& Persist,TFunction<void(bool,const FText&)>&& Completed,FText& Reason)
{
    FQueuedEconomyRequest Request;Request.Receipt=Command.Receipt;Request.Label=INVTEXT("SKILL TRAINING / BOOKS");Request.Skill=MakeUnique<FNativeSkillCommand>(MoveTemp(Command));
    Request.Validate=MoveTemp(Validate);Request.Persist=MoveTemp(Persist);Request.Completed=MoveTemp(Completed);return EnqueueEconomyRequest(MoveTemp(Request),Reason);
}
bool UGalaxyTrafficSubsystem::QueueOwnedCommand(FNativeOwnedCommand&& Command,const FText& Label,TFunction<bool(FText&)>&& Validate,TFunction<bool()>&& Persist,TFunction<void(bool,const FText&,FGuid)>&& Completed,FText& Reason)
{
    FQueuedEconomyRequest Request;Request.Receipt=Command.Receipt;Request.bCritical=Command.Action==EOwnedCommand::Loss;Request.Label=Label;Request.Owned=MakeUnique<FNativeOwnedCommand>(MoveTemp(Command));
    Request.Validate=MoveTemp(Validate);Request.Persist=MoveTemp(Persist);Request.MarketCompleted=MoveTemp(Completed);return EnqueueEconomyRequest(MoveTemp(Request),Reason);
}
bool UGalaxyTrafficSubsystem::QueueLedgerCommand(FNativeLedgerCommand&& Command,const FText& Label,TFunction<bool(FText&)>&& Validate,TFunction<bool()>&& Persist,TFunction<void(bool,const FText&,FGuid)>&& Completed,FText& Reason)
{
    FQueuedEconomyRequest Request;Request.Receipt=Command.Receipt;Request.Label=Label;Request.Ledger=MakeUnique<FNativeLedgerCommand>(MoveTemp(Command));
    Request.Validate=MoveTemp(Validate);Request.Persist=MoveTemp(Persist);Request.MarketCompleted=MoveTemp(Completed);return EnqueueEconomyRequest(MoveTemp(Request),Reason);
}
bool UGalaxyTrafficSubsystem::QueueFleetRepair(FNativeFleetRepairCommand&& Command,TFunction<FCampaignFleetState*()>&& Fleet,TFunction<bool(FText&)>&& Validate,TFunction<void(bool,const FFleetRepairStep&,const FText&)>&& Completed,FText& Reason)
{
    FQueuedEconomyRequest Request;Request.Receipt=FGuid::NewGuid();Request.Label=INVTEXT("FLEET MAINTENANCE");
    Request.Repair=MakeUnique<FNativeFleetRepairCommand>(MoveTemp(Command));Request.LiveFleet=MoveTemp(Fleet);Request.Validate=MoveTemp(Validate);Request.RepairCompleted=MoveTemp(Completed);
    return EnqueueEconomyRequest(MoveTemp(Request),Reason);
}
bool UGalaxyTrafficSubsystem::QueueMarketCommand(FNativeMarketCommand&& Command,TFunction<bool(FText&)>&& Validate,TFunction<bool()>&& Persist,TFunction<void(bool,const FText&,FGuid)>&& Completed,FText& Reason)
{
    if(SSWEconomyAuthority::RequiresService())
    {
        auto* Service=GetGameInstance()->GetSubsystem<UEconomyServiceSubsystem>();
        if(!Service){Reason=INVTEXT("The economy connection is unavailable. Nothing exchanged.");return false;}
        return Service->Trade(Command,MoveTemp(Validate),MoveTemp(Completed),Reason);
    }
    FQueuedEconomyRequest Request;Request.Receipt=Command.Receipt;
    const FText Action=Command.Action==EMarketCommand::Trade?(Command.Quote.bBuy?INVTEXT("BUY"):INVTEXT("SELL")):Command.Action==EMarketCommand::PlaceBuy?INVTEXT("BUY ORDER"):Command.Action==EMarketCommand::PlaceSell?INVTEXT("SELL ORDER"):Command.Action==EMarketCommand::Modify?INVTEXT("REPRICE ORDER"):INVTEXT("CANCEL ORDER");
    Request.Label=FText::Format(INVTEXT("{0} {1} x {2}"),Action,FText::FromName(Command.Item),FText::AsNumber(Command.Quantity));Request.Market=MakeUnique<FNativeMarketCommand>(MoveTemp(Command));Request.Validate=MoveTemp(Validate);Request.Persist=MoveTemp(Persist);Request.MarketCompleted=MoveTemp(Completed);
    return EnqueueEconomyRequest(MoveTemp(Request),Reason);
}
bool UGalaxyTrafficSubsystem::EnqueueEconomyRequest(FQueuedEconomyRequest&& Request,FText& Reason)
{
    check(IsInGameThread());
    if(Request.bCritical && !CanQueueTransaction() && !bShuttingDown)
    {
        FGuid Cancel;for(const auto& Pair:PendingCommands)if(!Pair.Value.bCritical){Cancel=Pair.Key;break;}
        if(Cancel.IsValid())CancelQueuedTransaction(Cancel);
    }
    if(!CanQueueTransaction() || UFractalVerseSubsystem::ProcessRole()!=EFractalVerseRole::Disabled)
    {Reason=INVTEXT("The transaction queue is full or unavailable. Nothing exchanged.");return false;}
    if(!Request.Validate || !Request.Validate(Reason))return false;
    if(!EconomyWorker)EconomyWorker=MakeUnique<FNativeEconomyWorker>();
    if(!EconomyWorker->IsAvailable()){Reason=INVTEXT("The economy worker is unavailable. Nothing exchanged.");return false;}
    if(!RequestQueue.Enqueue(Request.Receipt,Request.Label)){Reason=INVTEXT("This request is already queued or completed.");return false;}
    Request.Profile=EconomyProfileToken(false);PendingCommands.Add(Request.Receipt,MoveTemp(Request));OnTransactionQueueChanged.Broadcast();
    PumpEconomyRequests();Reason=INVTEXT("Transaction submitted to the economy. Awaiting saved confirmation.");return true;
}
bool UGalaxyTrafficSubsystem::CancelQueuedTransaction(FGuid Receipt)
{
    check(IsInGameThread());const FText Why=INVTEXT("Queued request cancelled. Nothing exchanged.");
    if(!PendingCommands.Contains(Receipt) || !RequestQueue.Cancel(Receipt,Why))return false;
    auto Request=MoveTemp(PendingCommands.FindChecked(Receipt));PendingCommands.Remove(Receipt);
    OnTransactionQueueChanged.Broadcast();Request.Complete(false,Why);return true;
}
void UGalaxyTrafficSubsystem::PumpEconomyRequests()
{
    check(IsInGameThread());if(bShuttingDown || ActiveCommand.IsSet() || (EconomyWorker && EconomyWorker->IsBusy()))return;
    while(RequestQueue.Next().IsValid())
    {
        const FGuid Id=RequestQueue.Next();auto* Pending=PendingCommands.Find(Id);check(Pending);
        auto* Players=GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();FText Reason;
        if(!Players || !Players->HasLoaded() || Pending->Profile!=EconomyProfileToken(false) || !Pending->Validate || !Pending->Validate(Reason))
        {
            if(Reason.IsEmpty())Reason=INVTEXT("Profile, dock, funds, stock or quote changed. Nothing exchanged.");
            auto Rejected=MoveTemp(*Pending);PendingCommands.Remove(Id);RequestQueue.Start(Id);RequestQueue.Finish(Id,false,Reason);OnTransactionQueueChanged.Broadcast();Rejected.Complete(false,Reason);continue;
        }
        FNativeEconomyInput Input;
        const bool ServiceRepair = Pending->Repair && SSWEconomyAuthority::RequiresService();
        if (!ServiceRepair) Input.State=Players->GetEconomy();
        Input.Revision=EconomyMutationRevision;Input.Profile=EconomyProfileToken();
        if(Pending->Skill)
        {
            Input.Skill=MakeUnique<FNativeSkillCommand>(*Pending->Skill);Input.Skill->Source=Players->GetPlayerInfo().Skills;Input.Skill->SourceQueue=Players->GetPlayerInfo().SkillQueue;
            Input.Skill->NowUtc=FDateTime::UtcNow().ToUnixTimestamp();
        }
        else if(Pending->Owned){Input.Owned=MakeUnique<FNativeOwnedCommand>(*Pending->Owned);Input.Owned->Source=FNativeOwnedState::Capture(Players->GetPlayerInfo());}
        else if(Pending->Ledger)Input.Ledger=MakeUnique<FNativeLedgerCommand>(*Pending->Ledger);
        else if(Pending->Repair)
        {
            Input.Repair=MakeUnique<FNativeFleetRepairCommand>(*Pending->Repair);
            if (ServiceRepair)
                Input.Repair->CaptureServiceInputs(Players->GetEconomy(), Input.State);
        }
        else if(Pending->Market)Input.Market=MakeUnique<FNativeMarketCommand>(*Pending->Market);
        else
        {
            Input.Purchase=MakeUnique<FNativeStorePurchase>();Input.Purchase->Offer=Pending->Command.Offer;Input.Purchase->Dock=Pending->Command.Dock;
            Input.Purchase->Quantity=Pending->Command.Quantity;Input.Purchase->ExpectedTotal=Pending->Command.ExpectedTotal;Input.Purchase->Receipt=Pending->Command.Receipt;
            Input.Purchase->Stored=Players->GetPlayerInfo().StoredShipEquipment;Input.Purchase->Skins=Players->GetPlayerInfo().OwnedShipSkins;
            Input.Purchase->PersonalArms=Players->GetPlayerInfo().OwnedPersonalArms;
            Input.Purchase->DutyDepartment=Players->GetPlayerInfo().OrionDutyDepartment;
        }
        if(!EconomyWorker)EconomyWorker=MakeUnique<FNativeEconomyWorker>();const TWeakObjectPtr<UGalaxyTrafficSubsystem> Weak(this);
        if(EconomyWorker->Submit(MoveTemp(Input),[Weak](){AsyncTask(ENamedThreads::GameThread,[Weak](){if(auto* Owner=Weak.Get())Owner->EconomyWorkerCompleted();});}))
        {
            ActiveCommand=MoveTemp(*Pending);PendingCommands.Remove(Id);RequestQueue.Start(Id);OnTransactionQueueChanged.Broadcast();
        }
        return;
    }
}

void UGalaxyTrafficSubsystem::FlushCriticalOwned()
{
    check(IsInGameThread());
    bool Critical=ActiveCommand.IsSet() && ActiveCommand->bCritical;
    for(const auto& Pair:PendingCommands)Critical|=Pair.Value.bCritical;
    if(!Critical)return;
    // A transition/save barrier, never a flight tick. Native tasks contain no I/O
    // or UI waits. Drain the confirmed loss before retiring its scene/profile.
    TArray<FGuid> Cancel;for(const auto& Pair:PendingCommands)if(!Pair.Value.bCritical)Cancel.Add(Pair.Key);
    for(const auto Id:Cancel)CancelQueuedTransaction(Id);
    if(ActiveCommand.IsSet() && !ActiveCommand->bCritical)
        ActiveCommand->Validate=[](FText& Why){Why=INVTEXT("Cancelled for a scene transition. Nothing exchanged.");return false;};
    while(ActiveCommand.IsSet() || !PendingCommands.IsEmpty())
    {
        if(EconomyWorker && EconomyWorker->IsBusy()){FPlatformProcess::SleepNoStats(.001f);continue;}
        EconomyWorkerCompleted();PumpEconomyRequests();
    }
}

bool UGalaxyTrafficSubsystem::QuiesceForExternal(FString& Reason)
{
    if(IsTransactionPending()){Reason=TEXT("Waiting for the current saved transaction before NPC handoff.");return false;}
    EconomyWorker.Reset();++EconomySessionEpoch;++EconomyMutationRevision;bWorkerInitialized=false;
    if(auto* Simulation=Sim::GetSim())BuildGraph(*Simulation);
    return true;
}
void UGalaxyTrafficSubsystem::QueueNpcProjection(TUniqueFunction<void()> Work)
{
    check(IsInGameThread());
    if(!EconomyWorker)EconomyWorker=MakeUnique<FNativeEconomyWorker>();
    EconomyWorker->QueueProjection(MoveTemp(Work));
}

void UGalaxyTrafficSubsystem::ApplyExternalTraffic(FGalaxyTrafficState&& Incoming)
{
    auto* Players=GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();if(!Players||!Players->HasLoaded())return;
    auto* Simulation=Sim::GetSim();if(Simulation&&(Sectors.IsEmpty()||LastMission!=Simulation->GetMission())){BuildGraph(*Simulation);LastMission=Simulation->GetMission();}
    auto& Current=Players->GetMutablePlayerInfo().Traffic;
    // Stable for this handoff only. Preserve station precedence and fleet depot fallbacks.
    struct FStationPrefix
    {
        const FGalaxyTrafficEndpoint* Entry;
        FString SystemPath;
        FString StationPath;
        bool bTransfer;
    };
    TArray<FStationPrefix> Prefixes;
    Prefixes.Reserve(Endpoints.Num());
    for (const auto& Pair : Endpoints)
    {
        const auto& E = Pair.Value;
        const FString SystemPath = E.System.ToString() + TEXT("/");
        const FString Station = E.Station.ToString();
        Prefixes.Add(FStationPrefix{&E, SystemPath, SystemPath + Station + TEXT("/"),
            Ship::IsTransferStationName(Station)});
    }
    TMap<FName, const FGalaxyTrafficEndpoint*> Resolved;
    const auto Endpoint = [&Resolved, &Prefixes, Players](FName Inventory) -> const FGalaxyTrafficEndpoint*
    {
        if (const auto* Cached = Resolved.Find(Inventory)) return *Cached;
        auto& Result = Resolved.Add(Inventory, nullptr);
        const FString Key = Inventory.ToString();
        const bool bFleetDepot = Key.StartsWith(TEXT("Fleet Repair/")) || Key.StartsWith(TEXT("Fleet Supply/"));
        const auto* Store = bFleetDepot ? Players->GetEconomy().Inventories.Find(Inventory) : nullptr;
        for (const auto& Prefix : Prefixes)
        {
            const auto* E = Prefix.Entry;
            if (!E->Station.IsNone() && Key.StartsWith(Prefix.StationPath))
            {
                Result = E;
                break;
            }
            if (Prefix.bTransfer && (Key.StartsWith(Prefix.SystemPath) || (Store && Store->System == E->System)) &&
                (!Result || E->Id.LexicalLess(Result->Id))) Result = E;
        }
        return Result;
    };
    TMap<FGuid,int32> Previous;
    Previous.Reserve(Current.Journeys.Num());
    for(int32 Row=Current.Journeys.Num()-1;Row>=0;--Row)
        Previous.Add(Current.Journeys[Row].Id,Row);
    for(auto& J:Incoming.Journeys)
    {
        ApplyFreightIdentity(J);
        const bool LocalLeg=LocalFreightLeg(J);
        if (LocalLeg && !BindLocalFreight(J,Sectors))
        {
            J.CurrentSector=NAME_None;
            J.Origin=J.Destination=NAME_None;
        }
        if(const auto* Row=Previous.Find(J.Id))
        {
            const auto& Old=Current.Journeys[*Row];
            if (J.Phase!=Old.Phase) LiveArrivals.Remove(J.Id);
            if (!LocalLeg)
            {
                J.CurrentSector=Old.CurrentSector;
                J.RouteIndex=Old.RouteIndex;
                J.Route=Old.Route;
                J.Origin=Old.Origin;
                J.Destination=Old.Destination;
            }
            if (Simulation && LiveShips.Contains(J.Id) &&
                (J.HullId!=Old.HullId || J.ShipName!=Old.ShipName || J.CurrentSector!=Old.CurrentSector))
            {
                auto* Craft=Simulation->FindShip(TCHAR_TO_UTF8(*LiveShips.FindChecked(J.Id)));
                if (Craft && SSWTrafficThreat::NeedsSimulation(*Craft))
                {
                    J.CurrentSector=Old.CurrentSector;
                    J.RouteIndex=Old.RouteIndex;
                    J.Origin=Old.Origin;
                    J.Destination=Old.Destination;
                }
                else Despawn(*Simulation,J.Id);
            }
        }
        if (LocalLeg) continue;
        if(const auto* From=Endpoint(J.SourceInventory))if(const auto* To=Endpoint(J.DestinationInventory))
        {J.Origin=From->Id;J.Destination=To->Id;if(J.Route.IsEmpty())J.Route=TrafficAI::Route(Sectors,From->Sector,To->Sector);if(J.CurrentSector.IsNone())J.CurrentSector=From->Sector;}
    }
    Incoming.Sequence = FMath::Max(Incoming.Sequence, Current.Sequence);
    for (const auto& Journey : Current.Journeys)
        if (Journey.bPatrol) Incoming.Journeys.Add(Journey);
    TSet<FGuid> Alive;for(const auto& J:Incoming.Journeys)if(!J.IsFinished())Alive.Add(J.Id);
    if(Simulation){TArray<FGuid> Old;LiveShips.GetKeys(Old);for(FGuid Id:Old)if(!Alive.Contains(Id))Despawn(*Simulation,Id);}
    Current=MoveTemp(Incoming);
    auto& Escort=Players->GetMutablePlayerInfo().RepairEscort;
    const auto PreviousEscort=Escort;
    bool bEscortChanged=false;
    for (const auto& Journey : Current.Journeys)
        bEscortChanged |= Escort.Observe(Journey,true);
    if (bEscortChanged && !Players->SaveActivePlayerProgress())
    {
        Escort=PreviousEscort;
        UE_LOG(LogTemp, Warning, TEXT("[GalaxyTraffic] Could not save the repair escort outcome."));
    }
    if(Simulation)for(auto& J:Current.Journeys)if(!J.IsFinished())
    {
        Realize(*Simulation,J,Players->GetEconomy());
        if(const auto* Name=LiveShips.Find(J.Id))if(auto* Craft=Simulation->FindShip(TCHAR_TO_UTF8(**Name)))
        {SSWFreightManifest::FLoad Load;Load.Item=J.Item.ToString();Load.Unit=J.UnitTonnes==1?TEXT("t"):TEXT("units");Craft->SetNpcCargoProjection(J.Hold,MoveTemp(Load));}
    }
}
void UGalaxyTrafficSubsystem::ReportExternalTraffic(TFunctionRef<void(FGuid,bool,bool,EGalaxyTrafficPhase)> Report)
{
    auto* Players=GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();auto* Simulation=Sim::GetSim();if(!Players||!Simulation)return;
    for(const auto& J:Players->GetPlayerInfo().Traffic.Journeys)if(!J.bPatrol && !J.IsFinished())if(const auto* Name=LiveShips.Find(J.Id))
    {
        auto* Craft=Simulation->FindShip(TCHAR_TO_UTF8(**Name));
        // A local waypoint is only a visual leg, never proof of delivery.
        // Let the service clock own pickup, transfer and final settlement.
        if (LocalFreightLeg(J) && (!Craft || (!Craft->IsDead() && !Craft->IsDying()))) continue;
        Report(J.Id,!Craft||Craft->IsDead()||Craft->IsDying(),LiveArrivals.Contains(J.Id),J.Phase);
    }
}

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSharedFreightTest,"Starshatter.Traffic.SharedFreight",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSharedFreightTest::RunTest(const FString&)
{
    FGalaxyTrafficJourney A;
    A.Id=FGuid(100,200,300,400);
    A.Item=TEXT("Ore");
    A.ServerRoute={FName(TEXT("Jarnell/Synad Mining Site")),FName(TEXT("Jarnell/Synad Mining Transfer Station"))};
    auto B=A;
    ApplyFreightIdentity(A);
    ApplyFreightIdentity(B);
    TestTrue(TEXT("Legacy server yields same hull on two clients"),A.HullId.IsValid() && A.HullId==B.HullId && A.HullId!=A.Id);
    TestTrue(TEXT("Stable freighter name"),!A.ShipName.IsEmpty() && A.ShipName==B.ShipName);
    B.HullId=FGuid(1,2,3,4);
    B.ShipName=TEXT("Server ship");
    ApplyFreightIdentity(B);
    TestTrue(TEXT("Explicit service identity wins"),B.HullId==FGuid(1,2,3,4) && B.ShipName==TEXT("Server ship"));
    TMap<FName,FGalaxyTrafficSector> Graph;
    const FName Planet(TEXT("Jarnell/Adonis"));
    for (const auto Id:{A.ServerRoute[0],A.ServerRoute[1],Planet})
    {
        auto& Sector=Graph.Add(Id);
        Sector.Id=Id;
        Sector.System=TEXT("Jarnell");
        Sector.bSurface=Id==A.ServerRoute[0];
    }
    A.Phase=EGalaxyTrafficPhase::Loading;
    TestTrue(TEXT("Pickup in surface region"),BindLocalFreight(A,Graph) && A.CurrentSector==A.ServerRoute[0]);
    A.Phase=EGalaxyTrafficPhase::Traveling;
    A.Remaining=61;
    TestTrue(TEXT("Ascending shuttle stays at surface"),BindLocalFreight(A,Graph) && A.RouteIndex==0);
    A.Remaining=60;
    TestTrue(TEXT("Lift enters transfer orbit"),BindLocalFreight(A,Graph) && A.CurrentSector==A.ServerRoute[1]);
    A.ServerRoute[0]=A.ServerRoute[1];
    A.ServerRoute[1]=TEXT("Jarnell/Adonis Orbital Warehouse");
    A.Remaining=91;
    TestTrue(TEXT("Warehouse leg starts at transfer station"),BindLocalFreight(A,Graph) && A.RouteIndex==0);
    A.Remaining=90;
    TestTrue(TEXT("Warehouse maps to planet orbit"),BindLocalFreight(A,Graph) && A.CurrentSector==Planet);
    TestTrue(TEXT("No surface waypoint retained"),A.Destination==FName(TEXT("Jarnell/Adonis/TransitB")));
    Graph.Remove(Planet);
    TestFalse(TEXT("Missing orbital region cannot silently redirect freight"),BindLocalFreight(A,Graph));
    A.ServerRoute[1]=TEXT("Korius/Rhomin Orbital Warehouse");
    TestFalse(TEXT("A local leg cannot cross a system boundary"),BindLocalFreight(A,Graph));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTrafficGateRouteTest, "Starshatter.Traffic.GateRegions",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTrafficGateRouteTest::RunTest(const FString&)
{
    StarSystem A("Janus", FVector::ZeroVector), B("Solus", FVector(1,0,0));
    OrbitalRegion Entry(&A,"Navara",0,100000,1), Exit(&B,"Trellis",0,100000,1);
    Entry.AddLink("Trellis");
    A.GetAllRegions().append(&Entry);
    B.GetAllRegions().append(&Exit);
    TMap<FName,StarSystem*> Systems;
    Systems.Add(TEXT("Janus"),&A);
    Systems.Add(TEXT("Solus"),&B);
    TMap<FName,FGalaxyTrafficSector> Graph;
    auto Add = [&](FName System, FName Region)
    {
        const FName Key = NodeKey(System,Region);
        auto& Node = Graph.Add(Key);
        Node.Id = Key;
        Node.System = System;
        Node.Region = Region;
        Node.bSurface = false;
        return Key;
    };
    const FName Home = Add(TEXT("Janus"),TEXT("Janek"));
    const FName From = Add(TEXT("Janus"),TEXT("Navara"));
    const FName To = Add(TEXT("Solus"),TEXT("Trellis"));
    const FName Remote = Add(TEXT("Solus"),TEXT("Kalon"));
    ConnectTrafficSectors(Graph,Systems);
    TestTrue(TEXT("Reach local gate"), Graph[Home].Neighbors.Contains(From));
    TestTrue(TEXT("Use outbound gate"), Graph[From].Neighbors.Contains(To));
    TestFalse(TEXT("No departure shortcut"), Graph[Home].Neighbors.Contains(To));
    TestFalse(TEXT("No arrival shortcut"), Graph[From].Neighbors.Contains(Remote));
    TestFalse(TEXT("No implicit reverse"), Graph[To].Neighbors.Contains(From));
    A.GetAllRegions().clear();
    B.GetAllRegions().clear();
    return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPatrolWakeTest,"Starshatter.Traffic.PatrolWake",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FPatrolWakeTest::RunTest(const FString&)
{
    const FVector Start(70000.,5000.,2000.), Velocity(900.,0.,0.);

    TArray<TPair<FVector,double>> Obstacles;
    FVector Reference=Start;
    for (int32 Frame=0;Frame<300;++Frame) Reference+=Velocity/60.;
    TestTrue(TEXT("Five second coast"),PatrolWakePoint(Start,Velocity,5000,1000.,Obstacles).Equals(Reference,.001));
    TestTrue(TEXT("No stale prediction"),PatrolWakePoint(Start,Velocity,5001,1000.,Obstacles)==Start);
    Obstacles.Emplace(Start+Velocity*2.5,100.);
    TestTrue(TEXT("Crossing blocked despite clear endpoints"),PatrolWakePoint(Start,Velocity,5000,1000.,Obstacles)==Start);
    Obstacles.Reset();
    for (int32 I=0;I<128;++I) Obstacles.Emplace(Start+FVector(I*300.,8000.,0.),100.);
    TArray<double> Samples;
    Samples.Reserve(256);
    double WorstError=0.;
    for (int32 I=1;I<=256;++I)
    {
        const double Begin=FPlatformTime::Seconds();
        const FVector P=PatrolWakePoint(Start,Velocity,I*10,1000.,Obstacles);
        Samples.Add((FPlatformTime::Seconds()-Begin)*1.e6);
        WorstError=FMath::Max(WorstError,FVector::Dist(P,Start+Velocity*(I*.01)));
    }
    Samples.Sort();
    AddInfo(FString::Printf(TEXT("Patrol wake 128 obstacles p95 %.3f us worst %.3f us max error %.6f m"),Samples[243],Samples.Last(),WorstError));
    return TestTrue(TEXT("Clear wake path"),WorstError<.001);
}
#endif
