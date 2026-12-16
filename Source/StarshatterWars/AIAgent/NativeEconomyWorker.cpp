#include "NativeEconomyWorker.h"
#include "Async/Async.h"
#include "PerformanceCapture.h"
#include "EconomyAI.h"
#include "EconomyRuntime.h"
#include "SimDataEvents.h"
#include "HAL/ThreadingBase.h"
#include "Misc/QueuedThreadPool.h"
#include "Misc/IQueuedWork.h"
#include "Misc/ScopeLock.h"
#include "Misc/ScopeExit.h"
#include "UObject/Class.h"
class FNativeEconomyWorker::FWork : public IQueuedWork
{
public:
    FWork(FNativeEconomyWorker& InOwner,FNativeEconomyInput&& In,TFunction<void()>&& Done):Owner(InOwner),Input(MoveTemp(In)),Completed(MoveTemp(Done)){}
    void DoThreadedWork()override
    {
        auto Output=MakeUnique<FNativeEconomyResult>(Calculate(MoveTemp(Input)));
        {FScopeLock Lock(&Owner.Mutex);Owner.Result=MoveTemp(Output);Owner.bBusy=false;}
        if(Completed)Completed();delete this;
    }
    void Abandon()override{{FScopeLock Lock(&Owner.Mutex);Owner.bBusy=false;}delete this;}
private:FNativeEconomyWorker& Owner;FNativeEconomyInput Input;TFunction<void()> Completed;
};
void FNativeFleetRepairCommand::CaptureServiceInputs(const FEconomyState& Live, FEconomyState& Snapshot)
{
    Context.bServiceSupplies = true;
    Context.ServiceWorld = Live.NpcAuthorityWorldId;
    Snapshot.NpcAuthorityWorldId = Live.NpcAuthorityWorldId;
    Snapshot.NpcAuthorityRevision = Live.NpcAuthorityRevision;
    Snapshot.FleetRepairOrders = Live.FleetRepairOrders;
    // Service depots and shipyards are read-only. Include existing orders even
    // when their hull has moved since the last assessment.
    const auto Include = [&](FName Id)
    {
        if (!Snapshot.Inventories.Contains(Id))
            if (const auto* Store = Live.Inventories.Find(Id))
                Snapshot.Inventories.Add(Id, *Store);
    };
    for (FName Id : Context.AuthorizedShipyards) Include(Id);
    for (const auto& Pair : Snapshot.FleetRepairOrders) Include(Pair.Value.Depot);
    TSet<FName> Systems{Context.SupplySystem};
    for (const auto& Pair : Fleet.Hulls)
        if (!Pair.Value.System.IsEmpty()) Systems.Add(FName(*Pair.Value.System));
    for (FName System : Systems) Include(RepairAI::Depot(Fleet, Context.AlliedFaction, System));
    for (const auto& Pair : Live.Reservations)
        if (Snapshot.Inventories.Contains(Pair.Value.Inventory)) Snapshot.Reservations.Add(Pair.Key, Pair.Value);
}

FNativeEconomyWorker::FNativeEconomyWorker()
{Pool=FQueuedThreadPool::Allocate();if(!Pool->Create(1,0,TPri_BelowNormal,TEXT("SSW Economy"))){delete Pool;Pool=nullptr;}}
FNativeEconomyWorker::~FNativeEconomyWorker(){if(Pool){Pool->Destroy();delete Pool;}}
bool FNativeEconomyWorker::IsBusy()const{FScopeLock Lock(&Mutex);return bBusy;}
void FNativeEconomyWorker::QueueProjection(TUniqueFunction<void()> Work)
{
    check(IsInGameThread());
    // Projection owns its inputs and posts its own completion. It never
    // consumes the result slot used by player transactions.
    if(Pool)AsyncPool(*Pool,MoveTemp(Work));
    else AsyncTask(ENamedThreads::AnyBackgroundThreadNormalTask,MoveTemp(Work));
}

