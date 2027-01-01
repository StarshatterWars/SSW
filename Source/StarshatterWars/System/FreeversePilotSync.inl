// The private transfer envelope uses UE's tagged save format. It never contains
// the regional clock, NPCs, traffic, unrelated pilots or their wallets.
namespace PilotSync
{
static void Split(FFractalVerseWorld& Source,FName Key,FFractalVerseWorld& Out,bool Remove)
{
    Out.Universe=Source.Universe;
    if(!Source.Pilots.Contains(Key)) return;
    auto Move=[Remove](auto& From,auto& To,const auto& Id)
    {
        if(const auto* Value=From.Find(Id)) { To.Add(Id,*Value); if(Remove) From.Remove(Id); }
    };
    Move(Source.Pilots,Out.Pilots,Key);
    Move(Source.PlayerShips,Out.PlayerShips,Key);
    const auto& Pilot=Out.Pilots.FindChecked(Key);
    if(!Pilot.LegacyDigest.IsEmpty()) Move(Source.MigrationSources,Out.MigrationSources,Pilot.LegacyDigest);
    auto& L=Source.Economy;
    auto& D=Out.Economy;
    Move(L.Wallets,D.Wallets,Key);
    D.PlayerAccounts.Add(Key);
    if(Remove) L.PlayerAccounts.Remove(Key);
    auto Maps=[Remove](auto& From,auto& To,auto Match)
    {
        for(auto It=From.CreateIterator();It;++It)
            if(Match(It.Value())) { To.Add(It.Key(),It.Value()); if(Remove) It.RemoveCurrent(); }
    };
    auto Owned=[Key](const auto& Row){return Row.Owner==Key;};
    Maps(Source.Receipts,Out.Receipts,[Key](const auto& Row){return Row.Principal==Key;});
    Maps(L.Inventories,D.Inventories,Owned);
    Maps(L.Reservations,D.Reservations,Owned);
    Maps(L.Blueprints,D.Blueprints,Owned);
    Maps(L.MarketOrders,D.MarketOrders,Owned);
    Maps(L.NpcTradeOutbox,D.NpcTradeOutbox,Owned);
    for(const auto& Order:D.MarketOrders) D.NextMarketSequence=FMath::Max(D.NextMarketSequence,Order.Value.Sequence);
    for(const auto& Alias:Pilot.ContractAliases) Move(L.Contracts,D.Contracts,Alias.Value);
    for(const auto& Hold:D.Inventories)
    {
        Move(L.MiningDrones,D.MiningDrones,Hold.Key);
        const FString Prefix=Hold.Key.ToString()+TEXT("/Optics/");
        for(auto It=L.MiningOptics.CreateIterator();It;++It)
            if(It.Key()==Hold.Key || It.Key().ToString().StartsWith(Prefix))
            { D.MiningOptics.Add(It.Key(),It.Value()); if(Remove) It.RemoveCurrent(); }
    }
    for(const auto& BP:D.Blueprints)
    {
        Move(L.BlueprintReceipts,D.BlueprintReceipts,BP.Key);
        if(auto* Id=D.BlueprintReceipts.Find(BP.Key)) D.CommittedTransactions.Add(*Id);
    }
    for(const auto& Job:L.Jobs) if(Owned(Job)) D.Jobs.Add(Job);
    if(Remove) L.Jobs.RemoveAll(Owned);
    for(const auto& Entry:L.Journal)
    {
        if(Entry.From!=Key && Entry.To!=Key && !Entry.WalletDeltas.Contains(Key)) continue;
        auto Copy=Entry;
        Copy.WalletBalancesAfter.Reset(); Copy.WalletDeltas.Reset();
        if(auto* V=Entry.WalletBalancesAfter.Find(Key)) Copy.WalletBalancesAfter.Add(Key,*V);
        if(auto* V=Entry.WalletDeltas.Find(Key)) Copy.WalletDeltas.Add(Key,*V);
        D.Journal.Add(MoveTemp(Copy));
        if(L.CommittedTransactions.Contains(Entry.Id)) D.CommittedTransactions.Add(Entry.Id);
    }
}
static bool Encode(FFractalVerseWorld& State,FName Key,FString& Data)
{
    TStrongObjectPtr<UFractalVerseCheckpoint> Save(NewObject<UFractalVerseCheckpoint>());
    Split(State,Key,Save->State,false);
    if(!Save->State.Economy.Wallets.Contains(Key)) return false;
    TArray<uint8> Bytes;
    if(!UGameplayStatics::SaveGameToMemory(Save.Get(),Bytes) || Bytes.Num()>11*1024*1024) return false;
    Data=FBase64::Encode(Bytes);
    return true;
}
static bool Install(FFractalVerseAuthority& Target,FName Key,const FString& Data)
{
    TArray<uint8> Bytes;
    if(!FBase64::Decode(Data,Bytes) || Bytes.Num()<16 || Bytes.Num()>11*1024*1024) return false;
    TStrongObjectPtr<UFractalVerseCheckpoint> Load(Cast<UFractalVerseCheckpoint>(UGameplayStatics::LoadGameFromMemory(Bytes)));
    if(!Load || Load->State.Schema!=1 || Load->State.Pilots.Num()!=1 || !Load->State.Pilots.Contains(Key) ||
        !Load->State.Economy.Wallets.Contains(Key) || Load->State.Economy.Wallets.FindRef(Key)<0) return false;
    FFractalVerseWorld Next=Target.Read(),Old,One;
    Split(Next,Key,Old,true);
    Split(Load->State,Key,One,false);
    auto& L=Next.Economy;
    const auto& D=One.Economy;
    auto Merge=[](auto& To,const auto& From)
    {
        for(const auto& Item:From) if(To.Contains(Item.Key)) return false;
        To.Append(From); return true;
    };
    if(!Merge(Next.Pilots,One.Pilots) || !Merge(Next.PlayerShips,One.PlayerShips) ||
       !Merge(Next.Receipts,One.Receipts) || !Merge(Next.MigrationSources,One.MigrationSources) ||
       !Merge(L.Wallets,D.Wallets) || !Merge(L.Inventories,D.Inventories) || !Merge(L.Contracts,D.Contracts) ||
       !Merge(L.Reservations,D.Reservations) || !Merge(L.Blueprints,D.Blueprints) ||
       !Merge(L.BlueprintReceipts,D.BlueprintReceipts) || !Merge(L.NpcTradeOutbox,D.NpcTradeOutbox) ||
       !Merge(L.MarketOrders,D.MarketOrders) || !Merge(L.MiningDrones,D.MiningDrones) ||
       !Merge(L.MiningOptics,D.MiningOptics) || Next.Revision==MAX_int64) return false;
    L.NextMarketSequence=FMath::Max(L.NextMarketSequence,D.NextMarketSequence);
    L.Jobs.Append(D.Jobs);
    for(const auto& Row:D.Journal)
        if(!L.Journal.ContainsByPredicate([&](const auto& V){return V.Id==Row.Id;})) L.Journal.Add(Row);
    L.CommittedTransactions.Append(D.CommittedTransactions);
    ++Next.Revision;
    FString Reason;
    return Target.Restore(Next,Reason);
}
}

