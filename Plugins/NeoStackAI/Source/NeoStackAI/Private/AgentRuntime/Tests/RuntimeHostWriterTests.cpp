// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "AgentRuntime/RuntimeHostClient.h"
#include "AgentRuntime/Tests/RuntimeHostWriterTestSupport.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Policies/CondensedJsonPrintPolicy.h"

namespace RuntimeHostWriterTestsPrivate
{
using FWriter = FRuntimeHostWriter;
TArray<uint8> Bytes(const FString& Text)
{
	FTCHARToUTF8 Utf8(*Text); TArray<uint8> Result;
	Result.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length()); return Result;
}
TArray<uint8> LargeFrame()
{
	TArray<uint8> Result; Result.Init(static_cast<uint8>('x'), FWriter::MaxFrameBytes);
	Result.Last() = '\n'; return Result;
}
struct FPipeFixture
{
	void* Read = nullptr; void* Write = nullptr;
	FWriter Writer;
	explicit FPipeFixture(FWriter::FLimits Limits = {}) : Writer(Limits) {}
	bool Start() { return FWriter::CreateInputPipe(Read, Write) && Writer.Start(Write); }
	~FPipeFixture() { Writer.StopAndJoin(); FPlatformProcess::ClosePipe(Read, Write); }
};
} // namespace RuntimeHostWriterTestsPrivate

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRuntimeHostWriterBoundsTest, "NeoStack.NativeChat.RuntimeWriter.BoundsAndBlockedStop",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRuntimeHostWriterBoundsTest::RunTest(const FString&)
{
	using namespace RuntimeHostWriterTestsPrivate;
	using namespace NeoStackRuntimeWriterTest;
	for (bool ByteLimit : {false, true})
	{
		FWriter::FLimits Limits; Limits.Frames = ByteLimit ? 8 : 2;
		Limits.Bytes = ByteLimit ? FWriter::MaxFrameBytes + 2 : NeoStackRuntimeWire::MaxQueuedWriteBytes;
		FPipeFixture Pipe(Limits);
		if (!TestTrue(TEXT("Create actual interruptible input pipe"), Pipe.Start())) return false;
		const double Deadline = FPlatformTime::Seconds() + 30;
		TestTrue(TEXT("First frame admitted"), Pipe.Writer.Enqueue(LargeFrame(), Deadline) == FWriter::EAdmission::Accepted);
		if (!TestTrue(TEXT("Unread real pipe reaches OS backpressure"), WaitUntil([&] { return Pipe.Writer.GetSnapshot().bBackpressured; }))) return false;
		TestTrue(TEXT("Second frame admitted behind active write"), Pipe.Writer.Enqueue(Bytes(TEXT("y\n")), Deadline) == FWriter::EAdmission::Accepted);
		auto Rejected = Bytes(TEXT("z\n")); const double Started = FPlatformTime::Seconds();
		TestTrue(TEXT("Active plus queued frames enforce independent count/byte caps"), Pipe.Writer.Enqueue(MoveTemp(Rejected), Deadline) == FWriter::EAdmission::Full);
		TestTrue(TEXT("Backpressure rejection does not wait for child"), FPlatformTime::Seconds() - Started < 0.25);
		TestEqual(TEXT("Rejected input remains caller-owned"), Rejected.Num(), 2);
		const auto Snapshot = Pipe.Writer.GetSnapshot();
		TestEqual(TEXT("Active frame counts against frame limit"), Snapshot.OutstandingFrames, 2);
		TestEqual(TEXT("Active frame counts against byte limit"), Snapshot.OutstandingBytes, static_cast<int64>(FWriter::MaxFrameBytes + 2));
		const double StopStarted = FPlatformTime::Seconds(); Pipe.Writer.StopAndJoin();
		TestTrue(TEXT("Stop joins an actually blocked write without reading or closing its peer"), FPlatformTime::Seconds() - StopStarted < 1.0);
		TestTrue(TEXT("Repeated stop is harmless"), Pipe.Writer.GetSnapshot().OutstandingFrames == 0 && Pipe.Writer.GetSnapshot().OutstandingBytes == 0);
		Pipe.Writer.StopAndJoin();
		TestTrue(TEXT("Stopped owner refuses reuse"), Pipe.Writer.Enqueue(Bytes(TEXT("later\n")), Deadline) == FWriter::EAdmission::Closed && !Pipe.Writer.Start(Pipe.Write));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRuntimeHostWriterOrderingTest, "NeoStack.NativeChat.RuntimeWriter.ExactBytesAndOrdering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRuntimeHostWriterOrderingTest::RunTest(const FString&)
{
	using namespace RuntimeHostWriterTestsPrivate;
	using namespace NeoStackRuntimeWriterTest;
	FPipeFixture Pipe;
	if (!TestTrue(TEXT("Real input pipe"), Pipe.Start())) return false;
	FString Expected;
	for (int32 Index = 0; Index < 100; ++Index)
	{
		const FString Frame = FString::Printf(TEXT("{\"id\":%d,\"text\":\"Grüße 日本語 🚀\"}\n"), Index);
		Expected += Frame;
		TestTrue(TEXT("Ordered frame admitted"), Pipe.Writer.Enqueue(Bytes(Frame), FPlatformTime::Seconds() + 10) == FWriter::EAdmission::Accepted);
	}
	const FString Actual = ReadAdmitted(Pipe.Writer, Pipe.Read);
	TestEqual(TEXT("Actual OS bytes retain order, UTF-8, and exactly one newline per frame"), Actual, Expected);
	TestEqual(TEXT("Successful drain releases accounting"), Pipe.Writer.GetSnapshot().OutstandingFrames, 0);
	auto TooLarge = LargeFrame(); TooLarge.Add('\n');
	TestTrue(TEXT("One byte beyond wire limit refused before mutation"), Pipe.Writer.Enqueue(MoveTemp(TooLarge), FPlatformTime::Seconds() + 10) == FWriter::EAdmission::TooLarge);
	TestTrue(TEXT("Expired admission is definitely unsent"), Pipe.Writer.Enqueue(Bytes(TEXT("expired\n")), FPlatformTime::Seconds() - 1) == FWriter::EAdmission::InvalidDeadline);
	TestTrue(TEXT("Refused frames produce no trailing wire bytes"), ReadAdmitted(Pipe.Writer, Pipe.Read).IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRuntimeHostWriterFailureTest, "NeoStack.NativeChat.RuntimeWriter.DeadlineAndBrokenPipe",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRuntimeHostWriterFailureTest::RunTest(const FString&)
{
	using namespace RuntimeHostWriterTestsPrivate;
	using namespace NeoStackRuntimeWriterTest;
	{
		FPipeFixture Pipe;
		if (!TestTrue(TEXT("Real deadline pipe"), Pipe.Start())) return false;
		const double Deadline = FPlatformTime::Seconds() + 0.75;
		TestTrue(TEXT("Large write admitted before deadline"), Pipe.Writer.Enqueue(LargeFrame(), Deadline) == FWriter::EAdmission::Accepted);
		TestTrue(TEXT("Later frame admitted to the same stream"), Pipe.Writer.Enqueue(Bytes(TEXT("MUST_NOT_FOLLOW\n")), Deadline + 10) == FWriter::EAdmission::Accepted);
		TestTrue(TEXT("Deadline interrupts real full pipe"), WaitUntil([&] { return Pipe.Writer.GetSnapshot().Failure == FWriter::EFailure::DeadlineExpired; }));
		TestTrue(TEXT("A poisoned stream cannot accept retry"), Pipe.Writer.Enqueue(Bytes(TEXT("retry\n")), Deadline + 10) == FWriter::EAdmission::Closed);
		Pipe.Writer.StopAndJoin();
		TArray<uint8> Actual; FPlatformProcess::ReadPipeToArray(Pipe.Read, Actual);
		TestTrue(TEXT("No next frame after partial deadline (only original prefix may exist)"), Actual.Num() < FWriter::MaxFrameBytes && !Actual.Contains(static_cast<uint8>('M')));
	}
	{
		FPipeFixture Pipe;
		if (!TestTrue(TEXT("Real queued-expiry pipe"), Pipe.Start())) return false;
		TestTrue(TEXT("Long-lived predecessor admitted"), Pipe.Writer.Enqueue(LargeFrame(), FPlatformTime::Seconds() + 10) == FWriter::EAdmission::Accepted);
		if (!TestTrue(TEXT("Predecessor is held by actual pipe backpressure"), WaitUntil([&] { return Pipe.Writer.GetSnapshot().bBackpressured; }))) return false;
		const double ShortDeadline = FPlatformTime::Seconds() + 0.1;
		TestTrue(TEXT("Short deadline belongs to queued frame"), Pipe.Writer.Enqueue(Bytes(TEXT("EXPIRED_MARKER\n")), ShortDeadline) == FWriter::EAdmission::Accepted);
		TestTrue(TEXT("Third frame waits behind expiring frame"), Pipe.Writer.Enqueue(Bytes(TEXT("LATER_MARKER\n")), ShortDeadline + 10) == FWriter::EAdmission::Accepted);
		TestTrue(TEXT("Queued deadline expires while predecessor is still blocked"), WaitUntil([&] { return FPlatformTime::Seconds() > ShortDeadline; })
			&& Pipe.Writer.GetSnapshot().bBackpressured && Pipe.Writer.GetSnapshot().OutstandingFrames == 3);
		const FString Actual = ReadAdmitted(Pipe.Writer, Pipe.Read);
		TestTrue(TEXT("Queued frame is checked before any of its bytes start"), Pipe.Writer.GetSnapshot().Failure == FWriter::EFailure::DeadlineExpired);
		TestTrue(TEXT("Only full admitted predecessor reaches wire; expired and following frames never execute"),
			Actual.Len() == FWriter::MaxFrameBytes && Actual.EndsWith(TEXT("\n")) && !Actual.Contains(TEXT("MARKER")));
	}
	{
		FPipeFixture Pipe;
		if (!TestTrue(TEXT("Real broken-peer pipe"), Pipe.Start())) return false;
		FPlatformProcess::ClosePipe(Pipe.Read, nullptr); Pipe.Read = nullptr;
		TestTrue(TEXT("Admission is distinct from delivery"), Pipe.Writer.Enqueue(Bytes(TEXT("cannot-deliver\n")), FPlatformTime::Seconds() + 10) == FWriter::EAdmission::Accepted);
		TestTrue(TEXT("Closed peer reports failure without crashing or blocking"), WaitUntil([&] { return Pipe.Writer.GetSnapshot().Failure == FWriter::EFailure::PipeFailure; }));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRuntimeHostFrameBudgetTest, "NeoStack.NativeChat.RuntimeWriter.FrameBudget",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRuntimeHostFrameBudgetTest::RunTest(const FString&)
{
	using namespace RuntimeHostWriterTestsPrivate;
	using namespace NeoStackRuntimeWriterTest;
	auto Client = MakeShared<FRuntimeHostClient, ESPMode::ThreadSafe>();
	void* Read = nullptr;
	if (!TestTrue(TEXT("Real client pipe"), FWriter::CreateInputPipe(Read, Client->StdinWritePipe) && Client->StartWriter())) return false;
	const auto Hello = [&](TSharedPtr<FJsonValue> Limit)
	{
		Client->State = FRuntimeHostClient::EState::AwaitingHello;
		auto Frame = MakeShared<FJsonObject>(); Frame->SetStringField(TEXT("t"), TEXT("hello"));
		Frame->SetNumberField(TEXT("protocolVersion"), 1); Frame->SetStringField(TEXT("runtimeVersion"), TEXT("fixture"));
		auto Caps = MakeShared<FJsonObject>();
		if (Limit) Caps->SetField(TEXT("maximumRequestFrameBytes"), Limit);
		Frame->SetObjectField(TEXT("capabilities"), Caps); Client->HandleFrameOnGameThread(Frame);
	};
	auto Params = MakeShared<FJsonObject>();
	TArray<TSharedPtr<FJsonValue>> Images;
	for (int32 Index = 0; Index < 3; ++Index)
	{
		auto Image = MakeShared<FJsonObject>(); Image->SetStringField(TEXT("type"), TEXT("image"));
		Image->SetStringField(TEXT("mimeType"), TEXT("image/png"));
		Image->SetStringField(TEXT("data"), FString::ChrN(2 * 1024 * 1024, TEXT('A')));
		Images.Add(MakeShared<FJsonValueObject>(Image));
	}
	Params->SetArrayField(TEXT("content"), Images);
	FString Error;
	for (const auto& Limit : { TSharedPtr<FJsonValue>(), TSharedPtr<FJsonValue>(MakeShared<FJsonValueString>(TEXT("20971520"))),
		TSharedPtr<FJsonValue>(MakeShared<FJsonValueNumber>(0)), TSharedPtr<FJsonValue>(MakeShared<FJsonValueNumber>(1.5)) })
	{
		Hello(Limit);
		TestEqual(TEXT("Legacy or malformed hello keeps legacy budget"), Client->PeerMaxRequestFrameBytes, NeoStackRuntimeWire::LegacyMaxFrameBytes);
		TestFalse(TEXT("Deferred oversized prompt is rejected before consumption"), Client->ValidateDeferredRequest(TEXT("session.prompt"), Params, &Error));
		int32 Rejections = 0;
		TestFalse(TEXT("Old host is never sent a large prompt"), Client->SendRequest(TEXT("session.prompt"), Params,
			[&](bool Ok, TSharedPtr<FJsonObject> Result)
			{ ++Rejections; TestTrue(TEXT("Specific size failure"), !Ok && Result->GetStringField(TEXT("code")) == TEXT("FRAME_TOO_LARGE")); }, 30, &Error));
		TestTrue(TEXT("Single completion with update guidance and no stranded callback"), Rejections == 1 && Error.Contains(TEXT("Update the runtime")) && Client->PendingRequests.IsEmpty());
	}
	Hello(MakeShared<FJsonValueNumber>(NeoStackRuntimeWire::MaxFrameBytes * 2.0));
	TestEqual(TEXT("Peer cannot remove the local upper bound"), Client->PeerMaxRequestFrameBytes, NeoStackRuntimeWire::MaxFrameBytes);
	Hello(MakeShared<FJsonValueNumber>(NeoStackRuntimeWire::MaxFrameBytes));
	TestTrue(TEXT("Three images above old cap pass deferred admission"), Client->ValidateDeferredRequest(TEXT("session.prompt"), Params, &Error));
	TestTrue(TEXT("Three images cross the real pipe"), Client->SendRequest(TEXT("session.prompt"), Params, {}));
	TSharedPtr<FJsonObject> Actual;
	TestTrue(TEXT("Large prompt is complete JSON"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(ReadAdmitted(*Client->Writer, Read)), Actual));
	if (Actual)
	{
		const auto& Received = Actual->GetObjectField(TEXT("params"))->GetArrayField(TEXT("content"));
		TestEqual(TEXT("All three images arrive"), Received.Num(), 3);
		for (const auto& Image : Received) TestEqual(TEXT("Image payload is unchanged"), Image->AsObject()->GetStringField(TEXT("data")), FString::ChrN(2 * 1024 * 1024, TEXT('A')));
	}
	TSharedPtr<FJsonObject> Boundary = MakeShared<FJsonObject>(); Boundary->SetStringField(TEXT("data"), TEXT(""));
	FString EmptyJson;
	FJsonSerializer::Serialize(Boundary.ToSharedRef(), TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&EmptyJson));
	const int32 DataSize = NeoStackRuntimeWire::MaxFrameBytes - FTCHARToUTF8(*EmptyJson).Length();
	Boundary->SetStringField(TEXT("data"), FString::ChrN(DataSize, TEXT('A')));
	TestTrue(TEXT("Exactly 20 MiB JSON admitted plus newline"), Client->WriteFrame(Boundary.ToSharedRef(), FPlatformTime::Seconds() + 30));
	const FString BoundaryWire = ReadAdmitted(*Client->Writer, Read);
	TestTrue(TEXT("Default queue holds and delivers the full boundary"), BoundaryWire.Len() == NeoStackRuntimeWire::MaxFrameBytes + 1 && BoundaryWire.EndsWith(TEXT("\n")));
	Boundary->SetStringField(TEXT("data"), FString::ChrN(DataSize + 1, TEXT('A')));
	FString Code;
	TestFalse(TEXT("One extra byte refused"), Client->WriteFrame(Boundary.ToSharedRef(), FPlatformTime::Seconds() + 30, &Code));
	TestEqual(TEXT("Boundary error is actionable"), Code, FString(TEXT("FRAME_TOO_LARGE")));
	Boundary->SetStringField(TEXT("data"), FString::ChrN(DataSize / 2 + 1, TCHAR(0x00e9)));
	TestFalse(TEXT("Budget counts UTF-8 bytes, not UTF-16 characters"), Client->WriteFrame(Boundary.ToSharedRef(), FPlatformTime::Seconds() + 30, &Code));
	TestTrue(TEXT("Refusal produced no wire bytes"), ReadAdmitted(*Client->Writer, Read).IsEmpty());
	Client->Disconnect(); FPlatformProcess::ClosePipe(Read, nullptr);
	TestEqual(TEXT("Disconnect clears negotiated limit"), Client->PeerMaxRequestFrameBytes, NeoStackRuntimeWire::LegacyMaxFrameBytes);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRuntimeHostWriterClientTest, "NeoStack.NativeChat.RuntimeWriter.ClientAdmissionAndLifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRuntimeHostWriterClientTest::RunTest(const FString&)
{
	using namespace RuntimeHostWriterTestsPrivate;
	using namespace NeoStackRuntimeWriterTest;
	auto Client = MakeShared<FRuntimeHostClient, ESPMode::ThreadSafe>();
	void* Read = nullptr;
	if (!TestTrue(TEXT("Client uses actual owned writer transport"), FWriter::CreateInputPipe(Read, Client->StdinWritePipe) && Client->StartWriter())) return false;
	Client->State = FRuntimeHostClient::EState::AwaitingHello;
	TestTrue(TEXT("Hello is admitted first"), Client->SendHello());
	int32 Calls = 0;
	TestTrue(TEXT("Requests share the hello FIFO"), Client->SendRequest(TEXT("fixture.read"), {}, [&](bool Ok, TSharedPtr<FJsonObject>)
	{ TestTrue(TEXT("Response completion remains game-thread owned"), IsInGameThread() && Ok); ++Calls; }));
	auto HostCall = MakeShared<FJsonObject>(); HostCall->SetStringField(TEXT("t"), TEXT("host-call")); HostCall->SetStringField(TEXT("callId"), TEXT("call-1"));
	Client->HandleFrameOnGameThread(HostCall);
	TArray<FString> Lines; ReadAdmitted(*Client->Writer, Read).ParseIntoArrayLines(Lines);
	TestEqual(TEXT("Hello, request, and host reply each use the one writer"), Lines.Num(), 3);
	FString RequestId;
	for (int32 Index = 0; Index < Lines.Num(); ++Index)
	{
		TSharedPtr<FJsonObject> Frame; TestTrue(TEXT("Complete wire frame"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Lines[Index]), Frame));
		if (!Frame) continue;
		const TCHAR* ExpectedType = Index == 0 ? TEXT("hello") : Index == 1 ? TEXT("request") : TEXT("host-result");
		TestEqual(TEXT("All frame classes retain admitted order"), Frame->GetStringField(TEXT("t")), FString(ExpectedType));
		if (Index == 1) RequestId = Frame->GetStringField(TEXT("requestId"));
	}
	TestEqual(TEXT("Admission is not success"), Calls, 0);
	auto Reply = MakeShared<FJsonObject>(); Reply->SetStringField(TEXT("t"), TEXT("response")); Reply->SetStringField(TEXT("requestId"), RequestId);
	Reply->SetBoolField(TEXT("ok"), true); Reply->SetObjectField(TEXT("result"), MakeShared<FJsonObject>());
	Client->HandleFrameOnGameThread(Reply); Client->HandleFrameOnGameThread(Reply);
	TestEqual(TEXT("Exactly one response completion"), Calls, 1);
	Client->Writer->StopAndJoin();
	TestFalse(TEXT("False guarantees not admitted"), Client->SendRequest(TEXT("fixture.rejected"), {}, [&](bool Ok, TSharedPtr<FJsonObject> Error)
	{
		TestTrue(TEXT("Inline rejection is GT, explicit, and already removed from pending map"), !Ok && IsInGameThread()
			&& Error->GetStringField(TEXT("code")) == TEXT("FRAME_REJECTED") && Client->PendingRequests.IsEmpty()); ++Calls;
	}));
	TestEqual(TEXT("One rejected completion"), Calls, 2);
	Client->Disconnect(); FPlatformProcess::ClosePipe(Read, nullptr); Read = nullptr;

	// A writer failure's callback is allowed to close this client. No second loss
	// notification or late pending completion may escape after that callback.
	if (!TestTrue(TEXT("Fresh failure transport"), FWriter::CreateInputPipe(Read, Client->StdinWritePipe) && Client->StartWriter())) return false;
	Client->bStopRequested = false; Client->State = FRuntimeHostClient::EState::Ready;
	int32 Losses = 0; Client->OnDisconnected.AddLambda([&](const FString&) { ++Losses; });
	FPlatformProcess::ClosePipe(Read, nullptr); Read = nullptr;
	TestTrue(TEXT("Broken-peer request can be admitted but must not claim saved"), Client->SendRequest(TEXT("fixture.save"), {}, [&](bool Ok, TSharedPtr<FJsonObject> Error)
	{
		TestTrue(TEXT("Admitted pipe loss is uncertain and completed on GT"), !Ok && IsInGameThread() && Error->GetStringField(TEXT("code")) == TEXT("WRITE_FAILED"));
		++Calls; Client->Disconnect();
	}));
	TestTrue(TEXT("Worker publishes terminal outcome without invoking user code"), WaitUntil([&] { return Client->Writer->GetSnapshot().Failure != FWriter::EFailure::None; }));
	TestEqual(TEXT("Worker never invokes callbacks"), Calls, 2);
	AddExpectedError(TEXT("The runtime input pipe failed."), EAutomationExpectedErrorFlags::Contains, 1);
	Client->DrainPendingFrames(8, 0.1); Client->DrainPendingFrames(8, 0.1);
	TestEqual(TEXT("Reentrant close preserves exactly-once failure"), Calls, 3);
	TestEqual(TEXT("Old writer cannot broadcast after callback closed it"), Losses, 0);
	TestTrue(TEXT("Transport resources released after reentrant close"), !Client->Writer && !Client->StdinWritePipe && Client->PendingRequests.IsEmpty());
	Client->OnDisconnected.Clear();

	for (const auto ClosingState : {FRuntimeHostClient::EState::Ready, FRuntimeHostClient::EState::Error})
	{
		auto ClosingClient = MakeShared<FRuntimeHostClient, ESPMode::ThreadSafe>();
		void* ClosingRead = nullptr;
		if (!TestTrue(TEXT("Isolated transport for shutdown reentrancy"), FWriter::CreateInputPipe(ClosingRead, ClosingClient->StdinWritePipe)
			&& ClosingClient->StartWriter())) return false;
		ClosingClient->State = FRuntimeHostClient::EState::Ready;
		ClosingClient->bSupportsAuthSelection = true;
		int32 PendingFailures = 0, NestedFailures = 0, DisconnectNotices = 0;
		ClosingClient->OnDisconnected.AddLambda([&](const FString&)
		{
			++DisconnectNotices;
			TestTrue(TEXT("Final disconnect notice follows cleanup and releases the admission guard"),
				!ClosingClient->bDisconnecting && !ClosingClient->Writer && ClosingClient->State == FRuntimeHostClient::EState::Disconnected);
		});
		TestTrue(TEXT("Original request admitted before shutdown"), ClosingClient->SendRequest(TEXT("fixture.before-disconnect"), {},
			[&](bool Ok, TSharedPtr<FJsonObject> Error)
			{
				++PendingFailures;
				TestTrue(TEXT("Shutdown fails original request once on GT"), !Ok && IsInGameThread() && Error->GetStringField(TEXT("code")) == TEXT("DISCONNECTED"));
				TestFalse(TEXT("Closing client is unavailable to ready-client consumers"), ClosingClient->IsReady());
				TestFalse(TEXT("A failure callback cannot strand a new send behind shutdown"), ClosingClient->SendRequest(TEXT("fixture.reentrant-send"), {},
					[&](bool NestedOk, TSharedPtr<FJsonObject> NestedError)
					{
						++NestedFailures;
						TestTrue(TEXT("Nested send is definitely unadmitted and completes immediately on GT"), !NestedOk && IsInGameThread()
							&& NestedError->GetStringField(TEXT("code")) == TEXT("NOT_CONNECTED"));
					}));
				FString ConnectError;
				TestFalse(TEXT("Callback cannot replace a transport still owned by outer cleanup"), ClosingClient->Connect({}, &ConnectError));
				TestEqual(TEXT("Reconnect refusal occurs before launch/config work, including Error state"), ConnectError, FString(TEXT("Runtime host client is shutting down")));
				TestTrue(TEXT("Refused reconnect preserves original capabilities until cleanup"), ClosingClient->SupportsAuthSelection());
				ClosingClient->Disconnect();
				TestTrue(TEXT("Nested disconnect leaves cleanup and notifications with the outer owner"), ClosingClient->Writer.IsValid()
					&& DisconnectNotices == 0 && ClosingClient->PendingRequests.IsEmpty());
			}));
		TestTrue(TEXT("Regression starts from an actual delivered request, not a fabricated pending callback"),
			ReadAdmitted(*ClosingClient->Writer, ClosingRead).Contains(TEXT("fixture.before-disconnect")));
		ClosingClient->State = ClosingState;
		ClosingClient->Disconnect(); ClosingClient->Disconnect();
		TestEqual(TEXT("Original shutdown completion is exactly once"), PendingFailures, 1);
		TestEqual(TEXT("Reentrant send completion is exactly once"), NestedFailures, 1);
		TestEqual(TEXT("One notice for normal close; no repeated previously-reported loss"), DisconnectNotices,
			ClosingState == FRuntimeHostClient::EState::Ready ? 1 : 0);
		TestTrue(TEXT("No stranded request, writer, pipe, or guard after shutdown"), ClosingClient->PendingRequests.IsEmpty()
			&& !ClosingClient->Writer && !ClosingClient->StdinWritePipe && !ClosingClient->bDisconnecting);
		ClosingClient->OnDisconnected.Clear(); FPlatformProcess::ClosePipe(ClosingRead, nullptr);
	}
	return true;
}
#endif
