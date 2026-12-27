#include "Async/Async.h"
#include "EconomyServiceSubsystem.h"
#include "EconomyAuthority.h"
#include "EconomySnapshot.h"
#include "EconomyOwnership.h"
#include "EconomyRuntime.h"
#include "Sim.h"
#include "Mission.h"
#include "GalaxyTrafficSubsystem.h"
#include "FleetRepairSubsystem.h"
#include "StarshatterPlayerSubsystem.h"
#include "CargoCatalogSubsystem.h"
#include "SimDataEvents.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonWriter.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif
namespace
{
// First binding commits a full pilot save synchronously. Leave it to the next
// status poll outside a solo sortie. Linked pilots still receive live deltas.
bool ShouldDelayInitialLink(bool Unbound, bool ActiveSortie, bool FreeFlight, bool Networked)
{
    return Unbound && ActiveSortie && !FreeFlight && !Networked;
}

bool DelayInitialNpcLink(const FEconomyState& State)
{
    if (!State.NpcAuthorityWorldId.IsEmpty()) return false;
    auto* Simulation = Sim::GetSim();
    auto* Sortie = Simulation ? Simulation->GetMission() : nullptr;
    return Sortie && ShouldDelayInitialLink(true, !Sortie->IsComplete(), Sortie->IsFreeFlight(), Simulation->IsNetworked());
}

FString SnapshotProfileKey(UStarshatterPlayerSubsystem* P){return P->GetSlotName()+TEXT("/")+P->GetActiveSavedPlayerSlot()+FString::Printf(TEXT("/%d/%lld"),P->GetUserIndex(),P->GetPlayerInfo().CreateTime);}
TSharedPtr<FJsonObject> MergeProjection(const TSharedPtr<FJsonObject>& Base,const FJsonObject& Patch)
{
    auto Result=Base?MakeShared<FJsonObject>(*Base):MakeShared<FJsonObject>();
    for(const auto& Field:Patch.Values)
    {
        if(Field.Value->IsNull())Result->RemoveField(Field.Key);
        else if(Field.Value->Type==EJson::Object)
        {
            const TSharedPtr<FJsonObject>* Prior=nullptr;
            Result->TryGetObjectField(Field.Key,Prior);
            Result->SetObjectField(Field.Key,MergeProjection(Prior?*Prior:nullptr,*Field.Value->AsObject()));
        }
        else Result->SetField(Field.Key,Field.Value);
    }
    return Result;
}
}
bool UEconomyServiceSubsystem::PublishRepairDemand(FGuid Fleet,int32 Faction,const TMap<FName,TMap<FName,double>>& Targets,
    const TMap<FName,TMap<FName,double>>& SupplyTargets)
{
    auto* Players=GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();
    if (!IsReady() || !Players || !Players->HasLoaded() || !Fleet.IsValid() || Faction<=0 ||
        Players->GetEconomy().NpcAuthorityWorldId!=Cached.WorldId || ProjectionProfile!=SnapshotProfileKey(Players))
        return false;
    if (bRepairDemandPending)
        return false;
    if (PendingRepairDemand && PendingRepairWorld!=Cached.WorldId)
        PendingRepairDemand.Reset();
    if (!PendingRepairDemand)
    {
        const auto SerializeTargets = [](const TMap<FName,TMap<FName,double>>& Demand)
        {
            auto Depots = MakeShared<FJsonObject>();
            TArray<FName> Systems;
            Demand.GetKeys(Systems);
            Systems.Sort([](FName A,FName B){return A.LexicalLess(B);});
            for (const FName System : Systems)
            {
                auto Materials = MakeShared<FJsonObject>();
                const auto& Stock = Demand.FindChecked(System);
                TArray<FName> Items;
                Stock.GetKeys(Items);
                Items.Sort([](FName A,FName B){return A.LexicalLess(B);});
                for (const FName Item : Items)
                    Materials->SetNumberField(Item.ToString(),Stock.FindChecked(Item));
                Depots->SetObjectField(System.ToString(),Materials);
            }
            return Depots;
        };
        const auto Depots = SerializeTargets(Targets);
        const auto Supplies = SerializeTargets(SupplyTargets);
        auto Desired = MakeShared<FJsonObject>();
        Desired->SetObjectField(TEXT("depots"), Depots);
        Desired->SetObjectField(TEXT("supplies"), Supplies);
        FString Signature;
        if (!FJsonSerializer::Serialize(Desired,TJsonWriterFactory<>::Create(&Signature)))
            return false;
        const FString FleetKey=Fleet.ToString(EGuidFormats::Digits);
        const FString Scope=Cached.WorldId+TEXT("/")+ProjectionProfile+TEXT("/")+FleetKey+FString::Printf(TEXT("/%d"),Faction);
        if (const auto* Published=PublishedRepairDemand.Find(Scope);Published && *Published==Signature)
            return true;
        auto Body=MakeShared<FJsonObject>();
        Body->SetStringField(TEXT("action"),TEXT("publish_repair_demand"));
        Body->SetStringField(TEXT("id"),FGuid::NewGuid().ToString(EGuidFormats::Digits));
        Body->SetStringField(TEXT("worldId"),Cached.WorldId);
        Body->SetStringField(TEXT("actor"),TEXT("Pilot/")+FMD5::HashAnsiString(*ProjectionProfile));
        Body->SetStringField(TEXT("fleet"),FleetKey);
        Body->SetNumberField(TEXT("faction"),Faction);
        Body->SetObjectField(TEXT("depots"),Depots);
        Body->SetObjectField(TEXT("supplies"),Supplies);
        PendingRepairDemand=Body;
        PendingRepairScope=Scope;
        PendingRepairSignature=Signature;
        PendingRepairWorld=Cached.WorldId;
    }
    bRepairDemandPending=true;
    FString Why;
    const TWeakObjectPtr<UEconomyServiceSubsystem> Weak(this);
    if (!Command(PendingRepairDemand.ToSharedRef(),[Weak](bool bOk,TSharedPtr<FJsonObject> Reply,const FString&)
    {
        auto* Self=Weak.Get();
        if (!Self)
            return;
        Self->bRepairDemandPending=false;
        FString State,World;
        if (!bOk || !Reply || !Reply->TryGetStringField(TEXT("worldId"),World) || World!=Self->PendingRepairWorld ||
            !Reply->TryGetStringField(TEXT("state"),State) || State!=TEXT("Accepted"))
            return;
        Self->PublishedRepairDemand.Add(Self->PendingRepairScope,Self->PendingRepairSignature);
        Self->PendingRepairDemand.Reset();
    },Why))
        bRepairDemandPending=false;
    return false;
}
void UEconomyServiceSubsystem::RecoverFleetRepairDebits()
{
    auto* Players=GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();
    if (bRepairDebitPending || !IsReady() || !Players || !Players->HasLoaded() ||
        Players->GetEconomy().NpcAuthorityWorldId!=Cached.WorldId || ProjectionProfile!=SnapshotProfileKey(Players))
        return;

    TArray<FGuid> Pending;
    const auto& Orders=Players->GetEconomy().FleetRepairOrders;
    for (const auto& Pair : Orders)
        if (!Pair.Value.bResourcesConsumed && Pair.Value.PendingSupplyWorld==Cached.WorldId)
            Pending.Add(Pair.Key);
    if (Pending.IsEmpty())
        return;
    Pending.Sort([](const FGuid& A,const FGuid& B){return A.ToString()<B.ToString();});
    RepairDebitCursor%=Pending.Num();
    const FGuid Id=Pending[RepairDebitCursor++];
    const auto& Order=Orders.FindChecked(Id);
    const bool bCancel=Order.State==EFleetRepairState::Cancelled;
    const FString Profile=ProjectionProfile;
    const FString World=Cached.WorldId;
    const FString Repair=Id.ToString(EGuidFormats::Digits);
    const FString Receipt=(bCancel?TEXT("fleet-repair-cancel/"):TEXT("fleet-repair-debit/"))+Repair;
    auto Body=MakeShared<FJsonObject>();
    Body->SetStringField(TEXT("action"),bCancel?TEXT("cancel_fleet_repair_debit"):TEXT("debit_fleet_repair"));
    Body->SetStringField(TEXT("id"),Receipt);
    Body->SetStringField(TEXT("worldId"),World);
    Body->SetStringField(TEXT("actor"),TEXT("Pilot/")+FMD5::HashAnsiString(*Profile));
    Body->SetStringField(TEXT("repair"),Repair);
    Body->SetStringField(TEXT("depot"),Order.Depot.ToString());
    if (!bCancel)
    {
        auto Materials=MakeShared<FJsonObject>();
        for (const auto& Pair : Order.Materials)
            Materials->SetNumberField(Pair.Key.ToString(),Pair.Value);
        Body->SetObjectField(TEXT("materials"),Materials);
    }
    bRepairDebitPending=true;
    FString Why;
    const TWeakObjectPtr<UEconomyServiceSubsystem> Weak(this);
    if (!Command(Body,[Weak,Id,Receipt,Profile,World](bool bOk,TSharedPtr<FJsonObject> Reply,const FString&)
    {
        auto* Self=Weak.Get();
        if (!Self)
            return;
        Self->bRepairDebitPending=false;
        FString State,ReplyWorld,ReplyReceipt;
        auto* Pilot=Self->GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();
        if (!bOk || !Reply || !Reply->TryGetStringField(TEXT("state"),State) ||
            (State!=TEXT("Debited") && State!=TEXT("Cancelled")) ||
            !Reply->TryGetStringField(TEXT("worldId"),ReplyWorld) || ReplyWorld!=World ||
            !Reply->TryGetStringField(TEXT("id"),ReplyReceipt) || ReplyReceipt!=Receipt ||
            !Pilot || !Pilot->HasLoaded() || SnapshotProfileKey(Pilot)!=Profile ||
            Pilot->GetEconomy().NpcAuthorityWorldId!=World)
            return;
        auto* Work=Pilot->GetEconomy().FleetRepairOrders.Find(Id);
        if (!Work)
            return;
        const auto Before=*Work;
        if (!RepairAI::ConfirmServiceSupply(*Work,World,State==TEXT("Debited")))
            return;
        if (!Pilot->SaveActivePlayerProgress())
        {
            *Work=Before;
            return;
        }
        FSimDataEvents::Publish(Pilot->GetEconomy());
        if (auto* FleetRepair=Self->GetGameInstance()->GetSubsystem<UFleetRepairSubsystem>())
            FleetRepair->Request();
    },Why))
        bRepairDebitPending=false;
}
namespace
{
TSharedPtr<FJsonObject> Read(const FString& Path){FString Text;TSharedPtr<FJsonObject> O;if(FFileHelper::LoadFileToString(Text,*Path))FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),O);return O;}
bool Durable(const FString& File,const TSharedRef<FJsonObject>& Object)
{
    FString Text;if(!FJsonSerializer::Serialize(Object,TJsonWriterFactory<>::Create(&Text)))return false;
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(File),true);const auto Temp=File+TEXT(".pending");FTCHARToUTF8 Bytes(*Text);
    TUniquePtr<IFileHandle> Handle(FPlatformFileManager::Get().GetPlatformFile().OpenWrite(*Temp));
    if(!Handle||!Handle->Write(reinterpret_cast<const uint8*>(Bytes.Get()),Bytes.Length())||!Handle->Flush(true))return false;Handle.Reset();
    return IFileManager::Get().Move(*File,*Temp,true,true);
}
bool PinWorld(const FString& File,const FString& World)
{
    if(const auto Existing=Read(File))
    {
        FString Pinned;
        return Existing->TryGetStringField(TEXT("worldId"),Pinned)&&Pinned==World;
    }
    if(IFileManager::Get().FileExists(*File))return false;
    const auto Pin=MakeShared<FJsonObject>();
    Pin->SetStringField(TEXT("worldId"),World);
    return Durable(File,Pin);
}
}
#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEconomyDisplayDeltaTest,"Starshatter.Economy.Service.DisplayDelta",
    EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::EngineFilter)
