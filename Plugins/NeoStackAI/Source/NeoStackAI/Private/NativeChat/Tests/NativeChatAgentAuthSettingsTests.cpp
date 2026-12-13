// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatAgentAuthSettings.h"
#include "Misc/AutomationTest.h"
#include "Framework/Application/SlateApplication.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SNullWidget.h"

namespace NeoStackNativeChat
{
namespace
{
TSharedPtr<SWidget> FindAuthWidget(const TSharedRef<SWidget>& Root, FName Tag)
{
	if (Root->GetTag() == Tag) return Root;
	auto* Children = Root->GetChildren();
	for (int32 Index = 0; Index < Children->Num(); ++Index)
		if (auto Found = FindAuthWidget(Children->GetChildAt(Index), Tag)) return Found;
	return nullptr;
}
TSharedPtr<FJsonObject> AuthFixtureStatus(const FString& Agent)
{
	TSharedPtr<FJsonObject> Result;
	FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(TEXT(R"({
		"agentId":"fixture","hostInstanceId":"fixture-host-1",
		"selection":{"available":true,"revision":"fixture-revision-1","methodId":null},
		"evidence":{"source":"saved_chat","sessionId":"fixture-chat","recordSequence":"7","recordTimestampMs":1,
		"historyTruncated":false,"connectionReady":false,"accountState":"unknown","reported":null,
		"methods":[{"id":"api-key","name":"API key","description":"Use a configured key","kind":"agent","executable":true},
		{"id":"account","name":"Account","description":"Use your account","kind":"agent","executable":true},
		{"id":"terminal","name":"Terminal login","description":"Requires a terminal","kind":"terminal","executable":false}]}}
	)")), Result);
	if (Result) Result->SetStringField(TEXT("agentId"), Agent);
	return Result;
}
struct FAuthPanelWire
{
	TArray<FString> Calls;
	TSharedPtr<FJsonObject> Saved;
	NeoStackNativeAgentAuth::FTransport::FCallback SaveCompletion;
	NeoStackNativeAgentAuth::FTransport Transport()
	{
		using namespace NeoStackNativeAgentAuth;
		FTransport Out;
		Out.GetConnection = [] { return FConnection{TEXT("fixture-connection"), true, true, TEXT("C:/fixture/project")}; };
		Out.SendRequest = [this](const FConnection&, const FString& Method, const TSharedPtr<FJsonObject>& Params, FTransport::FCallback Complete)
		{
			Calls.Add(Method);
			if (Method == TEXT("runtime.auth_status")) Complete(true, AuthFixtureStatus(Params->GetStringField(TEXT("agentId"))));
			else { Saved = Params; SaveCompletion = MoveTemp(Complete); }
			return true;
		};
		return Out;
	}
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAgentAuthPresentationTest, "NeoStack.NativeChat.AgentAuth.Presentation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeAgentAuthPresentationTest::RunTest(const FString&)
{
	using namespace NeoStackNativeAgentAuth;
	FSnapshot Snapshot;
	auto View = FormatNativeAgentAuth(Snapshot);
	TestTrue(TEXT("Unread selection is not invented as no saved choice"), View.SavedChoice.ToString().Contains(TEXT("not been read")));
	TestTrue(TEXT("Unknown account is not a signed-out claim"), View.Account.ToString().Contains(TEXT("not been checked")));
	Snapshot.AccountState = EAccountState::Reported; Snapshot.AccountKind = TEXT("none");
	TestTrue(TEXT("Only explicit report states signed out"), FormatNativeAgentAuth(Snapshot).Account.ToString().Contains(TEXT("Signed out")));
	Snapshot.AccountKind = TEXT("account"); Snapshot.AccountLabel = TEXT("Fixture account"); Snapshot.AccountState = EAccountState::Stale;
	View = FormatNativeAgentAuth(Snapshot);
	TestTrue(TEXT("Old identity is labelled stale and not access verification"), View.Account.ToString().Contains(TEXT("out of date")) && View.Account.ToString().Contains(TEXT("not verified")));
	Snapshot.EvidenceSource = EEvidenceSource::SavedChat;
	TestTrue(TEXT("Saved choices require provider revalidation"), FormatNativeAgentAuth(Snapshot).Source.ToString().Contains(TEXT("check the selected method again")));
	Snapshot.bSaveMayHaveCompleted = true;
	TestTrue(TEXT("Timed out or detached save never claims cancellation rolled it back"), FormatNativeAgentAuth(Snapshot).Recovery.ToString().Contains(TEXT("may still finish")));
	Snapshot.State = EState::Unsupported;
	TestTrue(TEXT("Old runtime has explicit recovery"), FormatNativeAgentAuth(Snapshot).Recovery.ToString().Contains(TEXT("Update")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAgentAuthPanelTest, "NeoStack.NativeChat.AgentAuth.PanelOwnership",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeAgentAuthPanelTest::RunTest(const FString&)
{
	using namespace NeoStackNativeAgentAuth;
	if (!TestTrue(TEXT("Slate initialized"), FSlateApplication::IsInitialized())) return false;
	FAuthPanelWire Wire;
	FContext Context{TEXT("C:/fixture/project"), TEXT("fixture-a"), TEXT("fixture-chat"), TEXT("config-1")};
	const auto Operation = FOperation::CreateForTransport(Context, Wire.Transport());
	auto Panel = BuildNativeAgentAuthSettings(Context, Operation);
	TestEqual(TEXT("Opening reads once and starts no provider or authentication"), Wire.Calls.Num(), 1);
	if (!TestEqual(TEXT("Read uses status RPC only"), Wire.Calls[0], FString(TEXT("runtime.auth_status")))) return false;
	TestEqual(TEXT("Valid advertised choices reach the native panel"), Operation->GetSnapshot().Methods.Num(), 3);
	FContext SameProject = Context; SameProject.ProjectDirectory += TEXT("/");
	SetNativeAgentAuthContext(Panel, SameProject);
	TestEqual(TEXT("Normalized project refresh does not repeat a status request"), Wire.Calls.Num(), 1);
	TestFalse(TEXT("No first-item default save"), SaveNativeAgentAuthMethodForTest(Panel));
	TestFalse(TEXT("Unsupported terminal flow cannot be selected"), SelectNativeAgentAuthMethodForTest(Panel, TEXT("terminal")));
	TestTrue(TEXT("Explicit account option selected despite API key first"), SelectNativeAgentAuthMethodForTest(Panel, TEXT("account")));
	TestTrue(TEXT("Explicit choice sends a save"), SaveNativeAgentAuthMethodForTest(Panel));
	if (!TestTrue(TEXT("Save captured without executing provider auth"), Wire.Saved.IsValid() && static_cast<bool>(Wire.SaveCompletion))) return false;
	TestEqual(TEXT("Exact selected method passed"), Wire.Saved->GetStringField(TEXT("methodId")), FString(TEXT("account")));
	TestEqual(TEXT("Original chat retained"), Wire.Saved->GetStringField(TEXT("sessionId")), Context.SessionId);
	TestEqual(TEXT("Owned revision passed"), Wire.Saved->GetStringField(TEXT("expectedRevision")), FString(TEXT("fixture-revision-1")));
	TestFalse(TEXT("Pending save prevents a second write"), SaveNativeAgentAuthMethodForTest(Panel));
	Panel->SlatePrepass(1.0f);
	const auto Cancel = FindAuthWidget(Panel, TEXT("NativeAuth.Cancel"));
	TestTrue(TEXT("Stopping observation stays available during a held save"), Cancel && Cancel->IsEnabled() && Cancel->GetVisibility().IsVisible());
	Context.ProviderId = TEXT("fixture-b"); Context.ConfigurationRevision = TEXT("config-2");
	SetNativeAgentAuthContext(Panel, Context);
	TestEqual(TEXT("Switching agent while write is held is nonblocking"), Operation->GetSnapshot().Context.ProviderId, Context.ProviderId);
	const auto NewState = Operation->GetSnapshot().State;
	auto OldReply = MakeShared<FJsonObject>(); OldReply->SetStringField(TEXT("message"), TEXT("Old provider failure must not replace B"));
	Wire.SaveCompletion(false, OldReply);
	TestEqual(TEXT("Late A reply cannot replace B state"), Operation->GetSnapshot().State, NewState);
	TestFalse(TEXT("Late A message cannot enter B panel"), Operation->GetSnapshot().Message.ToString().Contains(TEXT("Old provider")));
	TestEqual(TEXT("Only read/save/read RPCs; no hidden authenticate or retry"), Wire.Calls.Num(), 3);
	TWeakPtr<SWidget> Weak = Panel;
	ShutdownNativeAgentAuthSettings(Panel);
	Panel = SNullWidget::NullWidget;
	TestFalse(TEXT("Callback ownership does not retain closed widget"), Weak.IsValid());
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAgentAuthContinuationTest, "NeoStack.NativeChat.AgentAuth.SignInContinuation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeAgentAuthContinuationTest::RunTest(const FString&)
{
	using namespace NeoStackNativeAgentAuth;
	if (!TestTrue(TEXT("Slate initialized"), FSlateApplication::IsInitialized())) return false;
	for (int32 Scenario = 0; Scenario < 10; ++Scenario)
	{
		FContext Context{TEXT("C:/fixture/project"), TEXT("fixture-a"), TEXT("fixture-chat"), TEXT("config-1")};
		TWeakPtr<SWidget> CallbackOwner;
		int32 Starts = 0, Reads = 0; bool Current = true, Saved = false;
		FString ConnectionIdentity = TEXT("fixture-connection");
		FString Revision = TEXT("fixture-revision-2");
		FTransport::FCallback CompleteSave;
		FTransport Wire;
		Wire.GetConnection = [&] { return FConnection{ConnectionIdentity, true, true, TEXT("C:/fixture/project")}; };
		Wire.SendRequest = [&](const FConnection&, const FString& Method, const TSharedPtr<FJsonObject>&, FTransport::FCallback Complete)
		{
			if (Method == TEXT("runtime.auth_status"))
			{
				++Reads; auto Reply = AuthFixtureStatus(Context.ProviderId);
				if (Saved)
				{
					const auto Selection = Reply->GetObjectField(TEXT("selection"));
					Selection->SetStringField(TEXT("revision"), Revision);
					Selection->SetStringField(TEXT("methodId"), Scenario == 1 ? TEXT("api-key") : TEXT("account"));
					if (Scenario == 2) Reply->SetStringField(TEXT("hostInstanceId"), TEXT("replacement-host"));
				}
				Complete(true, Reply);
			}
			else CompleteSave = MoveTemp(Complete);
			return true;
		};
		const auto Operation = FOperation::CreateForTransport(Context, MoveTemp(Wire));
		auto Panel = BuildNativeAgentAuthSettings(Context, Operation, [&] { return Current; },
			[&](const FContext& Target, const FString& Method, FString& Error)
			{
				++Starts;
				TestTrue(TEXT("Continuation retains exact original chat and method"), Target == Context && Method == TEXT("account"));
				TestEqual(TEXT("Continuation occurs only after readback"), Reads, Starts + 1);
				if (Scenario == 9) if (const auto Owner = CallbackOwner.Pin()) ShutdownNativeAgentAuthSettings(Owner.ToSharedRef());
				if (Scenario == 8 && Starts == 1) { Error = TEXT("Runtime is busy. Try again."); return false; }
				return true;
			});
		CallbackOwner = Panel;
		TestEqual(TEXT("Opening does not initiate sign-in"), Starts, 0);
		TestTrue(TEXT("Choose advertised account method"), SelectNativeAgentAuthMethodForTest(Panel, TEXT("account")));
		TestTrue(TEXT("Explicit sign-in starts owned save"), SaveNativeAgentAuthMethodForTest(Panel));
		TestEqual(TEXT("Pending save does not start chat"), Starts, 0);
		if (Scenario == 3) Operation->Cancel();
		if (Scenario == 4) Current = false;
		if (Scenario == 6) { auto Other = Context; Other.ConfigurationRevision = TEXT("config-2"); SetNativeAgentAuthContext(Panel, Other); }
		if (Scenario == 7) ConnectionIdentity = TEXT("new-connection");
		Saved = true;
		auto Receipt = MakeShared<FJsonObject>();
		Receipt->SetStringField(TEXT("agentId"), Context.ProviderId);
		Receipt->SetStringField(TEXT("hostInstanceId"), TEXT("fixture-host-1"));
		Receipt->SetBoolField(TEXT("saved"), true); Receipt->SetBoolField(TEXT("authenticationStarted"), false);
		auto Selection = MakeShared<FJsonObject>(); Selection->SetStringField(TEXT("revision"), Revision);
		Selection->SetStringField(TEXT("methodId"), TEXT("account")); Receipt->SetObjectField(TEXT("selection"), Selection);
		CompleteSave(Scenario != 5, Receipt);
		TestEqual(TEXT("Only matching confirmed save/readback starts once"), Starts, Scenario == 0 || Scenario == 8 || Scenario == 9 ? 1 : 0);
		CompleteSave(true, Receipt);
		TestEqual(TEXT("Duplicate completion cannot restart"), Starts, Scenario == 0 || Scenario == 8 || Scenario == 9 ? 1 : 0);
		if (Scenario == 8)
		{
			const auto StatusWidget = FindAuthWidget(Panel, TEXT("NativeAuth.Status"));
			const auto DiagnosticWidget = FindAuthWidget(Panel, TEXT("NativeAuth.Diagnostics"));
			TestTrue(TEXT("Admission refusal has a concise state and retained diagnostic"), StatusWidget && DiagnosticWidget
				&& StaticCastSharedPtr<STextBlock>(StatusWidget)->GetText().ToString() == TEXT("Try again")
				&& StaticCastSharedPtr<STextBlock>(DiagnosticWidget)->GetText().ToString().Contains(TEXT("Runtime is busy")));
			TestTrue(TEXT("Refusal permits an explicit retry of the same method"), SaveNativeAgentAuthMethodForTest(Panel));
			Revision = TEXT("fixture-revision-3"); Selection->SetStringField(TEXT("revision"), Revision);
			CompleteSave(true, Receipt);
			TestEqual(TEXT("Explicit retry continues once after its own readback"), Starts, 2);
			TestFalse(TEXT("Accepted handoff cannot be repeated"), SaveNativeAgentAuthMethodForTest(Panel));
		}
		ShutdownNativeAgentAuthSettings(Panel);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeCodexAuthDefaultTest, "NeoStack.NativeChat.AgentAuth.CodexDirectChoice",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeCodexAuthDefaultTest::RunTest(const FString&)
{
	using namespace NeoStackNativeAgentAuth;
	if (!TestTrue(TEXT("Slate initialized"), FSlateApplication::IsInitialized())) return false;
	for (int32 Scenario = 0; Scenario < 8; ++Scenario)
	{
		FContext Context{TEXT("C:/fixture/project"), TEXT("codex"), TEXT("fixture-chat"), TEXT("config-1")};
		TSharedPtr<FJsonObject> Saved;
		FTransport Wire;
		Wire.GetConnection = [] { return FConnection{TEXT("fixture-connection"), true, true, TEXT("C:/fixture/project")}; };
		Wire.SendRequest = [&](const FConnection&, const FString& Method, const TSharedPtr<FJsonObject>& Params, FTransport::FCallback Complete)
		{
			if (Method == TEXT("runtime.auth_status"))
			{
				auto Reply = AuthFixtureStatus(TEXT("codex"));
				const auto Evidence = Reply->GetObjectField(TEXT("evidence"));
				if (Scenario != 2 && Scenario != 5)
				{
					const auto Methods = Evidence->GetArrayField(TEXT("methods"));
					Methods[1]->AsObject()->SetStringField(TEXT("id"), TEXT("chat-gpt"));
					Methods[1]->AsObject()->SetStringField(TEXT("name"), TEXT("ChatGPT"));
				}
				if (Scenario >= 3) Reply->GetObjectField(TEXT("selection"))->SetStringField(TEXT("methodId"), TEXT("api-key"));
				Complete(true, Reply);
			}
			else Saved = Params;
			return true;
		};
		const auto Operation = FOperation::CreateForTransport(Context, MoveTemp(Wire));
		TFunction<bool(const FContext&, const FString&, FString&)> Continue;
		if (Scenario != 1 && Scenario != 7) Continue = [](const FContext&, const FString&, FString&) { return true; };
		auto Panel = BuildNativeAgentAuthSettings(Context, Operation, {}, MoveTemp(Continue), Scenario >= 4 ? TEXT("chat-gpt") : TEXT(""));
		TestFalse(TEXT("Opening never saves or starts authentication"), Saved.IsValid());
		if (Scenario == 6)
		{
			TestTrue(TEXT("User can override subscription default"), SelectNativeAgentAuthMethodForTest(Panel, TEXT("api-key")));
			Operation->Refresh();
		}
		const auto Label = FindAuthWidget(Panel, TEXT("NativeAuth.PrimaryLabel"));
		if (!TestTrue(TEXT("Shared action retains its text widget"), Label.IsValid())) return false;
		TestEqual(TEXT("Only advertised direct ChatGPT selection gets the named action"),
			StaticCastSharedPtr<STextBlock>(Label)->GetText().ToString(),
			FString(Scenario == 0 || Scenario == 4 ? TEXT("Continue with ChatGPT") : Scenario == 1 || Scenario == 7 ? TEXT("Save choice") : TEXT("Sign in")));
		const bool Accepted = SaveNativeAgentAuthMethodForTest(Panel);
		TestEqual(TEXT("Only executable direct or saved sign-in choices proceed"), Accepted, Scenario == 0 || (Scenario >= 3 && Scenario <= 6));
		if (Saved) TestEqual(TEXT("Explicit subscription intent overrides saved choice once, without inventing methods"), Saved->GetStringField(TEXT("methodId")),
			FString(Scenario == 0 || Scenario == 4 ? TEXT("chat-gpt") : TEXT("api-key")));
		ShutdownNativeAgentAuthSettings(Panel);
	}
	return true;
}
}
#endif