bool UFractalVerseSubsystem::OwnsPilot(FName Key) const
{
    if(!FParse::Param(FCommandLine::Get(),TEXT("SSWUniversePilots"))) return true;
    auto* Lease=PilotLeases.Find(Key);
    return Lease && Lease->Active && !Lease->Closing && FPlatformTime::Seconds()<Lease->Until;
}

void UFractalVerseSubsystem::PilotMail(FName Key,const FString& Action,const FString& Payload)
{
    auto& Lease=PilotLeases.FindChecked(Key);
    auto Body=MakeShared<FJsonObject>();
    Body->SetStringField(TEXT("action"),Action);
    Body->SetStringField(TEXT("principal"),TEXT("EOS:")+Key.ToString().Mid(4).ToLower());
    Body->SetStringField(TEXT("authorityId"),Authority.Read().Universe.ToString(EGuidFormats::Digits).ToLower());
    Body->SetStringField(TEXT("instance"),InstanceId);
    Body->SetStringField(TEXT("sessionId"),Lease.Session);
    Body->SetStringField(TEXT("version"),Lease.Version);
    if(!Payload.IsEmpty()) Body->SetStringField(TEXT("payload"),Payload);
    Lease.Path=Directory/(TEXT("pilot-")+FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower());
    Lease.Sent=FPlatformTime::Seconds();
    Lease.Action=Action;
    FString Json;
    if(!FJsonSerializer::Serialize(Body,TJsonWriterFactory<>::Create(&Json)) ||
       !FFileHelper::SaveStringToFile(Json,*(Lease.Path+TEXT(".tmp")),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) ||
       !IFileManager::Get().Move(*(Lease.Path+TEXT(".request")),*(Lease.Path+TEXT(".tmp")),false))
        Lease.Sent-=15;
}

