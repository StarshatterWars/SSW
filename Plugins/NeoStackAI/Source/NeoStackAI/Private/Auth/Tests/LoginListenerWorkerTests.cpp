// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Auth/LoginListenerWorker.h"
#include "HAL/Event.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "SocketSubsystem.h"
#include "Sockets.h"
#include <atomic>

namespace NeoStackAuthAsync
{
namespace
{
TUniquePtr<FLoginListenerInput> MakeListener(int32& Port)
{
	ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	if (!Sockets) return {};
	auto Input = MakeUnique<FLoginListenerInput>();
	Input->Sockets = Sockets;
	Input->Listener = Sockets->CreateSocket(NAME_Stream, TEXT("AuthOwnedFixture"), false);
	if (!Input->Listener) return {};
	auto Address = Sockets->CreateInternetAddr();
	bool bValid = false;
	Address->SetIp(TEXT("127.0.0.1"), bValid);
	Address->SetPort(0);
	if (!bValid || !Input->Listener->Bind(*Address) || !Input->Listener->Listen(2)) return {};
	Input->Listener->GetAddress(*Address);
	Port = Address->GetPort();
	if (Port <= 0) return {};
	Input->State = TEXT("synthetic-owned-state");
	Input->TimeoutSeconds = 10;
	return Input;
}

FSocket* ConnectFixture(ISocketSubsystem* Sockets, int32 Port)
{
	FSocket* Client = Sockets->CreateSocket(NAME_Stream, TEXT("AuthSyntheticCallback"), false);
	if (!Client) return nullptr;
	auto Address = Sockets->CreateInternetAddr();
	bool bValid = false;
	Address->SetIp(TEXT("127.0.0.1"), bValid);
	Address->SetPort(Port);
	if (!bValid || !Client->Connect(*Address))
	{
		Sockets->DestroySocket(Client);
		return nullptr;
	}
	Client->SetNonBlocking(true);
	return Client;
}

FString RequestFixture(ISocketSubsystem* Sockets, int32 Port, const FString& Query)
{
	FSocket* Client = ConnectFixture(Sockets, Port);
	if (!Client) return {};
	ON_SCOPE_EXIT { Client->Close(); Sockets->DestroySocket(Client); };
	const FString Request = TEXT("GET /callback?") + Query + TEXT(" HTTP/1.1\r\nHost: localhost\r\n\r\n");
	const FTCHARToUTF8 Utf8(*Request);
	int32 Sent = 0;
	if (!Client->Send(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length(), Sent) || Sent != Utf8.Length()) return {};
	if (!Client->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromSeconds(3))) return {};
	uint8 Bytes[4096];
	int32 Read = 0;
	if (!Client->Recv(Bytes, sizeof(Bytes), Read) || Read <= 0) return {};
	return FString(FUTF8ToTCHAR(reinterpret_cast<const ANSICHAR*>(Bytes), Read));
}

struct FListenerRetirementProbe
{
	FEventRef Entered{EEventMode::ManualReset}, Release{EEventMode::ManualReset};
	std::atomic<bool> Returned{false}, ObservedStop{false}, ObservedBlocked{false}, TimedOut{false};
	std::atomic<int32> Destroyed{0}, DestroyedOnGT{0}, Accepted{0};
};

class FListenerReleaseThread final : public FRunnable
{
public:
	FListenerReleaseThread(FLoginListenerWorker& InWorker, TSharedRef<FListenerRetirementProbe> InProbe)
		: Worker(InWorker), Probe(MoveTemp(InProbe)) {}
	uint32 Run() override
	{
		const double Deadline = FPlatformTime::Seconds() + 5;
		while (!Worker.IsStopping() && FPlatformTime::Seconds() < Deadline) FPlatformProcess::SleepNoStats(0.001f);
		Probe->ObservedStop.store(Worker.IsStopping());
		Probe->ObservedBlocked.store(!Probe->Returned.load() && Probe->Destroyed.load() == 0);
		Probe->Release->Trigger();
		return 0;
	}
private:
	FLoginListenerWorker& Worker; // Fixture keeps the worker alive until this thread is joined.
	TSharedRef<FListenerRetirementProbe> Probe;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAuthLoginQueryTest, "NeoStack.NativeChat.Auth.LoginCallbackState",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeAuthLoginQueryTest::RunTest(const FString&)
{
	FString Value = TEXT("unchanged");
	TestTrue(TEXT("Foreign denial cannot terminate the active attempt"), ParseCallbackQuery(
		TEXT("state=old&error=access_denied"), TEXT("current"), Value) == ECallbackVerdict::Foreign);
	TestEqual(TEXT("Foreign state does not install an error"), Value, FString(TEXT("unchanged")));
	TestTrue(TEXT("Matching denied callback is an explicit failure"), ParseCallbackQuery(
		TEXT("state=current&error=access_denied"), TEXT("current"), Value) == ECallbackVerdict::Rejected);
	TestEqual(TEXT("Cancellation copy is preserved"), Value, FString(TEXT("Sign-in was cancelled.")));
	TestTrue(TEXT("Matching callback still requires code"), ParseCallbackQuery(TEXT("state=current"), TEXT("current"), Value) == ECallbackVerdict::Rejected);
	TestTrue(TEXT("Valid code uses existing URL decoding"), ParseCallbackQuery(
		TEXT("state=current&code=synthetic%2Bcode+space"), TEXT("current"), Value) == ECallbackVerdict::Accepted);
	TestEqual(TEXT("Decoded code is exact"), Value, FString(TEXT("synthetic+code space")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAuthLoginSocketTest, "NeoStack.NativeChat.Auth.LoginLoopback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeAuthLoginSocketTest::RunTest(const FString&)
{
	FLoginListenerWorker Worker;
	const auto Allowed = MakeShared<TAtomic<bool>, ESPMode::ThreadSafe>(true);
	FEventRef Partial{EEventMode::ManualReset};
	ON_SCOPE_EXIT { Allowed->Store(false); Worker.Shutdown(); };
	int32 Port = 0;
	auto Input = MakeListener(Port);
	if (!TestTrue(TEXT("Bind isolated ephemeral loopback fixture"), Input.IsValid())) return false;
	ISocketSubsystem* Sockets = Input->Sockets;
	Input->PartialRequestProbe = [&] { Partial->Trigger(); };
	auto Future = Worker.TryStart(Input, Allowed);
	if (!TestTrue(TEXT("Listener admitted and ownership moved"), Future.IsValid() && !Input)) return false;
	TestTrue(TEXT("Foreign callback receives 400"), RequestFixture(Sockets, Port,
		TEXT("state=old&code=ignored")).StartsWith(TEXT("HTTP/1.1 400")));
	TestFalse(TEXT("Foreign callback leaves current attempt listening"), Future.IsReady());
	TestTrue(TEXT("Over-limit callback receives bounded refusal"), RequestFixture(Sockets, Port,
		TEXT("state=synthetic-owned-state&code=") + FString::ChrN(9000, TEXT('x'))).StartsWith(TEXT("HTTP/1.1 400")));
	TestFalse(TEXT("Oversized callback cannot terminate the current attempt"), Future.IsReady());
	Partial->Reset();
	FSocket* Client = ConnectFixture(Sockets, Port);
	if (!TestNotNull(TEXT("Connect fragmented current callback"), Client)) return false;
	ON_SCOPE_EXIT { Client->Close(); Sockets->DestroySocket(Client); };
	const FTCHARToUTF8 First(TEXT("GET /callback?state=synthetic-owned-state&code=synthetic"));
	int32 Sent = 0;
	if (!TestTrue(TEXT("Send only a prefix of the valid code"), Client->Send(
		reinterpret_cast<const uint8*>(First.Get()), First.Length(), Sent) && Sent == First.Length())) return false;
	if (!TestTrue(TEXT("Worker acquired the incomplete request line"), Partial->Wait(3000))) return false;
	TestFalse(TEXT("Partial matching code is not accepted or rejected"), Future.IsReady());
	const FTCHARToUTF8 Rest(TEXT("%2Bcode HTTP/1.1\r\nHost: localhost\r\n\r\n"));
	if (!TestTrue(TEXT("Send remaining code and line delimiter"), Client->Send(
		reinterpret_cast<const uint8*>(Rest.Get()), Rest.Length(), Sent) && Sent == Rest.Length())) return false;
	uint8 Reply[4096]; int32 Read = 0;
	const bool bReplied = Client->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromSeconds(3))
		&& Client->Recv(Reply, sizeof(Reply), Read) && Read > 0;
	TestTrue(TEXT("Complete current callback receives 200"), bReplied
		&& FString(FUTF8ToTCHAR(reinterpret_cast<const ANSICHAR*>(Reply), Read)).StartsWith(TEXT("HTTP/1.1 200")));
	if (!TestTrue(TEXT("Current callback resolves the owned future"), Future.WaitFor(FTimespan::FromSeconds(3)))) return false;
	const auto Result = Future.Consume();
	TestTrue(TEXT("Only current callback succeeds"), Result.bCompleted && Result.bOk);
	TestEqual(TEXT("Synthetic callback code preserved"), Result.CodeOrError, FString(TEXT("synthetic+code")));
	Worker.Shutdown();
	TestEqual(TEXT("Joined worker has no surviving socket captures"), Worker.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAuthLoginCancellationTest, "NeoStack.NativeChat.Auth.LoginCancellation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeAuthLoginCancellationTest::RunTest(const FString&)
{
	FLoginListenerWorker Worker;
	const auto Allowed = MakeShared<TAtomic<bool>, ESPMode::ThreadSafe>(true);
	FEventRef Accepted{EEventMode::ManualReset};
	ON_SCOPE_EXIT { Allowed->Store(false); Worker.Shutdown(); };
	int32 Port = 0;
	auto Input = MakeListener(Port);
	if (!TestTrue(TEXT("Bind cancellation fixture"), Input.IsValid())) return false;
	ISocketSubsystem* Sockets = Input->Sockets;
	Input->AcceptedProbe = [&] { Accepted->Trigger(); };
	auto Future = Worker.TryStart(Input, Allowed);
	if (!TestTrue(TEXT("Cancellation listener admitted"), Future.IsValid())) return false;
	FSocket* Client = ConnectFixture(Sockets, Port); // Deliberately send no HTTP bytes.
	if (!TestNotNull(TEXT("Connect silent local client"), Client)) return false;
	ON_SCOPE_EXIT { Client->Close(); Sockets->DestroySocket(Client); };
	if (!TestTrue(TEXT("Worker accepted the silent client"), Accepted->Wait(3000))) return false;
	const double Before = FPlatformTime::Seconds();
	Allowed->Store(false);
	Worker.Shutdown();
	const double Elapsed = FPlatformTime::Seconds() - Before;
	AddInfo(FString::Printf(TEXT("Silent accepted-client cancellation joined in %.3f ms; 100 ms source wait slices, no scheduling guarantee."), Elapsed * 1000));
	TestTrue(TEXT("Cancellation escapes the old uninterruptible five-second read"), Elapsed < 3.0);
	if (!TestTrue(TEXT("Cancelled future is ready at the barrier"), Future.IsReady())) return false;
	TestFalse(TEXT("Cancelled connection publishes no login result"), Future.Consume().bCompleted);
	TestEqual(TEXT("Cancelled listener and client ownership are drained"), Worker.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAuthLoginBarrierTest, "NeoStack.NativeChat.Auth.LoginRetirementBarrier",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeAuthLoginBarrierTest::RunTest(const FString&)
{
	FLoginListenerWorker Worker;
	const auto Probe = MakeShared<FListenerRetirementProbe>();
	const auto Allowed = MakeShared<TAtomic<bool>, ESPMode::ThreadSafe>(true);
	const auto Cancelled = MakeShared<TAtomic<bool>, ESPMode::ThreadSafe>(true);
	ON_SCOPE_EXIT { Probe->Release->Trigger(); Worker.Shutdown(); };
	int32 Port = 0;
	auto RunningInput = MakeListener(Port);
	auto QueuedInput = MakeListener(Port);
	auto RejectedInput = MakeListener(Port);
	if (!TestTrue(TEXT("Three isolated sockets created"), RunningInput && QueuedInput && RejectedInput)) return false;
	const auto OnRetirement = [Probe]
	{
		if (IsInGameThread()) Probe->DestroyedOnGT.fetch_add(1);
		Probe->Destroyed.fetch_add(1);
	};
	RunningInput->TimeoutSeconds = 0;
	RunningInput->RetirementProbe = [Probe, OnRetirement]
	{
		Probe->Entered->Trigger();
		if (!Probe->Release->Wait(5000)) Probe->TimedOut.store(true);
		OnRetirement();
	};
	QueuedInput->RetirementProbe = OnRetirement;
	QueuedInput->AcceptedProbe = [Probe] { Probe->Accepted.fetch_add(1); };
	auto Running = Worker.TryStart(RunningInput, Allowed);
	if (!TestTrue(TEXT("First listener admitted"), Running.IsValid())) return false;
	if (!TestTrue(TEXT("Callable reaches controlled retirement gate"), Probe->Entered->Wait(3000))) return false;
	TestTrue(TEXT("Future can be ready before callable destruction"), Running.IsReady());
	TestEqual(TEXT("Ready result still consumes retirement capacity"), Worker.Num(), 1);
	auto Queued = Worker.TryStart(QueuedInput, Cancelled);
	TestTrue(TEXT("Second listener admitted"), Queued.IsValid() && !QueuedInput);
	auto Rejected = Worker.TryStart(RejectedInput, Allowed);
	TestFalse(TEXT("Third listener is rejected without waiting"), Rejected.IsValid());
	TestTrue(TEXT("Rejected socket remains with its caller"), RejectedInput.IsValid());
	TestEqual(TEXT("Admission includes running destructor and queued listener"), Worker.Num(), 2);
	Cancelled->Store(false);
	FListenerReleaseThread Releaser(Worker, Probe);
	TUniquePtr<FRunnableThread> Thread(FRunnableThread::Create(&Releaser, TEXT("AuthListenerBarrierFixture")));
	if (!TestTrue(TEXT("Finite release controller starts"), Thread.IsValid())) return false;
	Worker.Shutdown();
	Probe->Returned.store(true);
	Thread->WaitForCompletion();
	Thread.Reset();
	TestTrue(TEXT("Shutdown stops the lane before joining"), Probe->ObservedStop.load());
	TestTrue(TEXT("Shutdown has not returned while callable destruction is gated"), Probe->ObservedBlocked.load());
	TestFalse(TEXT("Retirement gate did not escape by timeout"), Probe->TimedOut.load());
	TestEqual(TEXT("All accepted socket owners destroyed before return"), Probe->Destroyed.load(), 2);
	TestEqual(TEXT("Accepted payloads retire on the joined lane"), Probe->DestroyedOnGT.load(), 0);
	TestEqual(TEXT("Cancelled queued listener never accepts a connection"), Probe->Accepted.load(), 0);
	if (TestTrue(TEXT("Cancelled queued future resolves"), Queued.IsReady())) TestFalse(TEXT("Cancelled job cannot publish"), Queued.Consume().bCompleted);
	TestEqual(TEXT("No accepted work survives shutdown"), Worker.Num(), 0);
	TestFalse(TEXT("Stopped lane rejects late input"), Worker.TryStart(RejectedInput, Allowed).IsValid());
	TestTrue(TEXT("Stopped rejection preserves caller ownership"), RejectedInput.IsValid());
	return true;
}
}
#endif
