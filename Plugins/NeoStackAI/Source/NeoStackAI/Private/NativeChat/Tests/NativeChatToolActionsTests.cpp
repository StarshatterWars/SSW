// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatToolActionsTestSource.h"
#include "Misc/AutomationTest.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Input/SButton.h"

namespace NeoStackNativeChat
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeToolTerminalOwnershipTest, "NeoStack.NativeChat.ToolTerminal.Ownership", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeToolTerminalOwnershipTest::RunTest(const FString&)
{
	using namespace ToolActionTest;
	FSource Source; const FString Call = TEXT("call-a"), Id = TEXT("terminal-a"); FRuntimeToolTerminalSnapshot Snapshot;
	Source.Apply(ToolActionTest::Terminal(Call, Id));
	TestFalse(TEXT("An unbound delta cannot invent a current live call"), Source.Read(Source.Session, Source.Message, Call, Snapshot));
	Source.Apply(Update(Call, TEXT("tool_call"), TEXT("in_progress"))); Source.Apply(Embed(Call, Id));
	TestTrue(TEXT("Known terminal without owned receipt is visible as unavailable"), Source.Read(Source.Session, Source.Message, Call, Snapshot) && Snapshot.State == ERuntimeToolTerminalState::Unavailable);
	TestFalse(TEXT("Display terminal ID alone cannot dispatch stop"), Source.Stop(Snapshot));
	Source.Apply(ToolActionTest::Terminal(Call, Id, false)); Source.Read(Source.Session, Source.Message, Call, Snapshot);
	TestFalse(TEXT("Explicit adapter-owned terminal cannot dispatch"), Source.Stop(Snapshot));
	auto FlagOnly = Update(Call); auto Meta = MakeShared<FJsonObject>(); auto Neo = MakeShared<FJsonObject>(); Neo->SetBoolField(TEXT("ownedTerminal"), true);
	Meta->SetObjectField(TEXT("neostack"), Neo); FlagOnly->SetObjectField(TEXT("_meta"), Meta); Source.Apply(FlagOnly);
	Source.Read(Source.Session, Source.Message, Call, Snapshot); TestFalse(TEXT("An unbound owned flag cannot promote an earlier terminal ID"), Source.Stop(Snapshot));
	Source.Apply(ToolActionTest::Terminal(Call, Id)); TestTrue(TEXT("Same-record runtime ownership enables the exact call"), Source.Read(Source.Session, Source.Message, Call, Snapshot) && Snapshot.State == ERuntimeToolTerminalState::Running);
	const auto Valid = Snapshot;
	auto CaseVariant = Valid; CaseVariant.TerminalId = TEXT("TERMINAL-A");
	TestFalse(TEXT("Case-variant terminal ID cannot authorize a different process"), Source.Stop(CaseVariant));
	CaseVariant = Valid; CaseVariant.ToolCallId = TEXT("CALL-A"); TestFalse(TEXT("Case-variant call ID cannot alias a receipt"), Source.Stop(CaseVariant));
	CaseVariant = Valid; CaseVariant.SessionId = TEXT("OWNED-FIXTURE-SESSION"); TestFalse(TEXT("Case-variant session cannot alias owner identity"), Source.Stop(CaseVariant));
	Source.Apply(Update(TEXT("CALL-A"), TEXT("tool_call"))); Source.Apply(ToolActionTest::Terminal(TEXT("CALL-A"), TEXT("TERMINAL-A")));
	FRuntimeToolTerminalSnapshot Upper;
	TestTrue(TEXT("Distinct case-sensitive call IDs coexist in the cache"), Source.Read(Source.Session, Source.Message, TEXT("CALL-A"), Upper)
		&& Upper.TerminalId.Equals(TEXT("TERMINAL-A"), ESearchCase::CaseSensitive) && !Upper.SameOwner(Valid));
	for (int32 Field = 0; Field < 6; ++Field)
	{
		auto Wrong = Valid;
		if (Field == 0) Wrong.SessionId = TEXT("sibling"); if (Field == 1) Wrong.Lease = FGuid::NewGuid();
		if (Field == 2) Wrong.MessageId = FGuid::NewGuid(); if (Field == 3) Wrong.ToolCallId = TEXT("other-call");
		if (Field == 4) Wrong.TerminalId = TEXT("pasted-terminal"); if (Field == 5) Wrong.Receipt = FGuid::NewGuid();
		TestFalse(TEXT("Every owner/receipt field is checked before dispatch"), Source.Stop(Wrong));
	}
	TestTrue(TEXT("Exact running terminal request is admitted"), Source.Stop(Valid));
	TestTrue(TEXT("Dispatcher receives only authoritative exact session and terminal"), Source.Requests.Num() == 1 && Source.Requests[0].Key == Source.Session && Source.Requests[0].Value == Id);
	Source.Read(Source.Session, Source.Message, Call, Snapshot);
	TestTrue(TEXT("Admission remains requested, never manufactures an exited process"), Snapshot.State == ERuntimeToolTerminalState::StopRequested);
	TestFalse(TEXT("Duplicate clicks cannot issue duplicate requests"), Source.Stop(Valid));
	Source.Apply(ToolActionTest::Terminal(Call, Id)); Source.Read(Source.Session, Source.Message, Call, Snapshot);
	TestTrue(TEXT("Ordinary output cannot clear pending request"), Snapshot.State == ERuntimeToolTerminalState::StopRequested);
	Source.Apply(ToolActionTest::Terminal(Call, Id, true, TEXT("terminal_exit"))); Source.Read(Source.Session, Source.Message, Call, Snapshot);
	TestTrue(TEXT("Only actual exit event reports exited"), Snapshot.State == ERuntimeToolTerminalState::Exited);
	Source.Apply(ToolActionTest::Terminal(Call, Id)); TestFalse(TEXT("Output after exit cannot resurrect the terminal"), Source.Stop(Valid));
	TestEqual(TEXT("All rejected ownership attempts stay off dispatch"), Source.Requests.Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeToolTerminalRetirementTest, "NeoStack.NativeChat.ToolTerminal.RetirementAndBounds", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeToolTerminalRetirementTest::RunTest(const FString&)
{
	using namespace ToolActionTest;
	FSource Source; FRuntimeToolTerminalSnapshot Old, Current; Source.Start(); Source.Read(Source.Session, Source.Message, TEXT("call-a"), Old);
	const auto OtherMessage = FGuid::NewGuid();
	TestFalse(TEXT("Late delta cannot replace the current message cache"), Source.Cache.Apply(Source.Session, Source.Lease, OtherMessage, ToolActionTest::Terminal(TEXT("call-a"), TEXT("terminal-a"))));
	TestTrue(TEXT("Late message delta leaves current ownership available"), Source.Read(Source.Session, Source.Message, TEXT("call-a"), Current) && Current.SameOwner(Old));
	TestFalse(TEXT("Wrong lease frame cannot replace the active cache"), Source.Cache.Apply(Source.Session, FGuid::NewGuid(), Source.Message, Update(TEXT("call-a"), TEXT("tool_call"))));
	Source.bAdmit = false; TestFalse(TEXT("Failed writer admission is not success"), Source.Stop(Old));
	Source.Read(Source.Session, Source.Message, TEXT("call-a"), Current); TestTrue(TEXT("Unsent stop remains retryable"), Current.State == ERuntimeToolTerminalState::Running);
	Source.bAdmit = true;
	Source.Apply(Update(TEXT("call-a"), TEXT("tool_call_update"), TEXT("completed"))); Source.Apply(ToolActionTest::Terminal(TEXT("call-a"), TEXT("terminal-a")));
	TestFalse(TEXT("Completed call cannot be resurrected by a late output delta"), Source.Stop(Old));
	Source.Retire(); Source.Lease = FGuid::NewGuid(); Source.Start();
	TestFalse(TEXT("Same session/call/terminal in a replacement lease rejects the old receipt"), Source.Stop(Old));
	Source.Read(Source.Session, Source.Message, TEXT("call-a"), Current);
	TestTrue(TEXT("New lease gets a distinct terminal receipt"), !Current.SameOwner(Old));
	// Exercise a callback retiring/replacing the same cache during dispatch.
	TestFalse(TEXT("Failed reentrant dispatch returns failure"), Source.Cache.RequestStop(Current, [&](const FString&, const FString&)
	{
		Source.Cache.Reset(); Source.Lease = FGuid::NewGuid(); Source.Start(); return false;
	}));
	Source.Read(Source.Session, Source.Message, TEXT("call-a"), Old);
	TestTrue(TEXT("Late admission failure cannot mutate the replacement entry"), Old.State == ERuntimeToolTerminalState::Running && !Old.SameOwner(Current));
	Source.Apply(ToolActionTest::Terminal(TEXT("call-a"), TEXT("different-terminal"))); Source.Apply(ToolActionTest::Terminal(TEXT("call-a"), TEXT("terminal-a")));
	TestFalse(TEXT("Conflicting terminal identity retires the call permanently"), Source.Stop(Old));
	Source.Retire(); Source.Message = FGuid::NewGuid();
	Source.Apply(Update(FString::ChrN(FRuntimeToolTerminalCache::MaxIdentityCharacters + 1, TEXT('x')), TEXT("tool_call")));
	Source.Apply(Update(FString(TEXT("bad\nidentity")), TEXT("tool_call")));
	TestEqual(TEXT("Oversized/control identity is refused without truncation/aliasing"), Source.Cache.Num(), 0);
	for (int32 I = 0; I < FRuntimeToolTerminalCache::MaxCalls + 32; ++I)
		Source.Apply(Update(FString::FromInt(I), TEXT("tool_call")));
	TestEqual(TEXT("Current-turn calls including tombstones have a strict bound"), Source.Cache.Num(), FRuntimeToolTerminalCache::MaxCalls);
	Source.Retire(); TestEqual(TEXT("Close/remove/turn retirement releases all retained cache entries"), Source.Cache.Num(), 0);
	for (const TCHAR* Field : {TEXT("terminal_info"), TEXT("terminal_output_delta"), TEXT("terminal_output")})
	{
		Source.Retire(); Source.Apply(Update(TEXT("call-a"), TEXT("tool_call"))); Source.Apply(ToolActionTest::Terminal(TEXT("call-a"), TEXT("term"), true, Field));
		TestTrue(TEXT("Supported owned metadata variants are admitted without parsing output"), Source.Read(Source.Session, Source.Message, TEXT("call-a"), Current) && Current.State == ERuntimeToolTerminalState::Running);
	}
	Source.Retire(); TestFalse(TEXT("Old message receipt is unavailable after retirement"), Source.Stop(Current));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeToolTerminalControlsTest, "NeoStack.NativeChat.ToolTerminal.OwnedControls", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeToolTerminalControlsTest::RunTest(const FString&)
{
	using namespace ToolActionTest;
	if (!TestTrue(TEXT("Real Slate is available"), FSlateApplication::IsInitialized())) return false;
	auto Source = MakeShared<FSource>(); bool OwnerCurrent = true;
	Source->Apply(Update(TEXT("call-a"), TEXT("tool_call"))); Source->Apply(Embed(TEXT("call-a"), TEXT("terminal-a")));
	auto Widget = BuildNativeToolActionsForTest(Source, Source->Session, Source->Message, TEXT("call-a"), [&] { return OwnerCurrent; });
	auto Button = StaticCastSharedPtr<SButton>(Find(Widget, TEXT("NativeChat.ToolTerminal.Stop")));
	if (!TestTrue(TEXT("Production Stop control exists"), Button.IsValid())) { ShutdownNativeToolActions(Widget); return false; }
	TestTrue(TEXT("Unproven known terminal is explicit and disabled immediately"), Widget->GetVisibility().IsVisible() && !Button->IsEnabled());
	Source->Apply(ToolActionTest::Terminal(TEXT("call-a"), TEXT("terminal-a")));
	TestTrue(TEXT("Owned event enables the real button without a prepass"), Button->IsEnabled());
	const int32 Reads = Source->Reads; Source->Events.Broadcast(TEXT("sibling"));
	TestEqual(TEXT("Sibling events do not read this row's source"), Source->Reads, Reads);
	Button->SimulateClick(); Button->SimulateClick(); TestEqual(TEXT("Real button admits one exact request"), Source->Requests.Num(), 1);
	TestFalse(TEXT("Requested control disables in the same event"), Button->IsEnabled());
	Source->Apply(ToolActionTest::Terminal(TEXT("call-a"), TEXT("terminal-a"), true, TEXT("terminal_exit")));
	TestTrue(TEXT("Exit collapses the actual action without a prepass"), Widget->GetVisibility() == EVisibility::Collapsed);
	Source->Retire(); Source->Lease = FGuid::NewGuid(); Source->Start(); Button->SimulateClick();
	TestEqual(TEXT("Retained button cannot follow a new lease of the same call"), Source->Requests.Num(), 1);
	ShutdownNativeToolActions(Widget);
	auto NewWidget = BuildNativeToolActionsForTest(Source, Source->Session, Source->Message, TEXT("call-a"), [&] { return OwnerCurrent; });
	auto NewButton = StaticCastSharedPtr<SButton>(Find(NewWidget, TEXT("NativeChat.ToolTerminal.Stop")));
	OwnerCurrent = false; NewButton->SimulateClick();
	TestEqual(TEXT("Closed/switched view is checked again at click time before source dispatch"), Source->Requests.Num(), 1);
	const int32 ClosedReads = Source->Reads; Source->Events.Broadcast(Source->Session);
	TestEqual(TEXT("Retired view unsubscribes from future source events"), Source->Reads, ClosedReads);
	TestFalse(TEXT("Retired view owns no wake timer"), NewWidget->HasActiveTimers());
	ShutdownNativeToolActions(NewWidget); return true;
}
}
#endif
