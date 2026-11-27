#include "NpcTradeAI.h"
#include "GameStructs.h"
#include "TransactionAI.h"
#include "SimDataEvents.h"
#include "SerializedHullStockAI.h"
#include "Engine/DataTable.h"
namespace NpcTradeAI
{
FName Escrow(FGuid Id){return FName(*(TEXT("Player trade escrow/")+Id.ToString(EGuidFormats::Digits)));}
namespace
{
struct FSilence {FSilence(){FSimDataEvents::Suppress(true);}~FSilence(){FSimDataEvents::Suppress(false);}};
bool Fail(FText& Reason,const TCHAR* Text){Reason=FText::FromString(Text);return false;}
bool Same(const FNpcTradeReceipt& A,const FNpcTradeReceipt& B)
{return A.Id==B.Id&&A.Principal==B.Principal&&A.WorldId==B.WorldId&&A.Owner==B.Owner&&A.Inventory==B.Inventory&&A.Market==B.Market&&A.Item==B.Item&&A.Quantity==B.Quantity&&A.UnitTonnes==B.UnitTonnes&&A.TotalCredits==B.TotalCredits&&A.BaseCredits==B.BaseCredits&&A.TaxCredits==B.TaxCredits&&A.bBuying==B.bBuying;}
template<typename F>bool Commit(FEconomyState& State,F&& Mutation,TFunctionRef<bool()> Save,FText& Reason)
{
    auto Candidate=State;bool Accepted=false;
    {FSilence Quiet;Accepted=Mutation(Candidate);}
    if(!Accepted)return false;
    auto Before=MoveTemp(State);State=MoveTemp(Candidate);
    if(!Save()){State=MoveTemp(Before);return Fail(Reason,TEXT("Could not save the trade. Player credits and cargo are unchanged."));}
    FSimDataEvents::Publish(State);return true;
}
void Describe(FEconomyState& State,const FNpcTradeReceipt& Trade)
{
    if(State.Journal.IsEmpty())return;
    auto& Entry=State.Journal.Last();Entry.Reference=Trade.Id;Entry.Category=EWalletTransactionCategory::Market;
    Entry.Item=Trade.Item;Entry.Quantity=Trade.Quantity;Entry.UnitPrice=double(Trade.TotalCredits)/Trade.Quantity;
    Entry.Source=Trade.bBuying?Trade.Market:Trade.Inventory;Entry.Destination=Trade.bBuying?Trade.Inventory:Trade.Market;
    Entry.BaseCredits=Trade.BaseCredits;Entry.TaxCredits=Trade.TaxCredits;
}
}
bool Stage(FEconomyState& State,const FNpcTradeReceipt& Trade,TFunctionRef<bool()> Save,FText& Reason,int64 OrderLimit)
{
    Reason=FText::GetEmpty();
    if(const auto* Prior=State.NpcTradeOutbox.Find(Trade.Id))
        return Same(*Prior,Trade)||Fail(Reason,TEXT("This trade identifier already belongs to another request."));
    if(Trade.WorldId.IsEmpty()||Trade.WorldId.Len()>128||!Trade.Id.IsValid()||!Trade.Principal.StartsWith(TEXT("Pilot/"))||Trade.Principal.Len()>128||!FEconomyLedger::IsPlayerOwner(State,Trade.Owner)||Trade.Inventory.IsNone()||Trade.Item.IsNone()||Trade.Market.IsNone()||
        !FMath::IsFinite(Trade.Quantity)||Trade.Quantity<=0||Trade.Quantity>1.e6||!FMath::IsFinite(Trade.UnitTonnes)||Trade.UnitTonnes<=0||!FMath::IsFinite(Trade.Quantity*Trade.UnitTonnes)||Trade.Quantity*Trade.UnitTonnes>1.e15||
        Trade.TotalCredits<=0||Trade.TotalCredits>9000000000000000LL||Trade.BaseCredits<0||Trade.TaxCredits<0||Trade.BaseCredits>Trade.TotalCredits||Trade.TotalCredits-Trade.BaseCredits!=Trade.TaxCredits)
        return Fail(Reason,TEXT("Invalid prepared NPC trade. Nothing exchanged."));
    return Commit(State,[&](FEconomyState& Work){
        auto* Hold=Work.Inventories.Find(Trade.Inventory);const double Mass=Trade.Quantity*Trade.UnitTonnes;const FName Pending=Escrow(Trade.Id);
        if(!Hold||Hold->Owner!=Trade.Owner||!Hold->bOperational||Work.Inventories.Contains(Pending)||Work.Wallets.Contains(Pending))return Fail(Reason,TEXT("The player's selected inventory is unavailable."));
        if(Trade.bBuying){
            if(FEconomyLedger::Used(*Hold)+Hold->ReservedOutputTonnes+Mass>Hold->CapacityTonnes+UE_SMALL_NUMBER||Work.Wallets.FindRef(Trade.Owner)<Trade.TotalCredits)
                return Fail(Reason,TEXT("Insufficient player credits or cargo space."));
            if(Trade.TotalCredits>0&&!FEconomyLedger::Pay(Work,Trade.Owner,Pending,Trade.TotalCredits,FGuid::NewGuid(),TEXT("Pending NPC purchase escrow")))return false;
            Describe(Work,Trade);Hold->ReservedOutputTonnes+=Mass;
        }else{
            const auto System=Hold->System;
            if(!FEconomyLedger::CreateInventory(Work,Pending,Trade.Owner,System,Mass)||!FEconomyLedger::Transfer(Work,Trade.Owner,Trade.Inventory,Pending,Trade.Item,Trade.Quantity))return Fail(Reason,TEXT("Sale cargo is unavailable or reserved by another operation."));
            Work.Inventories.FindChecked(Trade.Inventory).ReservedOutputTonnes+=Mass;
        }
        if (OrderLimit>0)
        {
            if (Work.MarketOrders.Contains(Trade.Id)) return false;
            auto& Order=Work.MarketOrders.Add(Trade.Id);
            Order.Id=Trade.Id;Order.Owner=Trade.Owner;Order.Market=Trade.Market;Order.Inventory=Trade.Inventory;
            Order.Item=Trade.Item;Order.Quantity=Order.Remaining=Trade.Quantity;Order.UnitTonnes=Trade.UnitTonnes;
            Order.UnitPrice=OrderLimit;Order.Side=Trade.bBuying?EMarketOrderSide::Buy:EMarketOrderSide::Sell;
            Order.CreatedUtc=FDateTime::UtcNow().ToUnixTimestamp();Order.ExpiresUtc=Order.CreatedUtc+86400;
            Order.EscrowCredits=Trade.bBuying?Trade.TotalCredits:0;
        }
        auto Stored=Trade;Stored.Phase=ENpcTradePhase::Escrowed;Work.NpcTradeOutbox.Add(Trade.Id,MoveTemp(Stored));return true;
    },Save,Reason);
}
bool Resolve(FEconomyState& State,FGuid Id,bool Committed,TFunctionRef<bool()> Save,FText& Reason)
{
    Reason=FText::GetEmpty();const auto* Prior=State.NpcTradeOutbox.Find(Id);
    if(!Prior)return Fail(Reason,TEXT("The player has no durable escrow for this receipt."));
    if(Prior->Phase!=ENpcTradePhase::Escrowed)return (Committed?Prior->Phase==ENpcTradePhase::Applied:Prior->Phase==ENpcTradePhase::Refunded)||Fail(Reason,TEXT("The settlement contradicts an already applied player receipt."));
    return Commit(State,[&](FEconomyState& Work){
        auto& Trade=Work.NpcTradeOutbox.FindChecked(Id);const auto Pending=Escrow(Id);const double Mass=Trade.Quantity*Trade.UnitTonnes;
        auto* Hold=Work.Inventories.Find(Trade.Inventory);
        if(!Hold||Hold->Owner!=Trade.Owner||!Hold->bOperational)return Fail(Reason,TEXT("Trade delivery is waiting for its player inventory. The receipt is retained."));
        Hold->ReservedOutputTonnes=FMath::Max(0.0,Hold->ReservedOutputTonnes-Mass);
        if(Trade.bBuying){
            if(Work.Wallets.FindRef(Pending)<Trade.TotalCredits)return Fail(Reason,TEXT("Trade payment escrow is incomplete. No delivery was applied."));
            if(Committed){
                if(!FEconomyLedger::Deposit(Work,Trade.Inventory,Trade.Item,Trade.Quantity,Trade.UnitTonnes))return Fail(Reason,TEXT("Trade delivery is waiting for cargo space."));
                if(Trade.TotalCredits>0&&!TransactionAI::ReconcileExternalBalance(Work,Pending,Work.Wallets.FindRef(Pending)-Trade.TotalCredits,TEXT("NPC purchase settled"),Trade.Market,EWalletTransactionCategory::Market,Id))return false;
                Describe(Work,Trade);
            }else if(Trade.TotalCredits>0&&!FEconomyLedger::Pay(Work,Pending,Trade.Owner,Trade.TotalCredits,FGuid::NewGuid(),TEXT("NPC purchase escrow refunded")))return false;
        }else if(Committed){
            const auto Balance=Work.Wallets.FindRef(Trade.Owner);
            if(Balance>MAX_int64-Trade.BaseCredits||!FEconomyLedger::Withdraw(Work,Trade.Owner,Pending,Trade.Item,Trade.Quantity))return Fail(Reason,TEXT("Sale settlement is waiting for its escrow cargo or wallet."));
            if(Trade.BaseCredits>0&&!TransactionAI::ReconcileExternalBalance(Work,Trade.Owner,Balance+Trade.BaseCredits,TEXT("NPC sale settled"),Trade.Market,EWalletTransactionCategory::Market,Id))return false;
            Describe(Work,Trade);
        }else if(!FEconomyLedger::Transfer(Work,Trade.Owner,Pending,Trade.Inventory,Trade.Item,Trade.Quantity))return Fail(Reason,TEXT("Sale refund is waiting for cargo space. Its escrow is retained."));
        if (auto* Order=Work.MarketOrders.Find(Id))
        {
            Order->State=Committed?EMarketOrderState::Filled:EMarketOrderState::Cancelled;
            if (Committed) Order->Remaining=0;
            Order->EscrowCredits=0;
        }
        Trade.Phase=Committed?ENpcTradePhase::Applied:ENpcTradePhase::Refunded;
        return true;
    },Save,Reason);
}
bool StageHull(FS_PlayerGameInfo& PilotInfo,const FNpcTradeReceipt& Trade,TFunctionRef<bool()> Save,FText& Reason)
{
    auto& State=PilotInfo.Economy;
    const auto Id=Trade.HullPayload.HullId;
    if (!Trade.Id.IsValid() || !Id.IsValid() || Trade.HullPayload.Design.IsNone() || Trade.WorldId.IsEmpty() ||
        Trade.TotalCredits<=0 || Trade.BaseCredits<0 || Trade.TaxCredits!=Trade.TotalCredits-Trade.BaseCredits)
        return Fail(Reason,TEXT("Invalid hull receipt."));
    if (const auto* Old=State.NpcTradeOutbox.Find(Trade.Id))
        return Same(*Old,Trade)&&Old->HullPayload.HullId==Id;
    auto* Existing=PilotInfo.HangarShips.FindByPredicate([Id](const auto& Hull){return Hull.HullId==Id;});
    if (Trade.bBuying)
    {
        if ((Existing&&!Existing->bSold&&!Existing->bLost) || State.Wallets.FindRef(Trade.Owner)<Trade.TotalCredits)
            return Fail(Reason,TEXT("The hull or purchase funds are unavailable."));
    }
    else if (!Existing || Existing->bSold || Existing->bLost || PilotInfo.AssignedHangarHull==Id)
        return Fail(Reason,TEXT("The hull cannot enter sale escrow."));
    for (const auto& Pair:State.NpcTradeOutbox)
        if (Pair.Value.HullPayload.HullId==Id && Pair.Value.Phase==ENpcTradePhase::Escrowed)
            return Fail(Reason,TEXT("This hull already has a pending transaction."));
    auto Before=PilotInfo;
    {
        FSilence Quiet;
        if(Trade.bBuying)
        {
            if(Trade.Market.ToString().StartsWith(TEXT("Fleet/")) &&
                !SerializedHullStockAI::Reserve(State,Id,Trade.Id,Trade.Market,Trade.HullPayload.Design))
                return Fail(Reason,TEXT("The squadron hull is no longer available."));
            if(!FEconomyLedger::Pay(State,Trade.Owner,Escrow(Trade.Id),Trade.TotalCredits,FGuid::NewGuid(),TEXT("Pending hull purchase")))
            {
                PilotInfo=MoveTemp(Before);
                return false;
            }
        }
        if (!Trade.bBuying) Existing->bSold=true;
        State.NpcTradeOutbox.Add(Trade.Id,Trade);
    }
    if (!Save()){PilotInfo=MoveTemp(Before);return Fail(Reason,TEXT("Could not save hull escrow."));}
    FSimDataEvents::Publish(State);return true;
}

bool ResolveHull(FS_PlayerGameInfo& PilotInfo,FGuid Receipt,bool Committed,TFunctionRef<bool()> Save,FText& Reason)
{
    auto& State=PilotInfo.Economy;
    auto* Trade=State.NpcTradeOutbox.Find(Receipt);
    if (!Trade || !Trade->HullPayload.HullId.IsValid()) return Fail(Reason,TEXT("Missing saved hull escrow."));
    const auto Target=Committed?ENpcTradePhase::Applied:ENpcTradePhase::Refunded;
    if(Trade->Phase!=ENpcTradePhase::Escrowed)return Trade->Phase==Target;
    if(Trade->bBuying && State.Wallets.FindRef(Escrow(Receipt))!=Trade->TotalCredits)
        return Fail(Reason,TEXT("Hull purchase escrow is incomplete."));
    const auto Id=Trade->HullPayload.HullId;
    auto* Existing=PilotInfo.HangarShips.FindByPredicate([Id](const auto& Hull){return Hull.HullId==Id;});
    if ((!Trade->bBuying && (!Existing || !Existing->bSold)) || (Trade->bBuying && Existing && !Existing->bSold && !Existing->bLost))
        return Fail(Reason,TEXT("Hull ownership changed while escrow was pending."));
    auto Before=PilotInfo;
    bool Applied=true;
    {
        FSilence Quiet;
        if(Trade->bBuying)
        {
            if(Trade->Market.ToString().StartsWith(TEXT("Fleet/")))
            {
                auto* Reserve=State.SerializedHulls.Find(Id);
                if(!Reserve||Reserve->ReservedBy!=Receipt)return Fail(Reason,TEXT("The squadron hull reservation is missing."));
                if(Committed)
                {
                    const auto* Store=State.Inventories.Find(Trade->Market);
                    const auto Item=DataTableUtils::MakeValidName(Trade->HullPayload.Design.ToString().ToLower()+TEXT(" assembled hull"));
                    if(!Store||!FEconomyLedger::Withdraw(State,Store->Owner,Trade->Market,Item,1)||
                        !SerializedHullStockAI::Deliver(State,Id,Receipt,Trade->HullPayload.Location))
                    {
                        PilotInfo=MoveTemp(Before);
                        return Fail(Reason,TEXT("Squadron delivery is waiting for its saved reserve."));
                    }
                }
                else Reserve->ReservedBy.Invalidate();
            }
            if(Committed)
            {
                Applied=TransactionAI::ReconcileExternalBalance(State,Escrow(Receipt),0,TEXT("Hull purchase settled"),Trade->Market,EWalletTransactionCategory::Shipyard,Receipt);
                if(Applied)
                {
                    auto Acquired=Trade->HullPayload;
                    Acquired.bSold=false;Acquired.bLost=false;Acquired.bAssigned=false;Acquired.bCashPurchased=false;
                    Acquired.RentalId.Invalidate();Acquired.Insurance={};
                    if(Existing)*Existing=MoveTemp(Acquired);else PilotInfo.HangarShips.Add(MoveTemp(Acquired));
                }
            }
            else Applied=FEconomyLedger::Pay(State,Escrow(Receipt),Trade->Owner,Trade->TotalCredits,FGuid::NewGuid(),TEXT("Hull purchase refunded"));
        }
        else if(Committed)
        {
            const auto Balance=State.Wallets.FindRef(Trade->Owner);
            Applied=Balance<=MAX_int64-Trade->BaseCredits&&TransactionAI::ReconcileExternalBalance(State,Trade->Owner,
                Balance+Trade->BaseCredits,TEXT("Hull sale settled"),Trade->Market,EWalletTransactionCategory::Shipyard,Receipt);
            if(Applied){Existing->Insurance.bSettled=true;if(PilotInfo.SelectedHangarHull==Id)PilotInfo.SelectedHangarHull.Invalidate();}
        }
        else Existing->bSold=false;
        if(Applied) State.NpcTradeOutbox.FindChecked(Receipt).Phase=Target;
    }
    if(!Applied||!Save()){PilotInfo=MoveTemp(Before);return Fail(Reason,TEXT("Hull settlement will retry from saved escrow."));}
    FSimDataEvents::Publish(State);return true;
}
bool StageIndustry(FEconomyState& State,const FIndustryJob& Job,FName System,double Capacity,TFunctionRef<bool()> Save,FText& Reason)
{
    if(!Job.Id.IsValid()||Job.AuthorityWorld.IsEmpty()||Job.AuthorityFacility.IsEmpty()||Job.Owner!=FEconomyLedger::Pilot()||
        Job.Runs<=0||Job.AuthorityCredits<0||Job.Products.IsEmpty()||State.Jobs.ContainsByPredicate([&](const auto& Row){return Row.Id==Job.Id;}))
        return Fail(Reason,TEXT("Invalid or repeated industry installation."));
    return Commit(State,[&](FEconomyState& Work)
    {
        auto* Blueprint=Work.Blueprints.Find(Job.Blueprint);
        if(!Blueprint||Blueprint->Owner!=Job.Owner||Blueprint->Recipe!=Job.Recipe||
            (!Blueprint->bOriginal&&Blueprint->RunsRemaining<Job.Runs))
            return Fail(Reason,TEXT("The blueprint is unavailable."));
        if(Work.Jobs.ContainsByPredicate([&](const auto& Row){return Row.Blueprint==Job.Blueprint&&
            Row.State!=EIndustryJobState::Completed&&Row.State!=EIndustryJobState::Cancelled;}))
            return Fail(Reason,TEXT("The blueprint already has an active job."));
        auto* Output=FEconomyLedger::CreateInventory(Work,Job.Output,Job.Owner,System,Capacity);
        double Mass=0;
        for(const auto& Product:Job.Products)Mass+=Product.Quantity*Product.UnitTonnes;
        if(!Output||Output->Owner!=Job.Owner||!Output->bOperational||!FMath::IsFinite(Mass)||Mass<0||
            FEconomyLedger::Used(*Output)+Output->ReservedOutputTonnes+Mass>Output->CapacityTonnes+UE_SMALL_NUMBER)
            return Fail(Reason,TEXT("The industry output store has insufficient space."));
        if(Job.AuthorityCredits>0&&!FEconomyLedger::Pay(Work,Job.Owner,Escrow(Job.Id),Job.AuthorityCredits,FGuid::NewGuid(),TEXT("Pending industry installation")))
            return Fail(Reason,TEXT("Insufficient credits for materials and installation."));
        if(Job.bPlayerSuppliesMaterials)
        {
            auto* Input=Work.Inventories.Find(Job.Input);
            if(!Input||Input->Owner!=Job.Owner||!Input->bOperational||Job.Input==Job.Output)
                return Fail(Reason,TEXT("The player input store is unavailable."));
            for(const auto& Material:Job.Materials)
            {
                if(!FEconomyLedger::Withdraw(Work,Job.Owner,Job.Input,Material.Item,Material.Quantity))
                    return Fail(Reason,TEXT("Player Input no longer has enough materials."));
                Input->ReservedOutputTonnes+=Material.Quantity*Material.UnitTonnes;
            }
        }
        if(!Blueprint->bOriginal)Blueprint->RunsRemaining-=Job.Runs;
        Output->ReservedOutputTonnes+=Mass;
        Work.Jobs.Add(Job);
        return true;
    },Save,Reason);
}

bool ResolveIndustry(FEconomyState& State,FGuid Id,bool Completed,TFunctionRef<bool()> Save,FText& Reason)
{
    const auto* Existing=State.Jobs.FindByPredicate([Id](const auto& Row){return Row.Id==Id;});
    if(!Existing||Existing->AuthorityWorld.IsEmpty())return Fail(Reason,TEXT("Missing saved industry receipt."));
    const auto Target=Completed?EIndustryJobState::Completed:EIndustryJobState::Cancelled;
    if(Existing->State==EIndustryJobState::Completed||Existing->State==EIndustryJobState::Cancelled)return Existing->State==Target;
    return Commit(State,[&](FEconomyState& Work)
    {
        auto& Job=*Work.Jobs.FindByPredicate([Id](const auto& Row){return Row.Id==Id;});
        auto* Output=Work.Inventories.Find(Job.Output);
        if(!Output||Output->Owner!=Job.Owner)return Fail(Reason,TEXT("The delivery store is unavailable."));
        double Mass=0;
        for(const auto& Product:Job.Products)Mass+=Product.Quantity*Product.UnitTonnes;
        if(Output->ReservedOutputTonnes+UE_SMALL_NUMBER<Mass||Work.Wallets.FindRef(Escrow(Id))!=Job.AuthorityCredits)
            return Fail(Reason,TEXT("Industry escrow is incomplete."));
        Output->ReservedOutputTonnes=FMath::Max(0.0,Output->ReservedOutputTonnes-Mass);
        if(Job.bPlayerSuppliesMaterials)
        {
            auto* Input=Work.Inventories.Find(Job.Input);
            if(!Input||Input->Owner!=Job.Owner)return Fail(Reason,TEXT("The player input store is unavailable."));
            double InputMass=0;
            for(const auto& Material:Job.Materials)InputMass+=Material.Quantity*Material.UnitTonnes;
            if(Input->ReservedOutputTonnes+UE_SMALL_NUMBER<InputMass)
                return Fail(Reason,TEXT("The material return reservation is unavailable."));
            Input->ReservedOutputTonnes=FMath::Max(0.0,Input->ReservedOutputTonnes-InputMass);
            if(!Completed)
                for(const auto& Material:Job.Materials)
                    if(!FEconomyLedger::Deposit(Work,Job.Input,Material.Item,Material.Quantity,Material.UnitTonnes))
                        return Fail(Reason,TEXT("The material refund is waiting for its original input store."));
        }
        if(Completed)
        {
            for(const auto& Product:Job.Products)
                if(!FEconomyLedger::Deposit(Work,Job.Output,Product.Item,Product.Quantity,Product.UnitTonnes))
                    return Fail(Reason,TEXT("The completed delivery is waiting for storage."));
            if(Job.AuthorityCredits>0&&!TransactionAI::ReconcileExternalBalance(Work,Escrow(Id),0,
                TEXT("Industry installation settled"),Job.Facility,EWalletTransactionCategory::Manufacturing,Id))return false;
        }
        else
        {
            auto* Blueprint=Work.Blueprints.Find(Job.Blueprint);
            if(!Blueprint||Blueprint->Owner!=Job.Owner)return Fail(Reason,TEXT("Blueprint refund is waiting for the original license."));
            if(!Blueprint->bOriginal)Blueprint->RunsRemaining+=Job.Runs;
            if(Job.AuthorityCredits>0&&!FEconomyLedger::Pay(Work,Escrow(Id),Job.Owner,Job.AuthorityCredits,FGuid::NewGuid(),TEXT("Industry escrow refunded")))return false;
        }
        Job.State=Target;Job.Remaining=0;Job.CompletionAt=0;return true;
    },Save,Reason);
}
bool HasPending(const FEconomyState& State)
{for(const auto& Pair:State.NpcTradeOutbox)if(Pair.Value.Phase==ENpcTradePhase::Escrowed)return true;return false;}
}
