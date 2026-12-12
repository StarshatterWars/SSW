#include "EconomyServiceSubsystem.h"
#include "StarshatterPlayerSubsystem.h"
#include "MarketCommandAI.h"
#include "OwnedCommandAI.h"
#include "NpcTradeAI.h"
#include "SimDataEvents.h"
#include "StationServices.h"
#include "Sim.h"
#include "Ship.h"
#include "Hangar.h"
#include "CarrierFighterSalesAI.h"
#include "Engine/GameInstance.h"
#include "Misc/SecureHash.h"
#include "Dom/JsonObject.h"
#include "JsonObjectConverter.h"
namespace
{
using FDone=TFunction<void(bool,const FText&,FGuid)>;
using FSharedDone=TSharedRef<FDone>;
bool IsSquadronSale(const FNpcTradeReceipt& Trade)
{
    return Trade.bBuying && Trade.Market.ToString().StartsWith(TEXT("Fleet/"));
}
bool UpdateSquadronSlot(Ship& Carrier,const FSerializedHullStock& Reserve,bool bRestore)
{
    auto* Bay=Carrier.GetHangar();
    if(!Bay)return false;
    for(int32 Squadron=0;Squadron<Bay->NumSquadrons();++Squadron)
        if(Reserve.Squadron.Equals(UTF8_TO_TCHAR(Bay->SquadronName(Squadron).data()),ESearchCase::IgnoreCase))
            return Bay->TransferStoredReserve(Squadron,Reserve.Slot,bRestore);
    return false;
}
FString TradeProfileKey(UStarshatterPlayerSubsystem* P){return P?P->GetSlotName()+TEXT("/")+P->GetActiveSavedPlayerSlot()+FString::Printf(TEXT("/%d/%lld"),P->GetUserIndex(),P->GetPlayerInfo().CreateTime):FString();}
void Finish(const FSharedDone& Done,bool Success,const FString& Text,FGuid Id={}){if(*Done){auto Callback=MoveTemp(*Done);Callback(Success,FText::FromString(Text),Id);}}
TSharedRef<FJsonObject> Request(const FNpcTradeReceipt& T,const TCHAR* Action,const TCHAR* Suffix)
{
    auto Body=MakeShared<FJsonObject>();const auto Id=T.Id.ToString(EGuidFormats::Digits);
    Body->SetStringField(TEXT("action"),Action);Body->SetStringField(TEXT("id"),Id+Suffix);Body->SetStringField(TEXT("tradeId"),Id);
    Body->SetStringField(TEXT("actor"),T.Principal);Body->SetStringField(TEXT("worldId"),T.WorldId);return Body;
}
bool Credits(const TSharedPtr<FJsonObject>& Root,const TCHAR* Name,int64& Out)
{double V=0;if(!Root||!Root->TryGetNumberField(Name,V)||!FMath::IsFinite(V)||V<0||V>9.e15||V!=FMath::FloorToDouble(V))return false;Out=int64(V);return true;}
}
bool UEconomyServiceSubsystem::Trade(const FNativeMarketCommand& CommandIn,TFunction<bool(FText&)>&& Validate,FDone&& Completed,FText& Reason)
{
    auto* Players=GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();
    if(!RequiresExternal()||!IsReady()||bTradePending||!Players||!Players->HasLoaded()||Players->GetEconomy().NpcAuthorityWorldId!=Cached.WorldId||ProjectionProfile!=TradeProfileKey(Players))
    {Reason=INVTEXT("The economy is not ready, or a trade is awaiting confirmation. Nothing exchanged.");return false;}
    if(!Validate||!Validate(Reason))return false;
    const FString Bound=TradeProfileKey(Players);
    if (CommandIn.Action==EMarketCommand::Cancel)
    {
        const auto* Order=Players->GetEconomy().NpcTradeOutbox.Find(CommandIn.Order);
        if (!Order || Order->WorldId!=Cached.WorldId || Order->Phase!=ENpcTradePhase::Escrowed)
        {Reason=INVTEXT("Select an open server order.");return false;}
        const auto T=*Order;
        const auto Done=MakeShared<FDone>(MoveTemp(Completed));
        const TWeakObjectPtr<UEconomyServiceSubsystem> Weak(this);
        FString Error;
        bTradePending=true;
        if (!Command(Request(T,TEXT("cancel_external_trade"),TEXT("/cancel")),[Weak,T,Bound,Done](bool Ok,TSharedPtr<FJsonObject> Reply,const FString& Failure)
        {
            auto* Self=Weak.Get();if(!Self)return;
            FString State;if(Reply)Reply->TryGetStringField(TEXT("state"),State);
            Self->ApplyTradeReply(T,Bound,Ok,MoveTemp(Reply),Failure,[Done,State](bool Applied,const FText& Text,FGuid Id)
            {Finish(Done,Applied || (State==TEXT("Cancelled") && Id.IsValid()),Text.ToString(),Id);});
        },Error))
        {bTradePending=false;Reason=FText::FromString(Error);return false;}
        Reason=INVTEXT("Cancellation submitted.");
        return true;
    }
    if (CommandIn.Action==EMarketCommand::Modify)
    {Reason=INVTEXT("Cancel the existing server order before placing it at a new price.");return false;}
    const bool bQueued=CommandIn.Action!=EMarketCommand::Trade;
    const int64 Limit=bQueued?CommandIn.LimitPrice:0;
    FNpcTradeReceipt T;T.Id=CommandIn.Receipt;T.WorldId=Cached.WorldId;
    T.Principal=TEXT("Pilot/")+FMD5::HashAnsiString(*Bound);T.Owner=FEconomyLedger::Pilot();
    T.bBuying=bQueued?CommandIn.Action==EMarketCommand::PlaceBuy:CommandIn.Quote.bBuy;
    T.Inventory=bQueued?CommandIn.Inventory:(T.bBuying?CommandIn.Quote.Destination:CommandIn.Quote.Source);
    T.Market=bQueued?CommandIn.Market:(T.bBuying?CommandIn.Quote.Source:CommandIn.Quote.Destination);
    T.Item=bQueued?CommandIn.Item:CommandIn.Quote.Item;
    T.Quantity=bQueued?CommandIn.Quantity:CommandIn.Quote.Quantity;
    T.TotalCredits=CommandIn.Quote.TotalCredits;
    if(!T.Id.IsValid()||T.Quantity<=0||(bQueued?Limit<=0:T.TotalCredits<=0))
    {Reason=INVTEXT("Invalid market quote or order limit. Nothing exchanged.");return false;}
    auto Body=Request(T,bQueued?TEXT("queue_external_order"):TEXT("prepare_external_trade"),TEXT("/prepare"));
    Body->SetStringField(TEXT("market"),T.Market.ToString());
    Body->SetStringField(TEXT("item"),T.Item.ToString());Body->SetNumberField(TEXT("quantity"),T.Quantity);
    Body->SetStringField(TEXT("side"),T.bBuying?TEXT("Buy"):TEXT("Sell"));
    if (bQueued) Body->SetStringField(TEXT("limitPrice"),FString::Printf(TEXT("%lld"),Limit));
    else Body->SetStringField(TEXT("expectedTotal"),FString::Printf(TEXT("%lld"),T.TotalCredits));
    const auto Done=MakeShared<FDone>(MoveTemp(Completed));const TWeakObjectPtr<UEconomyServiceSubsystem> Weak(this);bTradePending=true;FString Error;
    const bool Sent=Command(Body,[Weak,T,Bound,Done,Limit,bQueued,Check=MoveTemp(Validate)](bool Ok,TSharedPtr<FJsonObject> Reply,const FString& Failure)mutable{
        auto* Self=Weak.Get();if(!Self)return;
        auto* P=Self->GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();FText Why;FString World;
        bool Prepared=Ok&&Reply&&Reply->TryGetStringField(TEXT("worldId"),World)&&World==T.WorldId&&P&&P->HasLoaded()&&TradeProfileKey(P)==Bound&&Check&&Check(Why);
        if(Prepared)Prepared=Reply->TryGetNumberField(TEXT("unitTonnes"),T.UnitTonnes)&&Credits(Reply,TEXT("totalCredits"),T.TotalCredits)&&Credits(Reply,TEXT("baseCredits"),T.BaseCredits)&&Credits(Reply,TEXT("taxCredits"),T.TaxCredits);
        if(!Prepared||!NpcTradeAI::Stage(P->GetEconomy(),T,[P](){return P->SaveActivePlayerProgress();},Why,Limit)){
            Self->bTradePending=false;
            // No saved player escrow exists. Release NPC preparation when possible;
            // an unreachable service expires it without crediting the player.
            if(Ok){FString Ignored;Self->Command(Request(T,TEXT("cancel_external_trade"),TEXT("/cancel")),{},Ignored);}
            Finish(Done,false,!Why.IsEmpty()?Why.ToString():!Failure.IsEmpty()?Failure:TEXT("The prepared trade changed. No player exchange was applied."));return;
        }
        if (bQueued)
        {
            Self->bTradePending=false;
            Finish(Done,true,TEXT("Order saved. Matching begins once the server confirms escrow."),T.Id);
            Self->RecoverPendingTrades();
            return;
        }
        Self->SettleTrade(T,Bound,[Done](bool Good,const FText& Text,FGuid Id){Finish(Done,Good,Text.ToString(),Id);});
    },Error);
    if(!Sent){bTradePending=false;Reason=FText::FromString(Error);return false;}
    Reason=INVTEXT("Trade submitted. Waiting for saved settlement.");return true;
}
bool UEconomyServiceSubsystem::TradeHull(const FNativeOwnedCommand& In,TFunction<bool(FText&)>&& Validate,FDone&& Completed,FText& Reason)
{
    auto* Players=GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();
    if (!IsReady()||bTradePending||!Players||!Players->HasLoaded()||
        Players->GetEconomy().NpcAuthorityWorldId!=Cached.WorldId||ProjectionProfile!=TradeProfileKey(Players))
    {Reason=INVTEXT("The shipyard economy is unavailable or settling another receipt.");return false;}
    if (!Validate||!Validate(Reason)) return false;
    auto* Simulation=Sim::GetSim();
    const auto* Craft=Simulation?Simulation->GetPlayerShip():nullptr;
    const auto* Station=Craft?Craft->GetCarrier():nullptr;
    if(!Craft||!Station){Reason=INVTEXT("Dock before trading hulls.");return false;}
    const auto CraftId=Craft->GetHullId(),StationId=Station->GetHullId();
    const FString StationName(UTF8_TO_TCHAR(Station->GetName()));
    FNpcTradeReceipt Trade;
    Trade.Id=In.Receipt;Trade.HullPayload=In.PreparedHull;Trade.WorldId=Cached.WorldId;
    Trade.HullPayload.Location=In.Dock.Location;
    Trade.Market=In.Dock.Inventory;Trade.TotalCredits=In.Cost;Trade.bBuying=In.Action==EOwnedCommand::Purchase;
    const FString Bound=TradeProfileKey(Players);
    Trade.Principal=TEXT("Pilot/")+FMD5::HashAnsiString(*Bound);
    auto Body=Request(Trade,TEXT("prepare_hull_trade"),TEXT("/prepare"));
    Body->SetStringField(TEXT("market"),Trade.Market.ToString());
    Body->SetStringField(TEXT("hullId"),Trade.HullPayload.HullId.ToString(EGuidFormats::Digits));
    Body->SetStringField(TEXT("design"),Trade.HullPayload.Design.ToString());
    Body->SetStringField(TEXT("side"),Trade.bBuying?TEXT("Buy"):TEXT("Sell"));
    Body->SetNumberField(TEXT("expectedTotal"),double(Trade.TotalCredits));
    if(IsSquadronSale(Trade))
    {
        Body->SetStringField(TEXT("carrierId"),StationId.ToString(EGuidFormats::Digits).ToLower());
        Body->SetStringField(TEXT("market"),TEXT("Fleet/")+StationId.ToString(EGuidFormats::Digits).ToLower()+TEXT("/Squadron Sales/")+Trade.HullPayload.Design.ToString());
        Body->SetBoolField(TEXT("trainingPilot"),CarrierFighterSalesAI::IsTrainingPilot(Players->GetPlayerInfo()));
    }
    if(!Trade.bBuying)
    {
        Body->SetNumberField(TEXT("condition"),Trade.HullPayload.bHasCondition?Trade.HullPayload.HullCondition:1.f);
        const auto Payload=MakeShared<FJsonObject>();
        if(!FJsonObjectConverter::UStructToJsonObject(FPlayerHangarShip::StaticStruct(),&Trade.HullPayload,Payload,0,0))
        {Reason=INVTEXT("Could not encode the hull appraisal.");return false;}
        Body->SetObjectField(TEXT("hullData"),Payload);
    }
    const auto Done=MakeShared<FDone>(MoveTemp(Completed));
    const TWeakObjectPtr<UEconomyServiceSubsystem> Weak(this);
    FString Error;bTradePending=true;
    if(!Command(Body,[Weak,Trade,Bound,Done,CraftId,StationId,StationName,Check=MoveTemp(Validate)](bool Ok,TSharedPtr<FJsonObject> Reply,const FString& Failure)mutable
    {
        auto* Self=Weak.Get();if(!Self)return;
        auto* Current=Self->GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();
        FString World,Serial;
        FText Why;
        auto* ActiveSimulation=Sim::GetSim();
        auto* ActiveCraft=ActiveSimulation?ActiveSimulation->GetPlayerShip():nullptr;
        auto* ActiveStation=ActiveCraft?ActiveCraft->GetCarrier():nullptr;
        const bool SameDock=ActiveCraft&&ActiveStation&&FStationServices::IsDocked()&&
            ActiveCraft->GetHullId()==CraftId&&ActiveStation->GetHullId()==StationId&&
            StationName.Equals(UTF8_TO_TCHAR(ActiveStation->GetName()),ESearchCase::IgnoreCase);
        int64 Total=0;
        const bool bPrepared=Ok&&SameDock&&Reply&&Current&&Current->HasLoaded()&&TradeProfileKey(Current)==Bound&&
            Reply->TryGetStringField(TEXT("worldId"),World)&&World==Trade.WorldId&&
            Reply->TryGetStringField(TEXT("hullId"),Serial)&&Serial.Equals(Trade.HullPayload.HullId.ToString(EGuidFormats::Digits),ESearchCase::IgnoreCase)&&
            Credits(Reply,TEXT("totalCredits"),Total)&&Total==Trade.TotalCredits&&Credits(Reply,TEXT("baseCredits"),Trade.BaseCredits)&&
            Credits(Reply,TEXT("taxCredits"),Trade.TaxCredits)&&((Trade.bBuying&&!IsSquadronSale(Trade))||Check(Why));
        const auto Persist=[Current,ActiveStation,&Trade]()
        {
            if(!IsSquadronSale(Trade))return Current->SaveActivePlayerProgress();
            const auto* SavedReserve=Current->GetEconomy().SerializedHulls.Find(Trade.HullPayload.HullId);
            if(!SavedReserve||!ActiveStation)return false;
            const auto Reserve=*SavedReserve;
            if(!UpdateSquadronSlot(*ActiveStation,Reserve,false))return false;
            if(Current->SaveActivePlayerProgress())return true;
            UpdateSquadronSlot(*ActiveStation,Reserve,true);
            return false;
        };
        if(!bPrepared||!NpcTradeAI::StageHull(Current->GetMutablePlayerInfo(),Trade,Persist,Why))
        {
            Self->bTradePending=false;
            if(Ok){FString Ignored;Self->Command(Request(Trade,TEXT("cancel_external_trade"),TEXT("/cancel")),{},Ignored);}
            Finish(Done,false,!Why.IsEmpty()?Why.ToString():!Failure.IsEmpty()?Failure:TEXT("Hull preparation changed."));
            return;
        }
        Self->SettleTrade(Trade,Bound,[Done](bool Good,const FText& Note,FGuid Id){Finish(Done,Good,Note.ToString(),Id);});
    },Error))
    {bTradePending=false;Reason=FText::FromString(Error);return false;}
    Reason=INVTEXT("Hull transaction submitted.");
    return true;
}
void UEconomyServiceSubsystem::SettleTrade(FNpcTradeReceipt T,const FString& Bound,FDone&& Completed)
{
    const auto Done=MakeShared<FDone>(MoveTemp(Completed));const TWeakObjectPtr<UEconomyServiceSubsystem> Weak(this);
    auto Body=Request(T,TEXT("settle_external_trade"),TEXT("/settle"));Body->SetStringField(TEXT("playerEscrowId"),T.Id.ToString(EGuidFormats::Digits));FString Error;
    if(!Command(Body,[Weak,T,Bound,Done](bool Ok,TSharedPtr<FJsonObject> Reply,const FString& Failure){if(auto* Self=Weak.Get())Self->ApplyTradeReply(T,Bound,Ok,MoveTemp(Reply),Failure,[Done](bool Good,const FText& Text,FGuid Id){Finish(Done,Good,Text.ToString(),Id);});},Error))
    {bTradePending=false;Finish(Done,false,Error+TEXT(" Saved escrow will be reconciled on reconnect."));}
}
void UEconomyServiceSubsystem::ApplyTradeReply(const FNpcTradeReceipt& T,const FString& Bound,bool Ok,TSharedPtr<FJsonObject> Reply,const FString& Failure,FDone&& Completed)
{
    bTradePending=false;const auto Done=MakeShared<FDone>(MoveTemp(Completed));
    auto* Players=GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();FString State,World;FText Why;
    if(!Ok||!Reply||!Reply->TryGetStringField(TEXT("state"),State)||!Reply->TryGetStringField(TEXT("worldId"),World)||World!=T.WorldId||Cached.WorldId!=T.WorldId||
        !Players||!Players->HasLoaded()||TradeProfileKey(Players)!=Bound)
    {Finish(Done,false,Failure.IsEmpty()?TEXT("Settlement is pending verification. Saved escrow is retained."):Failure);return;}
    if(State!=TEXT("Committed")&&State!=TEXT("Cancelled")){Finish(Done,false,TEXT("Trade is pending. Saved escrow is retained."));return;}
    const bool Committed=State==TEXT("Committed");
    const auto Persist=[Players, Committed, &T]()
    {
        if (Committed && !T.bBuying && !T.HullPayload.HullId.IsValid())
            return Players->SaveActivePlayerProgressWithGuildExperience(EGuildCareer::Trader, 250);
        return Players->SaveActivePlayerProgress();
    };
    const bool Applied=T.HullPayload.HullId.IsValid()
        ? NpcTradeAI::ResolveHull(Players->GetMutablePlayerInfo(),T.Id,Committed,Persist,Why)
        : NpcTradeAI::Resolve(Players->GetEconomy(),T.Id,Committed,Persist,Why);
    if(!Applied)
    {Finish(Done,false,Why.ToString());return;}
    if(!Committed&&IsSquadronSale(T))
    {
        auto* Simulation=Sim::GetSim();
        auto* Craft=Simulation?Simulation->GetPlayerShip():nullptr;
        auto* Carrier=Craft?Craft->GetCarrier():nullptr;
        const auto* Reserve=Players->GetEconomy().SerializedHulls.Find(T.HullPayload.HullId);
        if(Carrier&&Reserve&&Reserve->Inventory.ToString().StartsWith(TEXT("Fleet/")+Carrier->GetHullId().ToString(EGuidFormats::Digits)+TEXT("/")))
            UpdateSquadronSlot(*Carrier,*Reserve,true);
    }
    if (auto* Simulation=Sim::GetSim())
        if (auto* Craft=Simulation->GetPlayerShip(); Craft && Craft->GetCargoInventoryKey()==T.Inventory)
            Craft->ApplyCargoInventoryToManifest();
    Finish(Done,Committed,Committed?TEXT("Trade settled and saved."):TEXT("Trade cancelled; player escrow returned."),T.Id);
}
void UEconomyServiceSubsystem::RecoverPendingTrades()
{
    if(!RequiresExternal()||!IsReady()||bTradePending)return;
    auto* Players=GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();if(!Players||!Players->HasLoaded())return;
    TArray<FNpcTradeReceipt> Pending;
    for (const auto& Pair : Players->GetEconomy().NpcTradeOutbox)
        if (Pair.Value.Phase==ENpcTradePhase::Escrowed) Pending.Add(Pair.Value);
    if (Pending.IsEmpty()) {PendingTradeCursor=0;return;}
    const auto T=Pending[PendingTradeCursor%Pending.Num()];
    PendingTradeCursor=(PendingTradeCursor+1)%Pending.Num();
    if(T.WorldId.IsEmpty()||T.WorldId!=Cached.WorldId)
    {Cached.Error=TEXT("A trade belongs to another economy world. Its escrow is retained.");return;}
    bTradePending=true;const auto Bound=TradeProfileKey(Players);const TWeakObjectPtr<UEconomyServiceSubsystem> Weak(this);FString Error;
    if(!Command(Request(T,TEXT("external_trade_status"),TEXT("/status")),[Weak,T,Bound](bool Ok,TSharedPtr<FJsonObject> Reply,const FString& Failure){
        auto* Self=Weak.Get();if(!Self)return;
        FString State,World;
        const bool Verified=Ok&&Reply&&Reply->TryGetStringField(TEXT("worldId"),World)&&World==T.WorldId&&
            Reply->TryGetStringField(TEXT("state"),State);
        if(Verified && State==TEXT("Prepared")){Self->SettleTrade(T,Bound,{});return;}
        if(Verified && State==TEXT("Queued"))
        {
            bool bArmed=false;Reply->TryGetBoolField(TEXT("escrowConfirmed"),bArmed);
            auto* Current=Self->GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();
            if(!bArmed && Current && Current->HasLoaded() && TradeProfileKey(Current)==Bound && Self->Cached.WorldId==World)
            {
                auto Arm=Request(T,TEXT("arm_external_order"),TEXT("/arm"));
                Arm->SetStringField(TEXT("playerEscrowId"),T.Id.ToString(EGuidFormats::Digits));
                FString Why;
                if(Self->Command(Arm,[Weak](bool,TSharedPtr<FJsonObject>,const FString&){if(auto* Service=Weak.Get())Service->bTradePending=false;},Why))return;
            }
            Self->bTradePending=false;
            return;
        }
        Self->ApplyTradeReply(T,Bound,Ok,MoveTemp(Reply),Failure,{});
    },Error)){bTradePending=false;Cached.Error=Error;}
}