bool FNativeEconomyWorker::Submit(FNativeEconomyInput&& Input,TFunction<void()> Completed)
{
    FScopeLock Lock(&Mutex);if(!Pool || bBusy || Result)return false;bBusy=true;
    Pool->AddQueuedWork(new FWork(*this,MoveTemp(Input),MoveTemp(Completed)));return true;
}
TUniquePtr<FNativeEconomyResult> FNativeEconomyWorker::TakeResult(){FScopeLock Lock(&Mutex);return MoveTemp(Result);}
FNativeEconomyResult FNativeEconomyWorker::Calculate(FNativeEconomyInput&& Input)
{
    const double MeasurementStarted=FPlatformTime::Seconds();
    ON_SCOPE_EXIT { if(!IsInGameThread())SSWPerformanceCapture::RecordEconomy(FPlatformTime::Seconds()-MeasurementStarted); };
    FNativeEconomyResult Out;Out.Revision=Input.Revision;Out.Profile=MoveTemp(Input.Profile);Out.State=MoveTemp(Input.State);Out.bOffGameThread=!IsInGameThread();
    FSimDataEvents::Suppress(true);auto* PriorChanges=FSimDataEvents::Capture(&Out.Changes);auto* Previous=ProductionEvents::Capture(&Out.Events);ON_SCOPE_EXIT{ProductionEvents::Capture(Previous);FSimDataEvents::Capture(PriorChanges);FSimDataEvents::Suppress(false);};
    if(Input.Skill)
    {Out.Skill=MakeUnique<FNativeSkillReply>(SkillCommandAI::Execute(Out.State,*Input.Skill));return Out;}
    if(Input.Owned)
    {Out.Owned=MakeUnique<FNativeOwnedReply>(OwnedCommandAI::Execute(Out.State,MoveTemp(*Input.Owned)));return Out;}
    if(Input.Ledger)
    {Out.Ledger=MakeUnique<FNativeLedgerReply>(LedgerCommandAI::Execute(Out.State,*Input.Ledger));return Out;}
    if(Input.Repair)
    {
        Out.Repair=MakeUnique<FNativeFleetRepairReply>();auto& Reply=*Out.Repair;
        Reply.bOrdersOnly = Input.Repair->Context.bServiceSupplies;
        Reply.ServiceWorld = Out.State.NpcAuthorityWorldId;
        Reply.ServiceRevision = Out.State.NpcAuthorityRevision;
        Reply.Source=Input.Repair->Fleet;Reply.Fleet=MoveTemp(Input.Repair->Fleet);
        Reply.Step=RepairAI::Advance(Reply.Fleet,Out.State,Input.Repair->Context,Input.Repair->Policy);return Out;
    }
    if(Input.Market)
    {
        Out.Market=MakeUnique<FNativeMarketReply>(MarketCommandAI::Execute(Out.State,*Input.Market));return Out;
    }
    if(Input.Purchase)
    {
        auto& Command=*Input.Purchase;Out.Purchase=MakeUnique<FNativeStorePurchaseResult>();auto& Reply=*Out.Purchase;Reply.Receipt=Command.Receipt;
        Reply.SourceStored=Command.Stored;Reply.SourceSkins=Command.Skins;
        FS_PlayerGameInfo Candidate;Candidate.Economy=MoveTemp(Out.State);Candidate.StoredShipEquipment=MoveTemp(Command.Stored);Candidate.OwnedShipSkins=MoveTemp(Command.Skins);
        Reply.SourcePersonalArms=Command.PersonalArms;
        Reply.SourceDutyDepartment=Command.DutyDepartment;
        Candidate.OwnedPersonalArms=MoveTemp(Command.PersonalArms);
        Candidate.OrionDutyDepartment=Command.DutyDepartment;
        if(Command.Quantity>0 && Command.Offer.Price>0 && Command.Offer.Price<=MAX_int64/Command.Quantity && Command.ExpectedTotal==Command.Offer.Price*Command.Quantity)
            Reply.bSucceeded=ShipStoreAI::Purchase(Candidate,Command.Offer,Command.Quantity,Command.Dock,true,Command.Receipt,[]{return true;},Reply.Reason);
        else Reply.Reason=INVTEXT("The purchase quote is invalid or changed. No credits were charged.");
        Out.State=MoveTemp(Candidate.Economy);Reply.Stored=MoveTemp(Candidate.StoredShipEquipment);Reply.Skins=MoveTemp(Candidate.OwnedShipSkins);
        Reply.PersonalArms=MoveTemp(Candidate.OwnedPersonalArms);return Out;
    }
    auto& State=Out.State;const double Now=State.EconomyClockSeconds;
    if(!FMath::IsFinite(Now) || Now<0)return Out;
    if(State.BackgroundMineDeadlines.IsEmpty())for(const auto& Mine:Input.Mines)
    {State.BackgroundMineDeadlines.Add(Mine.Id,Now+60);State.BackgroundMineLastCycle.Add(Mine.Id,Now);State.NextBackgroundMineAt=Now+60;}
    if(Input.bInventoryChanged || (State.NextBackgroundMineAt>0 && Now>=State.NextBackgroundMineAt))
    {
        State.NextBackgroundMineAt=0;
        for(const auto& Mine:Input.Mines)
        {
            double& Due=State.BackgroundMineDeadlines.FindOrAdd(Mine.Id);double& Last=State.BackgroundMineLastCycle.FindOrAdd(Mine.Id,Now);
            const FName Hold=FEconomyRuntime::Warehouse(Mine.System.ToString(),Mine.Region.ToString(),TEXT("Ore"));
            const auto HasSpace=[&](){const auto* Inv=State.Inventories.Find(Hold);return !Inv || FEconomyLedger::Used(*Inv)<Inv->CapacityTonnes-UE_SMALL_NUMBER;};
            if(State.BackgroundOreRemaining.Contains(Mine.Id) && State.BackgroundOreRemaining.FindRef(Mine.Id)<=0){Due=0;continue;}
            if(Due<=0 && Input.bInventoryChanged && HasSpace()){Last=Now;Due=Now+60;}
            if(Due>0 && Now>=Due)
            {EconomyAI::AdvanceMine(State,Mine.Id,Hold,Mine.System,Mine.Item,Mine.Reserve,Mine.Rate,Mine.Capacity,FMath::Max(UE_SMALL_NUMBER,Now-Last));Last=Now;Due=HasSpace()?Now+60:0;}
            if(Due>0 && (State.NextBackgroundMineAt<=0 || Due<State.NextBackgroundMineAt))State.NextBackgroundMineAt=Due;
        }
    }
    EconomyAI Controller;Controller.AdvanceProduction(State,Input.Facilities,Input.Recipes);Out.NextProductionAt=Controller.ProductionDeadline();
    if(State.NextRegionalPriceAt<=0)State.NextRegionalPriceAt=Now;
    if(Now>=State.NextRegionalPriceAt && !Input.Goods.IsEmpty())
    {Controller.AdvancePlain(State,Input.Goods,FMath::Max(UE_SMALL_NUMBER,Now-State.LastRegionalPriceAt),Input.NowUtc);State.LastRegionalPriceAt=Now;State.NextRegionalPriceAt=Now+60;}
    return Out;
}
bool FNativeEconomyWorker::CommitPurchase(FNativeEconomyResult&& Result,FS_PlayerGameInfo& Live,uint64 Revision,const FString& Profile,TFunctionRef<bool()> Save,FText& Reason)
{
    check(IsInGameThread());
    if(!Result.Purchase || !Result.Purchase->bSucceeded){Reason=Result.Purchase?Result.Purchase->Reason:INVTEXT("No purchase result.");return false;}
    if(Result.bCommitted || Result.Revision!=Revision || Result.Profile!=Profile)
    {Reason=INVTEXT("Your profile or inventory changed while processing the purchase. No credits were charged; please retry.");return false;}
    bool SameStores=Live.StoredShipEquipment.Num()==Result.Purchase->SourceStored.Num();
    if(SameStores)for(int32 I=0;I<Live.StoredShipEquipment.Num();++I)
        if(!FStoredShipEquipment::StaticStruct()->CompareScriptStruct(&Live.StoredShipEquipment[I],&Result.Purchase->SourceStored[I],0)){SameStores=false;break;}
    bool SameSkins=Live.OwnedShipSkins.Num()==Result.Purchase->SourceSkins.Num();
    if(SameSkins)for(const auto Id:Live.OwnedShipSkins)if(!Result.Purchase->SourceSkins.Contains(Id)){SameSkins=false;break;}
    bool SamePersonalArms=Live.OwnedPersonalArms.Num()==Result.Purchase->SourcePersonalArms.Num();
    if(SamePersonalArms)for(const auto Id:Live.OwnedPersonalArms)
        if(!Result.Purchase->SourcePersonalArms.Contains(Id)){SamePersonalArms=false;break;}
    const bool SidearmAccessChanged=Live.OrionDutyDepartment!=Result.Purchase->SourceDutyDepartment;
    if(!SameStores || !SameSkins || !SamePersonalArms || SidearmAccessChanged){Reason=INVTEXT("Local equipment or licenses changed during processing. Nothing was charged; please retry.");return false;}
    const auto Before=Live;FScopedSimDataChangeBatch Batch(Live.Economy);auto Reply=MoveTemp(Result.Purchase);
    if(!Commit(MoveTemp(Result),Live.Economy,Revision,Profile))return false;
    Live.StoredShipEquipment=MoveTemp(Reply->Stored);Live.OwnedShipSkins=MoveTemp(Reply->Skins);
    Live.OwnedPersonalArms=MoveTemp(Reply->PersonalArms);
    if(!Save()){Live=Before;Reason=INVTEXT("Could not save the purchase. Credits and inventory restored.");return false;}
    Reason=Reply->Reason;return true;
}
bool FNativeEconomyWorker::Commit(FNativeEconomyResult&& Result,FEconomyState& Live,uint64 Revision,const FString& Profile)
{
    check(IsInGameThread());
    if(Result.Purchase || Result.Market || Result.Repair || Result.Ledger || Result.Owned || Result.Skill || Result.bCommitted || Result.Revision!=Revision || Result.Profile!=Profile)return false;
    Result.bCommitted=true;
    // Clock pumping is not a commercial mutation; never rewind it to a worker snapshot.
    Result.State.EconomyClockSeconds=FMath::Max(Live.EconomyClockSeconds,Result.State.EconomyClockSeconds);
    // These live-game domains are not processed by this first worker step.
    // Preserve them even when a movement/scan update did not constitute a ledger transaction.
    Result.State.MiningLeases=MoveTemp(Live.MiningLeases);
    Result.State.MiningDrones=MoveTemp(Live.MiningDrones);
    Result.State.MiningOptics=MoveTemp(Live.MiningOptics);
    Result.State.Contracts=MoveTemp(Live.Contracts);
    Result.State.MarketOrders=MoveTemp(Live.MarketOrders);
    Result.State.GroundFactories=MoveTemp(Live.GroundFactories);
    Result.State.OfflineFacilities=MoveTemp(Live.OfflineFacilities);
    Live=MoveTemp(Result.State);
    for(const auto& Event:Result.Events)ProductionEvents::Emit(Event.Facility,Event.Job,Event.Phase,Event.Reason);
    FSimDataEvents::Publish(Live,Result.Changes);return true;
}
bool FNativeEconomyWorker::CommitMarket(FNativeEconomyResult&& Result,FEconomyState& Live,uint64 Revision,const FString& Profile,TFunctionRef<bool()> Save,FText& Reason)
{
    check(IsInGameThread());
    if(!Result.Market || !Result.Market->bSucceeded){Reason=Result.Market?Result.Market->Reason:INVTEXT("No market result.");return false;}
    if(Result.bCommitted || Result.Revision!=Revision || Result.Profile!=Profile)
    {Reason=INVTEXT("Market, profile or inventory changed during processing. Nothing exchanged; please retry.");return false;}
    bool Same=Live.MarketOrders.Num()==Result.Market->SourceOrders.Num();
    if(Same)for(const auto& Pair:Live.MarketOrders)
    {
        const auto* Source=Result.Market->SourceOrders.Find(Pair.Key);
        if(!Source || !FMarketOrder::StaticStruct()->CompareScriptStruct(&Pair.Value,Source,0)){Same=false;break;}
    }
    if(!Same){Reason=INVTEXT("The order book changed while processing. Nothing exchanged; please retry.");return false;}
    const auto Before=Live;FScopedSimDataChangeBatch Batch(Live);auto Reply=MoveTemp(Result.Market);auto Orders=MoveTemp(Result.State.MarketOrders);
    if(!Commit(MoveTemp(Result),Live,Revision,Profile))return false;
    Live.MarketOrders=MoveTemp(Orders);
    if(!Save()){Live=Before;Reason=INVTEXT("Could not save the market change. Cargo, credits, escrow and reservations restored.");return false;}
    Reason=Reply->Reason;return true;
}

