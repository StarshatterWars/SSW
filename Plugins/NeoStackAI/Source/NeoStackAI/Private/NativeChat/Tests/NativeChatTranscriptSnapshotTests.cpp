// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "ACPSessionManager.h"
#include "Async/Async.h"
#include "HAL/PlatformProcess.h"
#include "NativeChat/NativeChatSnapshot.h"

namespace
{
struct FSnapshotRead
{
 EACPTranscriptSnapshotResult Result = EACPTranscriptSnapshotResult::Pending;
 TArray<FACPTranscriptDisplayMessage> Messages;
 int32 Calls = 0, MaxCharacters = 0, MaxRecords = 0;
 uint64 Characters = 0;
 FACPTranscriptSnapshotStats TimingStats;
 bool bValidRecords = true;
};
FSnapshotRead ReadSnapshot(FACPSessionManager& Manager, const FACPTranscriptSnapshotPlan& Plan,
 TFunction<void()> AfterFirstSlice = {})
{
 FSnapshotRead Read; Read.Messages.SetNum(Plan.Messages.Num());
 FACPTranscriptSnapshotCursor Cursor; FACPTranscriptSnapshotSlice Slice;
 while (Read.Result == EACPTranscriptSnapshotResult::Pending && Read.Calls < 8192)
 {
  FACPTranscriptSnapshotLockTiming Timing;
  Read.Result = Manager.ReadTranscriptSnapshotSlice(Plan, Cursor, Slice, &Timing);
  Read.TimingStats.AccumulateTiming(Timing);
  ++Read.Calls; Read.Characters += Slice.CharacterCount;
  Read.MaxCharacters = FMath::Max(Read.MaxCharacters, Slice.CharacterCount);
  Read.MaxRecords = FMath::Max(Read.MaxRecords, Slice.RecordCount);
  if (Slice.CharacterCount < 0 || Slice.CharacterCount > FACPTranscriptSnapshotSlice::MaxCharacters
   || Slice.RecordCount < 0 || Slice.RecordCount > FACPTranscriptSnapshotSlice::MaxRecords)
  { Read.bValidRecords = false; break; }
  for (int32 I = 0; I < Slice.RecordCount; ++I)
  {
   const auto& Record = Slice.Records[I];
   if (!Read.Messages.IsValidIndex(Record.Message) || Record.Part < 0
    || Record.Offset < 0 || Record.Characters < 0 || Record.Offset + Record.Characters > Slice.CharacterCount)
   { Read.bValidRecords = false; break; }
   auto& Parts = Read.Messages[Record.Message].ContentBlocks;
   if (Record.Field == -1)
   {
    if (Record.Part != Parts.Num()) { Read.bValidRecords = false; break; }
    FACPTranscriptDisplayPart Part; Part.Type = Record.Type; Part.Timestamp = Record.Timestamp;
    Part.ImageCount = Record.ImageCount; Part.bSuccess = Record.bSuccess; Parts.Add(MoveTemp(Part));
   }
   else
   {
    if (!Parts.IsValidIndex(Record.Part)) { Read.bValidRecords = false; break; }
    auto& Part = Parts[Record.Part]; FString* Destination = nullptr;
    switch (Record.Field)
    {
     case 0: Destination = &Part.Source; break; case 1: Destination = &Part.ToolId; break;
     case 2: Destination = &Part.ToolName; break; case 3: Destination = &Part.ToolKind; break;
     case 4: Destination = &Part.ToolStatus; break;
     case 5: Destination = &Part.ParentToolId; break;
    }
    if (!Destination) { Read.bValidRecords = false; break; }
    Destination->AppendChars(Slice.Characters + Record.Offset, Record.Characters);
   }
  }
  if (Read.Calls == 1 && AfterFirstSlice) AfterFirstSlice();
  if (!Read.bValidRecords) break;
 }
 return Read;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatTranscriptSnapshotTest,
 "NeoStack.NativeChat.Snapshot.BoundedAcquisition",
 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatTranscriptSnapshotTest::RunTest(const FString&)
{
 FACPSessionManager Manager; const FString Id = TEXT("native-snapshot-owned-fixture");
 FACPActiveSession Session; Session.Metadata.SessionId = Id; Session.bIsLoadingHistory = true;
 for (int32 I = 0; I < 205; ++I)
 {
  FACPChatMessage Message; Message.Role = EACPMessageRole::Assistant;
  FACPContentBlock Part; Part.Text = FString::Printf(TEXT("History %d"), I);
  Message.ContentBlocks.Add(MoveTemp(Part)); Session.Messages.Add(MoveTemp(Message));
 }
 auto& Last = Session.Messages.Last(); Last.bIsStreaming = true;
 Last.ContentBlocks[0].bIsStreaming = true;
 const FString Source = FString::ChrN(16383, TEXT('a')) + TEXT("\U0001F600e\u0301")
  + FString::ChrN(4 * 1024 * 1024, TEXT('x'));
 Last.ContentBlocks[0].Text = Source;
 // An unrelated metadata-heavy message exercises record limits without bytes.
 auto& Many = Session.Messages[100]; Many.ContentBlocks.Reset();
 for (int32 I = 0; I < 2000; ++I) { FACPContentBlock Part; Part.Type = EACPContentBlockType::Thought; Many.ContentBlocks.Add(MoveTemp(Part)); }
 auto& Tool = Session.Messages[101].ContentBlocks[0]; Tool.Type = EACPContentBlockType::ToolCall;
 Tool.ToolCallId = TEXT("read-id"); Tool.ToolName = TEXT("Read"); Tool.ToolCallKind = TEXT("read");
 Tool.ToolCallStatus = TEXT("completed"); Tool.ToolArguments = TEXT("{\"file_path\":\"C:/owned.txt\"}");
 Tool.ParentToolCallId = FString::ChrN(18000, TEXT('p')) + TEXT("-parent-id");
 Manager.ActiveSessions.Add(Id, MoveTemp(Session)); Manager.InitializeSnapshotSession(Id);
 for (int32 I = 0; I < 205; ++I) Manager.QueueMessageChange(Id, I);
 FACPTranscriptSnapshotPlan Plan;
 if (!TestTrue(TEXT("A coherent newest-window plan is acquired"), Manager.BeginTranscriptSnapshot(Id, INDEX_NONE, 9999, Plan))) return false;
 TestEqual(TEXT("The count cap applies before source work"), Plan.Messages.Num(), 200);
 TestEqual(TEXT("The newest first index and total share the same read"), Plan.First, 5);
 TestEqual(TEXT("Total message count is exact"), Plan.Total, 205);
 const uint64 CapturedRevision = Plan.Messages.Last().Revision;
 FEvent* FirstSlice = FPlatformProcess::GetSynchEventFromPool(true);
 FEvent* Continue = FPlatformProcess::GetSynchEventFromPool(true);
 auto Future = Async(EAsyncExecution::Thread, [&Manager, &Plan, FirstSlice, Continue]
 { return ReadSnapshot(Manager, Plan, [FirstSlice, Continue] { FirstSlice->Trigger(); Continue->Wait(5000); }); });
 const bool ReachedGate = FirstSlice->Wait(5000);
 TestTrue(TEXT("Worker yields after its first bounded slice"), ReachedGate);
 // The public producer takes SessionLock. This must run while acquisition is
 // gated between slices, and more than128 appends must not invalidate a prefix.
 if (ReachedGate) for (int32 I = 0; I < 192; ++I) Manager.AppendStreamingText(Id, 204, EACPContentBlockType::Text, TEXT(" delta"));
 Continue->Trigger(); auto Read = Future.Get();
 FPlatformProcess::ReturnSynchEventToPool(FirstSlice); FPlatformProcess::ReturnSynchEventToPool(Continue);
 TestTrue(TEXT("All emitted record addresses are bounded and ordered"), Read.bValidRecords);
 TestTrue(TEXT("Acquisition completes after lineage eviction"), Read.Result == EACPTranscriptSnapshotResult::Complete);
 TestTrue(TEXT("Each lock acquisition copies at most16Ki TCHAR"), Read.MaxCharacters <= 16384);
 TestTrue(TEXT("Each lock acquisition emits at most32 records"), Read.MaxRecords <= 32);
 TestTrue(TEXT("Large sources require multiple lock slices"), Read.Calls > 256);
 if (Read.Messages.Num() == 200 && !Read.Messages.Last().ContentBlocks.IsEmpty())
 {
  TestEqual(TEXT("Unicode and the exact captured prefix survive concurrent appends"), Read.Messages.Last().ContentBlocks[0].Source, Source);
  TestEqual(TEXT("Metadata-heavy messages preserve every part"), Read.Messages[95].ContentBlocks.Num(), 2000);
  TestEqual(TEXT("Tool arguments are source, not empty Text"), Read.Messages[96].ContentBlocks[0].Source, TEXT("{\"file_path\":\"C:/owned.txt\"}"));
  TestEqual(TEXT("Tool identity is lossless"), Read.Messages[96].ContentBlocks[0].ToolId, TEXT("read-id"));
  TestEqual(TEXT("Parent identity survives bounded multi-slice acquisition"), Read.Messages[96].ContentBlocks[0].ParentToolId, FString::ChrN(18000, TEXT('p')) + TEXT("-parent-id"));
 }
 TestEqual(TEXT("Captured revision is immutable"), Plan.Messages.Last().Revision, CapturedRevision);
 TestTrue(TEXT("Append growth remains coherent beyond the128-point lineage"), Manager.ValidateTranscriptSnapshot(Plan, true));
 UE_LOG(LogTemp, Display, TEXT("NativeSnapshotAcquisition calls=%d copiedTCHAR=%llu maxTCHAR=%d maxRecords=%d appendedBetweenSlices=192 rendering=excluded"),
  Read.Calls, Read.Characters, Read.MaxCharacters, Read.MaxRecords);
 TestEqual(TEXT("Opt-in timing covers every actual lock slice"), Read.TimingStats.MeasuredLockSlices, static_cast<uint64>(Read.Calls));
 UE_LOG(LogTemp, Display, TEXT("NativeSnapshotLockTiming waitTotalMs=%.3f waitMaxMs=%.3f heldTotalMs=%.3f heldMaxMs=%.3f heldExcludesUnlock=true fixtureGateOutsideLock=true rendering=excluded"),
  Read.TimingStats.LockWaitSeconds*1000, Read.TimingStats.MaxLockWaitSeconds*1000,
  Read.TimingStats.LockHeldSeconds*1000, Read.TimingStats.MaxLockHeldSeconds*1000);
 return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatTranscriptSnapshotLifetimeTest,
 "NeoStack.NativeChat.Snapshot.LifetimeAndReplacement",
 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatTranscriptSnapshotLifetimeTest::RunTest(const FString&)
{
 FACPSessionManager Manager; const FString Id = TEXT("native-snapshot-lifetime-fixture");
 FACPActiveSession Session; Session.Metadata.SessionId = Id; Session.bIsLoadingHistory = true;
 FACPChatMessage Message; FACPContentBlock Part; Part.Text = FString::ChrN(64000, TEXT('x'));
 Message.ContentBlocks.Add(MoveTemp(Part)); Session.Messages.Add(MoveTemp(Message));
 Manager.ActiveSessions.Add(Id, MoveTemp(Session)); Manager.InitializeSnapshotSession(Id); Manager.QueueMessageChange(Id, 0);
 FACPTranscriptSnapshotPlan Plan; FACPTranscriptSnapshotCursor Cursor; FACPTranscriptSnapshotSlice Slice;
 auto Begin = [&] { Cursor = {}; return Manager.BeginTranscriptSnapshot(Id, 0, 200, Plan); };
 auto Started = [&] { return Manager.ReadTranscriptSnapshotSlice(Plan, Cursor, Slice) == EACPTranscriptSnapshotResult::Pending; };
 if (!TestTrue(TEXT("Replacement fixture starts"), Begin() && Started())) return false;
 Manager.ActiveSessions[Id].Messages[0].ContentBlocks[0].Text = TEXT("replacement"); Manager.QueueMessageChange(Id, 0);
 TestTrue(TEXT("Replacement invalidates partially acquired source"), Manager.ReadTranscriptSnapshotSlice(Plan, Cursor, Slice) == EACPTranscriptSnapshotResult::Obsolete);
 TestFalse(TEXT("Replacement fails strict coherence"), Manager.ValidateTranscriptSnapshot(Plan, true));
 TestTrue(TEXT("An already owned older snapshot may publish then catch up by identity"), Manager.ValidateTranscriptSnapshot(Plan, false));
 Begin(); Manager.QueueMessageChange(Id, INDEX_NONE);
 TestFalse(TEXT("Clear/replay invalidates even relaxed publication"), Manager.ValidateTranscriptSnapshot(Plan, false));
 Begin(); Manager.InitializeSnapshotSession(Id);
 TestFalse(TEXT("Same external session and message ID with a new lifetime cannot publish"), Manager.ValidateTranscriptSnapshot(Plan));
 Begin(); Manager.ActiveSessions[Id].Messages[0].MessageId = FGuid::NewGuid();
 TestFalse(TEXT("Replaced message identity cannot publish"), Manager.ValidateTranscriptSnapshot(Plan));
 Begin(); Cursor.Offset = MAX_int32;
 TestTrue(TEXT("Out-of-range cursors fail cleanly"), Manager.ReadTranscriptSnapshotSlice(Plan, Cursor, Slice) == EACPTranscriptSnapshotResult::Obsolete);
 Begin(); Manager.ActiveSessions.Remove(Id);
 TestFalse(TEXT("Closed sessions cannot publish"), Manager.ValidateTranscriptSnapshot(Plan));
 TestTrue(TEXT("Closed session reads resolve obsolete"), Manager.ReadTranscriptSnapshotSlice(Plan, Cursor, Slice) == EACPTranscriptSnapshotResult::Obsolete);

 const FString ImageId = TEXT("native-image-slice-fixture");
 FACPActiveSession Images; Images.Metadata.SessionId = ImageId; Images.bIsLoadingHistory = true;
 FACPChatMessage ImageMessage; ImageMessage.Role = EACPMessageRole::Assistant;
 FACPContentBlock ImagePart; ImagePart.Type = EACPContentBlockType::ToolResult;
 FACPToolResultImage Image; Image.MimeType = TEXT("image/png"); Image.Width = Image.Height = 64;
 Image.Base64Data = FString::ChrN(40000,TEXT('A')); ImagePart.ToolResultImages.Add(Image);
 ImageMessage.ContentBlocks.Add(MoveTemp(ImagePart)); Images.Messages.Add(ImageMessage);
 Manager.ActiveSessions.Add(ImageId,MoveTemp(Images)); Manager.InitializeSnapshotSession(ImageId); Manager.QueueMessageChange(ImageId,0);
 FACPToolImageReadToken Token; FString Error;
 TestFalse(TEXT("Oversized image is rejected before any encoded payload copy"),Manager.BeginSessionToolImageRead(ImageId,0,ImageMessage.MessageId,0,0,39999,Token,Error));
 TestTrue(TEXT("Image rejection retains no encoded payload"),Token.Header.Base64Data.IsEmpty());
 if(TestTrue(TEXT("Bounded image metadata read succeeds"),Manager.BeginSessionToolImageRead(ImageId,0,ImageMessage.MessageId,0,0,40000,Token,Error)))
 {
  TestTrue(TEXT("Image token contains metadata only"),Token.Header.Base64Data.IsEmpty());
  FACPToolImageReadChunk Chunk; FString Encoded;
  while(Encoded.Len()<Token.EncodedCharacters)
  {
   if(!TestTrue(TEXT("Image source slice succeeds"),Manager.ReadSessionToolImageSlice(Token,Encoded.Len(),Chunk,Error))) break;
   if(!TestTrue(TEXT("Each image copy is positive and bounded"),Chunk.Count>0 && Chunk.Count<=16384)) break;
   Encoded.AppendChars(Chunk.Characters,Chunk.Count);
  }
  TestEqual(TEXT("Image slices retain exact encoded source"),Encoded,Image.Base64Data);
  TestTrue(TEXT("Completed image read revalidates without recopying"),Manager.ReadSessionToolImageSlice(Token,Encoded.Len(),Chunk,Error) && Chunk.Count==0);
  Manager.AppendStreamingText(ImageId,0,EACPContentBlockType::Text,TEXT("changed content"));
  TestFalse(TEXT("Content change invalidates an in-flight image token"),Manager.ReadSessionToolImageSlice(Token,0,Chunk,Error));
 }
 // Real owned worker preparation must agree with the established canonical
 // preparation while excluding image bytes from display acquisition.
 NeoStackNativeChat::FNativeChatBackgroundJobs Jobs;
 if(!TestTrue(TEXT("Owned snapshot preparation worker starts"),Jobs.Start(1,4))) return false;
 NeoStackNativeChat::FBackgroundJobScope Scope;
 struct FPreparationPair { NeoStackNativeChat::FPreparedLiveTranscript Actual; NeoStackNativeChat::FPreparedTranscriptWindow Expected; };
 FACPChatMessage Canonical; uint64 Revision=0; Manager.TryGetSessionMessage(ImageId,0,Canonical,&Revision);
 auto Prepared=Jobs.Submit<FPreparationPair>(Scope,[&Manager,ImageId,Canonical=MoveTemp(Canonical),Revision](const NeoStackNativeChat::FBackgroundJobCancellation& Cancellation) mutable
 {
  FPreparationPair Pair; Pair.Actual=NeoStackNativeChat::PrepareLiveTranscriptSnapshot(Manager,ImageId,0,200,Cancellation,true);
  TArray<NeoStackNativeChat::FTranscriptSourceMessage> Sources; Sources.Add({MoveTemp(Canonical),Revision});
  Pair.Expected=NeoStackNativeChat::PrepareTranscriptWindow(MoveTemp(Sources),Cancellation); return Pair;
 });
 if(TestTrue(TEXT("Real snapshot preparation completes"),Prepared.WaitFor(FTimespan::FromSeconds(5))))
 {
  auto Pair=Prepared.Consume();
  if(TestTrue(TEXT("Prepared result remains owned"),Pair.IsSet()))
  {
   TestFalse(TEXT("Stable input prepares without invalidation"),Pair->Actual.bObsolete);
   TestTrue(TEXT("Owned preparation opt-in measures all source slices"),Pair->Actual.Stats.bTimingsMeasured
    && Pair->Actual.Stats.MeasuredLockSlices==Pair->Actual.Stats.Slices && Pair->Actual.Stats.Slices>0);
   UE_LOG(LogTemp,Display,TEXT("NativeSnapshotWorkerTiming acquisitionMs=%.3f preparationMs=%.3f lockSlices=%llu waitTotalMs=%.3f heldTotalMs=%.3f queueStagingRendering=excluded heldExcludesUnlock=true"),
    Pair->Actual.Stats.AcquisitionSeconds*1000,Pair->Actual.Stats.PreparationSeconds*1000,Pair->Actual.Stats.MeasuredLockSlices,
    Pair->Actual.Stats.LockWaitSeconds*1000,Pair->Actual.Stats.LockHeldSeconds*1000);
   TestTrue(TEXT("Encoded image bytes are excluded from transcript source copying"),Pair->Actual.Stats.Characters<1000);
   TestEqual(TEXT("Display and canonical preparation agree on message count"),Pair->Actual.Window.Messages.Num(),Pair->Expected.Messages.Num());
   if(!Pair->Actual.Window.Messages.IsEmpty() && !Pair->Expected.Messages.IsEmpty())
   {
    const auto& A=Pair->Actual.Window.Messages[0]; const auto& B=Pair->Expected.Messages[0];
    TestTrue(TEXT("Prepared identity and revision remain exact"),A.Id==B.Id && A.Revision==B.Revision);
    TestEqual(TEXT("Display and canonical part counts agree"),A.Parts.Num(),B.Parts.Num());
    for(int32 Index=0;Index<FMath::Min(A.Parts.Num(),B.Parts.Num());++Index)
    {
     TestEqual(TEXT("Prepared source is exact"),A.Parts[Index].Source,B.Parts[Index].Source);
     TestEqual(TEXT("Prepared prefix is exact"),A.Parts[Index].Prefix,B.Parts[Index].Prefix);
     TestEqual(TEXT("Prepared image suffix is exact"),A.Parts[Index].Suffix,B.Parts[Index].Suffix);
     TestEqual(TEXT("Prepared image count remains available to rows"),A.Parts[Index].ImageCount,B.Parts[Index].ImageCount);
    }
   }
  }
 }
 Jobs.Shutdown();
 return true;
}
#endif
