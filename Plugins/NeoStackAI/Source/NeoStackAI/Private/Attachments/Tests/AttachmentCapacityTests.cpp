// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "ACPAttachmentManager.h"
#include "Attachments/AttachmentPreparation.h"
#include "Attachments/AttachmentPreparationWorker.h"
#include "Curves/CurveFloat.h"
#include "Dom/JsonObject.h"
#include "HAL/Event.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include <atomic>

namespace
{
struct FCapacityGate
{
	FEventRef Entered{EEventMode::ManualReset}, Release{EEventMode::ManualReset};
	std::atomic<bool> TimedOut{false};
};

bool WaitForCapacity(TFunctionRef<bool()> Predicate)
{
	const double Deadline = FPlatformTime::Seconds() + 5;
	while (!Predicate() && FPlatformTime::Seconds() < Deadline) FPlatformProcess::SleepNoStats(0.001f);
	return Predicate();
}

FACPAssetReference Reference(int32 Index)
{
	return {FString::Printf(TEXT("/Game/Fixture/A%d.A%d"), Index, Index), FString::Printf(TEXT("A%d"), Index),
		TEXT("Blueprint"), TEXT("/Script/Engine.Blueprint")};
}

FACPContextAttachment FileResult(int32 Index)
{
	FACPContextAttachment Result;
	Result.Type = EACPAttachmentType::FileAsset;
	Result.FileAttachment.DisplayName = FString::Printf(TEXT("queued-%d"), Index);
	return Result;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAttachmentCapacityTest, "NeoStack.NativeChat.Attachments.SharedCapacity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAttachmentCapacityTest::RunTest(const FString&)
{
	// Separate private instances: no current session or singleton state changes.
	for (int32 Order = 0; Order < 2; ++Order)
	{
		FACPAttachmentManager Manager;
		const FString Session = TEXT("mixed-capacity");
		const auto Gate = MakeShared<FCapacityGate, ESPMode::ThreadSafe>();
		ON_SCOPE_EXIT { Gate->Release->Trigger(); Manager.Shutdown(); };
		int32 Rejections = 0;
		Manager.OnAttachmentRejected.AddLambda([&](const FString& Owner, const FString& Error)
		{
			TestEqual(TEXT("Capacity rejection names the owning session"), Owner, Session);
			TestTrue(TEXT("Admission explains pending slots"), Error.Contains(TEXT("including those still preparing")));
			++Rejections;
		});
		TStrongObjectPtr<UCurveFloat> Object(NewObject<UCurveFloat>(GetTransientPackage(), NAME_None, RF_Transient));
		const auto AddFour = [&]
		{
			for (int32 Index = 0; Index < 3; ++Index)
				TestTrue(TEXT("Reference uses shared synchronous admission"), Manager.AddAssetReference(Session, Reference(Index)));
			// Synchronous call site as well as the reference method.
			Manager.AddObjectContext(Session, Object.Get());
			TestEqual(TEXT("Three references and one legacy object install"), Manager.GetAttachmentCount(Session), 4);
		};
		if (Order == 1) AddFour();
		for (int32 Index = 0; Index < 8; ++Index)
		{
			TestTrue(TEXT("All eight real worker reservations admitted"), Manager.QueuePreparation(Session, 1, [&, Index]
			{
				return [Gate, Index](const FAttachmentPreparationCancellation&)
				{
					if (Index == 0)
					{
						Gate->Entered->Trigger();
						if (!Gate->Release->Wait(5000)) Gate->TimedOut.store(true);
					}
					FAttachmentPreparationResult Result;
					Result.Attachment = MakeShared<FACPContextAttachment>(FileResult(Index));
					return Result;
				};
			}));
		}
		if (!TestTrue(TEXT("Worker reached the finite gate before synchronous additions"), Gate->Entered->Wait(5000))) return false;
		if (Order == 0) AddFour();
		TestEqual(TEXT("Eight pending slots remain reserved"), Manager.GetPendingAttachmentCount(Session), 8);
		TestFalse(TEXT("A fifth synchronous reference cannot steal a queued slot"), Manager.AddAssetReference(Session, Reference(5)));
		Manager.AddObjectContext(Session, Object.Get());
		TestEqual(TEXT("Legacy synchronous extras are also rejected"), Rejections, 2);
		int32 ExtraFactories = 0;
		TestFalse(TEXT("A later queued extra is rejected before its factory"), Manager.QueuePreparation(Session, 1, [&]
		{
			++ExtraFactories;
			return [](const FAttachmentPreparationCancellation&) { return FAttachmentPreparationResult(); };
		}));
		TestEqual(TEXT("Rejected extra has no factory side effects"), ExtraFactories, 0);
		TestEqual(TEXT("Rejection does not evict installed attachments"), Manager.GetAttachmentCount(Session), 4);
		Gate->Release->Trigger();
		TestTrue(TEXT("All completions and retirement finish"), WaitForCapacity([&] { return !Manager.DrainPreparationForTest(); }));
		TestFalse(TEXT("Gate did not time out"), Gate->TimedOut.load());
		TestEqual(TEXT("All four installed plus eight accepted preparations survive"), Manager.GetAttachmentCount(Session), 12);
		for (int32 Index = 0; Index < 8; ++Index)
		{
			const FString Expected = FString::Printf(TEXT("queued-%d"), Index);
			TestTrue(TEXT("Every accepted queued identity remains present"), Manager.GetAttachments(Session).ContainsByPredicate(
				[&](const FACPContextAttachment& Value) { return Value.Type == EACPAttachmentType::FileAsset && Value.FileAttachment.DisplayName == Expected; }));
		}
		TestEqual(TEXT("All session reservations are released"), Manager.GetPendingAttachmentCount(Session), 0);
		TestEqual(TEXT("Publication produces no extra rejection"), Rejections, 3);
	}

	{
		FACPAttachmentManager Manager;
		ON_SCOPE_EXIT { Manager.Shutdown(); };
		int32 ReleasedNotifications = 0;
		Manager.OnAttachmentsChanged.AddLambda([&](const FString& Session)
		{ if (Session == TEXT("early-return")) ++ReleasedNotifications; });
		AddExpectedMessagePlain(TEXT("ACPAttachment: Pixel count (1) does not match dimensions (2x2=4)"),
			ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		Manager.AddImageFromRawData(TEXT("early-return"), {FColor::Black}, 2, 2);
		TestTrue(TEXT("Actual serializer early return releases its scoped slot and refreshes pending state"),
			Manager.GetPendingAttachmentCount(TEXT("early-return")) == 0 && Manager.GetAttachmentCount(TEXT("early-return")) == 0
			&& ReleasedNotifications == 1 && !Manager.HasPreparationTickerForTest());
		TestFalse(TEXT("Clear during synchronous preparation prevents stale publication"),
			Manager.PrepareSynchronousAttachmentForTest(TEXT("reused"), [&]
			{
				Manager.ClearAllAttachments(TEXT("reused"));
				TestTrue(TEXT("Same-ID fresh generation can prepare"), Manager.QueuePreparation(TEXT("reused"), 1, []
				{
					return [](const FAttachmentPreparationCancellation&)
					{
						FAttachmentPreparationResult Result;
						Result.Attachment = MakeShared<FACPContextAttachment>(FileResult(2)); return Result;
					};
				}));
				return FileResult(1);
			}));
		TestEqual(TEXT("Stale synchronous completion does not consume fresh pending state"), Manager.GetPendingAttachmentCount(TEXT("reused")), 1);
		TestTrue(TEXT("Fresh generation drains"), WaitForCapacity([&] { return !Manager.DrainPreparationForTest(); }));
		if (TestEqual(TEXT("Only the fresh result is installed"), Manager.GetAttachmentCount(TEXT("reused")), 1))
			TestEqual(TEXT("Fresh identity survives clear/requeue"), Manager.GetAttachments(TEXT("reused"))[0].FileAttachment.DisplayName, FString(TEXT("queued-2")));
		TestFalse(TEXT("Shutdown during synchronous preparation prevents publication"),
			Manager.PrepareSynchronousAttachmentForTest(TEXT("shutdown"), [&] { Manager.Shutdown(); return FileResult(3); }));
		TestEqual(TEXT("No result resurrects a stopped manager"), Manager.GetAttachmentCount(TEXT("shutdown")), 0);
	}
	{
		FACPAttachmentManager Manager;
		ON_SCOPE_EXIT { Manager.Shutdown(); };
		bool bCleared = false;
		Manager.OnAttachmentsChanged.AddLambda([&](const FString& Session)
		{
			if (!bCleared && Manager.GetAttachmentCount(Session)) { bCleared = true; Manager.ClearAllAttachments(Session); }
		});
		TestTrue(TEXT("Publication may be cleared reentrantly after insertion"), Manager.AddAssetReference(TEXT("clear-notification"), Reference(0)));
		TestTrue(TEXT("No stale array access after the callback clears all content"), bCleared && Manager.GetAttachmentCount(TEXT("clear-notification")) == 0);
	}
	{
		FACPAttachmentManager Manager;
		const auto Gate = MakeShared<FCapacityGate, ESPMode::ThreadSafe>();
		ON_SCOPE_EXIT { Gate->Release->Trigger(); Manager.Shutdown(); };
		int32 Rejections = 0;
		Manager.OnAttachmentRejected.AddLambda([&](const FString&, const FString& Reason)
		{
			++Rejections;
			TestTrue(TEXT("Restore overflow has an explicit retryable reason"), Reason.Contains(TEXT("restored attachments filled")));
		});
		TestTrue(TEXT("Admit work before restore"), Manager.QueuePreparation(TEXT("restore"), 1, [&]
		{
			return [Gate](const FAttachmentPreparationCancellation&)
			{
				Gate->Entered->Trigger();
				if (!Gate->Release->Wait(5000)) Gate->TimedOut.store(true);
				FAttachmentPreparationResult Result;
				Result.Attachment = MakeShared<FACPContextAttachment>(FileResult(99)); return Result;
			};
		}));
		if (!TestTrue(TEXT("Restore fixture reaches finite gate"), Gate->Entered->Wait(5000))) return false;
		TArray<FACPContextAttachment> Restored;
		for (int32 Index = 0; Index < 12; ++Index) Restored.Add(FileResult(Index));
		Manager.RestoreAttachments(TEXT("restore"), Restored);
		Gate->Release->Trigger();
		TestTrue(TEXT("Overflow result and retirement drain"), WaitForCapacity([&] { return !Manager.DrainPreparationForTest(); }));
		TestFalse(TEXT("Overflow gate did not time out"), Gate->TimedOut.load());
		TestEqual(TEXT("One successful result is explicitly declined, not silently dropped"), Rejections, 1);
		TestEqual(TEXT("Restore keeps all twelve original attachments"), Manager.GetAttachmentCount(TEXT("restore")), 12);
		for (int32 Index = 0; Index < FMath::Min(12, Manager.GetAttachmentCount(TEXT("restore"))); ++Index)
			TestEqual(TEXT("Overflow never evicts or replaces restored identities"), Manager.GetAttachments(TEXT("restore"))[Index].AttachmentId, Restored[Index].AttachmentId);
		TestEqual(TEXT("Overflow releases its reservation"), Manager.GetPendingAttachmentCount(TEXT("restore")), 0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAttachmentReferenceSerializationTest, "NeoStack.NativeChat.Attachments.AssetReferenceSerialization",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAttachmentReferenceSerializationTest::RunTest(const FString&)
{
	FACPAttachmentManager Manager;
	ON_SCOPE_EXIT { Manager.Shutdown(); };
	const FACPAssetReference First{TEXT("/Game/Fixture/Unicode_\u4efb\u52a1.Unicode_\u4efb\u52a1"), TEXT("Unicode_\u4efb\u52a1"), TEXT("Texture2D"), TEXT("/Script/Engine.Texture2D")};
	TestTrue(TEXT("Actual reference admission succeeds"), Manager.AddAssetReference(TEXT("references"), First));
	TestTrue(TEXT("Second reference preserves order"), Manager.AddAssetReference(TEXT("references"), Reference(2)));
	const auto& Attachments = Manager.GetAttachments(TEXT("references"));
	if (!TestEqual(TEXT("Exactly two metadata attachments installed"), Attachments.Num(), 2)) return false;
	const FString FirstBody = TEXT("Asset reference (contents not loaded).\nPath: ") + First.AssetPath + TEXT("\nClass: /Script/Engine.Texture2D");
	TestEqual(TEXT("Stored path remains canonical and exact"), Attachments[0].GenericObjectAttachment.AssetPath, First.AssetPath);
	TestEqual(TEXT("Stored context distinguishes a reference from asset contents"), Attachments[0].GenericObjectAttachment.SerializedContext, FirstBody);
	const FString SecondBody = TEXT("Asset reference (contents not loaded).\nPath: /Game/Fixture/A2.A2\nClass: /Script/Engine.Blueprint");
	const FString Expected = TEXT("## Context Attachments\n\n### Texture2D: ") + First.DisplayName + TEXT("\n```\n") + FirstBody
		+ TEXT("\n```\n\n### Blueprint: A2\n```\n") + SecondBody + TEXT("\n```\n\n---\n\n");
	const auto Blocks = Manager.SerializeForPrompt(TEXT("references"));
	if (TestEqual(TEXT("Texture reference is one combined text block, not image data"), Blocks.Num(), 1))
	{
		TestEqual(TEXT("Exact existing text-block contract"), Blocks[0]->AsObject()->GetStringField(TEXT("type")), FString(TEXT("text")));
		TestEqual(TEXT("Prompt is self-contained and retains attachment ordering"), Blocks[0]->AsObject()->GetStringField(TEXT("text")), Expected);
	}
	const FString ExpectedMarkdown = TEXT("## Context Attachments\n\n### Texture2D: ") + First.DisplayName
		+ TEXT("\nPath: ") + First.AssetPath + TEXT("\n```\n") + FirstBody
		+ TEXT("\n```\n\n### Blueprint: A2\nPath: /Game/Fixture/A2.A2\n```\n") + SecondBody + TEXT("\n```\n\n---\n\n");
	TestEqual(TEXT("Markdown preserves its separate path field and full reference body"), Manager.SerializeAsMarkdown(TEXT("references")), ExpectedMarkdown);
	int32 Rejections = 0;
	Manager.OnAttachmentRejected.AddLambda([&](const FString&, const FString&) { ++Rejections; });
	FACPAssetReference Invalid = First; Invalid.AssetPath = FString::ChrN(4097, TEXT('x'));
	TestFalse(TEXT("Public metadata boundary rejects oversized input before publication"), Manager.AddAssetReference(TEXT("references"), Invalid));
	Invalid = First; Invalid.ClassName = TEXT("bad\nclass");
	TestFalse(TEXT("Control characters cannot alter reference framing"), Manager.AddAssetReference(TEXT("references"), Invalid));
	TestEqual(TEXT("Invalid references explain rejection exactly once"), Rejections, 2);
	TestEqual(TEXT("Rejected metadata does not consume a pending slot"), Manager.GetPendingAttachmentCount(TEXT("references")), 0);
	return true;
}
#endif