bool FNativeEconomyWorker::CommitRepair(FNativeEconomyResult&& Result,FEconomyState& Live,FCampaignFleetState& Fleet,uint64 Revision,const FString& Profile,TFunctionRef<bool()> Save,FText& Reason)
{
    check(IsInGameThread());
    if(!Result.Repair || Result.bCommitted || Result.Revision!=Revision || Result.Profile!=Profile ||
        !FCampaignFleetState::StaticStruct()->CompareScriptStruct(&Fleet,&Result.Repair->Source,0))
    {Reason=INVTEXT("Fleet, profile or supplies changed; repair work will be reassessed.");return false;}
    if (Result.Repair->bOrdersOnly && (Result.Repair->ServiceWorld != Live.NpcAuthorityWorldId ||
        Result.Repair->ServiceRevision != Live.NpcAuthorityRevision))
    { Reason=INVTEXT("The supply projection changed. Repairs will be reassessed."); return false; }
    auto Reply=MoveTemp(Result.Repair);
    if(!Reply->Step.bChanged){Result.bCommitted=true;return true;}
    if (Reply->bOrdersOnly)
    {
        // Never commit the partial snapshot or worker changes to server stock.
        auto Previous = MoveTemp(Live.FleetRepairOrders);
        Live.FleetRepairOrders = MoveTemp(Result.State.FleetRepairOrders);
        if (!Save())
        {
            Live.FleetRepairOrders = MoveTemp(Previous);
            Reason = INVTEXT("Could not save repair orders. Nothing consumed.");
            return false;
        }
        Result.bCommitted = true;
        Fleet = MoveTemp(Reply->Fleet);
        FSimDataEvents::Publish(Live);
        return true;
    }
    const auto Before=Live;FScopedSimDataChangeBatch Batch(Live);
    if(!Commit(MoveTemp(Result),Live,Revision,Profile))return false;
    if(!Save()){Live=Before;Reason=INVTEXT("Could not save fleet repair supplies and work. Nothing consumed.");return false;}
    Fleet=MoveTemp(Reply->Fleet);Reason=INVTEXT("Fleet repair work saved.");return true;
}

