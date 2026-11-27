#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "NpcTradeAI.h"
#include "PlayerSaveGame.h"
#include "Kismet/GameplayStatics.h"
#include "Engine/DataTable.h"
#include "EconomyOwnership.h"
#include "EconomyRuntime.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNpcTradeOutboxTest,"Starshatter.Economy.Trades.PlayerEscrowRestartAndRetries",EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::EngineFilter)
bool FNpcTradeOutboxTest::RunTest(const FString&)
{
    FEconomyState State;State.Wallets.Add(TEXT("Pilot"),5000);State.bLegacyWalletMigrated=true;
    FEconomyLedger::CreateInventory(State,TEXT("Pilot/Cargo"),TEXT("Pilot"),TEXT("Janus"),50);
    FEconomyLedger::Deposit(State,TEXT("Pilot/Cargo"),TEXT("Iron"),10,1);
    FNpcTradeReceipt Trade;Trade.Id=FGuid::NewGuid();Trade.Principal=TEXT("Pilot/Fixture");Trade.WorldId=TEXT("FixtureWorld");Trade.Inventory=TEXT("Pilot/Cargo");Trade.Market=TEXT("Janus/NPC Market/Stock");Trade.Item=TEXT("Iron");Trade.Quantity=2;Trade.UnitTonnes=1;Trade.TotalCredits=102;Trade.BaseCredits=100;Trade.TaxCredits=2;
    FText Reason;int32 Saves=0;const auto Persist=[&](){++Saves;return true;};const auto Original=State;
    TestFalse(TEXT("Failed escrow save rejects purchase"),NpcTradeAI::Stage(State,Trade,[]{return false;},Reason));
    TestTrue(TEXT("Failed stage restores wallet, holds, receipts and history"),FEconomyState::StaticStruct()->CompareScriptStruct(&State,&Original,0));
    if(!TestTrue(TEXT("Prepared purchase escrows and persists"),NpcTradeAI::Stage(State,Trade,Persist,Reason)))return false;
    TestEqual(TEXT("Pending funds are not spendable"),State.Wallets.FindRef(TEXT("Pilot")),4898LL);
    TestEqual(TEXT("Goods are not granted before server settlement"),FEconomyLedger::Quantity(State,TEXT("Pilot/Cargo"),TEXT("Iron")),10.0);
    TestEqual(TEXT("Receiving space remains reserved"),State.Inventories.FindChecked(TEXT("Pilot/Cargo")).ReservedOutputTonnes,2.0);
    auto OtherWorld=Trade;OtherWorld.WorldId=TEXT("AnotherWorld");TestFalse(TEXT("Receipt cannot replay against another economy world"),NpcTradeAI::Stage(State,OtherWorld,Persist,Reason));
    const int32 FirstSaves=Saves;TestTrue(TEXT("Stage retry is idempotent"),NpcTradeAI::Stage(State,Trade,Persist,Reason));TestEqual(TEXT("Retry does not perform another save/debit"),Saves,FirstSaves);
    auto* Save=NewObject<UPlayerSaveGame>();Save->PlayerInfo.Economy=State;TArray<uint8> Bytes;
    TestTrue(TEXT("Player outbox serializes with assets"),UGameplayStatics::SaveGameToMemory(Save,Bytes));
    auto* Reloaded=Cast<UPlayerSaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));if(!TestNotNull(TEXT("Player assets and outbox reload"),Reloaded))return false;State=Reloaded->PlayerInfo.Economy;
    const auto Escrowed=State;
    TestFalse(TEXT("Failed delivery save leaves escrow retryable"),NpcTradeAI::Resolve(State,Trade.Id,true,[]{return false;},Reason));
    TestTrue(TEXT("Failed delivery rolls back all candidate changes"),FEconomyState::StaticStruct()->CompareScriptStruct(&State,&Escrowed,0));
    if(!TestTrue(TEXT("Committed native receipt delivers once"),NpcTradeAI::Resolve(State,Trade.Id,true,Persist,Reason)))return false;
    TestEqual(TEXT("Purchase delivers exactly the quantity"),FEconomyLedger::Quantity(State,TEXT("Pilot/Cargo"),TEXT("Iron")),12.0);
    TestEqual(TEXT("Settlement cannot debit player twice"),State.Wallets.FindRef(TEXT("Pilot")),4898LL);
    const auto Applied=State;TestTrue(TEXT("Repeated completion succeeds without exchanging again"),NpcTradeAI::Resolve(State,Trade.Id,true,Persist,Reason));TestTrue(TEXT("Applied receipt prevents every duplicate side effect"),FEconomyState::StaticStruct()->CompareScriptStruct(&State,&Applied,0));
    TestFalse(TEXT("Committed purchase cannot become a refund"),NpcTradeAI::Resolve(State,Trade.Id,false,Persist,Reason));
    auto Sale=Trade;Sale.Id=FGuid::NewGuid();Sale.bBuying=false;
    if(!TestTrue(TEXT("Sale moves cargo into durable player escrow"),NpcTradeAI::Stage(State,Sale,Persist,Reason)))return false;
    TestEqual(TEXT("Escrowed cargo cannot be sold or used again"),FEconomyLedger::Available(State,TEXT("Pilot/Cargo"),TEXT("Iron")),10.0);
    TestEqual(TEXT("Sale pays nothing before acknowledgement"),State.Wallets.FindRef(TEXT("Pilot")),4898LL);
    TestTrue(TEXT("Cancelled native sale returns player cargo"),NpcTradeAI::Resolve(State,Sale.Id,false,Persist,Reason));TestEqual(TEXT("Refund restores exact cargo quantity"),FEconomyLedger::Quantity(State,TEXT("Pilot/Cargo"),TEXT("Iron")),12.0);
    Sale.Id=FGuid::NewGuid();TestTrue(TEXT("Another sale can be prepared"),NpcTradeAI::Stage(State,Sale,Persist,Reason));TestTrue(TEXT("Committed sale credits proceeds"),NpcTradeAI::Resolve(State,Sale.Id,true,Persist,Reason));TestEqual(TEXT("Included tax is not paid to seller"),State.Wallets.FindRef(TEXT("Pilot")),4998LL);
    const auto Sold=State;TestTrue(TEXT("Sale settlement retries remain safe"),NpcTradeAI::Resolve(State,Sale.Id,true,Persist,Reason));TestTrue(TEXT("Sale completion cannot repeat credit or cargo removal"),FEconomyState::StaticStruct()->CompareScriptStruct(&State,&Sold,0));
    auto CancelledBuy=Trade;CancelledBuy.Id=FGuid::NewGuid();TestTrue(TEXT("Purchase reservation can be staged"),NpcTradeAI::Stage(State,CancelledBuy,Persist,Reason));TestTrue(TEXT("Expired/cancelled purchase refunds escrow"),NpcTradeAI::Resolve(State,CancelledBuy.Id,false,Persist,Reason));TestEqual(TEXT("Cancelled purchase returns full payment"),State.Wallets.FindRef(TEXT("Pilot")),4998LL);
    auto Order=Trade;Order.Id=FGuid::NewGuid();
    const auto BeforeOrder=State;
    TestFalse(TEXT("Failed order save leaves no visible order or escrow"),NpcTradeAI::Stage(State,Order,[]{return false;},Reason,51));
    TestTrue(TEXT("Order rollback is atomic"),FEconomyState::StaticStruct()->CompareScriptStruct(&State,&BeforeOrder,0));
    if(!TestTrue(TEXT("Place order with durable escrow"),NpcTradeAI::Stage(State,Order,Persist,Reason,51)))return false;
    TestEqual(TEXT("Saved order retains its limit"),State.MarketOrders.FindChecked(Order.Id).UnitPrice,51LL);
    TestTrue(TEXT("Order cancellation refunds escrow"),NpcTradeAI::Resolve(State,Order.Id,false,Persist,Reason));
    TestEqual(TEXT("Order cancellation appears in Marketplace"),State.MarketOrders.FindChecked(Order.Id).State,EMarketOrderState::Cancelled);
    TestTrue(TEXT("Cancellation retry is idempotent"),NpcTradeAI::Resolve(State,Order.Id,false,Persist,Reason));
    TestEqual(TEXT("Order is refunded exactly once"),State.Wallets.FindRef(TEXT("Pilot")),4998LL);
    TestFalse(TEXT("Terminal receipts leave no pending player exchange"),NpcTradeAI::HasPending(State));return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNpcOwnedCommerceOutboxTest,"Starshatter.Economy.Trades.HullAndIndustryReceipts",EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::EngineFilter)
