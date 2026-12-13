// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatToolNavigation.h"
#include "Misc/AutomationTest.h"

namespace
{
FACPChatMessage NavigationMessage()
{
 FACPChatMessage Message; Message.MessageId = FGuid::NewGuid(); Message.Role = EACPMessageRole::Assistant;
 auto Add = [&](const FString& Id, const FString& Parent)
 {
  FACPContentBlock Call; Call.Type = EACPContentBlockType::ToolCall; Call.ToolCallId = Id; Call.ParentToolCallId = Parent;
  Call.ToolName = Id; Call.ToolArguments = TEXT("{\"recorded\":true}"); Message.ContentBlocks.Add(Call);
  FACPContentBlock Result; Result.Type = EACPContentBlockType::ToolResult; Result.ToolCallId = Id;
  Result.ToolResultContent = TEXT("Recorded output for ") + Id; Message.ContentBlocks.Add(Result);
 };
 Add(TEXT("parent"), {});
 for (int32 Index = 0; Index < 8; ++Index) Add(FString::Printf(TEXT("child-%d"), Index), TEXT("parent"));
 Add(TEXT("grandchild"), TEXT("child-0")); Add(TEXT("CHILD-0"), TEXT("parent"));
 return Message;
}
TSharedRef<NeoStackNativeChat::FNativeToolNavigationContext> Context(NeoStackNativeChat::FTranscriptDocument& Document, const FGuid& MessageId, bool& Current, int32& Reads)
{
 using namespace NeoStackNativeChat;
 const uint64 Revision = Document.MessageRevision(MessageId);
 auto Nav = MakeShared<FNativeToolNavigationContext>(BuildNativeToolNavigation(Document.GetParts(MessageId), 0));
 Nav->IsCurrent = [&Document, MessageId, Revision, &Current] { return Current && Document.MessageRevision(MessageId) == Revision; };
 Nav->Read = [&Document, MessageId, &Reads](const FNativeRecordedTool& Node, FNativeToolDetailSnapshot& Out)
 {
  ++Reads; const auto& Parts = Document.GetParts(MessageId); FNativeToolRecordBudget Budget;
  const auto Input = Node.CallPart == INDEX_NONE ? TSharedPtr<const FNativeToolDetailRecord>() : MakeNativeToolRecord(Parts[Node.CallPart], Budget);
  const auto Output = Node.ResultPart == INDEX_NONE ? TSharedPtr<const FNativeToolDetailRecord>() : MakeNativeToolRecord(Parts[Node.ResultPart], Budget);
  Out = SnapshotNativeToolDetail(Input, Output); return true;
 };
 return Nav;
}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeToolNavigationGraphTest, "NeoStack.NativeChat.ToolDetails.ChildGraph",
 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeToolNavigationGraphTest::RunTest(const FString&)
{
 using namespace NeoStackNativeChat;
 auto Message = NavigationMessage(); FTranscriptDocument Document; Document.UpdateMessage(Message, 1);
 const auto Data = BuildNativeToolNavigation(Document.GetParts(Message.MessageId), 0);
 TestEqual(TEXT("Exact root index is retained"), Data.Root, 0);
 TestEqual(TEXT("Only direct calls are children, excluding grandchildren and paired results"), NativeRecordedChildren(Data, 0).Num(), 9);
 TestEqual(TEXT("Case-distinct IDs remain separate canonical tools"), Data.Tools.Num(), 11);
 TestEqual(TEXT("Metadata inspection does not materialize text"), Document.GetWorkCounters().MaterializedCharacters, uint64(0));
	TestTrue(TEXT("Output pairs to its exact call"), Data.Tools[1].CallPart == 2 && Data.Tools[1].ResultPart == 3);
	{
	 auto OutOfOrder = NavigationMessage(); OutOfOrder.ContentBlocks.Swap(2,3);
	 FTranscriptDocument OrderedDocument; OrderedDocument.UpdateMessage(OutOfOrder,1);
	 const auto Ordered = BuildNativeToolNavigation(OrderedDocument.GetParts(OutOfOrder.MessageId),0);
	 TestTrue(TEXT("Result-before-call order retains exact pair indices"), Ordered.Tools[1].CallPart == 3 && Ordered.Tools[1].ResultPart == 2);
	}
 Message.ContentBlocks[0].ParentToolCallId = TEXT("child-0"); Document.UpdateMessage(Message, 2);
 auto Cyclic = BuildNativeToolNavigation(Document.GetParts(Message.MessageId), 0);
 TestFalse(TEXT("Two-node cycle disables root navigation"), Cyclic.Tools[0].Refusal.IsEmpty());
 TestFalse(TEXT("Children of a cyclic ancestor are also refused"), Cyclic.Tools[2].Refusal.IsEmpty());
 Message = NavigationMessage(); Message.ContentBlocks[2].ParentToolCallId = TEXT("child-0"); Document.UpdateMessage(Message, 1);
 auto SelfCycle = BuildNativeToolNavigation(Document.GetParts(Message.MessageId), 0);
 TestFalse(TEXT("Self-parent cannot become a recursive action"), SelfCycle.Tools[1].Refusal.IsEmpty());
 Message = NavigationMessage(); auto Duplicate = Message.ContentBlocks[2]; Message.ContentBlocks.Add(Duplicate); Document.UpdateMessage(Message, 1);
 auto Ambiguous = BuildNativeToolNavigation(Document.GetParts(Message.MessageId), 0);
 TestFalse(TEXT("Duplicate exact call identity is refused, never last-one-wins"), Ambiguous.Tools[1].Refusal.IsEmpty());
 TArray<FTranscriptDocument::FPart> Huge; Huge.SetNum(NativeToolNavigationPartLimit+1);
 const auto Refused = BuildNativeToolNavigation(Huge, 0);
 TestTrue(TEXT("Part bound refuses before scanning or retaining a partial graph"), Refused.Tools.IsEmpty() && Refused.Root == INDEX_NONE && !Refused.Notice.IsEmpty());
 TArray<FTranscriptDocument::FPart> Many;
 for (int32 Index=0; Index<100; ++Index) { auto& Part=Many.AddDefaulted_GetRef(); Part.Type=EACPContentBlockType::ToolCall; Part.ToolId=FString::FromInt(Index); Part.ParentToolId=Index ? TEXT("0") : TEXT(""); }
 const auto Limited = BuildNativeToolNavigation(Many, 0);
 TestTrue(TEXT("Node capacity stays bounded and is disclosed"), Limited.Tools.Num()==NativeToolNavigationNodeLimit && !Limited.Notice.IsEmpty());
 Many[0].ToolId=FString::ChrN(513, TEXT('x'));
 TestEqual(TEXT("Truncated IDs cannot identify the requested root"), BuildNativeToolNavigation(Many,0).Root, INDEX_NONE);
 return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeToolNavigationOwnershipTest, "NeoStack.NativeChat.ToolDetails.ChildNavigationOwnership",
 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeToolNavigationOwnershipTest::RunTest(const FString&)
{
 using namespace NeoStackNativeChat;
 auto Message=NavigationMessage(); FTranscriptDocument Document; Document.UpdateMessage(Message,1); bool Current=true; int32 Reads=0;
 auto Nav=Context(Document,Message.MessageId,Current,Reads); FNativeToolDetailSnapshot Snapshot;
 TestTrue(TEXT("Root opens its exact recorded snapshot"), Nav->ReadCurrent(Snapshot) && Snapshot.Id==TEXT("parent"));
 TestTrue(TEXT("Pagination exposes the remaining direct children"), Nav->ChangePage(1) && Nav->PageIndex()==1);
 TestFalse(TEXT("Pagination cannot exceed the bounded child set"), Nav->ChangePage(1));
 TestFalse(TEXT("An unrelated/grandchild target cannot bypass a direct child choice"), Nav->Visit(9,Snapshot));
 TestTrue(TEXT("Choosing a child reads only that child's exact input/output"), Nav->Visit(1,Snapshot) && Snapshot.Id==TEXT("child-0") && Snapshot.Output==TEXT("Recorded output for child-0"));
 TestTrue(TEXT("A child can open its actual recorded grandchild"), Nav->Visit(9,Snapshot) && Snapshot.Id==TEXT("grandchild"));
 TestTrue(TEXT("Back reads the exact prior node, without a new window"), Nav->Back(Snapshot) && Snapshot.Id==TEXT("child-0"));
 Current=false; const int32 Before=Reads; const int32 Index=Nav->CurrentIndex(); Snapshot.Id=TEXT("unchanged");
 TestTrue(TEXT("Stale owner neither reads nor changes navigation/output"), !Nav->Back(Snapshot) && Reads==Before && Nav->CurrentIndex()==Index && Snapshot.Id==TEXT("unchanged"));
 Current=true; Message.ContentBlocks[0].ToolArguments=TEXT("changed"); Document.UpdateMessage(Message,2);
 TestTrue(TEXT("Same GUID with a replaced message revision is stale"), !Nav->Back(Snapshot) && Reads==Before);
 auto Retired=Context(Document,Message.MessageId,Current,Reads); const TWeakPtr<FNativeToolNavigationContext> Weak=Retired;
 Retired->IsCurrent=[Weak] { if(auto P=Weak.Pin()) P->Stop(); return true; };
 TestTrue(TEXT("Predicate retirement is rechecked before reading"), !Retired->ReadCurrent(Snapshot) && Reads==Before);
 auto DuringRead=Context(Document,Message.MessageId,Current,Reads); const TWeakPtr<FNativeToolNavigationContext> ReaderWeak=DuringRead;
 DuringRead->Read=[ReaderWeak](const FNativeRecordedTool& Node,FNativeToolDetailSnapshot& Out) { Out.Id=Node.Id; if(auto P=ReaderWeak.Pin()) P->Stop(); return true; };
 TestTrue(TEXT("Retirement inside reader never commits the chosen child"), !DuringRead->Visit(1,Snapshot) && DuringRead->CurrentIndex()==0);
 auto Nested=Context(Document,Message.MessageId,Current,Reads); const TWeakPtr<FNativeToolNavigationContext> NestedWeak=Nested; bool NestedAccepted=true;
 Nested->Read=[NestedWeak,&NestedAccepted](const FNativeRecordedTool& Node,FNativeToolDetailSnapshot& Out) { if(auto P=NestedWeak.Pin()) { FNativeToolDetailSnapshot Other; NestedAccepted=P->Visit(2,Other); } Out.Id=Node.Id; return true; };
 TestTrue(TEXT("Nested choice is refused while the original exact read can finish"), Nested->Visit(1,Snapshot) && !NestedAccepted && Nested->CurrentIndex()==1);
 auto Wrong=Context(Document,Message.MessageId,Current,Reads);
 Wrong->Read=[](const FNativeRecordedTool&,FNativeToolDetailSnapshot& Out) { Out.Id=TEXT("CHILD-0"); return true; };
 TestTrue(TEXT("Case-variant reader result cannot replace exact child"), !Wrong->Visit(1,Snapshot) && Wrong->CurrentIndex()==0);
 // Callbacks can release the caller's final reference. Public mutators must own
 // themselves through their post-read commit, not only inside ReadIndex.
 for (int32 Operation=0; Operation<3; ++Operation)
 {
  TSharedPtr<FNativeToolNavigationContext> Released=Context(Document,Message.MessageId,Current,Reads);
  if (Operation==1) TestTrue(TEXT("Release-during-Back fixture enters a child"),Released->Visit(1,Snapshot));
  const TWeakPtr<FNativeToolNavigationContext> WeakReleased=Released;
  if (Operation==2) Released->IsCurrent=[&Released] { Released.Reset(); return true; };
  else Released->Read=[&Released](const FNativeRecordedTool& Node,FNativeToolDetailSnapshot& Out) { Out.Id=Node.Id; Released.Reset(); return true; };
  auto* Raw=Released.Get();
  const bool Accepted=Operation==0 ? Raw->Visit(1,Snapshot) : Operation==1 ? Raw->Back(Snapshot) : Raw->ChangePage(1);
  TestTrue(TEXT("An admitted mutation finishes after its callback releases the caller reference"),Accepted);
  TestFalse(TEXT("No hidden owner remains after the public mutation returns"),WeakReleased.IsValid());
 }
 Nav->Stop(); Retired->Stop(); DuringRead->Stop(); Nested->Stop(); Wrong->Stop();
 return true;
}
#endif
