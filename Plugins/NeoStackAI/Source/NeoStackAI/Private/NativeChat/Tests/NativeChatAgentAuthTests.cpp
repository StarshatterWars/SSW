// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatAgentAuth.h"
#include "AgentRuntime/RuntimeHostClient.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
TSharedPtr<FJsonObject> Status()
{
	TSharedPtr<FJsonObject> Out;
	FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(TEXT(R"({
		"agentId":"codex","hostInstanceId":"fixture-host",
		"selection":{"available":true,"revision":"fixture:codex:0","methodId":null},
		"evidence":{"source":"current_connection","connectionGeneration":"1","connectionReady":true,
		"accountState":"reported","reportRevision":"2","lastReportRejected":false,"methodsError":null,
		"reported":{"kind":"account","label":"Fixture account","detail":null,
		"account":{"email":"fixture@example.test","organization":null,"plan":"Fixture plan"}},
		"methods":[{"id":"api-key","name":"API key","description":null,"kind":"environment_variable","executable":false},
		{"id":"chat-gpt","name":"Account","description":"Use your account","kind":"agent","executable":true},
		{"id":"terminal","name":"Terminal","description":null,"kind":"terminal","executable":false}]}}
	)")), Out);
	return Out;
}

TSharedPtr<FJsonObject> SavedStatus()
{
	auto Out = Status();
	auto Evidence = Out->GetObjectField(TEXT("evidence"));
	Evidence->SetStringField(TEXT("source"), TEXT("saved_chat"));
	Evidence->SetStringField(TEXT("sessionId"), TEXT("chat-a"));
	Evidence->SetStringField(TEXT("recordSequence"), TEXT("0"));
	Evidence->SetNumberField(TEXT("recordTimestampMs"), 0);
	Evidence->SetBoolField(TEXT("historyTruncated"), true);
	Evidence->SetBoolField(TEXT("connectionReady"), false);
	Evidence->SetStringField(TEXT("accountState"), TEXT("unknown"));
	Evidence->SetField(TEXT("reported"), MakeShared<FJsonValueNull>());
	return Out;
}

TSharedPtr<FJsonObject> Receipt(const TOptional<FString>& Method = FString(TEXT("chat-gpt")))
{
	auto Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("agentId"), TEXT("codex")); Out->SetStringField(TEXT("hostInstanceId"), TEXT("fixture-host"));
	Out->SetBoolField(TEXT("saved"), true); Out->SetBoolField(TEXT("authenticationStarted"), false);
	auto Selection = MakeShared<FJsonObject>(); Selection->SetStringField(TEXT("revision"), TEXT("fixture:codex:1"));
	if (Method.IsSet()) Selection->SetStringField(TEXT("methodId"), Method.GetValue());
	else Selection->SetField(TEXT("methodId"), MakeShared<FJsonValueNull>());
	Out->SetObjectField(TEXT("selection"), Selection);
	return Out;
}

