// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatAttachmentIngress.h"

#include "Input/DragAndDrop.h"
#include "Misc/AutomationTest.h"
#include "Widgets/SNullWidget.h"

namespace NeoStackNativeChat
{
namespace
{
void CheckPartition(FAutomationTestBase& Test, const FNativeAttachmentIngressResult& Result)
{
	Test.TestEqual(TEXT("Every candidate is accepted, rejected or skipped"),
		Result.Accepted + Result.Rejected + Result.Skipped, Result.Total);
	Test.TestTrue(TEXT("Inspection and accepted counts are independently bounded"),
		Result.Inspected <= 64 && Result.Accepted <= 12 && Result.Rejected <= Result.Inspected
		&& Result.Duplicates <= Result.Skipped && Result.InvalidPaths + Result.UnsupportedImages <= Result.Rejected
		&& Result.PathCharactersInspected <= 64 * 4096);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAttachmentIngressBoundsTest,
	"NeoStack.NativeChat.Attachments.IngressBounds", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeAttachmentIngressBoundsTest::RunTest(const FString&)
{
	const FNativeAttachmentTarget Target{TEXT("selected-chat"), 7};
	const auto Current = [&](const FNativeAttachmentTarget& Value)
	{ return Value.SessionId == Target.SessionId && Value.Generation == Target.Generation; };
	TArray<FString> Queued;
	TArray<bool> ImageRoutes;
	const auto Queue = [&](const FString& Session, const FString& Path, bool bImage)
	{
		TestEqual(TEXT("Admission uses the selected owner"), Session, FString(TEXT("selected-chat")));
		Queued.Add(Path); ImageRoutes.Add(bImage); return true;
	};
	const TArray<FString> Mixed{
		TEXT("C:/fixture/a.PNG"), TEXT("C:/fixture/a.PNG"), TEXT("C:/fixture/b.JpEg"),
		TEXT("C:/fixture/c.webp"), TEXT("C:/fixture/d.bmp"), TEXT("C:/fixture/folder"),
		TEXT(""), TEXT("C:/fixture/bad\nname.txt"), FString::ChrN(4097, TEXT('x'))};
	const auto MixedResult = AdmitNativeAttachmentPaths(Mixed, Target, Current, Queue);
	CheckPartition(*this, MixedResult);
	TestEqual(TEXT("Only unique valid supported candidate paths are queued"), MixedResult.Accepted, 3);
	TestEqual(TEXT("Duplicate is skipped once"), MixedResult.Duplicates, 1);
	TestEqual(TEXT("Empty, control and oversized paths are rejected"), MixedResult.InvalidPaths, 3);
	TestEqual(TEXT("Unsupported images are rejected instead of becoming metadata-only files"), MixedResult.UnsupportedImages, 2);
	TestTrue(TEXT("Only PNG/JPEG take the supported image route"), ImageRoutes.Num() == 3
		&& ImageRoutes[0] && ImageRoutes[1] && !ImageRoutes[2]);
	TestTrue(TEXT("Folder-looking path is passed unchanged without probing or recursion"),
		Queued.Num() == 3 && Queued[2] == TEXT("C:/fixture/folder"));
	TestTrue(TEXT("Unsupported image rejection tells users how to recover"), MixedResult.Details().ToString().Contains(TEXT("Convert them to PNG or JPEG")));
	TestFalse(TEXT("User paths are not exposed in aggregate diagnostics"), MixedResult.Details().ToString().Contains(TEXT("fixture")));
	TestTrue(TEXT("Queued copy does not imply successful preparation"), MixedResult.Details().ToString().Contains(TEXT("still being prepared")));

	Queued.Reset(); ImageRoutes.Reset();
	const TArray<FString> ExactPaths{TEXT("C:/fixture/Case.txt"), TEXT("C:/fixture/case.txt"),
		TEXT("C:/fixture/\u4efb\u52a1-\U0001f4ce.png"), FString::ChrN(4092, TEXT('a')) + TEXT(".png")};
	const auto ExactResult = AdmitNativeAttachmentPaths(ExactPaths, Target, Current, Queue);
	CheckPartition(*this, ExactResult);
	TestTrue(TEXT("Case, Unicode and the inclusive character ceiling retain exact original paths"), Queued == ExactPaths);
	TestEqual(TEXT("Lexical dedup never guesses filesystem case semantics"), ExactResult.Accepted, 4);

	Queued.Reset(); ImageRoutes.Reset();
	const TArray<FString> OtherImages{TEXT("animation.GIF"), TEXT("scan.tiff"), TEXT("render.EXR"), TEXT("icon.ico"),
		TEXT("texture.dds"), TEXT("photo.avif"), TEXT("photo.heic"), TEXT("vector.svg")};
	const auto Unsupported = AdmitNativeAttachmentPaths(OtherImages, Target, Current, Queue);
	CheckPartition(*this, Unsupported);
	TestTrue(TEXT("Known unsupported image families never fall through to file-reference preparation"),
		Unsupported.UnsupportedImages == OtherImages.Num() && Unsupported.Rejected == OtherImages.Num() && Queued.IsEmpty());
	const TArray<FString> References{TEXT("notes.txt"), TEXT("manual.pdf"), TEXT("source.cpp"), TEXT("data.bin")};
	const auto ReferenceResult = AdmitNativeAttachmentPaths(References, Target, Current, Queue);
	CheckPartition(*this, ReferenceResult);
	TestTrue(TEXT("Existing generic text/PDF/file-reference routes remain available"), Queued == References
		&& ReferenceResult.Accepted == 4 && ReferenceResult.UnsupportedImages == 0);
	TestFalse(TEXT("Generic references never claim an image route"), ImageRoutes.Contains(true));

	Queued.Reset(); ImageRoutes.Reset();
	TArray<FString> Many;
	for (int32 Index = 0; Index < 1000; ++Index) Many.Add(FString::Printf(TEXT("C:/fixture/%d.txt"), Index));
	const auto ManyResult = AdmitNativeAttachmentPaths(Many, Target, Current, Queue);
	CheckPartition(*this, ManyResult);
	TestEqual(TEXT("Large selection queues at most twelve"), Queued.Num(), 12);
	TestEqual(TEXT("Tail count uses array length without scanning it"), ManyResult.Skipped, 988);
	TestEqual(TEXT("Acceptance limit stops candidate inspection immediately"), ManyResult.Inspected, 12);
	TestTrue(TEXT("Acceptance cap is explained"), ManyResult.bAcceptanceLimitReached);

	Queued.Reset(); ImageRoutes.Reset();
	Many.Init(TEXT("C:/fixture/repeated.txt"), 1000);
	const auto Repeated = AdmitNativeAttachmentPaths(Many, Target, Current, Queue);
	CheckPartition(*this, Repeated);
	TestEqual(TEXT("Duplicate scan has its own finite ceiling"), Repeated.Inspected, 64);
	TestEqual(TEXT("Only inspected duplicates are claimed as duplicates"), Repeated.Duplicates, 63);
	TestEqual(TEXT("Uninspected tail still belongs to skipped partition"), Repeated.Skipped, 999);
	TestEqual(TEXT("Repeated path queues only once"), Repeated.Accepted, 1);
	TestTrue(TEXT("Scan limit is reported separately"), Repeated.bScanLimitReached);

	Queued.Reset(); ImageRoutes.Reset();
	Many = {FString::ChrN(1024 * 1024, TEXT('x'))};
	const auto Oversized = AdmitNativeAttachmentPaths(Many, Target, Current, Queue);
	CheckPartition(*this, Oversized);
	TestEqual(TEXT("Oversized path rejected using length before scanning its characters"), Oversized.PathCharactersInspected, 0);
	TestEqual(TEXT("Oversized path never enters queue"), Queued.Num(), 0);
	FString EmbeddedNull = TEXT("abc.txt"); EmbeddedNull[1] = TCHAR(0);
	const TArray<FString> NullPath{EmbeddedNull};
	const auto NullResult = AdmitNativeAttachmentPaths(NullPath, Target, Current, Queue);
	CheckPartition(*this, NullResult);
	TestTrue(TEXT("Embedded NUL is rejected before path utilities or queue see it"), NullResult.InvalidPaths == 1
		&& NullResult.PathCharactersInspected == 2 && Queued.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAttachmentIngressOwnershipTest,
	"NeoStack.NativeChat.Attachments.IngressOwnership", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeAttachmentIngressOwnershipTest::RunTest(const FString&)
{
	FNativeAttachmentTarget Target{TEXT("chat-a"), 1};
	FNativeAttachmentTarget Current = Target;
	const TArray<FString> Paths{TEXT("a.txt"), TEXT("b.txt"), TEXT("c.txt")};
	int32 Calls = 0;
	const auto Validate = [&](const FNativeAttachmentTarget& Expected)
	{ return Expected.SessionId == Current.SessionId && Expected.Generation == Current.Generation; };
	const auto Changed = AdmitNativeAttachmentPaths(Paths, Target, Validate,
		[&](const FString& Session, const FString&, bool)
		{
			++Calls; TestEqual(TEXT("First admission belongs to captured chat"), Session, FString(TEXT("chat-a")));
			Current = {TEXT("chat-b"), 2}; return true;
		});
	CheckPartition(*this, Changed);
	TestTrue(TEXT("Synchronous queue callback cannot retarget remaining paths"), Changed.bOwnerChanged && Calls == 1
		&& Changed.Accepted == 1 && Changed.Skipped == 2);

	Calls = 0; Current = Target;
	const auto Reused = AdmitNativeAttachmentPaths(Paths, Target, Validate,
		[&](const FString&, const FString&, bool) { ++Calls; ++Current.Generation; return true; });
	CheckPartition(*this, Reused);
	TestTrue(TEXT("Same session ID with replaced view generation is stale"), Reused.bOwnerChanged && Calls == 1);

	Calls = 0; Current = Target;
	const auto CallerMutated = AdmitNativeAttachmentPaths(Paths, Target, Validate,
		[&](const FString&, const FString&, bool)
		{
			++Calls; Target.Generation = 3; Current = Target; return true;
		});
	CheckPartition(*this, CallerMutated);
	TestTrue(TEXT("Caller mutation cannot rewrite the helper's owned target snapshot"), CallerMutated.bOwnerChanged && Calls == 1);

	Calls = 0; Current = Target;
	const auto Rejected = AdmitNativeAttachmentPaths(Paths, Target, Validate,
		[&](const FString&, const FString&, bool) { return ++Calls == 1; });
	CheckPartition(*this, Rejected);
	TestTrue(TEXT("First capacity rejection stops further callbacks"), Calls == 2 && Rejected.Accepted == 1
		&& Rejected.Rejected == 1 && Rejected.Skipped == 1 && Rejected.bQueueRejected);

	Calls = 0; Current.SessionId.Reset();
	const auto Closed = AdmitNativeAttachmentPaths(Paths, Target, Validate,
		[&](const FString&, const FString&, bool) { ++Calls; return true; });
	CheckPartition(*this, Closed);
	TestTrue(TEXT("Closed owner rejects batch before inspecting paths or invoking queue"), Closed.bOwnerChanged
		&& Closed.Inspected == 0 && Closed.Skipped == 3 && Calls == 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAttachmentIngressDragTest,
	"NeoStack.NativeChat.Attachments.IngressDragRouting", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeAttachmentIngressDragTest::RunTest(const FString&)
{
	FNativeAttachmentTarget Current{TEXT("selected-native-chat"), 11};
	int32 Captures = 0, Queued = 0, Reports = 0;
	FNativeAttachmentTarget ReportTarget;
	FNativeAttachmentIngressResult Report;
	const auto Widget = SNew(SNativeAttachmentDropTarget)
		.CaptureTarget(FNativeAttachmentTargetCapture::CreateLambda([&] { ++Captures; return Current; }))
		.IsCurrent(FNativeAttachmentTargetValidation::CreateLambda([&](const FNativeAttachmentTarget& Target)
		{ return Target.SessionId == Current.SessionId && Target.Generation == Current.Generation; }))
		.OnCompleted(FNativeAttachmentIngressCompleted::CreateLambda([&](const FNativeAttachmentTarget& Target, const FNativeAttachmentIngressResult& Result)
		{ ++Reports; ReportTarget = Target; Report = Result; }))
		.QueuePath([&](const FString& Session, const FString& Path, bool bImage)
		{
			++Queued;
			TestEqual(TEXT("Drop routes to captured native chat"), Session, FString(TEXT("selected-native-chat")));
			TestTrue(TEXT("Drop passes actual path and image route"), Path == TEXT("C:/fixture/drop.png") && bImage);
			return true;
		})
		[SNullWidget::NullWidget];
	const FGeometry Geometry;
	const FPointerEvent Pointer;
	const FDragDropEvent Text(Pointer, FExternalDragOperation::NewText(TEXT("Dragged text")));
	Widget->OnDragEnter(Geometry, Text);
	TestFalse(TEXT("External text drag remains unhandled without querying GetFiles"), Widget->OnDragOver(Geometry, Text).IsEventHandled());
	TestFalse(TEXT("External text drop remains Slate-owned without an ensure"), Widget->OnDrop(Geometry, Text).IsEventHandled());
	TestEqual(TEXT("Text does not capture a chat or queue files"), Captures + Queued + Reports, 0);
	const FDragDropEvent Empty(Pointer, FExternalDragOperation::NewFiles({}));
	Widget->OnDragEnter(Geometry, Empty);
	TestFalse(TEXT("Empty file payload is unhandled"), Widget->OnDrop(Geometry, Empty).IsEventHandled());
	const FDragDropEvent Files(Pointer, FExternalDragOperation::NewFiles({TEXT("C:/fixture/drop.png")}));
	Widget->OnDragEnter(Geometry, Files);
	TestTrue(TEXT("Real external file drag is accepted"), Widget->OnDragOver(Geometry, Files).IsEventHandled());
	TestTrue(TEXT("Real external file drop is handled"), Widget->OnDrop(Geometry, Files).IsEventHandled());
	TestTrue(TEXT("One drop captures and queues once"), Captures == 1 && Queued == 1 && Reports == 1 && Report.Accepted == 1);
	TestFalse(TEXT("Consumed drop cannot queue again without another enter"), Widget->OnDrop(Geometry, Files).IsEventHandled());

	Widget->OnDragEnter(Geometry, Files);
	Current.SessionId = TEXT("other-native-chat"); ++Current.Generation;
	TestFalse(TEXT("Changed owner disables hover acceptance"), Widget->OnDragOver(Geometry, Files).IsEventHandled());
	TestTrue(TEXT("Stale file drop is consumed with an explicit skipped result"), Widget->OnDrop(Geometry, Files).IsEventHandled());
	TestTrue(TEXT("Drop never recaptures the new chat"), Captures == 2 && Queued == 1 && Reports == 2
		&& ReportTarget.SessionId == TEXT("selected-native-chat") && Report.bOwnerChanged && Report.Skipped == 1);

	Current = {TEXT("selected-native-chat"), 13};
	Widget->OnDragEnter(Geometry, Files);
	++Current.Generation;
	Widget->OnDrop(Geometry, Files);
	TestTrue(TEXT("Reused session identity cannot accept old drag generation"), Queued == 1 && Report.bOwnerChanged);

	Widget->OnDragEnter(Geometry, Files);
	const FDragDropEvent DifferentOperation(Pointer, FExternalDragOperation::NewFiles({TEXT("C:/fixture/drop.png")}));
	TestFalse(TEXT("An unrelated operation cannot reuse another drag's owner"), Widget->OnDrop(Geometry, DifferentOperation).IsEventHandled());
	Widget->OnDragEnter(Geometry, Files); Widget->OnDragLeave(Files);
	TestFalse(TEXT("Leaving clears captured owner and drop outline"), Widget->OnDrop(Geometry, Files).IsEventHandled());
	return true;
}
}
#endif
