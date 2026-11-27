#include "EconomyServiceSubsystem.h"
#include "StarshatterPlayerSubsystem.h"
#include "MarketCommandAI.h"
#include "NpcTradeAI.h"
#include "Sim.h"
#include "Ship.h"
#include "Engine/GameInstance.h"
#include "Misc/SecureHash.h"
#include "Dom/JsonObject.h"
namespace
{
using FDone=TFunction<void(bool,const FText&,FGuid)>;
using FSharedDone=TSharedRef<FDone>;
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
    if(!NpcTradeAI::Resolve(Players->GetEconomy(),T.Id,Committed,[Players](){return Players->SaveActivePlayerProgress();},Why))
    {Finish(Done,false,Why.ToString());return;}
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