void UFractalVerseSubsystem::RegisterVerifiedPilot(FName Key,const FString& Slot,TFunction<void(bool)> Done)
{
    if(!FParse::Param(FCommandLine::Get(),TEXT("SSWUniversePilots"))) { Done(true); return; }
    if(!bReady || !bPersistenceReady || Role!=EFractalVerseRole::Server ||
       !Key.ToString().StartsWith(TEXT("EOS:")) || PilotLeases.Contains(Key)) { Done(false); return; }
    auto& Lease=PilotLeases.Add(Key);
    Lease.Session=FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower();
    Lease.Slot=Slot;
    Lease.Done=MoveTemp(Done);
    PilotMail(Key,TEXT("acquire"),{});
}

void UFractalVerseSubsystem::EndPilot(FName Key)
{
    if(Key.IsNone()) return;
    ReleaseShip(Key);
    if(auto* Lease=PilotLeases.Find(Key))
    {
        Lease->Closing=true;
        Lease->Next=0;
        uint32 Object=0;
        if(ResidentShips.RemoveAndCopyValue(Key,Object))
            if(auto* Simulation=Sim::GetSim())
                if(auto* Vessel=Simulation->FindShipByObjID(Object)) Simulation->DestroyShip(Vessel);
    }
}

void UFractalVerseSubsystem::TickPilotMail()
{
    const double Now=FPlatformTime::Seconds();
    TArray<FName> Keys;
    PilotLeases.GetKeys(Keys);
    for(FName Key:Keys)
    {
        auto& Lease=PilotLeases.FindChecked(Key);
        bool Failed=false,Finished=false;
        if(!Lease.Path.IsEmpty())
        {
            FString Text;
            if(!FFileHelper::LoadFileToString(Text,*(Lease.Path+TEXT(".response"))) && Now-Lease.Sent<10) continue;
            IFileManager::Get().Delete(*(Lease.Path+TEXT(".response")));
            IFileManager::Get().Delete(*(Lease.Path+TEXT(".request")));
            Lease.Path.Empty();
            TSharedPtr<FJsonObject> Response;
            bool Ok=false,Missing=false;
            Failed=Now-Lease.Sent>=10 || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Response) || !Response.IsValid() ||
                !Response->TryGetBoolField(TEXT("ok"),Ok) || !Ok;
            if(!Failed && Response->TryGetBoolField(TEXT("missing"),Missing) && Missing && !Lease.Seeding)
            {
                Lease.Seeding=true;
                Lease.Action=TEXT("prepare");
                const FString Slot=Lease.Slot;
                PreparePilot(Key,Slot,[Weak=TWeakObjectPtr<UFractalVerseSubsystem>(this),Key,Slot](bool Ready)
                {
                    auto* Self=Weak.Get();
                    if(!Self || !Self->PilotLeases.Contains(Key)) return;
                    FFractalVersePilotView View;
                    if(Ready && Self->BindVerifiedPilot(Key,Slot,View))
                        Self->PilotMail(Key,TEXT("acquire"),{});
                    else Self->PilotLeases.FindChecked(Key).Action=TEXT("failed");
                });
                continue;
            }
            if(!Failed && !Response->TryGetStringField(TEXT("version"),Lease.Version)) Failed=true;
            if(!Failed && Lease.Action==TEXT("acquire"))
            {
                FString Data;
                if(Response->TryGetStringField(TEXT("payload"),Data) && !Data.IsEmpty())
                {
                    Failed=!PilotSync::Install(Authority,Key,Data) || !Save();
                }
                else
                {
                    if(PilotSync::Encode(Authority.World,Key,Data))
                    {
                        PilotMail(Key,TEXT("sync"),Data);
                        continue;
                    }
                    Failed=true;
                }
            }
            if(!Failed)
            {
                Lease.Until=Lease.Sent+18;
                Lease.Next=Lease.Closing?0:Lease.Sent+5;
                Finished=Lease.Action==TEXT("release");
                if(!Lease.Active && !Finished)
                {
                    Lease.Active=true;
                    auto Callback=MoveTemp(Lease.Done);
                    Callback(true);
                    continue;
                }
            }
        }
        if(Lease.Action==TEXT("prepare")) continue;
        if(Failed || Finished || Lease.Action==TEXT("failed") || Now>=Lease.Until)
        {
            if(!Finished) EndPilot(Key);
            auto Callback=MoveTemp(Lease.Done);
            PilotLeases.Remove(Key);
            if(Callback) Callback(false);
            continue;
        }
        if(Now>=Lease.Next)
        {
            CapturePlayerShips();
            FString Data;
            if(!PilotSync::Encode(Authority.World,Key,Data)) { Lease.Action=TEXT("failed"); continue; }
            PilotMail(Key,Lease.Closing?TEXT("release"):TEXT("sync"),Data);
        }
    }
}