bool FNativeEconomyWorker::CommitLedger(FNativeEconomyResult&& Result,FEconomyState& Live,uint64 Revision,const FString& Profile,TFunctionRef<bool()> Save,FText& Reason)
{
    check(IsInGameThread());
    if(!Result.Ledger || !Result.Ledger->bSucceeded){Reason=Result.Ledger?Result.Ledger->Reason:INVTEXT("No service result.");return false;}
    if(Result.bCommitted || Result.Revision!=Revision || Result.Profile!=Profile)
    {Reason=INVTEXT("Profile or inventory changed. Request rejected without exchange.");return false;}
    if(Result.Ledger->bContracts)
    {
        bool Same=Live.Contracts.Num()==Result.Ledger->SourceContracts.Num();
        if(Same)for(const auto& Pair:Live.Contracts){const auto* Old=Result.Ledger->SourceContracts.Find(Pair.Key);if(!Old || !FContractTransaction::StaticStruct()->CompareScriptStruct(&Pair.Value,Old,0)){Same=false;break;}}
        if(!Same){Reason=INVTEXT("Contract changed while processing. Nothing exchanged.");return false;}
    }
    if(Result.Ledger->bOrders)
    {
        bool Same=Live.MarketOrders.Num()==Result.Ledger->SourceOrders.Num();
        if(Same)for(const auto& Pair:Live.MarketOrders){const auto* Old=Result.Ledger->SourceOrders.Find(Pair.Key);if(!Old || !FMarketOrder::StaticStruct()->CompareScriptStruct(&Pair.Value,Old,0)){Same=false;break;}}
        if(!Same){Reason=INVTEXT("Orders changed while processing. Nothing exchanged.");return false;}
    }
    auto Reply=MoveTemp(Result.Ledger);
    if(!Reply->bChanged){Result.bCommitted=true;return true;}
    const auto Before=Live;auto Contracts=MoveTemp(Result.State.Contracts);auto Orders=MoveTemp(Result.State.MarketOrders);FScopedSimDataChangeBatch Batch(Live);
    if(!Commit(MoveTemp(Result),Live,Revision,Profile))return false;
    if(Reply->bContracts)Live.Contracts=MoveTemp(Contracts);
    if(Reply->bOrders)Live.MarketOrders=MoveTemp(Orders);
    if(!Save()){Live=Before;Reason=INVTEXT("Could not save. Credits, cargo, contracts, jobs and reservations restored.");return false;}
    Reason=Reply->Reason;return true;
}

