// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "MCPServer.h"
#include "MCPProtocol.h"
#include "MCPToolTimeoutScheduler.h"
#include "NeoStackAIModule.h"
#include "EntitlementClient.h"
#include "Tools/NeoStackToolRegistry.h"
#include "HttpServerRequest.h"
#include "HttpServerResponse.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace
{
TSharedRef<FJsonObject> ToolUseClientParams(const FString& Name, const FString& Version = TEXT("1.2.3"))
{
	const auto P = MakeShared<FJsonObject>(), C = MakeShared<FJsonObject>();
	C->SetStringField(TEXT("name"), Name); C->SetStringField(TEXT("version"), Version);
	P->SetObjectField(TEXT("clientInfo"), C); P->SetStringField(TEXT("protocolVersion"), TEXT("2025-03-26")); return P;
}
TSharedRef<FJsonObject> ToolUseCallParams(const FString& Name)
{
	const auto P = MakeShared<FJsonObject>(); P->SetStringField(TEXT("name"), Name);
	P->SetObjectField(TEXT("arguments"), MakeShared<FJsonObject>()); return P;
}
FHttpServerRequest ToolUseHttpRequest(const FString& Method, const TSharedRef<FJsonObject>& Params, const FString& Session = {})
{
	const auto J = MakeShared<FJsonObject>(); J->SetStringField(TEXT("jsonrpc"), TEXT("2.0"));
	J->SetStringField(TEXT("id"), TEXT("caller-supplied-id-not-retained")); J->SetStringField(TEXT("method"), Method); J->SetObjectField(TEXT("params"), Params);
	FString Json; FJsonSerializer::Serialize(J, TJsonWriterFactory<>::Create(&Json)); const FTCHARToUTF8 Bytes(*Json);
	FHttpServerRequest R; R.Verb = EHttpServerRequestVerbs::VERB_POST; R.Headers.Add(TEXT("Content-Type"), {TEXT("application/json")});
	R.Headers.Add(TEXT("Accept"), {TEXT("application/json")}); if (!Session.IsEmpty()) R.Headers.Add(TEXT("MCP-Session-Id"), {Session});
	R.Body.Append(reinterpret_cast<const uint8*>(Bytes.Get()), Bytes.Length()); return R;
}
TSharedPtr<FJsonObject> ToolUseReadResponse(const FHttpServerResponse& Response)
{
	const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Response.Body.GetData()), Response.Body.Num());
	TSharedPtr<FJsonObject> Result; FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString(Text.Length(), Text.Get())), Result); return Result;
}
FString ToolUseResponseSession(const FHttpServerResponse& Response)
{
	for (const auto& H : Response.Headers) if (H.Key.Equals(TEXT("MCP-Session-Id"), ESearchCase::IgnoreCase) && H.Value.Num() == 1) return H.Value[0];
	return {};
}
class FToolUseFixture final : public FNeoStackToolBase
{
public:
	explicit FToolUseFixture(FString InName) : Name(MoveTemp(InName)) {}
	FString GetName() const override { return Name; }
	FString GetDescription() const override { return TEXT("Owned MCP observation fixture."); }
	TSharedPtr<FJsonObject> GetInputSchema() const override { return MakeShared<FJsonObject>(); }
	bool IsReadOnly() const override { return true; }
	bool IsSynchronous() const override { return false; }
	void ExecuteWithHandle(const FGuid& Id, const TSharedPtr<FJsonObject>& P, const FResultCallback& C) override
	{ Handle.Id = Id; Execute(P, C); }
	void Execute(const TSharedPtr<FJsonObject>&, const FResultCallback& C) override { Current = C; Late = C; if (Inline) Finish(FToolResult::Ok(TEXT("inline"))); }
	void Cancel() override { ++Cancels; Finish(FToolResult::Cancelled()); }
	void Finish(const FToolResult& R) { auto C = MoveTemp(Current); if (C) C(R); }
	void DeliverLate() { if (Late) Late(FToolResult::Ok(TEXT("late"))); }
	FString Name; FNeoStackToolHandle Handle; FResultCallback Current, Late; int32 Cancels = 0; bool Inline = false;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMCPToolUseContextTest, "NeoStack.MCP.ToolUse.ContextAndBounds", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMCPToolUseContextTest::RunTest(const FString&)
{
	const FString Session = TEXT("ABCDEF1234567890ABCDEF1234567890");
	const auto Params = ToolUseClientParams(TEXT("Peer-A"));
	const auto Captured = FMCPServer::MakeStreamableToolUseContext(Session, Params);
	TestTrue(TEXT("Only exact reported initialize fields form client context"), Captured.bClientInfoReported && Captured.ClientName.Equals(TEXT("Peer-A"), ESearchCase::CaseSensitive) && Captured.ClientVersion == TEXT("1.2.3") && Captured.SessionId == Session);
	Params->GetObjectField(TEXT("clientInfo"))->SetStringField(TEXT("name"), TEXT("Peer-B"));
	TestTrue(TEXT("Captured identity owns its values independently of initialize JSON"), Captured.ClientName.Equals(TEXT("Peer-A"), ESearchCase::CaseSensitive));
	for (const FString& Name : TArray<FString>{FString(), FString::ChrN(129, TEXT('x')), FString::ChrN(32768, TEXT('x')), TEXT("Peer\nforged")})
	{
		const auto Rejected = FMCPServer::MakeStreamableToolUseContext(Session, ToolUseClientParams(Name));
		TestTrue(TEXT("Empty, oversized and control-bearing identity stays unattributed without truncation"), !Rejected.bClientInfoReported && Rejected.ClientName.IsEmpty() && Rejected.ClientVersion.IsEmpty());
	}
	const auto Typed = ToolUseClientParams(TEXT("Peer")); Typed->GetObjectField(TEXT("clientInfo"))->SetNumberField(TEXT("version"), 3);
	TestFalse(TEXT("Numeric version cannot be coerced into reported identity"), FMCPServer::MakeStreamableToolUseContext(Session, Typed).bClientInfoReported);
	TestTrue(TEXT("Maximum bounded identity is retained exactly"), FMCPServer::MakeStreamableToolUseContext(Session, ToolUseClientParams(FString::ChrN(128, TEXT('x')))).ClientName.Len() == 128);
	TestTrue(TEXT("Unvalidated legacy query IDs cannot become transport identity"), FMCPServer::MakeStreamableToolUseContext(TEXT("arbitrary-session"), ToolUseClientParams(TEXT("Peer"))).SessionId.IsEmpty());

	FMCPServer Server; // never Start(): no route, port, auth, provider or client
	Server.StreamableToolUseContexts.Add(Session, Captured);
	TestTrue(TEXT("Exact server-issued session captures its reported peer"), Server.CaptureStreamableToolUseContext(Session).bClientInfoReported);
	TestTrue(TEXT("Case-insensitive map alias is not accepted as exact attribution"), Server.CaptureStreamableToolUseContext(Session.ToLower()).SessionId.IsEmpty());
	for (int32 I = Server.StreamableToolUseContexts.Num(); I < 256; ++I)
	{
		const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
		Server.StreamableToolUseContexts.Add(Id, FMCPServer::MakeStreamableToolUseContext(Id, ToolUseClientParams(TEXT("Peer"))));
	}
	FString OverflowSession;
	Server.HandleStreamableHTTPRequest(ToolUseHttpRequest(TEXT("initialize"), ToolUseClientParams(TEXT("Overflow-peer"))), [&](TUniquePtr<FHttpServerResponse>&& R) { OverflowSession = ToolUseResponseSession(*R); });
	TestTrue(TEXT("Observation context capacity does not reject protocol initialization"), !OverflowSession.IsEmpty() && Server.StreamableSessions.Contains(OverflowSession));
	TestTrue(TEXT("Attribution retention is capped independently at 256 contexts"), Server.StreamableToolUseContexts.Num() == 256 && !Server.CaptureStreamableToolUseContext(OverflowSession).bClientInfoReported);
	Server.OnToolUseObserved.AddLambda([](const FMCPToolUseObservation&) {});
	TArray<FGuid> Ids;
	for (int32 I = 0; I < 257; ++I) { Ids.Add(FGuid::NewGuid()); Server.BeginToolUse(Ids.Last(), TEXT("owned-tool"), Captured, false); }
	TestTrue(TEXT("Pending observation records are capped across ordinary and task work"), Server.ToolUseRequests.Num() == 256 && !Server.ToolUseRequests.Contains(Ids.Last()));
	Server.ToolUseRequests.Remove(Ids[0]); Server.BeginToolUse(Ids.Last(), TEXT("owned-tool"), Captured, true);
	TestTrue(TEXT("Released observation capacity can admit a task without new storage"), Server.ToolUseRequests.Num() == 256 && Server.ToolUseRequests.FindChecked(Ids.Last()).bNegotiatedTask);
	Server.Stop();
	TestTrue(TEXT("Stop retires observation and context ownership even for an isolated unstarted server"), Server.ToolUseRequests.IsEmpty() && Server.StreamableToolUseContexts.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMCPToolUseCompletionTest, "NeoStack.MCP.ToolUse.CompletionOwnership", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMCPToolUseCompletionTest::RunTest(const FString&)
{
	if (!TestTrue(TEXT("Actual registry execution is available without changing auth"), FEntitlementClient::Get().IsEntitled())) return false;
	auto& Registry = FNeoStackToolRegistry::Get(); const FString Owner = TEXT("mcp-use-") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const auto Tool = MakeShared<FToolUseFixture>(Owner); const auto Registration = Registry.RegisterOwned(Owner, Tool);
	ON_SCOPE_EXIT { Registry.Unregister(Registration.RegistrationId); };
	const auto Params = ToolUseCallParams(Tool->Name); FGuid PreviousGeneration;
	AddExpectedMessagePlain(TEXT("[AIK] Tool '") + Tool->Name + TEXT("' failed: owned failure"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessagePlain(TEXT("[AIK] Tool '") + Tool->Name + TEXT("' failed: Tool execution was cancelled."), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 3);
	AddExpectedMessagePlain(TEXT("MCPServer: [TIMEOUT] Tool '") + Tool->Name + TEXT("' timed out"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	{
		FMCPServer Server; FString Session; int32 Replies = 0; TArray<FMCPToolUseObservation> Uses;
		Server.HandleStreamableHTTPRequest(ToolUseHttpRequest(TEXT("initialize"), ToolUseClientParams(TEXT("Established-peer"))),
			[&](TUniquePtr<FHttpServerResponse>&& R) { Session = ToolUseResponseSession(*R); });
		TestTrue(TEXT("Initialize retains bounded identity before an observer subscribes"),
			!Session.IsEmpty() && Server.CaptureStreamableToolUseContext(Session).bClientInfoReported);
		const auto Submit = [&]
		{
			Server.HandleStreamableHTTPRequest(ToolUseHttpRequest(TEXT("tools/call"), Params, Session),
				[&](TUniquePtr<FHttpServerResponse>&& R)
				{
					++Replies; const auto Json = ToolUseReadResponse(*R);
					TestTrue(TEXT("Unobserved ordinary work still returns its actual successful result"),
						Json && Json->HasTypedField<EJson::Object>(TEXT("result")) && !Json->GetObjectField(TEXT("result"))->HasField(TEXT("isError")));
				});
		};
		Submit();
		TestTrue(TEXT("No-listener ordinary admission retains no observation or sequence"), Server.ToolUseRequests.IsEmpty() && Server.ToolUseSequence == 0);
		Tool->Finish(FToolResult::Ok(TEXT("unobserved"))); Tool->DeliverLate();
		TestTrue(TEXT("No-listener ordinary completion replies once without observation work"), Replies == 1 && Server.ToolUseRequests.IsEmpty() && Server.ToolUseSequence == 0);
		Submit(); Server.OnToolUseObserved.AddLambda([&](const FMCPToolUseObservation& Use) { Uses.Add(Use); });
		Tool->Finish(FToolResult::Ok(TEXT("admitted before subscription"))); Tool->DeliverLate();
		TestTrue(TEXT("Subscribing mid-flight does not invent ordinary admission evidence"), Replies == 2 && Uses.IsEmpty() && Server.ToolUseRequests.IsEmpty() && Server.ToolUseSequence == 0);
		Submit(); Tool->Finish(FToolResult::Ok(TEXT("observed")));
		TestTrue(TEXT("Later subscribed work uses the original session without reinitializing it"), Replies == 3 && Uses.Num() == 1
			&& Uses[0].Context.SessionId.Equals(Session, ESearchCase::CaseSensitive)
			&& Uses[0].Context.ClientName.Equals(TEXT("Established-peer"), ESearchCase::CaseSensitive)
			&& Uses[0].AdmissionSequence == 1 && Uses[0].CompletionSequence == 2);
	}
	{
		FMCPServer Server; TArray<FMCPToolUseObservation> Uses; int32 Replies = 0, ImageResults = 0;
		Server.OnToolUseObserved.AddLambda([&](const FMCPToolUseObservation& Use) { TestTrue(TEXT("Observation is delivered on GT"), IsInGameThread()); Uses.Add(Use); });
		Server.OnToolExecuted.AddLambda([&](const FString& Name, bool Success, const FMCPToolResult& R) { ++ImageResults; TestTrue(TEXT("Original image consumer receives the unchanged image result"), Name == Tool->Name && Success && R.Images.Num() == 1); });
		FString SessionA, SessionB;
		Server.HandleStreamableHTTPRequest(ToolUseHttpRequest(TEXT("initialize"), ToolUseClientParams(TEXT("Peer-A"))), [&](TUniquePtr<FHttpServerResponse>&& R) { SessionA = ToolUseResponseSession(*R); });
		Server.HandleStreamableHTTPRequest(ToolUseHttpRequest(TEXT("tools/call"), Params, SessionA), [&](TUniquePtr<FHttpServerResponse>&&) { ++Replies; });
		Server.HandleStreamableHTTPRequest(ToolUseHttpRequest(TEXT("initialize"), ToolUseClientParams(TEXT("Peer-B"))), [&](TUniquePtr<FHttpServerResponse>&& R) { SessionB = ToolUseResponseSession(*R); });
		FHttpServerRequest Delete; Delete.Headers.Add(TEXT("MCP-Session-Id"), {SessionA});
		Server.HandleStreamableHTTPDelete(Delete, [](TUniquePtr<FHttpServerResponse>&&) {});
		Tool->Finish(FToolResult::Ok(TEXT("Image-free result, never copied to observation"))); Tool->DeliverLate();
		if (!TestTrue(TEXT("Ordinary image-free success publishes exactly once and replies once"), Uses.Num() == 1 && Replies == 1 && ImageResults == 0)) return false;
		TestTrue(TEXT("Completion keeps original session/client identity after a second initialization and old-session deletion"), Uses[0].Context.SessionId.Equals(SessionA, ESearchCase::CaseSensitive) && Uses[0].Context.ClientName.Equals(TEXT("Peer-A"), ESearchCase::CaseSensitive) && !Uses[0].Context.SessionId.Equals(SessionB, ESearchCase::CaseSensitive));
		const auto* Module = FModuleManager::GetModulePtr<FNeoStackAIModule>(TEXT("NeoStackAI")); FGuid Instance;
		TestTrue(TEXT("Editor identity comes from the actual module, independent of request fields"), Module && FGuid::Parse(Module->GetProjectDiscoveryInstanceId(), Instance) && Uses[0].EditorInstanceId == Instance);
		FString Project = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()); FPaths::NormalizeDirectoryName(Project); FPaths::CollapseRelativeDirectories(Project);
		TestTrue(TEXT("Canonical project is the editor's owned project directory"), Uses[0].CanonicalProject.Equals(Project, ESearchCase::CaseSensitive));
		PreviousGeneration = Uses[0].ServerGeneration;
		TestTrue(TEXT("Server request and generation are valid and completion follows admission"), Uses[0].RequestId.IsValid() && Uses[0].ServerGeneration.IsValid() && Uses[0].ServerGeneration == Server.GetToolUseGeneration() && Uses[0].AdmissionSequence > 0 && Uses[0].CompletionSequence > Uses[0].AdmissionSequence && !Uses[0].bNegotiatedTask);
		const FHttpResultCallback Reply = [&](TUniquePtr<FHttpServerResponse>&&) { ++Replies; };
		Server.HandleToolsCallAsync(MakeShared<FJsonValueNumber>(1), Params, Reply); Tool->Finish(FToolResult::Fail(TEXT("owned failure"))); Tool->DeliverLate();
		TestEqual(TEXT("Failure and its late success cannot publish success"), Uses.Num(), 1);
		Server.HandleToolsCallAsync(MakeShared<FJsonValueNumber>(2), Params, Reply);
		TestTrue(TEXT("Cancellation targets the actual handle delivered to the in-flight tool"), Tool->Handle.IsValid() && Registry.IsHandleInFlight(Tool->Handle));
		const int32 CancelsBefore = Tool->Cancels;
		Registry.CancelExecute(Tool->Handle); Tool->DeliverLate();
		TestTrue(TEXT("Actual tool cancellation ran once and retired its registry handle"), Tool->Cancels == CancelsBefore + 1 && !Registry.IsHandleInFlight(Tool->Handle));
		TestEqual(TEXT("Cancellation and its late success cannot publish"), Uses.Num(), 1);
		Server.ToolTimeoutSecondsForTest = 0.005;
		Server.HandleToolsCallAsync(MakeShared<FJsonValueNumber>(3), Params, Reply);
		const double Deadline = FPlatformTime::Seconds() + 3;
		while (!Server.ToolTimeouts->GetReadyCount() && FPlatformTime::Seconds() < Deadline) FPlatformProcess::Sleep(0.001f);
		TestEqual(TEXT("Actual deadline worker owns one expired response"), Server.ToolTimeouts->GetReadyCount(), 1);
		Server.ToolTimeouts->DrainReady(); Tool->DeliverLate(); Server.ToolTimeoutSecondsForTest.Reset();
		TestEqual(TEXT("Timeout cancellation and stale tool success never publish"), Uses.Num(), 1);
		TestTrue(TEXT("Negative settlements release bounded observation ownership"), Server.ToolUseRequests.IsEmpty());
		Server.HandleToolsCallAsync(MakeShared<FJsonValueNumber>(4), Params, Reply); Tool->Finish(FToolResult::OkWithImage(TEXT("original"), TEXT("fixture-bytes"), TEXT("image/png"), 1, 1));
		TestTrue(TEXT("Image consumers remain independent of the new success event"), ImageResults == 1 && Uses.Num() == 2 && Uses[1].RequestId != Uses[0].RequestId && Uses[1].AdmissionSequence > Uses[0].CompletionSequence);
		auto Legacy = ToolUseHttpRequest(TEXT("tools/call"), Params); Legacy.QueryParams.Add(TEXT("sessionId"), TEXT("unvalidated-legacy-query"));
		Server.HandleMessageRequest(Legacy, Reply); Tool->Finish(FToolResult::Ok(TEXT("legacy")));
		TestTrue(TEXT("Legacy success is explicit about its unattributed query session"), Uses.Num() == 3 && Uses.Last().Context.Transport == EMCPToolUseTransport::LegacySSE && Uses.Last().Context.SessionId.IsEmpty() && !Uses.Last().Context.bClientInfoReported);
		Server.HandleToolsCallAsync(MakeShared<FJsonValueNumber>(5), Params, Reply); const int32 BeforeStop = Replies; Server.Stop(); Tool->DeliverLate();
		TestTrue(TEXT("Stop suppresses pending/late observations and replies"), Uses.Num() == 3 && Replies == BeforeStop && Server.ToolUseRequests.IsEmpty());
	}
	{
		FMCPServer Server; int32 Uses = 0, Replies = 0;
		Server.OnToolUseObserved.AddLambda([&](const FMCPToolUseObservation&) { ++Uses; });
		Server.OnToolExecuted.AddLambda([&](const FString&, bool, const FMCPToolResult&) { Server.Stop(); });
		Server.HandleToolsCallAsync(MakeShared<FJsonValueNumber>(6), Params, [&](TUniquePtr<FHttpServerResponse>&&) { ++Replies; });
		Tool->Finish(FToolResult::OkWithImage(TEXT("owned"), TEXT("fixture"), TEXT("image/png"), 1, 1));
		TestTrue(TEXT("Reentrant image-consumer Stop wins before success observation"), Uses == 0 && Replies == 0);
	}
	{
		FMCPServer Server; int32 Uses = 0, Replies = 0;
		Server.OnToolUseObserved.AddLambda([&](const FMCPToolUseObservation& O) { ++Uses; TestTrue(TEXT("A new server cannot share the stopped observer generation"), O.ServerGeneration != PreviousGeneration); Server.Stop(); Tool->DeliverLate(); });
		Server.HandleToolsCallAsync(MakeShared<FJsonValueNumber>(7), Params, [&](TUniquePtr<FHttpServerResponse>&&) { ++Replies; }); Tool->Finish(FToolResult::Ok(TEXT("owned")));
		TestTrue(TEXT("Observer reentry cannot publish twice or reply after Stop"), Uses == 1 && Replies == 0 && Server.ToolUseRequests.IsEmpty());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMCPToolUseTasksTest, "NeoStack.MCP.ToolUse.NegotiatedTasks", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMCPToolUseTasksTest::RunTest(const FString&)
{
	if (!TestTrue(TEXT("Actual registry execution is available without changing auth"), FEntitlementClient::Get().IsEntitled())) return false;
	auto& Registry = FNeoStackToolRegistry::Get(); const FString Owner = TEXT("mcp-task-use-") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const auto Tool = MakeShared<FToolUseFixture>(Owner); const auto Registration = Registry.RegisterOwned(Owner, Tool);
	ON_SCOPE_EXIT { Registry.Unregister(Registration.RegistrationId); };
	const auto Params = ToolUseCallParams(Tool->Name), Meta = MakeShared<FJsonObject>(), Caps = MakeShared<FJsonObject>(), Extensions = MakeShared<FJsonObject>();
	Extensions->SetObjectField(UE::NeoStack::MCP::TasksExtensionId, MakeShared<FJsonObject>()); Caps->SetObjectField(TEXT("extensions"), Extensions);
	Meta->SetObjectField(UE::NeoStack::MCP::ClientCapabilitiesMetaKey, Caps); Meta->SetStringField(UE::NeoStack::MCP::ProtocolVersionMetaKey, UE::NeoStack::MCP::ModernProtocolVersion);
	Meta->SetObjectField(TEXT("clientInfo"), ToolUseClientParams(TEXT("untrusted-argument-peer"))->GetObjectField(TEXT("clientInfo"))); Params->SetObjectField(TEXT("_meta"), Meta);
	const auto Request = MakeShared<FJsonObject>(); Request->SetStringField(TEXT("jsonrpc"), TEXT("2.0")); Request->SetStringField(TEXT("method"), TEXT("tools/call")); Request->SetNumberField(TEXT("id"), 1); Request->SetObjectField(TEXT("params"), Params);
	AddExpectedMessagePlain(TEXT("[AIK] Tool '") + Tool->Name + TEXT("' failed: owned task failure"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessagePlain(TEXT("[AIK] Tool '") + Tool->Name + TEXT("' failed: Tool execution was cancelled."), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 3);
	{
		FMCPServer Unobserved; int32 Replies = 0, Uses = 0; FString CurrentTask;
		const auto SubmitUnobserved = [&]
		{
			CurrentTask.Empty();
			Unobserved.HandleModernHTTPRequest(Request, [&](TUniquePtr<FHttpServerResponse>&& R)
			{
				++Replies; const auto Json = ToolUseReadResponse(*R);
				if (Json && Json->HasTypedField<EJson::Object>(TEXT("result"))) Json->GetObjectField(TEXT("result"))->TryGetStringField(TEXT("taskId"), CurrentTask);
			}, false);
		};
		const auto CheckCompleted = [&]
		{
			const auto Lookup = MakeShared<FJsonObject>(); Lookup->SetStringField(TEXT("taskId"), CurrentTask);
			const auto Reply = Unobserved.HandleModernTaskMethod(TEXT("tasks/get"), MakeShared<FJsonValueNumber>(10), Lookup);
			const auto Result = Reply && Reply->HasTypedField<EJson::Object>(TEXT("result")) ? Reply->GetObjectField(TEXT("result")) : TSharedPtr<FJsonObject>();
			FString Status;
			TestTrue(TEXT("Unobserved negotiated task preserves its completed result for the client"), Result && Result->TryGetStringField(TEXT("status"), Status)
				&& Status == TEXT("completed") && Result->HasTypedField<EJson::Object>(TEXT("result")) && !Result->GetObjectField(TEXT("result"))->HasField(TEXT("isError")));
		};
		SubmitUnobserved();
		TestTrue(TEXT("No-listener task admission acknowledges without retaining observation metadata"), !CurrentTask.IsEmpty() && Replies == 1 && Unobserved.ToolUseRequests.IsEmpty() && Unobserved.ToolUseSequence == 0);
		Tool->Finish(FToolResult::Ok(TEXT("unobserved task"))); Tool->DeliverLate(); CheckCompleted();
		SubmitUnobserved(); Unobserved.OnToolUseObserved.AddLambda([&](const FMCPToolUseObservation&) { ++Uses; });
		Tool->Finish(FToolResult::Ok(TEXT("task admitted before subscription"))); Tool->DeliverLate(); CheckCompleted();
		TestTrue(TEXT("Subscribing mid-flight cannot manufacture task admission evidence"), Replies == 2 && Uses == 0 && Unobserved.ToolUseRequests.IsEmpty() && Unobserved.ToolUseSequence == 0);
		SubmitUnobserved(); Tool->Finish(FToolResult::Ok(TEXT("observed task"))); CheckCompleted();
		TestTrue(TEXT("Later task admission is observed exactly once after subscription"), Replies == 3 && Uses == 1 && Unobserved.ToolUseRequests.IsEmpty() && Unobserved.ToolUseSequence == 2);
	}
	FMCPServer Server; TArray<FMCPToolUseObservation> Uses; int32 Replies = 0; FString TaskId;
	Server.OnToolUseObserved.AddLambda([&](const FMCPToolUseObservation& O) { Uses.Add(O); });
	const auto Submit = [&]
	{
		TaskId.Empty(); Server.HandleModernHTTPRequest(Request, [&](TUniquePtr<FHttpServerResponse>&& R)
		{ ++Replies; const auto J = ToolUseReadResponse(*R); if (J && J->HasTypedField<EJson::Object>(TEXT("result"))) J->GetObjectField(TEXT("result"))->TryGetStringField(TEXT("taskId"), TaskId); }, false);
	};
	Submit(); TestTrue(TEXT("Negotiated async task acknowledges before completion, without success evidence"), !TaskId.IsEmpty() && Uses.IsEmpty() && Replies == 1);
	Tool->Finish(FToolResult::Ok(TEXT("done"))); Tool->DeliverLate();
	if (!TestEqual(TEXT("Completed negotiated task publishes exactly once"), Uses.Num(), 1)) return false;
	TestTrue(TEXT("Stateless metadata is explicitly unattributed, never inferred from arbitrary clientInfo"), Uses[0].bNegotiatedTask && Uses[0].Context.Transport == EMCPToolUseTransport::StatelessHTTP && !Uses[0].Context.bClientInfoReported && Uses[0].Context.SessionId.IsEmpty() && Uses[0].Context.ClientName.IsEmpty());
	Extensions->RemoveField(UE::NeoStack::MCP::TasksExtensionId); Submit(); Tool->Finish(FToolResult::Ok(TEXT("ordinary modern")));
	TestTrue(TEXT("Non-negotiated modern completion is also explicitly unattributed"), Uses.Num() == 2 && !Uses.Last().bNegotiatedTask && Uses.Last().Context.Transport == EMCPToolUseTransport::StatelessHTTP && !Uses.Last().Context.bClientInfoReported);
	Extensions->SetObjectField(UE::NeoStack::MCP::TasksExtensionId, MakeShared<FJsonObject>());
	Submit(); Tool->Finish(FToolResult::Fail(TEXT("owned task failure"))); Tool->DeliverLate(); TestEqual(TEXT("Task failure stays negative"), Uses.Num(), 2);
	Submit(); const auto Cancel = MakeShared<FJsonObject>(); Cancel->SetStringField(TEXT("taskId"), TaskId);
	Server.HandleModernTaskMethod(TEXT("tasks/cancel"), MakeShared<FJsonValueNumber>(2), Cancel); Tool->DeliverLate(); TestEqual(TEXT("Cancelled task cannot publish late success"), Uses.Num(), 2);
	Submit(); Server.PruneExpiredTasks(FDateTime::UtcNow() + FTimespan::FromHours(2)); Tool->DeliverLate(); TestEqual(TEXT("Expired task cannot publish late success"), Uses.Num(), 2);
	Tool->Inline = true; Submit(); Tool->Inline = false;
	TestTrue(TEXT("Inline task completion still publishes once and returns its immediate result"), Uses.Num() == 3 && TaskId.IsEmpty());
	Submit(); const int32 BeforeStop = Replies; Server.Stop(); Tool->DeliverLate();
	TestTrue(TEXT("Task Stop cancels pending ownership without another reply or success"), Uses.Num() == 3 && Replies == BeforeStop && Server.ToolUseRequests.IsEmpty());
	{
		FMCPServer ImageServer; int32 ImageUses = 0, Images = 0;
		ImageServer.OnToolUseObserved.AddLambda([&](const FMCPToolUseObservation&) { ++ImageUses; });
		ImageServer.OnToolExecuted.AddLambda([&](const FString&, bool, const FMCPToolResult& R) { Images += R.Images.Num(); ImageServer.Stop(); });
		ImageServer.HandleModernToolsCallAsTask(MakeShared<FJsonValueNumber>(8), Params, [](TUniquePtr<FHttpServerResponse>&&) {}, false);
		Tool->Finish(FToolResult::OkWithImage(TEXT("owned"), TEXT("fixture"), TEXT("image/png"), 1, 1));
		TestTrue(TEXT("Task image consumers are preserved and may retire observation before publication"), Images == 1 && ImageUses == 0 && ImageServer.ToolUseRequests.IsEmpty());
	}
	{
		FMCPServer InlineServer; int32 InlineUses = 0, InlineReplies = 0;
		InlineServer.OnToolUseObserved.AddLambda([&](const FMCPToolUseObservation&) { ++InlineUses; InlineServer.Stop(); });
		Tool->Inline = true;
		InlineServer.HandleModernToolsCallAsTask(MakeShared<FJsonValueNumber>(9), Params, [&](TUniquePtr<FHttpServerResponse>&&) { ++InlineReplies; }, false);
		Tool->Inline = false; Tool->DeliverLate();
		TestTrue(TEXT("Inline task observer Stop retains the existing no-late-acknowledgement behavior"), InlineUses == 1 && InlineReplies == 0 && InlineServer.ToolUseRequests.IsEmpty());
	}
	return true;
}
#endif