bool UEconomyServiceSubsystem::InstallIndustry(FIndustryJob Job,FName System,double Capacity,FDone&& Completed,FText& Why)
{
    auto* Players=GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();
    if (!IsReady()||!Players||!Players->HasLoaded()||ProjectionProfile!=TradeProfileKey(Players))
    {Why=INVTEXT("The economy service is unavailable.");return false;}
    Job.AuthorityWorld=Cached.WorldId;
    if(!NpcTradeAI::StageIndustry(Players->GetEconomy(),Job,System,Capacity,[Players](){return Players->SaveActivePlayerProgress();},Why))
        return false;
    Why=INVTEXT("Industry job and escrow saved. Waiting for the server queue.");
    if(Completed)Completed(true,Why,Job.Id);
    RecoverIndustry();
    return true;
}

bool UEconomyServiceSubsystem::CancelIndustry(FGuid Id,FDone&& Completed,FText& Why)
{
    auto* Players=GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();
    const auto* Job=Players?Players->GetEconomy().Jobs.FindByPredicate([Id](const auto& Row){return Row.Id==Id;}):nullptr;
    if(!IsReady()||!Players||!Players->HasLoaded()||!Job||Job->AuthorityWorld!=Cached.WorldId||Job->AuthorityJobId.IsEmpty()||bIndustryPending)
    {Why=INVTEXT("Wait for the server to confirm this job before cancelling.");return false;}
    const FString Bound=TradeProfileKey(Players),World=Cached.WorldId,RemoteId=Job->AuthorityJobId;
    auto Request=MakeShared<FJsonObject>();
    Request->SetStringField(TEXT("action"),TEXT("cancel_player_job"));
    Request->SetStringField(TEXT("worldId"),World);
    Request->SetStringField(TEXT("id"),Id.ToString(EGuidFormats::Digits)+TEXT("/cancel"));
    Request->SetStringField(TEXT("jobId"),RemoteId);
    Request->SetStringField(TEXT("actor"),TEXT("Pilot/")+FMD5::HashAnsiString(*Bound));
    const auto Done=MakeShared<FDone>(MoveTemp(Completed));
    const TWeakObjectPtr<UEconomyServiceSubsystem> Weak(this);
    FString Error;bIndustryPending=true;
    if(!Command(Request,[Weak,Id,Bound,World,RemoteId,Done](bool Ok,TSharedPtr<FJsonObject> Reply,const FString& Failure)
    {
        auto* Self=Weak.Get();if(!Self)return;
        Self->bIndustryPending=false;
        auto* Current=Self->GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();
        FString ReplyState,ReplyWorld,ReplyId;
        FText Reason;
        const bool bCancelled=Ok&&Reply&&Current&&Current->HasLoaded()&&TradeProfileKey(Current)==Bound&&Self->Cached.WorldId==World&&
            Reply->TryGetStringField(TEXT("worldId"),ReplyWorld)&&ReplyWorld==World&&Reply->TryGetStringField(TEXT("jobId"),ReplyId)&&ReplyId==RemoteId&&
            Reply->TryGetStringField(TEXT("state"),ReplyState)&&ReplyState==TEXT("Cancelled")&&
            NpcTradeAI::ResolveIndustry(Current->GetEconomy(),Id,false,[Current](){return Current->SaveActivePlayerProgress();},Reason);
        Finish(Done,bCancelled,bCancelled?TEXT("Job cancelled and escrow refunded."):Reason.IsEmpty()?Failure:Reason.ToString(),Id);
    },Error))
    {bIndustryPending=false;Why=FText::FromString(Error);return false;}
    Why=INVTEXT("Cancellation submitted.");
    return true;
}