struct FWire : TSharedFromThis<FWire>
{
	struct FRequest
	{
		FString Method;
		TSharedPtr<FJsonObject> Params;
		NeoStackNativeAgentAuth::FTransport::FCallback Callback;
	};
	NeoStackNativeAgentAuth::FConnection Connection{TEXT("fixture-connection"), true, true, TEXT("C:/fixture/project")};
	TArray<FRequest> Pending;
	TArray<FString> Sent;
	bool bRefuse = false;
	bool bInlineError = false;
	NeoStackNativeAgentAuth::FTransport Transport()
	{
		using namespace NeoStackNativeAgentAuth;
		FTransport Out;
		const auto Self = AsShared();
		Out.GetConnection = [Self] { return Self->Connection; };
		Out.SendRequest = [Self](const FConnection&, const FString& Method, const TSharedPtr<FJsonObject>& Params, FTransport::FCallback Callback)
		{
			if (Self->bInlineError)
			{
				auto Error = MakeShared<FJsonObject>(); Error->SetStringField(TEXT("code"), TEXT("NOT_CONNECTED"));
				Callback(false, Error); return false;
			}
			if (Self->bRefuse) return false;
			Self->Sent.Add(Method);
			Self->Pending.Add({Method, Params, MoveTemp(Callback)});
			return true;
		};
		return Out;
	}
	TSharedRef<NeoStackNativeAgentAuth::FOperation> Operation()
	{ return NeoStackNativeAgentAuth::FOperation::CreateForTransport({Connection.ProjectDirectory, TEXT("codex"), TEXT("chat-a"), TEXT("config-a")}, Transport()); }
	void Reply(TSharedPtr<FJsonObject> Payload, bool bOk = true, int32 Index = 0)
	{
		FRequest Request = MoveTemp(Pending[Index]);
		Pending.RemoveAt(Index);
		Request.Callback(bOk, MoveTemp(Payload));
	}
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAgentAuthStatusTest, "NeoStack.NativeChat.AgentAuth.StatusBoundaries",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeAgentAuthStatusTest::RunTest(const FString&)
{
	using namespace NeoStackNativeAgentAuth;
	auto Wire = MakeShared<FWire>(); auto Op = Wire->Operation();
	TestEqual(TEXT("Construction never connects or reads"), Wire->Sent.Num(), 0);
	TestTrue(TEXT("Explicit refresh admitted"), Op->Refresh());
	TestTrue(TEXT("Pending prevents overlapping read"), !Op->Refresh() && Wire->Pending.Num() == 1);
	TestTrue(TEXT("Only exact agent/session passed"), Wire->Pending[0].Method == TEXT("runtime.auth_status")
		&& Wire->Pending[0].Params->GetStringField(TEXT("agentId")) == TEXT("codex")
		&& Wire->Pending[0].Params->GetStringField(TEXT("sessionId")) == TEXT("chat-a"));
	Wire->Reply(Status());
	TestTrue(TEXT("Typed advertised methods and accepted account report retained"), Op->GetSnapshot().Methods.Num() == 3
		&& Op->GetSnapshot().AccountState == EAccountState::Reported && Op->GetSnapshot().bCanSave);
	TestTrue(TEXT("Freshness is scoped to host and agent connection"), Op->GetSnapshot().HostInstanceId == TEXT("fixture-host")
		&& Op->GetSnapshot().ConnectionGeneration == TEXT("1") && Op->GetSnapshot().ReportRevision == TEXT("2")
		&& Op->GetSnapshot().ObservedAtSeconds > 0);
	TestFalse(TEXT("API-key-first is not implicitly selected"), Op->GetSnapshot().SelectedMethodId.IsSet());
	Op->Refresh(); auto Stale = Status();
	Stale->GetObjectField(TEXT("evidence"))->SetBoolField(TEXT("lastReportRejected"), true);
	Stale->GetObjectField(TEXT("evidence"))->SetStringField(TEXT("accountState"), TEXT("stale"));
	Wire->Reply(Stale);
	TestTrue(TEXT("Retained report after malformed newer report is explicitly stale"), Op->GetSnapshot().AccountState == EAccountState::Stale
		&& Op->GetSnapshot().bLastReportRejected && Op->GetSnapshot().AccountLabel == TEXT("Fixture account"));
	Op->Refresh(); Wire->Reply(SavedStatus());
	TestTrue(TEXT("Saved chat choices and zero-based first record are supported without account claim"), Op->GetSnapshot().State == EState::Ready
		&& Op->GetSnapshot().EvidenceSource == EEvidenceSource::SavedChat && Op->GetSnapshot().SavedRecordSequence == TEXT("0")
		&& Op->GetSnapshot().AccountState == EAccountState::Unknown && Op->GetSnapshot().bHistoryTruncated);
	Op->Refresh(); auto Unavailable = Status();
	auto Selection = Unavailable->GetObjectField(TEXT("selection")); Selection->SetBoolField(TEXT("available"), false);
	Selection->SetField(TEXT("revision"), MakeShared<FJsonValueNull>()); Selection->SetField(TEXT("methodId"), MakeShared<FJsonValueNull>());
	Selection->SetStringField(TEXT("error"), TEXT("PRIVATE_PATH must not appear in the UI"));
	Wire->Reply(Unavailable);
	TestTrue(TEXT("Unavailable selection is separate from an automatic choice and never leaks raw errors"), !Op->GetSnapshot().bSelectionAvailable
		&& !Op->GetSnapshot().bCanSave && !Op->GetSnapshot().Message.ToString().Contains(TEXT("PRIVATE_PATH")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAgentAuthValidationTest, "NeoStack.NativeChat.AgentAuth.StrictResponseValidation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeAgentAuthValidationTest::RunTest(const FString&)
{
	using namespace NeoStackNativeAgentAuth;
	using FMutation = TFunction<void(TSharedPtr<FJsonObject>)>;
	TArray<FMutation> Bad;
	Bad.Add([](auto P) { P->SetStringField(TEXT("agentId"), TEXT("CODEX")); });
	Bad.Add([](auto P) { P->RemoveField(TEXT("hostInstanceId")); });
	Bad.Add([](auto P) { P->GetObjectField(TEXT("selection"))->RemoveField(TEXT("methodId")); });
	Bad.Add([](auto P) { P->GetObjectField(TEXT("selection"))->SetStringField(TEXT("available"), TEXT("true")); });
	Bad.Add([](auto P) { P->GetObjectField(TEXT("selection"))->SetStringField(TEXT("revision"), FString::ChrN(513, TEXT('x'))); });
	Bad.Add([](auto P) { P->GetObjectField(TEXT("evidence"))->SetStringField(TEXT("connectionGeneration"), TEXT("18446744073709551616")); });
	Bad.Add([](auto P) { P->GetObjectField(TEXT("evidence"))->SetNumberField(TEXT("reportRevision"), 2); });
	Bad.Add([](auto P) { P->GetObjectField(TEXT("evidence"))->SetStringField(TEXT("accountState"), TEXT("stale")); });
	Bad.Add([](auto P) { P->GetObjectField(TEXT("evidence"))->SetBoolField(TEXT("connectionReady"), false); });
	Bad.Add([](auto P) { P->GetObjectField(TEXT("evidence"))->SetStringField(TEXT("methodsError"), TEXT("failed")); });
	Bad.Add([](auto P) { P->GetObjectField(TEXT("evidence"))->GetArrayField(TEXT("methods"))[0]->AsObject()->SetBoolField(TEXT("executable"), true); });
	Bad.Add([](auto P) { P->GetObjectField(TEXT("evidence"))->GetArrayField(TEXT("methods"))[1]->AsObject()->SetBoolField(TEXT("executable"), false); });
	Bad.Add([](auto P) { P->GetObjectField(TEXT("evidence"))->GetArrayField(TEXT("methods"))[2]->AsObject()->SetStringField(TEXT("kind"), TEXT("unsupported"));
		P->GetObjectField(TEXT("evidence"))->GetArrayField(TEXT("methods"))[2]->AsObject()->SetBoolField(TEXT("executable"), true); });
	Bad.Add([](auto P) { P->GetObjectField(TEXT("evidence"))->GetArrayField(TEXT("methods"))[1]->AsObject()->SetStringField(TEXT("id"), TEXT("api-key")); });
	Bad.Add([](auto P) { P->GetObjectField(TEXT("evidence"))->GetArrayField(TEXT("methods"))[1]->AsObject()->SetStringField(TEXT("id"), TEXT(" chat-gpt")); });
	Bad.Add([](auto P) { P->GetObjectField(TEXT("evidence"))->GetArrayField(TEXT("methods"))[1]->AsObject()->SetStringField(TEXT("description"), TEXT("hidden\nline")); });
	Bad.Add([](auto P) { P->GetObjectField(TEXT("evidence"))->GetArrayField(TEXT("methods"))[1]->AsObject()->SetStringField(TEXT("description"), FString::ChrN(100000, TEXT('x'))); });
	Bad.Add([](auto P) { auto E = P->GetObjectField(TEXT("evidence")); auto Rows = E->GetArrayField(TEXT("methods"));
		// TArray::Add must not receive a reference into its own storage.
		const TSharedPtr<FJsonValue> Duplicate = Rows[0];
		while (Rows.Num() <= 32) Rows.Add(Duplicate); E->SetArrayField(TEXT("methods"), Rows); });
	for (int32 I = 0; I < Bad.Num(); ++I)
	{
		auto Wire = MakeShared<FWire>(); auto Op = Wire->Operation(); Op->Refresh(); auto P = Status(); Bad[I](P); Wire->Reply(P);
		TestTrue(*FString::Printf(TEXT("Malformed status %d publishes no partial choices/account/revision"), I),
			Op->GetSnapshot().State == EState::Rejected && Op->GetSnapshot().Methods.IsEmpty()
			&& Op->GetSnapshot().SelectionRevision.IsEmpty() && Op->GetSnapshot().AccountState == EAccountState::Unknown && !Op->GetSnapshot().bCanSave);
	}
	{
		auto Wire = MakeShared<FWire>(); auto Op = Wire->Operation(); Op->Refresh(); auto P = SavedStatus();
		P->GetObjectField(TEXT("evidence"))->SetStringField(TEXT("sessionId"), TEXT("chat-b")); Wire->Reply(P);
		TestTrue(TEXT("A saved advertisement from another chat is refused"), Op->GetSnapshot().State == EState::Rejected);
	}
	{
		auto Wire = MakeShared<FWire>(); auto Op = Wire->Operation(); Op->Refresh(); auto P = Status();
		auto Method = P->GetObjectField(TEXT("evidence"))->GetArrayField(TEXT("methods"))[1]->AsObject();
		Method->SetStringField(TEXT("description"), FString::ChrN(1024, TCHAR(0x00e9))); Wire->Reply(P);
		TestTrue(TEXT("Exact 2048 UTF-8 byte description is accepted"), Op->GetSnapshot().State == EState::Ready);
		Op->Refresh(); P = Status(); P->GetObjectField(TEXT("evidence"))->GetArrayField(TEXT("methods"))[1]->AsObject()
			->SetStringField(TEXT("description"), FString::ChrN(1025, TCHAR(0x00e9))); Wire->Reply(P);
		TestTrue(TEXT("UTF-8 byte limit is not mistaken for TCHAR count"), Op->GetSnapshot().State == EState::Rejected);
	}
	{
		// The chat passes Unreal's project path with a trailing slash; the operation
		// stores it canonical. Sign-in must still see the same chat.
		FContext Editor{TEXT("C:/Fixture/Project/"), TEXT("claude-code"), TEXT("chat-a"), TEXT("rev-1")};
		FContext Canonical{TEXT("C:/Fixture/Project"), TEXT("claude-code"), TEXT("chat-a"), TEXT("rev-1")};
		TestTrue(TEXT("A trailing slash is the same project"), Editor == Canonical && Canonical == Editor);
		FContext Other = Canonical; Other.ProjectDirectory = TEXT("C:/Fixture/Other");
		TestFalse(TEXT("A different project is not the same chat"), Editor == Other);
		const auto Operation = FOperation::Create(Editor);
		TestTrue(TEXT("The operation's canonical context still matches its owner"), Operation->GetSnapshot().Context == Editor);
	}
	{
		// The runtime runs terminal sign-ins (Claude's `auth login`) when their arguments allow it.
		auto Wire = MakeShared<FWire>(); auto Op = Wire->Operation(); Op->Refresh(); auto P = Status();
		P->GetObjectField(TEXT("evidence"))->GetArrayField(TEXT("methods"))[2]->AsObject()->SetBoolField(TEXT("executable"), true);
		Wire->Reply(P);
		const auto* Terminal = Op->GetSnapshot().Methods.FindByPredicate([](const FMethod& Method) { return Method.Id == TEXT("terminal"); });
		TestTrue(TEXT("A runnable terminal method is accepted"), Op->GetSnapshot().State == EState::Ready
			&& Terminal && Terminal->Kind == EMethodKind::Terminal && Terminal->bExecutable);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAgentAuthSelectionTest, "NeoStack.NativeChat.AgentAuth.SelectionReceipts",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeAgentAuthSelectionTest::RunTest(const FString&)
{
	using namespace NeoStackNativeAgentAuth;
	auto Wire = MakeShared<FWire>(); auto Op = Wire->Operation();
	TestFalse(TEXT("Saving requires observed owned settings"), Op->Save(FString(TEXT("chat-gpt"))));
	Op->Refresh(); Wire->Reply(Status());
	TestFalse(TEXT("Environment flow is not advertised as implemented"), Op->Save(FString(TEXT("api-key"))));
	TestFalse(TEXT("Terminal flow cannot be selected"), Op->Save(FString(TEXT("terminal"))));
	TestFalse(TEXT("Missing/case-changed explicit method refuses without RPC"), Op->Save(FString(TEXT("CHAT-GPT"))));
	TestEqual(TEXT("Refused choices did not start a provider or send a save"), Wire->Sent.Num(), 1);
	TestTrue(TEXT("Explicit supported account saves despite API-key-first list"), Op->Save(FString(TEXT("chat-gpt"))));
	TestTrue(TEXT("CAS and exact nullable choice are sent"), Wire->Pending[0].Method == TEXT("runtime.auth_select")
		&& Wire->Pending[0].Params->GetStringField(TEXT("expectedRevision")) == TEXT("fixture:codex:0")
		&& Wire->Pending[0].Params->GetStringField(TEXT("methodId")) == TEXT("chat-gpt"));
	const double ObservedBeforeSave = Op->GetSnapshot().ObservedAtSeconds;
	Wire->Reply(Receipt());
	TestTrue(TEXT("Exact receipt confirms selection but never refreshes account evidence"), Op->GetSnapshot().State == EState::Ready
		&& Op->GetSnapshot().SelectedMethodId.Get(FString()) == TEXT("chat-gpt") && Op->GetSnapshot().SelectionRevision == TEXT("fixture:codex:1")
		&& Op->GetSnapshot().ObservedAtSeconds == ObservedBeforeSave && !Op->GetSnapshot().bSaveMayHaveCompleted);
	TestTrue(TEXT("Explicit clear is admitted"), Op->Save({}));
	TestTrue(TEXT("Clear writes JSON null, not missing/empty string"), Wire->Pending[0].Params->TryGetField(TEXT("methodId"))->Type == EJson::Null);
	auto Clear = Receipt({}); Clear->GetObjectField(TEXT("selection"))->SetStringField(TEXT("revision"), TEXT("fixture:codex:2"));
	Wire->Reply(Clear);
	TestTrue(TEXT("Confirmed automatic selection retains valid revision"), !Op->GetSnapshot().SelectedMethodId.IsSet() && Op->GetSnapshot().bSelectionAvailable);
	for (int32 I = 0; I < 7; ++I)
	{
		Op->Refresh(); Wire->Reply(Status()); Op->Save(FString(TEXT("chat-gpt"))); auto Wrong = Receipt();
		if (I == 0) Wrong->SetStringField(TEXT("agentId"), TEXT("other"));
		if (I == 1) Wrong->SetStringField(TEXT("hostInstanceId"), TEXT("other-host"));
		if (I == 2) Wrong->GetObjectField(TEXT("selection"))->SetStringField(TEXT("methodId"), TEXT("api-key"));
		if (I == 3) Wrong->GetObjectField(TEXT("selection"))->SetStringField(TEXT("revision"), TEXT("fixture:codex:0"));
		if (I == 4) Wrong->SetBoolField(TEXT("authenticationStarted"), true);
		if (I == 5) Wrong->SetStringField(TEXT("saved"), TEXT("true"));
		if (I == 6) Wrong->GetObjectField(TEXT("selection"))->RemoveField(TEXT("methodId"));
		Wire->Reply(Wrong);
		TestTrue(*FString::Printf(TEXT("Wrong receipt %d is unconfirmed and cannot authorize another save"), I),
			Op->GetSnapshot().State == EState::Unconfirmed && Op->GetSnapshot().bSaveMayHaveCompleted && !Op->GetSnapshot().bCanSave);
	}
	Op->Refresh(); Wire->Reply(Status()); Op->Save(FString(TEXT("chat-gpt")));
	auto Conflict = MakeShared<FJsonObject>(); Conflict->SetStringField(TEXT("code"), TEXT("AUTH_REVISION_CONFLICT"));
	Conflict->SetStringField(TEXT("message"), TEXT("PRIVATE_TOKEN must not be shown")); Wire->Reply(Conflict, false);
	TestTrue(TEXT("CAS conflict demands refresh, displays safe owned message, and does not claim save"), Op->GetSnapshot().State == EState::Rejected
		&& !Op->GetSnapshot().bCanSave && !Op->GetSnapshot().bSaveMayHaveCompleted && !Op->GetSnapshot().Message.ToString().Contains(TEXT("PRIVATE_TOKEN")));
	Op->Refresh(); Wire->Reply(Status()); Op->Save(FString(TEXT("chat-gpt")));
	auto Busy = MakeShared<FJsonObject>(); Busy->SetStringField(TEXT("code"), TEXT("RUNTIME_BUSY")); Wire->Reply(Busy, false);
	TestTrue(TEXT("Known pre-admission queue refusal is definitive and described as busy"), Op->GetSnapshot().State == EState::Rejected
		&& !Op->GetSnapshot().bSaveMayHaveCompleted && Op->GetSnapshot().Message.ToString().Contains(TEXT("queue is full")));
	Op->Refresh(); Wire->Reply(Status());
	TOptional<FString> Draft(TEXT("chat-gpt"));
	const auto DraftHandle = Op->OnChanged.AddLambda([&] { if (Op->GetSnapshot().State == EState::Saving) Draft = FString(TEXT("api-key")); });
	TestTrue(TEXT("Caller draft may change reentrantly after pending publication"), Op->Save(Draft));
	TestTrue(TEXT("Request owns original choice before notifying listeners"), Draft.GetValue() == TEXT("api-key")
		&& Wire->Pending[0].Params->GetStringField(TEXT("methodId")) == TEXT("chat-gpt"));
	Wire->Reply(Receipt()); Op->OnChanged.Remove(DraftHandle);
	TestTrue(TEXT("Receipt validates owned original choice, not mutated draft"), Op->GetSnapshot().State == EState::Ready
		&& Op->GetSnapshot().SelectedMethodId.Get(FString()) == TEXT("chat-gpt"));
	for (const auto& Method : Wire->Sent) TestTrue(TEXT("Only read/select RPCs issued"), Method == TEXT("runtime.auth_status") || Method == TEXT("runtime.auth_select"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAgentAuthOwnershipTest, "NeoStack.NativeChat.AgentAuth.AsyncOwnership",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeAgentAuthOwnershipTest::RunTest(const FString&)
{
	using namespace NeoStackNativeAgentAuth;
	auto Wire = MakeShared<FWire>(); auto Op = Wire->Operation();
	Wire->Connection.bReady = false;
	TestFalse(TEXT("Disconnected read is unavailable without starting host"), Op->Refresh());
	Wire->Connection.bReady = true; Wire->Connection.bSupportsAuthSelection = false;
	TestFalse(TEXT("Legacy runtime gets no speculative auth RPC"), Op->Refresh());
	TestTrue(TEXT("Legacy capability state is explicit"), Op->GetSnapshot().State == EState::Unsupported && Wire->Sent.IsEmpty());
	Wire->Connection.bSupportsAuthSelection = true; Wire->Connection.ProjectDirectory = TEXT("C:/another/project");
	TestFalse(TEXT("Current host cannot be used for a different project"), Op->Refresh());
	Wire->Connection.ProjectDirectory = TEXT("C:/fixture/project");
	Op->Refresh();
	FContext NewContext = Op->GetSnapshot().Context; NewContext.ConfigurationRevision = TEXT("config-b");
	Op->SetContext(NewContext); Wire->Reply(Status());
	TestTrue(TEXT("Old configuration response cannot publish"), Op->GetSnapshot().State == EState::Idle && Op->GetSnapshot().Methods.IsEmpty());
	Op->Refresh(); NewContext.SessionId = TEXT("chat-b"); Op->SetContext(NewContext); Wire->Reply(Status());
	TestTrue(TEXT("Old session response cannot publish"), Op->GetSnapshot().State == EState::Idle);
	Op->Refresh(); Wire->Connection.Identity = TEXT("replacement-connection"); Wire->Reply(Status());
	TestTrue(TEXT("Same provider on replacement/reconnected host cannot accept old response"), Op->GetSnapshot().State == EState::Unavailable);
	Op->Refresh(); Wire->Reply(Status());
	Op->Save(FString(TEXT("chat-gpt"))); Op->Poll(1.e100);
	TestTrue(TEXT("Timeout never claims a persisted save was undone"), Op->GetSnapshot().State == EState::Unconfirmed && Op->GetSnapshot().bSaveMayHaveCompleted);
	Wire->Reply(Receipt());
	TestTrue(TEXT("Late successful save cannot overwrite timeout"), Op->GetSnapshot().State == EState::Unconfirmed);
	Op->Refresh(); Wire->Reply(Status()); Op->Save(FString(TEXT("chat-gpt"))); Op->Cancel(); Wire->Reply(Receipt());
	TestTrue(TEXT("Stopping observation preserves uncertainty and discards late save"), Op->GetSnapshot().State == EState::Unconfirmed);
	Op->Refresh(); Wire->Reply(Status()); Wire->Connection.bReady = false; Op->Poll(0);
	TestTrue(TEXT("Connection death removes previously displayed account evidence"), Op->GetSnapshot().AccountState == EAccountState::Unknown
		&& Op->GetSnapshot().AccountLabel.IsEmpty() && !Op->GetSnapshot().bCanSave);
	Wire->Connection.bReady = true; Wire->bInlineError = true;
	TestFalse(TEXT("Inline error is safe with pending state already installed"), Op->Refresh());
	TestFalse(TEXT("Inline failure never leaves spinner pending"), Op->GetSnapshot().IsPending());
	Wire->bInlineError = false; Wire->bRefuse = true;
	TestFalse(TEXT("Admission refusal without callback also clears pending"), Op->Refresh());
	TestFalse(TEXT("Admission refusal cannot hang"), Op->GetSnapshot().IsPending());
	Wire->bRefuse = false;
	const int32 Before = Wire->Sent.Num();
	const auto Handle = Op->OnChanged.AddLambda([&] { if (Op->GetSnapshot().State == EState::Loading) Op->Cancel(); });
	TestFalse(TEXT("Reentrant observer cancellation prevents send"), Op->Refresh());
	TestEqual(TEXT("No request after reentrant cancel"), Wire->Sent.Num(), Before); Op->OnChanged.Remove(Handle);
	{
		TSharedPtr<FOperation> Closing = Wire->Operation(); Closing->Refresh(); TWeakPtr<FOperation> Weak = Closing;
		Closing.Reset(); TestFalse(TEXT("Outstanding callback does not retain operation/widget"), Weak.IsValid()); Wire->Reply(Status());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAgentAuthRuntimeTest, "NeoStack.NativeChat.AgentAuth.RuntimeCapability",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeAgentAuthRuntimeTest::RunTest(const FString&)
{
	using namespace NeoStackNativeAgentAuth;
	// Actual hello parser on an unconnected fixture-owned client. No process,
	// singleton, personal state, provider or network is touched.
	auto Client = MakeShared<FRuntimeHostClient, ESPMode::ThreadSafe>();
	auto Hello = [&](const TSharedPtr<FJsonValue>& Version)
	{
		Client->State = FRuntimeHostClient::EState::AwaitingHello;
		auto Frame = MakeShared<FJsonObject>(); Frame->SetStringField(TEXT("t"), TEXT("hello"));
		Frame->SetNumberField(TEXT("protocolVersion"), 1); Frame->SetStringField(TEXT("runtimeVersion"), TEXT("auth-fixture"));
		auto Cap = MakeShared<FJsonObject>(); if (Version) Cap->SetField(TEXT("authSelectionVersion"), Version);
		Frame->SetObjectField(TEXT("capabilities"), Cap); Client->HandleFrameOnGameThread(Frame);
	};
	Hello(nullptr); TestFalse(TEXT("Missing capability stays legacy"), Client->SupportsAuthSelection());
	Hello(MakeShared<FJsonValueString>(TEXT("1"))); TestFalse(TEXT("String version not coerced"), Client->SupportsAuthSelection());
	Hello(MakeShared<FJsonValueBoolean>(true)); TestFalse(TEXT("Boolean version not coerced"), Client->SupportsAuthSelection());
	Hello(MakeShared<FJsonValueNumber>(1.5)); TestFalse(TEXT("Unknown numeric version refused"), Client->SupportsAuthSelection());
	Hello(MakeShared<FJsonValueNumber>(1));
	TestTrue(TEXT("Exact capability recognized"), Client->SupportsAuthSelection() && Client->IsReady());
	const FString First = Client->GetConnectionIdentity();
	Hello(MakeShared<FJsonValueNumber>(1));
	TestTrue(TEXT("Same object gets a new identity for every accepted connection"), !First.IsEmpty() && First != Client->GetConnectionIdentity());
	Client->Disconnect();
	TestFalse(TEXT("Cleanup clears auth support and readiness"), Client->SupportsAuthSelection() || Client->IsReady());
	return true;
}
#endif