bool FNpcOwnedCommerceOutboxTest::RunTest(const FString&)
{
    FS_PlayerGameInfo PilotInfo;
    auto& State=PilotInfo.Economy;
    const FName Owner=FEconomyLedger::Pilot();
    State.Wallets.Add(Owner,5000);
    FNpcTradeReceipt Hull;Hull.Id=FGuid::NewGuid();Hull.WorldId=TEXT("FixtureWorld");Hull.Owner=Owner;
    Hull.HullPayload.HullId=FGuid::NewGuid();Hull.HullPayload.Design=TEXT("Falcon");Hull.HullPayload.Location=TEXT("Janek");
    Hull.TotalCredits=1000;Hull.BaseCredits=980;Hull.TaxCredits=20;
    FText Why;
    if(!TestTrue(TEXT("Save purchase escrow"),NpcTradeAI::StageHull(PilotInfo,Hull,[]{return true;},Why)))return false;
    TestTrue(TEXT("No hull before server commit"),PilotInfo.HangarShips.IsEmpty());
    TestTrue(TEXT("Settlement delivers one hull"),NpcTradeAI::ResolveHull(PilotInfo,Hull.Id,true,[]{return true;},Why));
    TestTrue(TEXT("Duplicate settlement is safe"),NpcTradeAI::ResolveHull(PilotInfo,Hull.Id,true,[]{return true;},Why));
    TestEqual(TEXT("One purchased hull"),PilotInfo.HangarShips.Num(),1);
    TestEqual(TEXT("One purchase debit"),State.Wallets.FindRef(Owner),4000LL);
    Hull.Id=FGuid::NewGuid();Hull.bBuying=false;
    TestTrue(TEXT("Sale quarantines hull"),NpcTradeAI::StageHull(PilotInfo,Hull,[]{return true;},Why));
    TestTrue(TEXT("Pending sale cannot use hull"),PilotInfo.HangarShips[0].bSold);
    TestTrue(TEXT("Refund restores hull custody"),NpcTradeAI::ResolveHull(PilotInfo,Hull.Id,false,[]{return true;},Why));
    TestFalse(TEXT("Cancelled sale returns hull"),PilotInfo.HangarShips[0].bSold);
    FIndustryJob Job;Job.Id=FGuid::NewGuid();Job.Owner=Owner;Job.AuthorityWorld=TEXT("FixtureWorld");
    Job.AuthorityFacility=TEXT("FixtureRefinery");Job.Facility=TEXT("Fixture Refinery");
    Job.Recipe=TEXT("concentrate");Job.Blueprint=FEconomyLedger::GrantBlueprint(State,Owner,Job.Recipe,false,3);
    Job.Runs=2;Job.AuthorityCredits=100;Job.Output=TEXT("Janek/Player Output");
    FCommodityAmount Product;Product.Item=TEXT("Concentrate");Product.Quantity=2;Product.UnitTonnes=1;Job.Products.Add(Product);
    if(!TestTrue(TEXT("Stage industry funds, blueprint runs and capacity"),NpcTradeAI::StageIndustry(State,Job,TEXT("Janus"),20,[]{return true;},Why)))return false;
    TestEqual(TEXT("Copy runs escrowed"),State.Blueprints.FindChecked(Job.Blueprint).RunsRemaining,1);
    TestFalse(TEXT("Unpersisted delivery is retryable"),NpcTradeAI::ResolveIndustry(State,Job.Id,true,[]{return false;},Why));
    TestEqual(TEXT("Failed save grants no finished stock"),FEconomyLedger::Quantity(State,Job.Output,Product.Item),0.0);
    TestTrue(TEXT("Issued receipt delivers finished stock"),NpcTradeAI::ResolveIndustry(State,Job.Id,true,[]{return true;},Why));
    TestTrue(TEXT("Duplicate receipt is idempotent"),NpcTradeAI::ResolveIndustry(State,Job.Id,true,[]{return true;},Why));
    TestEqual(TEXT("Finished stock only deposited once"),FEconomyLedger::Quantity(State,Job.Output,Product.Item),2.0);
    TestEqual(TEXT("One installation debit"),State.Wallets.FindRef(Owner),3900LL);
    Job.Id=FGuid::NewGuid();
    Job.Runs=1;
    Job.bPlayerSuppliesMaterials=true;
    Job.Input=TEXT("Janek/Player Input");
    FCommodityAmount Material;
    Material.Item=TEXT("Ore");Material.Quantity=3;Material.UnitTonnes=1;
    Job.Materials.Add(Material);
    FEconomyLedger::CreateInventory(State,Job.Input,Owner,TEXT("Janus"),20);
    FEconomyLedger::Deposit(State,Job.Input,Material.Item,3,1);
    TestFalse(TEXT("Failed installation save keeps materials available"),NpcTradeAI::StageIndustry(State,Job,TEXT("Janus"),20,[]{return false;},Why));
    TestEqual(TEXT("Materials still in input"),FEconomyLedger::Quantity(State,Job.Input,Material.Item),3.0);
    if(!TestTrue(TEXT("Player input moves into escrow"),NpcTradeAI::StageIndustry(State,Job,TEXT("Janus"),20,[]{return true;},Why)))return false;
    TestEqual(TEXT("Escrow stock cannot be spent again"),FEconomyLedger::Quantity(State,Job.Input,Material.Item),0.0);
    auto Restarted=State;
    TestTrue(TEXT("Cancellation restores player materials after reload"),NpcTradeAI::ResolveIndustry(Restarted,Job.Id,false,[]{return true;},Why));
    TestTrue(TEXT("Repeated cancellation is safe"),NpcTradeAI::ResolveIndustry(Restarted,Job.Id,false,[]{return true;},Why));
    TestEqual(TEXT("One material refund"),FEconomyLedger::Quantity(Restarted,Job.Input,Material.Item),3.0);
    TestEqual(TEXT("One installation refund"),Restarted.Wallets.FindRef(Owner),3900LL);
    Hull.Id=FGuid::NewGuid();Hull.bBuying=true;Hull.Market=TEXT("Fleet/TestCarrier/Squadron Sales/Falcon");
    Hull.HullPayload.HullId=FGuid::NewGuid();Hull.HullPayload.Location=TEXT("Carrier / Orion");
    FSerializedHullStock Reserve;
    Reserve.HullId=Hull.HullPayload.HullId;Reserve.Inventory=Hull.Market;Reserve.Design=Hull.HullPayload.Design;
    Reserve.Squadron=TEXT("Stallions");Reserve.Slot=2;
    PilotInfo.Economy.SerializedHulls.Add(Reserve.HullId,Reserve);
    FEconomyLedger::CreateInventory(State,Hull.Market,FEconomyRuntime::IndustryOwner(),TEXT("Janus"),10);
    FEconomyLedger::Deposit(State,Hull.Market,DataTableUtils::MakeValidName(TEXT("falcon assembled hull")),1,1);
    if(!TestTrue(TEXT("Save exact squadron serial in escrow"),NpcTradeAI::StageHull(PilotInfo,Hull,[]{return true;},Why)))return false;
    auto ReconnectedPilot=PilotInfo;
    SSWEconomyOwnership::ApplyNpcProjection(ReconnectedPilot.Economy,FEconomyState{});
    TestTrue(TEXT("Reconnect grants the bought carrier fighter"),NpcTradeAI::ResolveHull(ReconnectedPilot,Hull.Id,true,[]{return true;},Why));
    TestTrue(TEXT("Repeated carrier receipt is safe"),NpcTradeAI::ResolveHull(ReconnectedPilot,Hull.Id,true,[]{return true;},Why));
    TestEqual(TEXT("Carrier purchase retains its exact serial"),ReconnectedPilot.Economy.HullPurchaseReceipts.FindRef(Hull.Id),Reserve.HullId);
    TestEqual(TEXT("Pilot paid once for the squadron fighter"),ReconnectedPilot.Economy.Wallets.FindRef(Owner),2800LL);
    return true;
}

#endif
