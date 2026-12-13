// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "ACPAttachmentManager.h"
#include "Attachments/AttachmentPreparation.h"
#include "Attachments/AttachmentPreparationWorker.h"
#include "HAL/Event.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include "Misc/AutomationTest.h"
#include "Misc/Base64.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "IImageWrapperModule.h"
#include "Modules/ModuleManager.h"
#include <atomic>

namespace
{
bool WaitFor(TFunctionRef<bool()> Predicate)
{
	const double End = FPlatformTime::Seconds() + 5;
	while (!Predicate() && FPlatformTime::Seconds() < End) FPlatformProcess::SleepNoStats(0.001f);
	return Predicate();
}
struct FWorkerProbe
{
	FEventRef Entered{EEventMode::ManualReset}, Release{EEventMode::ManualReset};
	TUniquePtr<FAttachmentPreparationCancellation> Cancellation;
	std::atomic<int32> Destroyed{0}, DestroyedOnGT{0}, QueuedBodies{0};
	std::atomic<bool> BodyReturned{false}, ShutdownReturned{false}, StopObserved{false}, StillJoining{false}, TimedOut{false};
};
struct FCapture
{
	TSharedRef<FWorkerProbe, ESPMode::ThreadSafe> Probe;
	bool bGate;
	FCapture(TSharedRef<FWorkerProbe, ESPMode::ThreadSafe> InProbe, bool bInGate) : Probe(InProbe), bGate(bInGate) {}
	~FCapture()
	{
		if (bGate)
		{
			Probe->Entered->Trigger();
			if (!Probe->Release->Wait(5000)) Probe->TimedOut.store(true);
		}
		Probe->Destroyed.fetch_add(1);
		if (IsInGameThread()) Probe->DestroyedOnGT.fetch_add(1);
	}
};
class FReleaseOnStop final : public FRunnable
{
public:
	explicit FReleaseOnStop(TSharedRef<FWorkerProbe, ESPMode::ThreadSafe> InProbe) : Probe(InProbe) {}
	uint32 Run() override
	{
		WaitFor([&] { return Probe->Cancellation->IsCancelled(); });
		Probe->StopObserved.store(Probe->Cancellation->IsCancelled());
		Probe->StillJoining.store(!Probe->ShutdownReturned.load() && Probe->Destroyed.load() == 0);
		Probe->Release->Trigger(); return 0;
	}
private:
	TSharedRef<FWorkerProbe, ESPMode::ThreadSafe> Probe;
};
FAttachmentPreparationResult FixtureResult(const FString& Name)
{
	FAttachmentPreparationResult Result;
	Result.Attachment = MakeShared<FACPContextAttachment>();
	Result.Attachment->Type = EACPAttachmentType::FileAsset;
	Result.Attachment->FileAttachment.DisplayName = Name;
	return Result;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAttachmentWorkerShutdownTest, "NeoStack.NativeChat.Attachments.WorkerShutdown",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAttachmentWorkerShutdownTest::RunTest(const FString&)
{
	FAttachmentPreparationWorker Worker(3, 96);
	const auto Probe = MakeShared<FWorkerProbe, ESPMode::ThreadSafe>();
	const auto Allowed = MakeShared<TAtomic<bool>, ESPMode::ThreadSafe>(true);
	const auto Cancelled = MakeShared<TAtomic<bool>, ESPMode::ThreadSafe>(true);
	ON_SCOPE_EXIT { Probe->Release->Trigger(); Worker.Shutdown(); };
	int32 Factories = 0;
	TestTrue(TEXT("Admit controlled returning body"), Worker.TrySubmit(TEXT("a"), 1, 32, Allowed, [&]
	{
		++Factories;
		return [Capture = MakeUnique<FCapture>(Probe, true)](const FAttachmentPreparationCancellation& Cancellation)
		{
			Capture->Probe->Cancellation = MakeUnique<FAttachmentPreparationCancellation>(Cancellation);
			Capture->Probe->BodyReturned.store(true); return FixtureResult(TEXT("ready body"));
		};
	}));
	if (!TestTrue(TEXT("Callable destructor reaches its controlled gate"), Probe->Entered->Wait(5000))) return false;
	TUniquePtr<FAttachmentPreparationCompletion> Completion;
	TestTrue(TEXT("Body returned before destruction completes"), Probe->BodyReturned.load());
	TestFalse(TEXT("Completion is not published before input callable destruction"), Worker.PopCompleted(Completion));
	const auto Queued = [&]
	{
		++Factories;
		return [Capture = MakeUnique<FCapture>(Probe, false)](const FAttachmentPreparationCancellation&)
		{ Capture->Probe->QueuedBodies.fetch_add(1); return FixtureResult(TEXT("must not run")); };
	};
	TestFalse(TEXT("Byte capacity rejects before constructing owned captures"), Worker.TrySubmit(TEXT("b"), 1, 65, Allowed, Queued));
	TestTrue(TEXT("Queue cancellable admitted work"), Worker.TrySubmit(TEXT("b"), 1, 32, Cancelled, Queued));
	TestTrue(TEXT("Queue another admitted work item"), Worker.TrySubmit(TEXT("c"), 1, 32, Allowed, Queued));
	TestFalse(TEXT("Count capacity rejects gracefully"), Worker.TrySubmit(TEXT("d"), 1, 1, Allowed, Queued));
	TestEqual(TEXT("Rejected factories never run"), Factories, 3);
	Cancelled->Store(false);
	FReleaseOnStop Releaser(Probe);
	TUniquePtr<FRunnableThread> Thread(FRunnableThread::Create(&Releaser, TEXT("AttachmentShutdownFixture")));
	if (!TestTrue(TEXT("Owned release thread starts"), Thread.IsValid())) return false;
	Worker.Shutdown(); Probe->ShutdownReturned.store(true);
	Thread->WaitForCompletion(); Thread.Reset();
	TestTrue(TEXT("Stop reaches the gated callable"), Probe->StopObserved.load());
	TestTrue(TEXT("Shutdown joins actual destruction"), Probe->StillJoining.load());
	TestFalse(TEXT("No fixture gate escaped by timeout"), Probe->TimedOut.load());
	TestEqual(TEXT("Cancelled queued bodies never run"), Probe->QueuedBodies.load(), 0);
	TestEqual(TEXT("All accepted callable captures are destroyed"), Probe->Destroyed.load(), 3);
	TestEqual(TEXT("Captured payloads retire on the owned worker"), Probe->DestroyedOnGT.load(), 0);
	TestEqual(TEXT("All envelope credits released"), Worker.GetStats().Outstanding, 0);
	TestEqual(TEXT("All byte credits released"), Worker.GetStats().ReservedBytes, int64(0));
	TestFalse(TEXT("Stopped queue rejects late admission"), Worker.TrySubmit(TEXT("a"), 2, 1, Allowed, Queued));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAttachmentWorkerRetirementTest, "NeoStack.NativeChat.Attachments.Retirement",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAttachmentWorkerRetirementTest::RunTest(const FString&)
{
	FAttachmentPreparationWorker Worker(1, 64);
	const auto Allowed = MakeShared<TAtomic<bool>, ESPMode::ThreadSafe>(true);
	const auto Factory = [] { return [](const FAttachmentPreparationCancellation&) { return FixtureResult(TEXT("owned result")); }; };
	TestTrue(TEXT("Admit one result"), Worker.TrySubmit(TEXT("a"), 1, 32, Allowed, Factory));
	TUniquePtr<FAttachmentPreparationCompletion> Completion;
	if (!TestTrue(TEXT("Result becomes available"), WaitFor([&] { return Completion || Worker.PopCompleted(Completion); }))) return false;
	TestEqual(TEXT("Ready borrowed result remains charged"), Worker.GetStats().ReservedBytes, int64(32));
	TestFalse(TEXT("Ready result cannot bypass count admission"), Worker.TrySubmit(TEXT("a"), 2, 32, Allowed, Factory));
	Allowed->Store(false); // Simulate clear after the prepared result became ready.
	Worker.Recycle(MoveTemp(Completion));
	TestTrue(TEXT("Retirement succeeds using its original reserved slot"), WaitFor([&] { return Worker.GetStats().Outstanding == 0; }));
	TestEqual(TEXT("Stale prepared result retired on worker"), Worker.GetStats().DestroyedOnWorker, 1);
	TestEqual(TEXT("Normal cancellation does not retire on GT"), Worker.GetStats().DestroyedAtShutdownOnGT, 0);
	Allowed->Store(true);
	TestTrue(TEXT("Credits become available after actual retirement"), Worker.TrySubmit(TEXT("a"), 3, 64, Allowed, Factory));
	if (!TestTrue(TEXT("Borrow second completion"), WaitFor([&] { return Completion || Worker.PopCompleted(Completion); }))) return false;
	Worker.Shutdown(); // A GT publication callback reenters shutdown while borrowing this envelope.
	Worker.Recycle(MoveTemp(Completion));
	TestEqual(TEXT("Reentrant final barrier releases the borrowed completion"), Worker.GetStats().DestroyedAtShutdownOnGT, 1);
	TestEqual(TEXT("Reentrant teardown has no count leak"), Worker.GetStats().Outstanding, 0);
	TestEqual(TEXT("Reentrant teardown has no byte underflow or leak"), Worker.GetStats().ReservedBytes, int64(0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAttachmentManagerOwnershipTest, "NeoStack.NativeChat.Attachments.ManagerOwnership",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAttachmentManagerOwnershipTest::RunTest(const FString&)
{
	FACPAttachmentManager Manager;
	const auto Probe = MakeShared<FWorkerProbe, ESPMode::ThreadSafe>();
	ON_SCOPE_EXIT { Probe->Release->Trigger(); Manager.Shutdown(); };
	TestTrue(TEXT("Actual manager admits gated work"), Manager.QueuePreparation(TEXT("a"), 1, [&]
	{
		return [Probe](const FAttachmentPreparationCancellation&)
		{
			Probe->Entered->Trigger();
			if (!Probe->Release->Wait(5000)) Probe->TimedOut.store(true);
			return FixtureResult(TEXT("old a"));
		};
	}));
	if (!TestTrue(TEXT("Manager work reaches controlled gate"), Probe->Entered->Wait(5000))) return false;
	const auto QueueNamed = [&](const FString& Session, const FString& Name)
	{
		return Manager.QueuePreparation(Session, 1, [&] { return [Name](const FAttachmentPreparationCancellation&) { return FixtureResult(Name); }; });
	};
	TestTrue(TEXT("Second session admitted independently"), QueueNamed(TEXT("b"), TEXT("kept b")));
	Manager.ClearAllAttachments(TEXT("a"));
	TestFalse(TEXT("Clear removes visible pending state immediately"), Manager.HasPendingAttachments(TEXT("a")));
	TestTrue(TEXT("Same session can start a new generation"), QueueNamed(TEXT("a"), TEXT("new a")));
	TestTrue(TEXT("Queued preparation owns a finite ticker"), Manager.HasPreparationTickerForTest());
	Probe->Release->Trigger();
	TestTrue(TEXT("All real manager completions and retirement drain"), WaitFor([&] { return !Manager.DrainPreparationForTest(); }));
	TestFalse(TEXT("No stale completion consumes a new pending reservation"), Manager.HasPendingAttachments(TEXT("a")));
	if (TestEqual(TEXT("Only fresh a result retained"), Manager.GetAttachmentCount(TEXT("a")), 1))
		TestEqual(TEXT("Fresh generation identity survives"), Manager.GetAttachments(TEXT("a"))[0].FileAttachment.DisplayName, FString(TEXT("new a")));
	TestEqual(TEXT("Other session result remains isolated"), Manager.GetAttachmentCount(TEXT("b")), 1);
	TestFalse(TEXT("Idle manager has no wake ticker"), Manager.HasPreparationTickerForTest());
	TestFalse(TEXT("Gate did not time out"), Probe->TimedOut.load());
	auto* Module = FModuleManager::GetModulePtr<IImageWrapperModule>(TEXT("ImageWrapper"));
	if (!TestNotNull(TEXT("Image dependency is loaded before queueing"), Module)) return false;
	TArray<FColor> Pixels; Pixels.Init(FColor(11, 82, 203, 255), 16 * 8);
	TArray64<uint8> Png;
	Module->CompressImage(Png, EImageFormat::PNG, FImageView(Pixels.GetData(), 16, 8));
	TArray<uint8> Encoded; Encoded.Append(Png.GetData(), static_cast<int32>(Png.Num()));
	const FString ExpectedBase64 = FBase64::Encode(Encoded);
	TestTrue(TEXT("Actual encoded image pipeline admits owned bytes"), Manager.QueueImageFromEncodedData(TEXT("image"), MoveTemp(Encoded), TEXT("fixture image")));
	TestTrue(TEXT("Actual image preparation and retirement drain"), WaitFor([&] { return !Manager.DrainPreparationForTest(); }));
	if (TestEqual(TEXT("Image is delivered once"), Manager.GetAttachmentCount(TEXT("image")), 1))
	{
		const auto& Image = Manager.GetAttachments(TEXT("image"))[0].ImageAttachment;
		TestEqual(TEXT("Canonical encoded payload is unchanged"), Image.ImageBase64, ExpectedBase64);
		TestEqual(TEXT("Image display name preserved"), Image.DisplayName, FString(TEXT("fixture image")));
		TestEqual(TEXT("Detected MIME preserved"), Image.MimeType, FString(TEXT("image/png")));
		TestTrue(TEXT("Dimensions and thumbnail are prepared"), Image.Width == 16 && Image.Height == 8 && !Image.ThumbnailBase64.IsEmpty());
		TArray<uint8> Thumbnail; FImage DecodedThumbnail;
		TestTrue(TEXT("Thumbnail is a real decodable PNG"), FBase64::Decode(Image.ThumbnailBase64, Thumbnail)
			&& Module->DecompressImage(Thumbnail.GetData(), Thumbnail.Num(), DecodedThumbnail)
			&& DecodedThumbnail.SizeX == 16 && DecodedThumbnail.SizeY == 8);
	}
	FACPAttachmentManager RetryManager;
	RetryManager.OnAttachmentRejected.AddLambda([&](const FString& Session, const FString& Reason)
	{
		TestEqual(TEXT("Actual failure reason reaches the existing callback"), Reason, FString(TEXT("fixture read failure")));
		RetryManager.ClearAllAttachments(Session);
		RetryManager.QueuePreparation(Session, 1, [] { return [](const FAttachmentPreparationCancellation&) { return FixtureResult(TEXT("retried")); }; });
	});
	AddExpectedError(TEXT("Background ingestion failed"), EAutomationExpectedErrorFlags::Contains, 1);
	TestTrue(TEXT("Failure callback fixture admitted"), RetryManager.QueuePreparation(TEXT("retry"), 1, []
	{
		return [](const FAttachmentPreparationCancellation&) { FAttachmentPreparationResult Result; Result.Error = TEXT("fixture read failure"); return Result; };
	}));
	TestTrue(TEXT("Failure callback can clear and requeue without losing pending work"), WaitFor([&] { return !RetryManager.DrainPreparationForTest(); }));
	TestEqual(TEXT("Reentrant retry installs exactly one result"), RetryManager.GetAttachmentCount(TEXT("retry")), 1);
	Manager.OnAttachmentsChanged.AddLambda([&](const FString& Session)
	{
		if (Session == TEXT("shutdown") && Manager.GetAttachmentCount(Session)) Manager.Shutdown();
	});
	TestTrue(TEXT("Reentrant shutdown fixture admitted"), QueueNamed(TEXT("shutdown"), TEXT("close during callback")));
	TestTrue(TEXT("Publication can reenter shutdown without using invalid map references"), WaitFor([&] { return !Manager.DrainPreparationForTest(); }));
	TestTrue(TEXT("Manager stopped"), Manager.bShuttingDown);
	TestFalse(TEXT("Shutdown removes its ticker"), Manager.HasPreparationTickerForTest());
	TestFalse(TEXT("Stopped manager cannot queue more work"), QueueNamed(TEXT("a"), TEXT("late")));
	return true;
}
#endif
