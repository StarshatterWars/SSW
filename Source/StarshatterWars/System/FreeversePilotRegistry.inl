// A login remains pending until both the universe receipt and UE checkpoint exist.
// The supervisor holds the service secrets, never the connecting client.
void UFractalVerseSubsystem::RegisterVerifiedPilot(FName Principal,const FString& Slot,TFunction<void(bool)> Done)
{
    if (!FParse::Param(FCommandLine::Get(),TEXT("SSWUniversePilots"))) { Done(true); return; }
    if (Role!=EFractalVerseRole::Server || !bReady || !bPersistenceReady || Principal.IsNone()) { Done(false); return; }
    auto Request=MakeShared<FJsonObject>();
    Request->SetStringField(TEXT("principal"),TEXT("EOS:")+Principal.ToString().Mid(4).ToLower());
    if (!Principal.ToString().StartsWith(TEXT("EOS:"))) { Done(false); return; }
    Request->SetStringField(TEXT("authorityId"),Authority.Read().Universe.ToString(EGuidFormats::Digits).ToLower());
    Request->SetStringField(TEXT("instance"),InstanceId);
    TSharedPtr<FFractalVersePilotCandidate> Candidate;
    if (const auto* Existing=Authority.Read().Pilots.Find(Principal))
    {
        Request->SetStringField(TEXT("action"),TEXT("lookup"));
        Request->SetStringField(TEXT("expectedDigest"),Existing->LegacyDigest.ToLower());
    }
    else if (FParse::Param(FCommandLine::Get(),TEXT("FractalVerseImportLegacyPilots")))
    {
        FString Source=Directory/TEXT("LegacyImports"), Reason, Backup;
        FParse::Value(FCommandLine::Get(),TEXT("FractalVerseLegacySaveDir="),Source);
        Candidate=MakeShared<FFractalVersePilotCandidate>();
        FFractalVerseWorld Preview;
        if (Slot.IsEmpty() || !FFractalVersePilotMigration::ReadDirectory(Source,Slot,*Candidate,Reason) ||
            !FFractalVersePilotPromotion::Build(Authority.Read(),Principal,*Candidate,Preview,Reason) ||
            !FFractalVersePilotMigration::Stage(Directory/TEXT("PilotImports"),Principal,*Candidate,Backup,Reason))
        {
            UE_LOG(LogTemp,Warning,TEXT("[PilotRegistry] Migration blocked: %s"),*Reason);
            Done(false); return;
        }
        FString Manifest;
        TSharedPtr<FJsonObject> Bundle;
        if (!FFileHelper::LoadFileToString(Manifest,*(Backup/TEXT("prepared.json"))) ||
            !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Manifest),Bundle) || !Bundle.IsValid())
        { Done(false); return; }
        FJsonObjectConverter::CustomExportCallback Exact;
        Exact.BindLambda([](FProperty* Property,const void* Value)->TSharedPtr<FJsonValue>
        {
            if (const auto* Signed=CastField<FInt64Property>(Property)) return MakeShared<FJsonValueString>(LexToString(Signed->GetPropertyValue(Value)));
            if (const auto* Unsigned=CastField<FUInt64Property>(Property)) return MakeShared<FJsonValueString>(LexToString(Unsigned->GetPropertyValue(Value)));
            return nullptr;
        });
        // Project this pilot alone, never the region's other wallets or NPC stock.
        FFractalVerseWorld Empty, Single;
        Empty.Universe=Authority.Read().Universe;
        if (!FFractalVersePilotPromotion::Build(Empty,Principal,*Candidate,Single,Reason)) { Done(false); return; }
        auto Ledger=FJsonObjectConverter::UStructToJsonObject(Single.Economy,0,0,&Exact);
        if (!Ledger.IsValid()) { Done(false); return; }
        Bundle->SetObjectField(TEXT("ledger"),Ledger);
        Request->SetObjectField(TEXT("bundle"),Bundle);
        Request->SetStringField(TEXT("action"),TEXT("migrate"));
    }
    else if (FParse::Param(FCommandLine::Get(),TEXT("FractalVerseAllowNewPilot")))
        Request->SetStringField(TEXT("action"),TEXT("register"));
    else { Done(false); return; }

    const FString Id=FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower();
    const FString Base=Directory/(TEXT("pilot-")+Id);
    FString Body;
    if (!FJsonSerializer::Serialize(Request,TJsonWriterFactory<>::Create(&Body)) ||
        !FFileHelper::SaveStringToFile(Body,*(Base+TEXT(".tmp")),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) ||
        !IFileManager::Get().Move(*(Base+TEXT(".request")),*(Base+TEXT(".tmp")),false))
    { Done(false); return; }
    TWeakObjectPtr<UFractalVerseSubsystem> Weak(this);
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
        [Weak,Base,Id,Principal,Candidate,Done=MoveTemp(Done),Deadline=FPlatformTime::Seconds()+12](float)
        {
            FString Reply;
            if (!FFileHelper::LoadFileToString(Reply,*(Base+TEXT(".response"))) && Weak.IsValid() && FPlatformTime::Seconds()<Deadline) return true;
            IFileManager::Get().Delete(*(Base+TEXT(".response")));
            IFileManager::Get().Delete(*(Base+TEXT(".request")));
            auto* Self=Weak.Get();
            bool Ok=Self && Self->bPersistenceReady && Reply.TrimStartAndEnd()==Id;
            if (Ok && Candidate)
            {
                FString Reason;
                Ok=FFractalVersePilotCommit::Commit(Self->Authority,Principal,*Candidate,[Self](){return Self->Save();},Reason);
            }
            Done(Ok);
            return false;
        }),0.1f);
}