bool FNativeEconomyWorker::CommitOwned(FNativeEconomyResult&& Result,FS_PlayerGameInfo& Live,uint64 Revision,const FString& Profile,TFunctionRef<bool()> Save,FText& Reason)
{
    check(IsInGameThread());
    if(!Result.Owned || !Result.Owned->bSucceeded){Reason=Result.Owned?Result.Owned->Reason:INVTEXT("No ownership result.");return false;}
    if(Result.bCommitted || Result.Revision!=Revision || Result.Profile!=Profile || !Result.Owned->Source.Matches(Live))
    {Reason=INVTEXT("Pilot, hangar or equipment changed. Ownership request rejected without exchange.");return false;}
    const auto Before=Live;auto Reply=MoveTemp(Result.Owned);FScopedSimDataChangeBatch Batch(Live.Economy);
    auto Leases=MoveTemp(Result.State.MiningLeases);auto Drones=MoveTemp(Result.State.MiningDrones);auto Optics=MoveTemp(Result.State.MiningOptics);
    if(!Commit(MoveTemp(Result),Live.Economy,Revision,Profile))return false;Reply->Owned.Apply(Live);
    if(Reply->bLoss){Live.Economy.MiningLeases=MoveTemp(Leases);Live.Economy.MiningDrones=MoveTemp(Drones);Live.Economy.MiningOptics=MoveTemp(Optics);}
    if(!Save()){Live=Before;Reason=INVTEXT("Could not save. Hulls, credits, insurance and stored equipment restored.");return false;}
    Reason=Reply->Reason;return true;
}

