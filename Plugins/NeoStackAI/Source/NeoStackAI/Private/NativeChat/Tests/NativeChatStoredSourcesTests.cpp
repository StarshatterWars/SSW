// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatStoredSources.h"
#include "NativeChat/NativeChatPreparation.h"
#include "Chat/ChatStore.h"
#include "SQLiteDatabase.h"
#include "Misc/AutomationTest.h"
#include "HAL/Event.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeExit.h"
#include <atomic>
namespace StoredSourcesTestsPrivate
{
bool SamePrepared(const NeoStackNativeChat::FPreparedTranscriptWindow& A, const NeoStackNativeChat::FPreparedTranscriptWindow& B)
{
 if (A.Messages.Num()!=B.Messages.Num() || A.BlockCount!=B.BlockCount || A.RowCapacity!=B.RowCapacity || A.bCancelled!=B.bCancelled) return false;
 for (int32 M=0; M<A.Messages.Num(); ++M)
 {
  const auto& X=A.Messages[M]; const auto& Y=B.Messages[M];
  if (X.Id!=Y.Id || X.Revision!=Y.Revision || X.Role!=Y.Role || X.Timestamp!=Y.Timestamp || X.bStreaming!=Y.bStreaming || X.BlockCount!=Y.BlockCount || X.RowCapacity!=Y.RowCapacity || X.Fold.AnswerText!=Y.Fold.AnswerText || X.Fold.Steps!=Y.Fold.Steps || X.Fold.StandingBodies!=Y.Fold.StandingBodies || X.Parts.Num()!=Y.Parts.Num()) return false;
  for (int32 P=0; P<X.Parts.Num(); ++P)
  {
   const auto& C=X.Parts[P]; const auto& D=Y.Parts[P];
   if (C.Type!=D.Type || C.Prefix!=D.Prefix || C.Source!=D.Source || C.Suffix!=D.Suffix || C.ToolId!=D.ToolId || C.ToolName!=D.ToolName || C.ToolKind!=D.ToolKind || C.ToolStatus!=D.ToolStatus || C.ParentToolId!=D.ParentToolId || !C.Label.EqualTo(D.Label) || C.FilePath!=D.FilePath || C.ImageCount!=D.ImageCount || C.ResultIndex!=D.ResultIndex || C.Timestamp!=D.Timestamp || C.bSuccess!=D.bSuccess || C.Segments.Num()!=D.Segments.Num()) return false;
   for (int32 S=0; S<C.Segments.Num(); ++S)
   {
    const auto& E=C.Segments[S]; const auto& F=D.Segments[S];
    if (E.Offset!=F.Offset || E.Text!=F.Text || E.Language!=F.Language || E.bGraphemeSplit!=F.bGraphemeSplit || E.bStartsInCode!=F.bStartsInCode || E.Markdown.Num()!=F.Markdown.Num()) return false;
    for (int32 R=0; R<E.Markdown.Num(); ++R)
    {
     const auto& G=E.Markdown[R]; const auto& H=F.Markdown[R];
     if (G.Offset!=H.Offset || G.Text!=H.Text || G.Language!=H.Language || G.bCode!=H.bCode || G.bCodeStart!=H.bCodeStart || G.bTable!=H.bTable || G.bMarkdown!=H.bMarkdown) return false;
    }
   }
  }
 }
 return true;
}
FACPChatMessage StoredMessage(int32 Index)
{
 FACPChatMessage M; M.Role=Index%2 ? EACPMessageRole::Assistant : EACPMessageRole::User;
 FACPContentBlock Text; Text.Text=FString::Printf(TEXT("Message %d\n**bold** and `inline`\n\n```cpp\nint answer=42;\n```\n| A | B |\n| --- | --- |\n| x | y |\n"),Index); M.ContentBlocks.Add(MoveTemp(Text));
 if (Index==4)
 {
  FACPContentBlock Thought; Thought.Type=EACPContentBlockType::Thought; Thought.Text=TEXT("Thinking through fixture"); M.ContentBlocks.Add(MoveTemp(Thought));
  FACPContentBlock Call; Call.Type=EACPContentBlockType::ToolCall; Call.ToolCallId=TEXT("owned-read"); Call.ToolCallKind=TEXT("read"); Call.ToolName=TEXT("Read"); Call.ToolCallStatus=TEXT("completed"); Call.ToolArguments=TEXT("{\"file_path\":\"C:/synthetic/read.cpp\"}"); M.ContentBlocks.Add(MoveTemp(Call));
  M.ContentBlocks.Last().ParentToolCallId=TEXT("recorded-parent-identity");
  FACPContentBlock Output; Output.Type=EACPContentBlockType::ToolResult; Output.ToolCallId=TEXT("owned-read"); Output.ToolResultContent=FString::ChrN(40*1024,TEXT('x'));
  FACPToolResultImage Image; Image.MimeType=TEXT("image/png"); Image.Width=320; Image.Height=180; Image.StoredFileName=TEXT("12345678901234567890123456789012.png"); Output.ToolResultImages.Add(MoveTemp(Image));
  M.ContentBlocks.Add(MoveTemp(Output));
 }
 return M;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatStoredSourceOracleTest, "NeoStack.NativeChat.StoredSources.SQLiteOracle", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatStoredSourceOracleTest::RunTest(const FString&)
{
 using namespace NeoStackNativeChat;
 using namespace StoredSourcesTestsPrivate;
 const TSharedPtr<FNeoStackChatStore, ESPMode::ThreadSafe> Store(new FNeoStackChatStore(), [](FNeoStackChatStore* Value) { Value->Shutdown(); delete Value; });
 Store->Database=MakeUnique<FSQLiteDatabase>();
 if (!TestTrue(TEXT("Open isolated real SQLite"),Store->Database->Open(TEXT(":memory:")))) return false;
 Store->bInitialized=true;
 if (!TestTrue(TEXT("Create production schema"),Store->CreateSchema())) return false;
 FACPSessionMetadata Metadata; Metadata.SessionId=TEXT("stored-source-oracle"); Metadata.AgentName=TEXT("fixture"); Metadata.Title=TEXT("Owned source oracle"); Metadata.CreatedAt=Metadata.LastModifiedAt=FDateTime::UtcNow();
 TestTrue(TEXT("Save fixture metadata"),Store->UpsertSession(Metadata));
 TArray<FACPChatMessage> Messages; for(int32 I=0;I<8;++I) Messages.Add(StoredMessage(I));
 if (!TestTrue(TEXT("Persist exact fixture source"),Store->SaveMessages(Metadata.SessionId,Messages))) return false;
 FACPSessionMetadata Extra=Metadata; Extra.SessionId=TEXT("stored-source-oversized");
 TestTrue(TEXT("Save oversized fixture metadata"),Store->UpsertSession(Extra));
 auto Huge=StoredMessage(0); Huge.ContentBlocks[0].Text=FString::ChrN(1100*1024,TEXT('x'));
 TestTrue(TEXT("Save oversized first row"),Store->SaveMessage(Extra.SessionId,0,Huge));
 Extra.SessionId=TEXT("stored-source-legacy"); TestTrue(TEXT("Save legacy fixture metadata"),Store->UpsertSession(Extra));
 TestTrue(TEXT("Seed actual legacy-only JSON"),Store->Database->Execute(TEXT("INSERT INTO chat_messages(session_id,messages_json,updated_at) VALUES('stored-source-legacy','[]','2026-01-01');")));
 FNativeChatBackgroundJobs Jobs; if (!TestTrue(TEXT("Start isolated owner workers"),Jobs.Start(1,4))) return false;
 FStoredSourceRetirement Retirement(Jobs);
 ON_SCOPE_EXIT { Jobs.Shutdown(); Retirement.Shutdown(); };
 struct FOracleResult { bool bRead=false,bEqual=false,bOlder=false,bForward=false,bGeneration=false,bImages=false,bOversized=false,bCorrupt=false,bLegacy=false,bRecallProvenance=false; FStoredTranscriptPage Page; };
 FBackgroundJobScope Scope;
 auto Future=Jobs.Submit<FOracleResult>(Scope,[Store,&Retirement,Id=Metadata.SessionId](const FBackgroundJobCancellation& Cancel)
 {
  FOracleResult Result; FNeoStackStoredMessagePage First, Second;
  Result.bRead=Store->LoadMessagesBefore(Id,INDEX_NONE,4,First) && Store->LoadMessagesBefore(Id,INDEX_NONE,4,Second);
  if(!Result.bRead) return Result;
  auto Compare=[&](FStoredTranscriptPage& Owned,FNeoStackStoredMessagePage&& CanonicalPage)
  {
   if(Owned.Entries.Num()!=CanonicalPage.Messages.Num()) return false;
   TArray<FTranscriptSourceMessage> Canonical;
   for(int32 I=0;I<CanonicalPage.Messages.Num();++I)
   {
    FTranscriptSourceMessage Item; Item.Message=MoveTemp(CanonicalPage.Messages[I].Message); Item.Revision=Owned.Entries[I].Revision; Canonical.Add(MoveTemp(Item));
   }
   auto Oracle=PrepareTranscriptWindow(MoveTemp(Canonical),Cancel);
   auto Handles=Owned.Entries; auto Prepared=Retirement.PrepareWindow(MoveTemp(Handles),Cancel);
   for(const auto& Message:Prepared.Messages) for(const auto& Part:Message.Parts) if(Part.ImageCount==1) Result.bImages=true;
   return SamePrepared(Oracle,Prepared);
  };
  Result.Page=Retirement.AdoptPage(MoveTemp(First),17);
  Result.bEqual=Compare(Result.Page,MoveTemp(Second));
  if(Store->LoadMessagesBefore(Id,4,4,First) && Store->LoadMessagesBefore(Id,4,4,Second))
  {
   auto Older=Retirement.AdoptPage(MoveTemp(First),18);
   Result.bOlder=Older.Entries.Num()==4 && Older.Entries[0].MessageIndex==0 && Older.NextBeforeIndex==0 && !Older.bHasOlder && Older.bHasNewer && Compare(Older,MoveTemp(Second));
  }
  if(Store->LoadMessagesAfter(Id,1,3,First) && Store->LoadMessagesAfter(Id,1,3,Second))
  {
   auto Forward=Retirement.AdoptPage(MoveTemp(First),19);
   Result.bForward=Forward.Entries.Num()==3 && Forward.Entries[0].MessageIndex==2 && Forward.NextAfterIndex==4 && Forward.bHasOlder && Forward.bHasNewer && Compare(Forward,MoveTemp(Second));
  }
  if(Store->LoadMessagesBefore(Id,INDEX_NONE,4,First))
  {
   auto ReRead=Retirement.AdoptPage(MoveTemp(First),20);
   Result.bGeneration=ReRead.Entries.Num()==Result.Page.Entries.Num() && ReRead.Entries[0].MessageId==Result.Page.Entries[0].MessageId && ReRead.Entries[0].Revision!=Result.Page.Entries[0].Revision;
   auto Bad=ReRead.Entries; Bad[0].Revision=Result.Page.Entries[0].Revision;
   Result.bGeneration &= Retirement.PrepareWindow(MoveTemp(Bad),Cancel).bCancelled;
  }
  if(Store->LoadMessagesBefore(TEXT("stored-source-oversized"),INDEX_NONE,100,First) && Store->LoadMessagesBefore(TEXT("stored-source-oversized"),INDEX_NONE,100,Second))
  {
   auto Large=Retirement.AdoptPage(MoveTemp(First),21);
   Result.bOversized=Large.Entries.Num()==1 && Large.NextBeforeIndex==0 && Large.NextAfterIndex==0 && Compare(Large,MoveTemp(Second));
  }
  // Only explicit standalone provenance seeds stored recall; a lone Text block
  // without attachment provenance does not.
  FACPSessionMetadata RecallMetadata;
  RecallMetadata.SessionId=TEXT("stored-source-recall-provenance"); RecallMetadata.AgentName=TEXT("fixture");
  TArray<FACPChatMessage> Prompts;
  for(int32 I=0;I<5;++I)
  {
   FACPChatMessage Prompt; Prompt.Role=EACPMessageRole::User;
   Prompt.bStandaloneTextPrompt=I!=1;
   FACPContentBlock Text; Text.Text=FString::Printf(TEXT("exact saved prompt %d"),I); Prompt.ContentBlocks.Add(MoveTemp(Text));
   if(I==2) Prompt.Contexts.AddDefaulted();
   if(I==3) Prompt.ProviderText=TEXT("extra hidden serialized attachment context");
   if(I==4) { FACPContentBlock Image; Image.Type=EACPContentBlockType::Image; Prompt.ContentBlocks.Add(MoveTemp(Image)); }
   Prompts.Add(MoveTemp(Prompt));
  }
  if(Store->UpsertSession(RecallMetadata) && Store->SaveMessages(RecallMetadata.SessionId,Prompts)
   && Store->LoadMessagesBefore(RecallMetadata.SessionId,INDEX_NONE,8,First)
   && Store->LoadMessagesBefore(RecallMetadata.SessionId,INDEX_NONE,8,Second))
  {
   const bool Flags=First.Messages.Num()==5 && First.Messages[0].Message.bStandaloneTextPrompt
    && !First.Messages[1].Message.bStandaloneTextPrompt;
   auto Owned=Retirement.AdoptPage(MoveTemp(First),24);
   auto Handles=Owned.Entries; auto Prepared=Retirement.PrepareWindow(MoveTemp(Handles),Cancel);
   TArray<FTranscriptSourceMessage> Canonical;
   for(auto& Stored:Second.Messages) { FTranscriptSourceMessage Item; Item.Message=MoveTemp(Stored.Message); Canonical.Add(MoveTemp(Item)); }
   const auto Direct=PrepareTranscriptWindow(MoveTemp(Canonical),Cancel);
   Result.bRecallProvenance=Flags && Prepared.PromptRecall.Entries.Num()==1 && Direct.PromptRecall.Entries.Num()==1
    && Prepared.PromptRecall.Entries[0].Text==TEXT("exact saved prompt 0")
    && Prepared.PromptRecall.Entries[0].MessageId==Direct.PromptRecall.Entries[0].MessageId
    && Prepared.PromptRecall.SkippedUnsupported==4 && Direct.PromptRecall.SkippedUnsupported==4;
  }
  const bool CorruptSeeded=Store->Database->Execute(TEXT("UPDATE chat_messages_v2 SET message_json='{' WHERE session_id='stored-source-oracle' AND message_index=7;"));
  const bool CorruptRead=Store->LoadMessagesBefore(Id,INDEX_NONE,4,First);
  auto Corrupt=Retirement.AdoptPage(MoveTemp(First),22);
  Result.bCorrupt=CorruptSeeded && !CorruptRead && Corrupt.Entries.IsEmpty() && Corrupt.NextBeforeIndex==INDEX_NONE && Corrupt.NextAfterIndex==INDEX_NONE && !Corrupt.bHasOlder && !Corrupt.bHasNewer;
  if(Store->LoadMessagesBefore(TEXT("stored-source-legacy"),INDEX_NONE,50,First))
  {
   auto Legacy=Retirement.AdoptPage(MoveTemp(First),23);
   Result.bLegacy=Legacy.Entries.IsEmpty() && Legacy.bRequiresLegacyMigration && Legacy.NextBeforeIndex==INDEX_NONE && Legacy.NextAfterIndex==INDEX_NONE;
  }
  return Result;
 });
 if(!TestTrue(TEXT("SQLite and both real worker preparation paths complete"),Future.WaitFor(FTimespan::FromSeconds(5)))) return false;
 auto Result=Future.Consume(); if(!TestTrue(TEXT("Owned page delivered"),Result.IsSet())) return false;
 TestTrue(TEXT("Both SQLite bounded reads succeed"),Result->bRead);
 TestTrue(TEXT("Immutable source preparation matches canonical display oracle"),Result->bEqual);
 TestTrue(TEXT("Older page oracle and original cursors"),Result->bOlder);
 TestTrue(TEXT("Forward page oracle and original cursors"),Result->bForward);
 TestTrue(TEXT("Repeated IDs get distinct generation revisions; stale descriptors reject"),Result->bGeneration);
 TestTrue(TEXT("Lazy stored image count reaches prepared metadata"),Result->bImages);
 TestTrue(TEXT("Oversized first row preserves progress and display equivalence"),Result->bOversized);
 TestTrue(TEXT("Corrupt actual JSON clears owners and cursors"),Result->bCorrupt);
 TestTrue(TEXT("Legacy actual JSON retains explicit migration outcome"),Result->bLegacy);
 TestTrue(TEXT("SQLite canonical and owned DTO recall exclude unknown, context and attachment prompts"),Result->bRecallProvenance);
 TestEqual(TEXT("Page keeps bounded entry count"),Result->Page.Entries.Num(),4);
 if(Result->Page.Entries.Num()==4)
 {
  TestEqual(TEXT("Original indices survive ownership transfer"),Result->Page.Entries[0].MessageIndex,4);
  TestTrue(TEXT("Message identity survives SQLite and adoption"),Result->Page.Entries[0].MessageId==Messages[4].MessageId);
 }
 TestEqual(TEXT("Original before cursor preserved"),Result->Page.NextBeforeIndex,4);
 TestTrue(TEXT("Older-page flag preserved"),Result->Page.bHasOlder);
 TestFalse(TEXT("Newest page does not invent newer records"),Result->Page.bHasNewer);
 auto Handles=Result->Page.Entries; Result.Reset(); Handles.Reset();
 const double Deadline=FPlatformTime::Seconds()+5;
 while((Retirement.GetStats().LiveSources || Retirement.GetStats().ActiveBatches) && FPlatformTime::Seconds()<Deadline) { Retirement.Tick(); FPlatformProcess::Sleep(0.001f); }
 const auto Stats=Retirement.GetStats();
 TestEqual(TEXT("Last UI handles retire payload on workers"),Stats.LiveSources,uint64(0));
 TestEqual(TEXT("No source payload cloning on GT"),Stats.GameThreadClonedCharacters,uint64(0));
 TestEqual(TEXT("No source payload destruction on GT"),Stats.GameThreadDestroyed,uint64(0));
 TestTrue(TEXT("Actual worker clones were exercised"),Stats.WorkerClonedCharacters>0);
 return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatStoredSourceDisposalTest, "NeoStack.NativeChat.StoredSources.Disposal", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatStoredSourceDisposalTest::RunTest(const FString&)
{
 using namespace NeoStackNativeChat;
 using namespace StoredSourcesTestsPrivate;
 FNativeChatBackgroundJobs Jobs; if(!TestTrue(TEXT("Start one-slot isolated pool"),Jobs.Start(1,1))) return false;
 FStoredSourceRetirement Retirement(Jobs); FBackgroundJobScope Scope;
 ON_SCOPE_EXIT { Jobs.Shutdown(); Retirement.Shutdown(); };
 auto MakePage=[&]()
 {
  return Jobs.Submit<FStoredTranscriptPage>(Scope,[&Retirement](const FBackgroundJobCancellation&)
  {
   FNeoStackStoredMessagePage Page;
   for(int32 I=0;I<24;++I) { FNeoStackStoredMessage Item; Item.MessageIndex=I; Item.Message=StoredMessage(4); Page.Messages.Add(MoveTemp(Item)); }
   return Retirement.AdoptPage(MoveTemp(Page),2);
  });
 };
 auto Read=MakePage(); if(!TestTrue(TEXT("Owner construction completes"),Read.WaitFor(FTimespan::FromSeconds(5)))) return false;
 auto Page=Read.Consume(); if(!TestTrue(TEXT("Owner construction delivered"),Page.IsSet())) return false;
 const double IdleDeadline=FPlatformTime::Seconds()+5;
 while(Jobs.GetOutstandingJobs() && FPlatformTime::Seconds()<IdleDeadline) FPlatformProcess::Sleep(0.001f);
 struct FGate { FEventRef Started{EEventMode::ManualReset}, Release{EEventMode::ManualReset}; };
 const auto Gate=MakeShared<FGate,ESPMode::ThreadSafe>();
 auto Busy=Jobs.Submit<bool>(Scope,[Gate](const FBackgroundJobCancellation&) { Gate->Started->Trigger(); return Gate->Release->Wait(5000); });
 if(!TestTrue(TEXT("Pool held at capacity"),Gate->Started->Wait(5000))) { Gate->Release->Trigger(); return false; }
 Page.Reset(); Retirement.Tick(); Retirement.Tick();
 auto Stats=Retirement.GetStats();
 TestTrue(TEXT("Pool rejection actually exercised"),Stats.RejectedBatches>0);
 TestEqual(TEXT("Rejected last references remain alive"),Stats.LiveSources,uint64(24));
 TestEqual(TEXT("Rejected payload is not destroyed on GT"),Stats.GameThreadDestroyed,uint64(0));
 Gate->Release->Trigger(); TestTrue(TEXT("Gate completes"),Busy.WaitFor(FTimespan::FromSeconds(5)));
 const double Deadline=FPlatformTime::Seconds()+5;
 while((Retirement.GetStats().LiveSources || Retirement.GetStats().ActiveBatches) && FPlatformTime::Seconds()<Deadline) { Retirement.Tick(); FPlatformProcess::Sleep(0.001f); }
 Stats=Retirement.GetStats();
 TestEqual(TEXT("Retained rejected payload eventually retires"),Stats.LiveSources,uint64(0));
 TestEqual(TEXT("Every payload was destroyed by a worker"),Stats.WorkerDestroyed,uint64(24));
 TestEqual(TEXT("No active disposal leaked"),Stats.GameThreadDestroyed,uint64(0));
 TestTrue(TEXT("Retirement respects concurrent batch bound"),Stats.MaxActiveBatches<=FStoredSourceRetirement::MaxConcurrentBatches);
 const double NextIdle=FPlatformTime::Seconds()+5;
 while(Jobs.GetOutstandingJobs() && FPlatformTime::Seconds()<NextIdle) FPlatformProcess::Sleep(0.001f);
 auto More=MakePage(); if(!TestTrue(TEXT("Second page completes"),More.WaitFor(FTimespan::FromSeconds(5)))) return false;
 auto MorePage=More.Consume(); if(!TestTrue(TEXT("Second page delivered"),MorePage.IsSet())) return false;
 FBackgroundJobScope Closed; Closed.Cancel();
 auto Rejected=Jobs.Submit<bool>(Closed,[Owners=MoveTemp(MorePage->Entries)](const FBackgroundJobCancellation&) { return false; });
 MorePage.Reset();
 TestTrue(TEXT("Cancelled queue resolves immediately"),Rejected.IsReady());
 TestFalse(TEXT("Cancelled preparation is not delivered"),Rejected.Consume().IsSet());
 TestEqual(TEXT("Cancelled callable release still defers source destruction"),Retirement.GetStats().GameThreadDestroyed,uint64(0));
 Jobs.Shutdown(); Retirement.Shutdown();
 Stats=Retirement.GetStats();
 TestEqual(TEXT("Final teardown leaves no live source"),Stats.LiveSources,uint64(0));
 TestEqual(TEXT("Final teardown leaves no pending source"),Stats.PendingSources,uint64(0));
 TestEqual(TEXT("Only explicit teardown may dispose synchronously"),Stats.GameThreadDestroyed,uint64(0));
 TestTrue(TEXT("Teardown path exercised"),Stats.TeardownDestroyed>0);
 return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatStoredSourcePressureTest, "NeoStack.NativeChat.StoredSources.AdmissionPressure", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatStoredSourcePressureTest::RunTest(const FString&)
{
 using namespace NeoStackNativeChat;
 FNativeChatBackgroundJobs Jobs; if(!TestTrue(TEXT("Start pressure fixture pool"),Jobs.Start(1,4))) return false;
 FStoredSourceRetirement Retirement(Jobs); FBackgroundJobScope Scope;
 ON_SCOPE_EXIT { Jobs.Shutdown(); Retirement.Shutdown(); };
 auto Read=Jobs.Submit<FStoredTranscriptPage>(Scope,[&Retirement](const FBackgroundJobCancellation&)
 {
  FNeoStackStoredMessagePage Page;
  for(uint64 I=0;I<=FStoredSourceRetirement::PendingSourceThreshold;++I)
  {
   FNeoStackStoredMessage Item; Item.MessageIndex=static_cast<int32>(I); FACPContentBlock Text; Text.Text=TEXT("x"); Item.Message.ContentBlocks.Add(MoveTemp(Text)); Page.Messages.Add(MoveTemp(Item));
  }
  return Retirement.AdoptPage(MoveTemp(Page),1);
 });
 if(!TestTrue(TEXT("Pressure owner fixture prepared"),Read.WaitFor(FTimespan::FromSeconds(5)))) return false;
 auto Page=Read.Consume(); if(!TestTrue(TEXT("Pressure fixture returned"),Page.IsSet())) return false;
 Page.Reset();
 TestFalse(TEXT("Pending disposal pressure stops new acquisition"),Retirement.CanAcquire());
 TestEqual(TEXT("Pressure never releases payload synchronously"),Retirement.GetStats().GameThreadDestroyed,uint64(0));
 const double Deadline=FPlatformTime::Seconds()+5;
 while((Retirement.GetStats().LiveSources || Retirement.GetStats().ActiveBatches) && FPlatformTime::Seconds()<Deadline) { Retirement.Tick(); FPlatformProcess::Sleep(0.001f); }
 TestTrue(TEXT("Acquisition recovers after bounded retirement"),Retirement.CanAcquire());
 TestEqual(TEXT("All pressure sources retired"),Retirement.GetStats().LiveSources,uint64(0));
 TestTrue(TEXT("Work remains batch bounded"),Retirement.GetStats().MaxActiveBatches<=FStoredSourceRetirement::MaxConcurrentBatches);
 return true;
}
#endif