bool FEconomyDisplayDeltaTest::RunTest(const FString&)
{
    const auto Base=MakeShared<FJsonObject>();
    const auto Inventories=MakeShared<FJsonObject>();
    Inventories->SetNumberField(TEXT("retained"),12);
    Inventories->SetNumberField(TEXT("removed"),20);
    Base->SetObjectField(TEXT("inventories"),Inventories);
    const auto Patch=MakeShared<FJsonObject>();
    const auto InventoryPatch=MakeShared<FJsonObject>();
    InventoryPatch->SetField(TEXT("removed"),MakeShared<FJsonValueNull>());
    InventoryPatch->SetNumberField(TEXT("added"),42);
    Patch->SetObjectField(TEXT("inventories"),InventoryPatch);
    const auto Merged=MergeProjection(Base,*Patch);
    const auto& Data=Merged->GetObjectField(TEXT("inventories"));
    TestEqual(TEXT("Unchanged inventory is retained"),Data->GetNumberField(TEXT("retained")),12.0);
    TestFalse(TEXT("Deleted records are removed"),Data->HasField(TEXT("removed")));
    TestEqual(TEXT("New records are applied"),Data->GetNumberField(TEXT("added")),42.0);
    TestTrue(TEXT("The verified base remains unchanged"),Inventories->HasField(TEXT("removed"))&&!Inventories->HasField(TEXT("added")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEconomySortieLinkTest,"Starshatter.Economy.Service.SortieLink",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FEconomySortieLinkTest::RunTest(const FString&)
{
    TestTrue(TEXT("New link waits during solo sortie"), ShouldDelayInitialLink(true,true,false,false));
    TestFalse(TEXT("Debrief can persist the link"), ShouldDelayInitialLink(true,false,false,false));
    TestFalse(TEXT("Existing links update"), ShouldDelayInitialLink(false,true,false,false));
    TestFalse(TEXT("Free flight can trade"), ShouldDelayInitialLink(true,true,true,false));
    TestFalse(TEXT("Network authority is immediate"), ShouldDelayInitialLink(true,true,false,true));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEconomyWorldLinkTest,"Starshatter.Economy.Service.WorldLinkPersistence",
    EAutomationTestFlags_ApplicationContextMask|EAutomationTestFlags::EngineFilter)
bool FEconomyWorldLinkTest::RunTest(const FString&)
{
    const auto Directory=FPaths::ProjectSavedDir()/TEXT("Automation/EconomyWorldLink")/FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const auto File=Directory/TEXT("client-world.json");
    if(!TestTrue(TEXT("A successful move persists the world link"),PinWorld(File,TEXT("fixture-world"))))return false;
    TestTrue(TEXT("The same link is accepted on reconnect"),PinWorld(File,TEXT("fixture-world")));
    TestFalse(TEXT("A foreign world cannot replace the existing link"),PinWorld(File,TEXT("foreign-world")));
    const auto Link=Read(File);
    TestTrue(TEXT("The original world link survives"),Link&&Link->GetStringField(TEXT("worldId"))==TEXT("fixture-world"));
    TestFalse(TEXT("The temporary file is moved into place"),IFileManager::Get().FileExists(*(File+TEXT(".pending"))));
    return true;
}
#endif
void UEconomyServiceSubsystem::RetryProjection(const FString& Reason)
{
    UE_LOG(LogTemp,Warning,TEXT("[Economy] NPC update deferred: %.160s"),*Reason);
    ProjectionFailures=FMath::Min(ProjectionFailures+1,4);
    NextProjectionAt=FPlatformTime::Seconds()+double(1 << ProjectionFailures);
    Cached.Error=Reason;
    OnStatusChanged.Broadcast();
}
bool UEconomyServiceSubsystem::HasCachedProjection() const
{
    auto* Players=GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();
    return Players && Players->HasLoaded() && LastProjectionUtc.GetTicks()>0 &&
        ProjectionProfile==SnapshotProfileKey(Players) && !Cached.WorldId.IsEmpty() &&
        Players->GetPlayerInfo().Economy.NpcAuthorityWorldId==Cached.WorldId;
}

void UEconomyServiceSubsystem::SynchronizeNpc()
{
    if(IsEngineExitRequested()||!bExternalRequired||bSyncPending||bStopping||!Cached.bConnected||!Cached.bCheckpointReady)return;
    auto* Players=GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();auto* Traffic=GetGameInstance()->GetSubsystem<UGalaxyTrafficSubsystem>();
    if(!Players||!Players->HasLoaded()||!Traffic)return;
    const auto Bound=SnapshotProfileKey(Players);if(ProjectionProfile!=Bound){bProjectionReady=false;ProjectedRevision=-1;ProjectedOffline.Reset();}if(Cached.Revision<ProjectedRevision){bProjectionReady=false;ProjectedRevision=-1;}
    auto& State=Players->GetEconomy();const auto Root=SSWEconomyAuthority::StateDirectory();const auto LinkPath=Root/TEXT("client-world.json"),PendingPath=Root/TEXT("handoff-request.json");
    const auto Link=Read(LinkPath);if(!Link&&IFileManager::Get().FileExists(*LinkPath)){bProjectionReady=false;Cached.Error=TEXT("The saved economy identity is unreadable. No replacement world was accepted.");return;}FString Pinned;if(Link)Link->TryGetStringField(TEXT("worldId"),Pinned);
    if((!Pinned.IsEmpty()&&Pinned!=Cached.WorldId)||(!State.NpcAuthorityWorldId.IsEmpty()&&State.NpcAuthorityWorldId!=Cached.WorldId))
    {bProjectionReady=false;Cached.Error=TEXT("The economy world identity changed. Existing pilot assets and NPC state were retained.");return;}
    const TWeakObjectPtr<UEconomyServiceSubsystem> Weak(this);
    if(!Cached.bNpcAuthorityActive)
    {
        if(!Pinned.IsEmpty()||!State.NpcAuthorityWorldId.IsEmpty()){Cached.Error=TEXT("The pinned economy is not active. No replacement world was initialized.");return;}
        auto Request=Read(PendingPath);FString Reason;
        if(!Request)
        {
            if(IFileManager::Get().FileExists(*PendingPath)){Cached.Error=TEXT("The pending NPC handoff is unreadable; it was not overwritten.");return;}
            auto* Cargo=GetGameInstance()->GetSubsystem<UCargoCatalogSubsystem>();if(!Cargo||!Cargo->HasDefinitions())return;
            if(!Traffic->QuiesceForExternal(Reason)){Cached.Error=Reason;return;}
            FEconomyRuntime::InitializeMarkets(State,*Cargo);
            auto Snapshot=SSWEconomySnapshot::Capture(State,Players->GetPlayerInfo().Traffic,Reason);
            if(!Snapshot){Cached.Error=Reason;return;}
            Request=MakeShared<FJsonObject>();Request->SetStringField(TEXT("action"),TEXT("bootstrap_npc"));Request->SetStringField(TEXT("format"),TEXT("SSW-UE-NPC-1"));
            Request->SetStringField(TEXT("handoffId"),FGuid::NewGuid().ToString(EGuidFormats::Digits));Request->SetStringField(TEXT("sourceId"),FGuid::NewGuid().ToString(EGuidFormats::Digits));Request->SetObjectField(TEXT("snapshot"),Snapshot);
            if(!Players->SaveActivePlayerProgress()||!Durable(PendingPath,Request.ToSharedRef())){Cached.Error=TEXT("The source NPC snapshot could not be saved. No server activation was requested.");return;}
        }
        if(!SSWEconomyAuthority::BeginHandoff(Reason)){Cached.Error=Reason;return;}
        bSyncPending=true;
        if(!Command(Request.ToSharedRef(),[Weak](bool Ok,TSharedPtr<FJsonObject>,const FString& Error){if(auto* Self=Weak.Get()){Self->bSyncPending=false;if(!Ok)Self->Cached.Error=Error;Self->Poll();}},Reason)){bSyncPending=false;Cached.Error=Reason;}
        return;
    }
    if(DelayInitialNpcLink(State))return;
    if(bProjectionReady&&ProjectionProfile==Bound&&SiteSignature!=SSWEconomySnapshot::SitesSignature(State))
    {
        FString Why;auto Sites=SSWEconomySnapshot::Sites(State,Why);if(!Sites){Cached.Error=Why;return;}
        const FString Signature=SSWEconomySnapshot::SitesSignature(State);Sites->SetStringField(TEXT("action"),TEXT("register_sites"));Sites->SetStringField(TEXT("id"),TEXT("sites/")+Cached.WorldId+TEXT("/")+Signature);Sites->SetStringField(TEXT("worldId"),Cached.WorldId);bSyncPending=true;
        if(!Command(Sites.ToSharedRef(),[Weak,Signature](bool Ok,TSharedPtr<FJsonObject>,const FString& Error){if(auto* Self=Weak.Get()){Self->bSyncPending=false;if(Ok){Self->SiteSignature=Signature;Self->ProjectedRevision=-1;}else Self->Cached.Error=Error;}},Why)){bSyncPending=false;Cached.Error=Why;}return;
    }
    if(bProjectionReady&&ProjectionProfile==Bound)
    {State.EconomyClockSeconds=Cached.EconomySeconds;ObserveTraffic();}
    if(FPlatformTime::Seconds()<NextProjectionAt)return;
    auto Request=MakeShared<FJsonObject>();Request->SetStringField(TEXT("action"),TEXT("npc_projection"));Request->SetStringField(TEXT("worldId"),Cached.WorldId);const FString World=Cached.WorldId;
    const int32 ProcessId=Cached.ProcessId;
    const int64 BaseRevision=ProjectedRevision;
    if(ProjectionDocument && BaseRevision>=0)
    {
        Request->SetNumberField(TEXT("sinceRevision"),double(BaseRevision));
        Request->SetBoolField(TEXT("waitForDisplayChange"),true);
    }
    bSyncPending=true;FString Reason;
    if(!Command(Request,[Weak,Bound,World,LinkPath,ProcessId,BaseRevision](bool Ok,TSharedPtr<FJsonObject> Reply,const FString& Error){
        auto* Self=Weak.Get();if(!Self)return;Self->bSyncPending=false;
        auto* P=Self->GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();auto* T=Self->GetGameInstance()->GetSubsystem<UGalaxyTrafficSubsystem>();
        if(!P||!P->HasLoaded()||!T||SnapshotProfileKey(P)!=Bound||Self->Cached.WorldId!=World||Self->Cached.ProcessId!=ProcessId)return;
        if(!Ok||!Reply){Self->RetryProjection(Error);return;}
        FString Returned;double Revision=0;if(!Reply->TryGetStringField(TEXT("worldId"),Returned)||Returned!=World||!Reply->TryGetNumberField(TEXT("revision"),Revision)||Revision<0||Revision>9007199254740991.0||!FMath::IsFinite(Revision)||(Self->ProjectedRevision>=0&&Revision<Self->ProjectedRevision))
        {Self->bProjectionReady=false;Self->RetryProjection(TEXT("Rejected a stale or foreign NPC projection."));return;}
        const TSharedPtr<FJsonObject>* Patch=nullptr;
        if(Reply->TryGetObjectField(TEXT("projectionPatch"),Patch))
        {
            double ReturnedBase=0;
            if(!Self->ProjectionDocument || Self->ProjectedRevision!=BaseRevision ||
                !Reply->TryGetNumberField(TEXT("baseRevision"),ReturnedBase) || ReturnedBase!=double(BaseRevision))
            {
                Self->ProjectionDocument.Reset();
                Self->RetryProjection(TEXT("Economy delta base expired. Requesting a fresh snapshot."));
                return;
            }
            if(Patch->Get()->Values.IsEmpty() && Revision==ReturnedBase)
            {
                Self->bProjectionReady=true;
                Self->ProjectionFailures=0;
                Self->NextProjectionAt=FPlatformTime::Seconds()+60.0;
                Self->Cached.Error.Reset();
                Self->OnStatusChanged.Broadcast();
                return;
            }
        }

        // Only one projection may be in flight. A small delta still needs a
        // full conversion. Share the immutable base, never the live player.
        Self->bSyncPending=true;
        auto Base=Self->ProjectionDocument;
        auto Delta=Patch?*Patch:TSharedPtr<FJsonObject>();
        const double CaptureStart=FPlatformTime::Seconds();
        TSharedPtr<SSWEconomyOwnership::FInventoryIndex> Index=MakeShared<SSWEconomyOwnership::FInventoryIndex>(P->GetEconomy());
        UE_LOG(LogTemp,Display,TEXT("[Economy] NPC identity capture %.2f ms"),1000.*(FPlatformTime::Seconds()-CaptureStart));
        T->QueueNpcProjection(
            [Weak,Bound,World,LinkPath,ProcessId,BaseRevision,Revision,Base,Delta,Index,Reply=MoveTemp(Reply)]() mutable
        {
            const double Started=FPlatformTime::Seconds();
            auto Document=Delta?MergeProjection(Base,*Delta):MoveTemp(Reply);
            double MergedRevision=0;
            FString MergedWorld,Why;
            FEconomyState Decoded;
            FGalaxyTrafficState Trips;
            TMap<FGuid,FString> Ids;
            if(!Document->TryGetNumberField(TEXT("revision"),MergedRevision)||MergedRevision!=Revision||
               !Document->TryGetStringField(TEXT("worldId"),MergedWorld)||MergedWorld!=World)
                Why=TEXT("Economy delta could not be applied. Requesting a fresh snapshot.");
            else if(!SSWEconomySnapshot::Decode(Document,Decoded,Trips,Ids,Why)&&Why.IsEmpty())
                Why=TEXT("Invalid NPC snapshot.");
            Index->Classify();
            auto Filtered=SSWEconomyOwnership::ExtractNpc(Decoded);
            const auto Signature=SSWEconomySnapshot::SitesSignature(Decoded);
            UE_LOG(LogTemp,Display,TEXT("[Economy] NPC preparation worker %.2f ms"),1000.*(FPlatformTime::Seconds()-Started));

            AsyncTask(ENamedThreads::GameThread,
                [Weak,Bound,World,LinkPath,ProcessId,BaseRevision,Revision,Signature,Why,Index,
                 Prior=MoveTemp(Base),Document=MoveTemp(Document),Npc=MoveTemp(Filtered),
                 Trips=MoveTemp(Trips),Ids=MoveTemp(Ids)]() mutable
            {
                const double Begin=FPlatformTime::Seconds();
                auto* Owner=Weak.Get();
                if(!Owner||Owner->bStopping)return;
                Owner->bSyncPending=false;
                const auto* ReceivingWorld=Owner->GetWorld();
                if(IsEngineExitRequested() || !ReceivingWorld || ReceivingWorld->bIsTearingDown) return;
                auto* Player=Owner->GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();
                auto* Traffic=Owner->GetGameInstance()->GetSubsystem<UGalaxyTrafficSubsystem>();
                if(!Player||!Player->HasLoaded()||!Traffic||SnapshotProfileKey(Player)!=Bound||
                   Owner->Cached.WorldId!=World||Owner->Cached.ProcessId!=ProcessId||
                   !Owner->Cached.bConnected||!Owner->Cached.bCheckpointReady||!Owner->Cached.bNpcAuthorityActive||
                   Owner->ProjectedRevision!=BaseRevision||Owner->ProjectionDocument!=Prior)
                {
                    UE_LOG(LogTemp,Display,TEXT("[Economy] Discarded superseded snapshot connected=%d ready=%d active=%d base=%lld current=%lld"),
                        Owner->Cached.bConnected,Owner->Cached.bCheckpointReady,Owner->Cached.bNpcAuthorityActive,BaseRevision,Owner->ProjectedRevision);
                    if(Traffic)Traffic->QueueNpcProjection([Stale=MoveTemp(Document),Unused=MoveTemp(Npc)]() mutable {Stale.Reset();Unused=FEconomyState{};});
                    return;
                }
                if(!Why.IsEmpty())
                {
                    Owner->ProjectionDocument.Reset();
                    Owner->bProjectionReady=false;
                    Owner->RetryProjection(Why);
                    return;
                }
                // A request started in the menu can finish after takeoff.
                if(DelayInitialNpcLink(Player->GetEconomy()))
                {
                    Traffic->QueueNpcProjection([Deferred=MoveTemp(Document),Unused=MoveTemp(Npc)]() mutable {Deferred.Reset();Unused=FEconomyState{};});
                    return;
                }
                if(!PinWorld(LinkPath,World)){Owner->RetryProjection(TEXT("Could not persist the economy world link."));return;}

                auto& Local=Player->GetEconomy();
                if(!Index->Matches(Local))
                {
                    Owner->RetryProjection(TEXT("Inventory ownership changed while receiving the NPC update."));
                    return;
                }
                // A full rollback copy is needed only on first binding.
                TUniquePtr<FEconomyState> Backup;
                if(Local.NpcAuthorityWorldId!=World)Backup=MakeUnique<FEconomyState>(Local);
                auto Sites=MoveTemp(Local.GroundFactories);
                auto Offline=MoveTemp(Local.OfflineFacilities);
                auto RemoteOffline=Npc.OfflineFacilities;
                const double BeforeSwap=FPlatformTime::Seconds();
                SSWEconomyOwnership::ApplyFilteredNpc(Local,MoveTemp(Npc),*Index);
                const double AfterSwap=FPlatformTime::Seconds();
                for(auto& Pair:Sites)if(!Local.GroundFactories.Contains(Pair.Key))Local.GroundFactories.Add(Pair.Key,MoveTemp(Pair.Value));
                if(!Local.NpcAuthorityWorldId.IsEmpty())for(FName Id:Offline)if(!Owner->ProjectedOffline.Contains(Id))Local.OfflineFacilities.Add(Id);
                Local.NpcAuthorityWorldId=World;
                Local.NpcAuthorityRevision=int64(Revision);
                if(Backup&&!Player->SaveActivePlayerProgress())
                {
                    Local=MoveTemp(*Backup);
                    Owner->Cached.Error=TEXT("Could not save the pilot economy link. No trades enabled.");
                    return;
                }
                Owner->ProjectedOffline=MoveTemp(RemoteOffline);
                Owner->SiteSignature=Signature;
                Owner->ProjectedRevision=int64(Revision);
                Owner->ProjectionProfile=Bound;
                Owner->JourneyIds=MoveTemp(Ids);
                Owner->bProjectionReady=true;
                Owner->Cached.Error.Reset();
                Owner->ProjectionDocument=MoveTemp(Document);
                // Releasing a superseded JSON tree can traverse millions of values.
                Traffic->QueueNpcProjection([Index,Old=MoveTemp(Prior),Retired=MoveTemp(Npc)]() mutable
                {
                    Index.Reset();
                    Old.Reset();
                    Retired=FEconomyState{};
                });
                Owner->ProjectionFailures=0;
                Owner->NextProjectionAt=FPlatformTime::Seconds()+60.0;
                Owner->LastProjectionUtc=FDateTime::UtcNow();
                const double Applied=FPlatformTime::Seconds();
                Traffic->ApplyExternalTraffic(MoveTemp(Trips));
                const double AfterTraffic=FPlatformTime::Seconds();
                FSimDataEvents::Publish(Local);
                Owner->OnStatusChanged.Broadcast();
                Owner->RecoverPendingTrades();
                Owner->ObserveTraffic();
                UE_LOG(LogTemp,Display,TEXT("[Economy] NPC pre=%.2f swap=%.2f post=%.2f traffic=%.2f inventories=%d jobs=%d"),
                    (BeforeSwap-Begin)*1000.,(AfterSwap-BeforeSwap)*1000.,(Applied-AfterSwap)*1000.,(AfterTraffic-Applied)*1000.,Local.Inventories.Num(),Local.Jobs.Num());
                UE_LOG(LogTemp,Display,TEXT("[Economy] NPC projection applied at revision %lld merge=%.2f ms notify=%.2f ms"),
                    Owner->ProjectedRevision,1000.*(Applied-Begin),1000.*(FPlatformTime::Seconds()-Applied));
            });
        });
    },Reason)){bSyncPending=false;RetryProjection(Reason);}
}
void UEconomyServiceSubsystem::ObserveTraffic()
{
    if(!IsReady())return;auto* T=GetGameInstance()->GetSubsystem<UGalaxyTrafficSubsystem>();if(!T)return;
    T->ReportExternalTraffic([this](FGuid Id,bool Lost,bool Arrived,EGalaxyTrafficPhase Phase){
        const auto* Native=JourneyIds.Find(Id);if(!Native)return;auto Body=MakeShared<FJsonObject>();Body->SetStringField(TEXT("action"),TEXT("observe_freight"));Body->SetStringField(TEXT("id"),FGuid::NewGuid().ToString(EGuidFormats::Digits));
        Body->SetStringField(TEXT("worldId"),Cached.WorldId);Body->SetStringField(TEXT("journey"),*Native);Body->SetBoolField(TEXT("lost"),Lost);Body->SetBoolField(TEXT("arrived"),Arrived);Body->SetStringField(TEXT("phase"),Phase==EGalaxyTrafficPhase::Loading||Phase==EGalaxyTrafficPhase::Waiting?TEXT("Pickup"):TEXT("Transit"));
        FString Why;Command(Body,{},Why);
    });
}

bool UEconomyServiceSubsystem::SupportsFreightLookup() const
{
    bool Enabled=false;
    return IsReady() && ProjectionDocument && ProjectionDocument->TryGetBoolField(TEXT("freightLookup"),Enabled) && Enabled;
}

bool UEconomyServiceSubsystem::ReadCrewDuty(const FString& Carrier, int32 Post, FString& Activity, float& Dwell) const
{
    const TSharedPtr<FJsonObject>* Ships = nullptr;
    const TArray<TSharedPtr<FJsonValue>>* Posts = nullptr;
    if (!IsReady() || !ProjectionDocument ||
        !ProjectionDocument->TryGetObjectField(TEXT("crewRoutines"), Ships) || !Ships || !Ships->IsValid() ||
        !(*Ships)->TryGetArrayField(Carrier, Posts) || !Posts || !Posts->IsValidIndex(Post)) return false;
    const auto Entry = (*Posts)[Post]->AsObject();
    int32 Active = -1;
    double Duration = 0.;
    const TArray<TSharedPtr<FJsonValue>>* Reliefs = nullptr;
    if (!Entry || !Entry->TryGetNumberField(TEXT("active"), Active) ||
        !Entry->TryGetNumberField(TEXT("dwell"), Duration) || !FMath::IsFinite(Duration) || Duration < 1. || Duration > 30. ||
        !Entry->TryGetArrayField(TEXT("reliefs"), Reliefs) || !Reliefs || !Reliefs->IsValidIndex(Active) ||
        !(*Reliefs)[Active]->TryGetString(Activity)) return false;
    Dwell = float(Duration);
    return true;
}
