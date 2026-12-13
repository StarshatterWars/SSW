// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "AgentRuntime/RuntimeHostSessionBridge.h"
#include "HAL/PlatformProcess.h"
#include "AgentRuntime/Tests/RuntimeHostWriterTestSupport.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeRuntimeSessionActionsTest,"NeoStack.NativeChat.SessionActions.RuntimeCompletion",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeRuntimeSessionActionsTest::RunTest(const FString&)
{
	// Isolated bridge and real writer-backed pipe exercise the transport callback
	// path without starting a runtime, touching a user chat or using a fake success.
	FRuntimeHostSessionBridge Bridge;
	Bridge.Client=MakeShared<FRuntimeHostClient,ESPMode::ThreadSafe>();
	auto Client=Bridge.Client;
	void* ReadPipe=nullptr;
	if (!TestTrue(TEXT("Create isolated request pipe"),(FRuntimeHostWriter::CreateInputPipe(ReadPipe,Client->StdinWritePipe) && Client->StartWriter()))) return false;
	Client->State=FRuntimeHostClient::EState::Ready;
	Bridge.Sessions.Add(TEXT("target")); Bridge.Sessions.Add(TEXT("sibling"));
	auto& Rejected = Bridge.Sessions.Add(TEXT("rejected-start"));
	Rejected.LastState = EACPClientState::Error; Rejected.LastStateMessage = TEXT("Catalog is unavailable"); Rejected.bStartRejected = true;
	FACPAgentPrompt Unsent; Unsent.Text = TEXT("Keep this draft"); FString Rejection;
	TestFalse(TEXT("Rejected startup cannot accept an orphaned prompt"), Bridge.SendPrompt(TEXT("rejected-start"), Unsent, &Rejection));
	TestEqual(TEXT("Actual startup error survives"), Rejection, FString(TEXT("Catalog is unavailable")));
	TestTrue(TEXT("No orphaned prompt is queued"), Rejected.QueuedPrompts.IsEmpty());
	TestFalse(TEXT("Rejected creation offers reconnect instead of a false live session"), Bridge.HasLiveSession(TEXT("rejected-start")));
	Bridge.Sessions.Remove(TEXT("rejected-start"));

	Bridge.LatestSessionForAgent.Add(TEXT("fixture-agent"),TEXT("target"));
	Bridge.PendingResumeCwd.Add(TEXT("target"),TEXT("fixture"));
	Bridge.PendingPermissionSessions.Add(TEXT("permission"),TEXT("target"));
	FRuntimeHostSessionBridge::FRuntimeChatSummary Chat; Chat.SessionId=TEXT("target"); Bridge.CachedChats.Add(Chat);
	Bridge.CachedChats[0].ProviderSessionId=TEXT("stale-catalog-id");
	Bridge.Sessions.FindChecked(TEXT("target")).ProviderSessionId=TEXT("current-live-id");
	Bridge.Sessions.FindChecked(TEXT("target")).AgentName=TEXT("fixture-agent");
	FString LiveAgent, LiveId;
	TestTrue(TEXT("Live identity exists independently of catalog refresh"),Bridge.GetLiveSessionIdentity(TEXT("target"),LiveAgent,LiveId));
	TestEqual(TEXT("Stale catalog never overrides live provider ID"),LiveId,FString(TEXT("current-live-id")));
	Bridge.Sessions.FindChecked(TEXT("target")).ProviderSessionId.Empty();
	TestTrue(TEXT("Owned session with unknown ID remains authoritative"),Bridge.GetLiveSessionIdentity(TEXT("target"),LiveAgent,LiveId));
	TestTrue(TEXT("Unknown live ID clears prior identity"),LiveId.IsEmpty());
	TestFalse(TEXT("Missing session allows fresh persisted metadata fallback"),Bridge.GetLiveSessionIdentity(TEXT("missing"),LiveAgent,LiveId));
	Bridge.Sessions.FindChecked(TEXT("target")).Usage.ContextUsed=42000;
	Bridge.Sessions.FindChecked(TEXT("target")).Usage.ContextSize=100000;
	const auto* Usage=Bridge.FindSessionUsage(TEXT("target"));
	TestTrue(TEXT("Reopened usage can hydrate from the selected live session"),Usage && Usage->ContextUsed==42000 && Usage->ContextSize==100000);
	TestNull(TEXT("Unknown usage does not copy another session"),Bridge.FindSessionUsage(TEXT("missing")));
	int32 Calls=0, ListChanges=0; bool Succeeded=false; FString Error;
	Bridge.OnChatListUpdated.AddLambda([&] { ++ListChanges; });
	auto Completed=[&](bool Ok,const FString& Message) { ++Calls; Succeeded=Ok; Error=Message; };
	auto Reply=[&](const TCHAR* Id,bool Ok,TSharedRef<FJsonObject> Payload)
	{
		auto Frame=MakeShared<FJsonObject>(); Frame->SetStringField(TEXT("t"),TEXT("response"));
		Frame->SetStringField(TEXT("requestId"),Id); Frame->SetBoolField(TEXT("ok"),Ok);
		Frame->SetObjectField(Ok?TEXT("result"):TEXT("error"),Payload); Client->HandleFrameOnGameThread(Frame);
	};
	TestTrue(TEXT("Delete enqueued"),Bridge.DeleteSessionAsync(TEXT("target"),Completed));
	TestEqual(TEXT("Enqueue is not completion"),Calls,0);
	TestTrue(TEXT("Pending delete keeps chat"),Bridge.HasLiveSession(TEXT("target")));
	NeoStackRuntimeWriterTest::ReadAdmitted(*Client->Writer, ReadPipe);
	auto Failure=MakeShared<FJsonObject>(); Failure->SetStringField(TEXT("message"),TEXT("catalog locked"));
	Reply(TEXT("ue-1"),false,Failure);
	TestEqual(TEXT("One failure completion"),Calls,1); TestFalse(TEXT("Failure is reported"),Succeeded);
	TestEqual(TEXT("Failure detail retained"),Error,FString(TEXT("catalog locked")));
	TestTrue(TEXT("Failed delete preserves permission ownership"),Bridge.PendingPermissionSessions.Contains(TEXT("permission")));
	TestTrue(TEXT("Failed delete preserves chat"),Bridge.HasLiveSession(TEXT("target")));
	TestEqual(TEXT("Failure does not refresh catalog as deleted"),ListChanges,0);
	TestTrue(TEXT("Retry enqueued"),Bridge.DeleteSessionAsync(TEXT("target"),Completed)); NeoStackRuntimeWriterTest::ReadAdmitted(*Client->Writer, ReadPipe);
	auto Deleted=MakeShared<FJsonObject>(); Deleted->SetBoolField(TEXT("deleted"),true);
	Reply(TEXT("ue-2"),true,Deleted);
	TestEqual(TEXT("Retry completion"),Calls,2); TestTrue(TEXT("Server success reported"),Succeeded);
	TestFalse(TEXT("Confirmed deletion removes only target"),Bridge.HasLiveSession(TEXT("target")));
	TestNull(TEXT("Deletion invalidates the usage lookup"),Bridge.FindSessionUsage(TEXT("target")));
	TestTrue(TEXT("Sibling is untouched"),Bridge.HasLiveSession(TEXT("sibling")));
	TestFalse(TEXT("Confirmed deletion clears permission"),Bridge.PendingPermissionSessions.Contains(TEXT("permission")));
	TestEqual(TEXT("Confirmed deletion refreshes cached catalog once"),ListChanges,1);
	TestTrue(TEXT("Target absent from cached catalog"),Bridge.CachedChats.IsEmpty());
	TestFalse(TEXT("Deleted target no longer occupies agent fallback cache"),Bridge.LatestSessionForAgent.Contains(TEXT("fixture-agent")));
	Reply(TEXT("ue-2"),true,MakeShared<FJsonObject>()); TestEqual(TEXT("Duplicate response is inert"),Calls,2);
	int32 PageCalls=0; TSharedPtr<FJsonObject> Page; FString PageError;
	auto Loaded=[&](TSharedPtr<FJsonObject> Value,const FString& Message) { ++PageCalls; Page=Value; PageError=Message; };
	TestTrue(TEXT("Read-only page enqueued"),Bridge.LoadSessionPage(TEXT("saved"),TEXT("cursor-7"),9999,Loaded));
	TSharedPtr<FJsonObject> Request;
	TestTrue(TEXT("Request is valid JSON"),FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(NeoStackRuntimeWriterTest::ReadAdmitted(*Client->Writer, ReadPipe)),Request));
	if (Request)
	{
		const auto Params=Request->GetObjectField(TEXT("params"));
		TestEqual(TEXT("Forward cursor preserved"),Params->GetStringField(TEXT("cursor")),FString(TEXT("cursor-7")));
		TestEqual(TEXT("Page size bounded"),Params->GetIntegerField(TEXT("maxRecords")),256);
	}
	auto Body=MakeShared<FJsonObject>(); Body->SetArrayField(TEXT("records"),{}); Body->SetField(TEXT("nextCursor"),MakeShared<FJsonValueNull>());
	Reply(TEXT("ue-3"),true,Body);
	TestTrue(TEXT("Page returned without replay"),Page==Body); TestFalse(TEXT("Read does not attach a saved session"),Bridge.HasLiveSession(TEXT("saved")));
	Bridge.LoadSessionPage(TEXT("saved"),FString(),10,Loaded); NeoStackRuntimeWriterTest::ReadAdmitted(*Client->Writer, ReadPipe);
	Reply(TEXT("ue-4"),true,MakeShared<FJsonObject>());
	TestFalse(TEXT("Malformed success is rejected"),Page.IsValid()); TestFalse(TEXT("Malformed page has error"),PageError.IsEmpty());
	TestFalse(TEXT("Empty ID rejected before connection"),Bridge.LoadSessionPage(FString(),FString(),10,Loaded));
	TestEqual(TEXT("Each page attempt completes once"),PageCalls,3);
	Bridge.LoadSessionPage(TEXT("saved"),FString(),10,Loaded); NeoStackRuntimeWriterTest::ReadAdmitted(*Client->Writer, ReadPipe);
	auto MissingCursor=MakeShared<FJsonObject>(); MissingCursor->SetArrayField(TEXT("records"),{});
	Reply(TEXT("ue-5"),true,MissingCursor);
	TestFalse(TEXT("Missing continuation cannot silently truncate history"),Page.IsValid());
	Bridge.LoadSessionPage(TEXT("saved"),TEXT("7"),10,Loaded); NeoStackRuntimeWriterTest::ReadAdmitted(*Client->Writer, ReadPipe);
	auto StuckCursor=MakeShared<FJsonObject>(); StuckCursor->SetArrayField(TEXT("records"),{}); StuckCursor->SetStringField(TEXT("nextCursor"),TEXT("7"));
	Reply(TEXT("ue-6"),true,StuckCursor);
	TestFalse(TEXT("Non-advancing continuation rejected"),Page.IsValid());
	Bridge.LoadSessionPage(TEXT("saved"),FString(),10,Loaded); NeoStackRuntimeWriterTest::ReadAdmitted(*Client->Writer, ReadPipe);
	auto InvalidRows=MakeShared<FJsonObject>(); InvalidRows->SetArrayField(TEXT("records"),{MakeShared<FJsonValueNull>()}); InvalidRows->SetField(TEXT("nextCursor"),MakeShared<FJsonValueNull>());
	Reply(TEXT("ue-7"),true,InvalidRows);
	TestFalse(TEXT("Malformed records rejected"),Page.IsValid());
	Bridge.DeleteSessionAsync(TEXT("sibling"),Completed); NeoStackRuntimeWriterTest::ReadAdmitted(*Client->Writer, ReadPipe);
	Reply(TEXT("ue-8"),true,MakeShared<FJsonObject>());
	TestFalse(TEXT("Delete needs actual acknowledgement"),Succeeded);
	TestTrue(TEXT("Malformed acknowledgement preserves live chat"),Bridge.HasLiveSession(TEXT("sibling")));
	Bridge.LoadSessionPage(TEXT("saved"),FString(),10,Loaded); NeoStackRuntimeWriterTest::ReadAdmitted(*Client->Writer, ReadPipe);
	TestEqual(TEXT("Pending page has not completed"),PageCalls,6);
	// A broken pipe reports enqueue failure once and keeps the live chat.
	Client->Writer->StopAndJoin(); Client->Writer.Reset();
	FPlatformProcess::ClosePipe(nullptr,Client->StdinWritePipe); Client->StdinWritePipe=nullptr;
	TestFalse(TEXT("Unsendable deletion is rejected"),Bridge.DeleteSessionAsync(TEXT("sibling"),Completed));
	TestEqual(TEXT("Enqueue failure completes once"),Calls,4); TestTrue(TEXT("Unsent delete preserves sibling"),Bridge.HasLiveSession(TEXT("sibling")));
	Bridge.Shutdown();
	TestEqual(TEXT("Shutdown completes pending page exactly once"),PageCalls,7);
	TestFalse(TEXT("Shutdown reports page failure"),Page.IsValid());
	TestFalse(TEXT("Shutdown reports a reason"),PageError.IsEmpty());
	Reply(TEXT("ue-9"),true,Body); TestEqual(TEXT("Late reply after shutdown is inert"),PageCalls,7);
	FPlatformProcess::ClosePipe(ReadPipe,nullptr);
	return true;
}
#endif