void UEconomyServiceSubsystem::RecoverIndustry()
{
    if(!RequiresExternal()||!IsReady()||bIndustryPending)return;
    auto* Players=GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();
    if(!Players||!Players->HasLoaded()||ProjectionProfile!=TradeProfileKey(Players))return;
    TArray<const FIndustryJob*> Pending;
    for(const auto& Job:Players->GetEconomy().Jobs)
        if(Job.AuthorityWorld==Cached.WorldId&&Job.State!=EIndustryJobState::Completed&&Job.State!=EIndustryJobState::Cancelled)
            Pending.Add(&Job);
    if(Pending.IsEmpty()){PendingIndustryCursor=0;return;}
    const FIndustryJob Job=*Pending[PendingIndustryCursor%Pending.Num()];
    PendingIndustryCursor=(PendingIndustryCursor+1)%Pending.Num();
    const FString Key=Job.Id.ToString(EGuidFormats::Digits),Bound=TradeProfileKey(Players);
    const bool bSubmit=Job.AuthorityJobId.IsEmpty();
    auto Request=MakeShared<FJsonObject>();
    Request->SetStringField(TEXT("actor"),TEXT("Pilot/")+FMD5::HashAnsiString(*Bound));
    Request->SetStringField(TEXT("worldId"),Job.AuthorityWorld);
    if(bSubmit)
    {
        Request->SetStringField(TEXT("action"),TEXT("queue_player_job"));
        Request->SetStringField(TEXT("id"),Key);
        Request->SetStringField(TEXT("playerEscrowId"),Key);
        Request->SetStringField(TEXT("facility"),Job.AuthorityFacility);
        Request->SetStringField(TEXT("recipe"),Job.Recipe.ToString());
        Request->SetNumberField(TEXT("runs"),Job.Runs);
        Request->SetNumberField(TEXT("expectedTotal"),double(Job.AuthorityCredits));
        if(Job.bPlayerSuppliesMaterials)
        {
            TArray<TSharedPtr<FJsonValue>> Materials;
            for(const auto& Material:Job.Materials)
            {
                auto Line=MakeShared<FJsonObject>();
                Line->SetStringField(TEXT("item"),Material.Item.ToString());
                Line->SetNumberField(TEXT("quantity"),Material.Quantity);
                Materials.Add(MakeShared<FJsonValueObject>(Line));
            }
            Request->SetArrayField(TEXT("playerMaterials"),MoveTemp(Materials));
        }
    }
    else
    {
        Request->SetStringField(TEXT("action"),TEXT("player_job_status"));
        Request->SetStringField(TEXT("jobId"),Job.AuthorityJobId);
    }
    const TWeakObjectPtr<UEconomyServiceSubsystem> Weak(this);
    FString Error;bIndustryPending=true;
    if(!Command(Request,[Weak,Job,Bound,Key,bSubmit](bool Ok,TSharedPtr<FJsonObject> Reply,const FString& Failure)
    {
        auto* Self=Weak.Get();if(!Self)return;
        Self->bIndustryPending=false;
        auto* Current=Self->GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();
        FString World,Id,Status;
        if(!Ok||!Reply||!Current||!Current->HasLoaded()||TradeProfileKey(Current)!=Bound||
            Self->Cached.WorldId!=Job.AuthorityWorld||!Reply->TryGetStringField(TEXT("worldId"),World)||World!=Job.AuthorityWorld||
            !Reply->TryGetStringField(TEXT("jobId"),Id)||Id.IsEmpty()||!Reply->TryGetStringField(TEXT("state"),Status))
        {if(!Failure.IsEmpty())Self->Cached.Error=Failure;return;}
        auto& State=Current->GetEconomy();
        auto* Live=State.Jobs.FindByPredicate([&](const auto& Row){return Row.Id==Job.Id&&Row.AuthorityWorld==World;});
        if(!Live)return;
        if(bSubmit)
        {
            if(Status==TEXT("Rejected")&&Id==Key)
            {
                FText Reason;
                if(NpcTradeAI::ResolveIndustry(State,Job.Id,false,[Current](){return Current->SaveActivePlayerProgress();},Reason))
                    Reply->TryGetStringField(TEXT("reason"),Self->Cached.Error);
                else Self->Cached.Error=Reason.ToString();
                return;
            }
            if(Status!=TEXT("Queued"))return;
            Live->AuthorityJobId=Id;
            FSimDataEvents::Job(State,Job.Id,Job.Facility);
            return;
        }
        if(Id!=Job.AuthorityJobId)return;
        if(Status==TEXT("Completed")||Status==TEXT("Cancelled"))
        {
            FString Escrow;
            int64 Total=0;
            if(!Reply->TryGetStringField(TEXT("playerEscrowId"),Escrow)||Escrow!=Key||
                !Credits(Reply,TEXT("totalCredits"),Total)||Total!=Job.AuthorityCredits)return;
            if(Status==TEXT("Completed"))
            {
                const TArray<TSharedPtr<FJsonValue>>* Products=nullptr;
                if(!Reply->TryGetArrayField(TEXT("products"),Products)||Products->Num()!=Job.Products.Num())return;
                for(int32 Index=0;Index<Products->Num();++Index)
                {
                    const auto Row=(*Products)[Index]->AsObject();
                    FString Item;double Quantity=0;
                    if(!Row||!Row->TryGetStringField(TEXT("item"),Item)||!Row->TryGetNumberField(TEXT("quantity"),Quantity)||
                        DataTableUtils::MakeValidName(Item)!=DataTableUtils::MakeValidName(Job.Products[Index].Item.ToString())||
                        !FMath::IsNearlyEqual(Quantity,Job.Products[Index].Quantity))return;
                }
            }
            FText Reason;
            const bool bCompleted = Status == TEXT("Completed");
            if(!NpcTradeAI::ResolveIndustry(State,Job.Id,bCompleted,[Current,bCompleted](){
                return bCompleted ? Current->SaveActivePlayerProgressWithGuildExperience(EGuildCareer::Industrialist, 1000)
                    : Current->SaveActivePlayerProgress();
            },Reason))
                Self->Cached.Error=Reason.ToString();
        }
        else
        {
            const auto Next=(Status==TEXT("Running")||Status==TEXT("Paused"))?EIndustryJobState::Running:
                Status==TEXT("Blocked")?EIndustryJobState::Blocked:EIndustryJobState::Queued;
            if(Live->State!=Next){Live->State=Next;FSimDataEvents::Job(State,Job.Id,Job.Facility);}
        }
    },Error)){bIndustryPending=false;Cached.Error=Error;}
}