bool FNativeEconomyWorker::CommitSkill(FNativeEconomyResult&& Result,FS_PlayerGameInfo& Live,uint64 Revision,const FString& Profile,TFunctionRef<bool()> Save,FText& Reason)
{
    check(IsInGameThread());
    if(!Result.Skill || !Result.Skill->bSucceeded){Reason=Result.Skill?Result.Skill->Reason:INVTEXT("No skill result.");return false;}
    bool Same=Live.Skills.Num()==Result.Skill->Source.Num() && Live.SkillQueue.Num()==Result.Skill->SourceQueue.Num();
    if(Same)for(const auto& Pair:Live.Skills){const auto* Old=Result.Skill->Source.Find(Pair.Key);if(!Old || !FSkillProgress::StaticStruct()->CompareScriptStruct(&Pair.Value,Old,0)){Same=false;break;}}
    if(Same)for(int32 I=0;I<Live.SkillQueue.Num();++I)if(!FSkillTrainingEntry::StaticStruct()->CompareScriptStruct(&Live.SkillQueue[I],&Result.Skill->SourceQueue[I],0)){Same=false;break;}
    if(!Same || Result.bCommitted || Result.Revision!=Revision || Result.Profile!=Profile)
    {Reason=INVTEXT("Pilot, skills or queue changed. Nothing charged; please retry.");return false;}
    auto Reply=MoveTemp(Result.Skill);Reason=Reply->Reason;
    if(!Reply->bChanged){Result.bCommitted=true;return true;}
    const auto Before=Live;FScopedSimDataChangeBatch Batch(Live.Economy);
    if(!Commit(MoveTemp(Result),Live.Economy,Revision,Profile))return false;
    Live.Skills=MoveTemp(Reply->Skills);Live.SkillQueue=MoveTemp(Reply->Queue);
    if(!Save()){Live=Before;Reason=INVTEXT("Could not save. Skill books, training queue and credits restored.");return false;}
    return true;
}
