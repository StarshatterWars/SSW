// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "NativeChat/NativeChatPresentation.h"

namespace
{
struct FAppendProjectionFixture
{
 FACPChatMessage Message;
 NeoStackNativeChat::FTranscriptDocument Document, OracleDocument;
 NeoStackNativeChat::FTranscriptPresentation View, OracleView;
 TArray<NeoStackNativeChat::FTranscriptBlockPtr> Rows, OracleRows;
 uint64 Revision = 1;
 explicit FAppendProjectionFixture(const FString& Source, EACPContentBlockType Type = EACPContentBlockType::Text)
 {
  Message.Role = EACPMessageRole::Assistant; Message.bIsStreaming = true;
  FACPContentBlock Part; Part.Type = Type; Part.Text = Source; Part.bIsStreaming = true;
  Message.ContentBlocks.Add(MoveTemp(Part));
  Document.UpdateMessage(Message, Revision); OracleDocument.UpdateMessage(Message, Revision);
  View.Rebuild(Document, {Message.MessageId}, Rows); OracleView.Rebuild(OracleDocument, {Message.MessageId}, OracleRows);
 }
 FACPMessageAppend Append(const FString& Text)
 {
  using namespace NeoStackNativeChat;
  FACPMessageAppend Delta; Document.GetAppendCursor(Message.MessageId, Delta.Base);
  Delta.Revision = ++Revision; Delta.Type = Message.ContentBlocks.Last().Type; Delta.Text = Text;
  Message.ContentBlocks.Last().Text += Text;
  FTranscriptDocumentUpdate Update; Document.ApplyAppend(Delta, Update);
  OracleDocument.UpdateMessage(Message, Revision); OracleView.Rebuild(OracleDocument, {Message.MessageId}, OracleRows);
  return Delta;
 }
 void Compare(FAutomationTestBase& Test)
 {
  Test.TestEqual(TEXT("Differential row count"), Rows.Num(), OracleRows.Num());
  for (int32 Index = 0; Index < FMath::Min(Rows.Num(), OracleRows.Num()); ++Index)
  {
   const auto& A = *Rows[Index]; const auto& B = *OracleRows[Index];
   Test.TestTrue(TEXT("Differential row identity"), A.Id == B.Id);
   Test.TestEqual(TEXT("Differential content"), A.CopyBlockText(), B.CopyBlockText());
   Test.TestTrue(TEXT("Differential role/type"), A.Role == B.Role && A.Type == B.Type);
   Test.TestTrue(TEXT("Differential streaming/first flags"), A.bStreaming == B.bStreaming && A.bFirstInMessage == B.bFirstInMessage);
   Test.TestTrue(TEXT("Differential Unicode/code boundary flags"), A.bGraphemeSplit == B.bGraphemeSplit && A.bStartsInCode == B.bStartsInCode && A.CodeLanguage == B.CodeLanguage);
   Test.TestTrue(TEXT("Differential presentation presence"), A.Presentation.IsValid() == B.Presentation.IsValid());
   if (!A.Presentation || !B.Presentation) continue;
   const auto& X = *A.Presentation; const auto& Y = *B.Presentation;
   Test.TestTrue(TEXT("Differential presentation flags"), X.Kind == Y.Kind && X.bExpanded == Y.bExpanded
    && X.bRunning == Y.bRunning && X.bFailed == Y.bFailed && X.bDetail == Y.bDetail
    && X.bCode == Y.bCode && X.bCodeStart == Y.bCodeStart && X.bMarkdown == Y.bMarkdown && X.bTable == Y.bTable);
   Test.TestEqual(TEXT("Differential title"), X.Title.ToString(), Y.Title.ToString());
   Test.TestEqual(TEXT("Differential label"), X.Label.ToString(), Y.Label.ToString());
   Test.TestEqual(TEXT("Differential state"), X.State.ToString(), Y.State.ToString());
   Test.TestEqual(TEXT("Differential preview"), X.Preview.ToString(), Y.Preview.ToString());
   Test.TestEqual(TEXT("Differential language"), X.Language, Y.Language);
   Test.TestEqual(TEXT("Differential file path"), X.FilePath, Y.FilePath);
   Test.TestTrue(TEXT("Differential source offsets"), X.PrefixCharacters == Y.PrefixCharacters && X.SuffixCharacters == Y.SuffixCharacters);
   Test.TestTrue(TEXT("Differential times"), X.Started == Y.Started && X.Finished == Y.Finished);
  }
 }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativePresentationAppendDifferentialTest,
 "NeoStack.NativeChat.Presentation.AppendDifferential", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativePresentationAppendDifferentialTest::RunTest(const FString&)
{
 using namespace NeoStackNativeChat;
 FAppendProjectionFixture Fixture(FString::ChrN(32 * 1024, TEXT('p')) + TEXT("\n"));
 const auto Prefix = Fixture.Rows[0]; const auto PrefixRevision = Prefix->TextRevision;
 const FText PrefixText = Prefix->GetText();
 const TArray<FString> Chunks = {TEXT("# He"), TEXT("ading\n\n**bo"), TEXT("ld** and `inline`\n\n``"),
  TEXT("`cpp\nint answer = "), TEXT("42;\n"), FString::ChrN(2100, TEXT('x')),
  TEXT("\n```\n\n| A | B |\n"), TEXT("| --- | --- |\n"), TEXT("| one | two |\n"), TEXT("\nAfter table.\n")};
 for (const auto& Chunk : Chunks)
 {
  const auto Delta = Fixture.Append(Chunk); bool Changed = false;
  TestTrue(TEXT("Exact markdown append is projected incrementally"), Fixture.View.TryApplyAppend(Fixture.Document, Delta, Fixture.Rows, Changed));
  Fixture.Compare(*this);
  TestTrue(TEXT("Completed prefix object is retained"), Fixture.Rows[0] == Prefix);
  TestEqual(TEXT("Completed prefix revision is retained"), Prefix->TextRevision, PrefixRevision);
  TestTrue(TEXT("Completed prefix FText is retained"), Prefix->GetText().IdenticalTo(PrefixText));
 }
 TestEqual(TEXT("Every chunk used incremental projection"), Fixture.View.GetStats().AcceptedAppends, uint64(Chunks.Num()));
 // Force new Unicode clusters across the canonical 2048-TCHAR split candidate,
 // rather than merely putting Unicode inside an already completed prefix.
 const FString BoundaryPrefix = FString::ChrN(TranscriptBlockCharacters - 1, TEXT('u'));
 const FString Emoji = TEXT("\U0001F469\u200D\U0001F4BB");
 auto CheckUnicodeBoundary = [&](const FString& Initial, const FString& FirstAppend, const FString& Cluster)
 {
  FAppendProjectionFixture Unicode(Initial);
  const TArray<FString> UnicodeChunks = {FirstAppend, TEXT(" **accent e"), TEXT("\u0301** ") + Emoji, TEXT("\nDone.\n")};
  for (int32 Index = 0; Index < UnicodeChunks.Num(); ++Index)
  {
   const auto Delta = Unicode.Append(UnicodeChunks[Index]); bool Changed = false;
   TestTrue(TEXT("Unicode boundary append projects incrementally"), Unicode.View.TryApplyAppend(Unicode.Document, Delta, Unicode.Rows, Changed));
   Unicode.Compare(*this);
   const auto& Blocks = Unicode.Document.GetMessageBlocks(Unicode.Message.MessageId);
   const auto& OracleBlocks = Unicode.OracleDocument.GetMessageBlocks(Unicode.Message.MessageId);
   TestEqual(TEXT("Unicode canonical block count matches snapshot oracle"), Blocks.Num(), OracleBlocks.Num());
   FString Joined;
   for (int32 BlockIndex = 0; BlockIndex < Blocks.Num(); ++BlockIndex)
   {
    Joined += Blocks[BlockIndex]->CopyBlockText();
    if (OracleBlocks.IsValidIndex(BlockIndex))
    {
     TestTrue(TEXT("Unicode canonical offsets match"), Blocks[BlockIndex]->Id == OracleBlocks[BlockIndex]->Id);
     TestEqual(TEXT("Unicode canonical text matches"), Blocks[BlockIndex]->CopyBlockText(), OracleBlocks[BlockIndex]->CopyBlockText());
     TestEqual(TEXT("Unicode canonical split metadata matches"), Blocks[BlockIndex]->bGraphemeSplit, OracleBlocks[BlockIndex]->bGraphemeSplit);
    }
   }
   TestEqual(TEXT("Unicode append retains every source code unit"), Joined, Unicode.Message.ContentBlocks[0].Text);
   if (Index == 0 && TestTrue(TEXT("Unicode fixture crosses a canonical boundary"), Blocks.Num() >= 2))
   {
    TestEqual(TEXT("Split retreats before the arriving cluster"), Blocks[0]->NumCharacters(), TranscriptBlockCharacters - 1);
    TestTrue(TEXT("Combining/emoji cluster remains together in next block"), Blocks[1]->CopyBlockText().StartsWith(Cluster));
   }
  }
  TestEqual(TEXT("All Unicode chunks use the append path"), Unicode.View.GetStats().AcceptedAppends, uint64(UnicodeChunks.Num()));
 };
 CheckUnicodeBoundary(BoundaryPrefix + TEXT("e"), TEXT("\u0301") + Emoji, TEXT("e\u0301") + Emoji);
 CheckUnicodeBoundary(BoundaryPrefix, Emoji + TEXT("z"), Emoji);
 FAppendProjectionFixture Thought(TEXT("Inspect"), EACPContentBlockType::Thought);
 const auto ThoughtRows = Thought.Rows;
 for (const auto& Chunk : {FString(TEXT(" the component")), FString(TEXT("\nPrivate reasoning continues"))})
 {
  const auto Delta = Thought.Append(Chunk); bool Changed = true;
  TestTrue(TEXT("Collapsed thought uses header-only append"), Thought.View.TryApplyAppend(Thought.Document, Delta, Thought.Rows, Changed));
  TestFalse(TEXT("Header-only change does not replace row structure"), Changed);
  TestTrue(TEXT("Collapsed thought keeps all row objects"), Thought.Rows == ThoughtRows);
  Thought.Compare(*this);
 }
 TestEqual(TEXT("Both thought chunks used header-only projection"), Thought.View.GetStats().HeaderOnlyAppends, uint64(2));
 return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativePresentationAppendFallbackTest,
 "NeoStack.NativeChat.Presentation.AppendFallback", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativePresentationAppendFallbackTest::RunTest(const FString&)
{
 using namespace NeoStackNativeChat;
 FAppendProjectionFixture Fixture(TEXT("Initial text"));
 const auto Delta = Fixture.Append(TEXT(" appended")); const auto OriginalRows = Fixture.Rows;
 auto Reject = [&](const FACPMessageAppend& Candidate, const TOptional<FGuid>& Selection = {}, bool Deferred = false)
 {
  bool Changed = true;
  TestFalse(TEXT("Unsafe append requires fallback"), Fixture.View.TryApplyAppend(Fixture.Document, Candidate, Fixture.Rows, Changed, Selection, Deferred));
  TestFalse(TEXT("Rejected append does not advertise changed structure"), Changed);
  TestTrue(TEXT("Rejected append preserves row objects"), Fixture.Rows == OriginalRows);
  TestEqual(TEXT("Rejected append does not advance accepted count"), Fixture.View.GetStats().AcceptedAppends, uint64(0));
 };
 auto Wrong = Delta; ++Wrong.Base.Revision; Reject(Wrong);
 Wrong = Delta; ++Wrong.Base.PartIndex; Reject(Wrong);
 Wrong = Delta; ++Wrong.Base.SourceCharacters; Reject(Wrong);
 Reject(Delta, Fixture.Message.MessageId); Reject(Delta, {}, true);
 bool Changed = false;
 // TArray::Add rejects references into its own storage even with spare capacity.
 const auto DuplicateRow = Fixture.Rows.Last();
 Fixture.Rows.Add(DuplicateRow);
 const auto WrongWindow = Fixture.Rows;
 TestFalse(TEXT("Changed display window requires fallback"), Fixture.View.TryApplyAppend(Fixture.Document, Delta, Fixture.Rows, Changed));
 TestTrue(TEXT("Rejected window retains its input rows"), Fixture.Rows == WrongWindow);
 Fixture.Rows.Pop();
 TestTrue(TEXT("Exact retry still succeeds after rejected candidates"), Fixture.View.TryApplyAppend(Fixture.Document, Delta, Fixture.Rows, Changed));
 Fixture.Compare(*this);
 TestFalse(TEXT("Duplicate append is rejected"), Fixture.View.TryApplyAppend(Fixture.Document, Delta, Fixture.Rows, Changed));

 FAppendProjectionFixture Expanded(TEXT("Inspect"), EACPContentBlockType::Thought);
 const FTranscriptBlockId ThoughtId{Expanded.Message.MessageId, 0, -1};
 Expanded.View.Toggle(ThoughtId); Expanded.OracleView.Toggle(ThoughtId);
 Expanded.View.Rebuild(Expanded.Document, {Expanded.Message.MessageId}, Expanded.Rows);
 const auto ThoughtDelta = Expanded.Append(TEXT(" more details"));
 TestFalse(TEXT("Expanded thought requires full projection"), Expanded.View.TryApplyAppend(Expanded.Document, ThoughtDelta, Expanded.Rows, Changed));
 Expanded.View.Rebuild(Expanded.Document, {Expanded.Message.MessageId}, Expanded.Rows); Expanded.Compare(*this);

 Fixture.Message.bIsStreaming = false; Fixture.Message.ContentBlocks[0].bIsStreaming = false;
 Fixture.Document.UpdateMessage(Fixture.Message, ++Fixture.Revision);
 Fixture.OracleDocument.UpdateMessage(Fixture.Message, Fixture.Revision);
 TestFalse(TEXT("Completion metadata cannot reuse an append"), Fixture.View.TryApplyAppend(Fixture.Document, Delta, Fixture.Rows, Changed));
 Fixture.View.Rebuild(Fixture.Document, {Fixture.Message.MessageId}, Fixture.Rows);
 Fixture.OracleView.Rebuild(Fixture.OracleDocument, {Fixture.Message.MessageId}, Fixture.OracleRows); Fixture.Compare(*this);
 TestTrue(TEXT("Completion fallback adds answer footer"), !Fixture.Rows.IsEmpty() && Fixture.Rows.Last()->Presentation->Kind == ETranscriptRowKind::Footer);
 return true;
}
#endif
