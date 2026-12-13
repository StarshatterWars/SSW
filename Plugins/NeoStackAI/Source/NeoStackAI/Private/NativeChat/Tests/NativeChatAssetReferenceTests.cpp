// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatAssetReferenceIngress.h"
#include "Curves/CurveFloat.h"
#include "DragAndDrop/AssetDragDropOp.h"
#include "Input/DragAndDrop.h"
#include "Misc/AutomationTest.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "Widgets/SNullWidget.h"

namespace NeoStackNativeChat
{
namespace
{
FAssetData AssetFixture(const FString& Name)
{
	return FAssetData(FName(*(TEXT("/Game/NativeReferenceFixture/") + Name)), FName(TEXT("/Game/NativeReferenceFixture")),
		FName(*Name), FTopLevelAssetPath(FName(TEXT("/Script/Engine")), FName(TEXT("Blueprint"))));
}

void CheckAssetPartition(FAutomationTestBase& Test, const FNativeAssetReferenceIngressResult& Result)
{
	Test.TestEqual(TEXT("Every asset/folder candidate is added, rejected or skipped"), int64(Result.Added) + Result.Rejected + Result.Skipped, Result.Total);
	Test.TestTrue(TEXT("Independent candidate, reference and metadata work caps"), Result.Inspected <= 64 && Result.Added <= 12
		&& Result.Rejected <= Result.Inspected && Result.InvalidAssets <= Result.Rejected
		&& Result.Duplicates + int64(Result.SkippedFolders) <= Result.Skipped && Result.CharactersInspected <= 64 * 8192);
}

// UE Init eagerly calls GetAsset. Use an already-created isolated transient
// object in real event tests, and disable only thumbnail creation. Synthetic
// unloaded metadata is reserved for the pure receiver tests below.
class FAssetReferenceDragFixture final : public FAssetDragDropOp
{
public:
	static TSharedRef<FAssetReferenceDragFixture> New(TArray<FAssetData> Assets, TArray<FString> Folders = {})
	{
		const auto Operation = MakeShared<FAssetReferenceDragFixture>();
		Operation->Init(MoveTemp(Assets), MoveTemp(Folders), static_cast<UActorFactory*>(nullptr));
		Operation->Construct();
		return Operation;
	}
protected:
	void InitThumbnail() override {}
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAssetReferenceBoundsTest, "NeoStack.NativeChat.Attachments.AssetReferenceBounds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeAssetReferenceBoundsTest::RunTest(const FString&)
{
	const FNativeAttachmentTarget Target{TEXT("selected"), 1};
	const auto Current = [&](const FNativeAttachmentTarget& Value) { return Value.SessionId == Target.SessionId && Value.Generation == Target.Generation; };
	TArray<FACPAssetReference> Added;
	const auto Add = [&](const FString& Session, const FACPAssetReference& Value)
	{
		TestEqual(TEXT("Metadata goes to selected chat"), Session, Target.SessionId);
		Added.Add(Value); return true;
	};
	const TArray<FAssetData> Mixed{AssetFixture(TEXT("Case")), AssetFixture(TEXT("Case")), AssetFixture(TEXT("case")),
		AssetFixture(TEXT("Unicode_\u4efb\u52a1")), FAssetData(), AssetFixture(TEXT("bad\nname"))};
	TestNull(TEXT("Synthetic reference has no loaded object before admission"), FindObject<UObject>(nullptr, TEXT("/Game/NativeReferenceFixture/Case.Case")));
	const auto Result = AdmitNativeAssetReferences(Mixed, 3, Target, Current, Add);
	CheckAssetPartition(*this, Result);
	TestTrue(TEXT("Only explicit valid metadata is admitted; folders are not traversed"), Result.Added == 3
		&& Result.Duplicates == 1 && Result.InvalidAssets == 2 && Result.SkippedFolders == 3 && Result.Total == 9);
	if (TestEqual(TEXT("Three independent exact paths captured"), Added.Num(), 3))
	{
		TestTrue(TEXT("Object path case is preserved and not collapsed by FString set equality"),
			Added[0].AssetPath.Equals(TEXT("/Game/NativeReferenceFixture/Case.Case"), ESearchCase::CaseSensitive)
			&& Added[1].AssetPath.Equals(TEXT("/Game/NativeReferenceFixture/case.case"), ESearchCase::CaseSensitive));
		TestEqual(TEXT("Unicode name is intact"), Added[2].DisplayName, FString(TEXT("Unicode_\u4efb\u52a1")));
		TestEqual(TEXT("Full class path is preserved without resolving UClass"), Added[0].ClassPath, FString(TEXT("/Script/Engine.Blueprint")));
	}
	TestNull(TEXT("Metadata admission does not load the synthetic asset"), FindObject<UObject>(nullptr, TEXT("/Game/NativeReferenceFixture/Case.Case")));
	TestTrue(TEXT("Result describes references and skipped folders"), Result.Details().ToString().Contains(TEXT("image pixels are not attached"))
		&& Result.Details().ToString().Contains(TEXT("Folders were skipped")));
	Added.Reset();
	TArray<FAssetData> Many;
	for (int32 Index = 0; Index < 1000; ++Index) Many.Add(AssetFixture(FString::Printf(TEXT("Item%d"), Index)));
	const auto Limited = AdmitNativeAssetReferences(Many, 1000, Target, Current, Add);
	CheckAssetPartition(*this, Limited);
	TestTrue(TEXT("Large drag stops immediately at 12 accepted references"), Limited.Added == 12 && Limited.Inspected == 12
		&& Limited.Skipped == 1988 && Limited.bAcceptanceLimitReached);
	Added.Reset();
	Many.Init(AssetFixture(TEXT("Repeated")), 1000);
	const auto Repeated = AdmitNativeAssetReferences(Many, 0, Target, Current, Add);
	CheckAssetPartition(*this, Repeated);
	TestTrue(TEXT("Duplicate scan stops at 64, without inspecting or claiming duplicate tail entries"), Repeated.Added == 1
		&& Repeated.Inspected == 64 && Repeated.Duplicates == 63 && Repeated.Skipped == 999 && Repeated.bScanLimitReached);
	const TArray<FAssetData> Empty;
	const auto Folders = AdmitNativeAssetReferences(Empty, MAX_int32, Target, Current, Add);
	CheckAssetPartition(*this, Folders);
	TestTrue(TEXT("Folder counts use wide arithmetic without enumeration"), Folders.Total == MAX_int32 && Folders.Skipped == MAX_int32 && Folders.Inspected == 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAssetReferenceOwnershipTest, "NeoStack.NativeChat.Attachments.AssetReferenceOwnership",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeAssetReferenceOwnershipTest::RunTest(const FString&)
{
	FNativeAttachmentTarget Target{TEXT("first"), 7}, Current = Target;
	const auto Validate = [&](const FNativeAttachmentTarget& Value) { return Value.SessionId == Current.SessionId && Value.Generation == Current.Generation; };
	const TArray<FAssetData> Assets{AssetFixture(TEXT("A")), AssetFixture(TEXT("B")), AssetFixture(TEXT("C"))};
	int32 Calls = 0;
	const auto Changed = AdmitNativeAssetReferences(Assets, 2, Target, Validate, [&](const FString& Session, const FACPAssetReference&)
	{
		++Calls; TestEqual(TEXT("First callback uses captured target"), Session, FString(TEXT("first")));
		Current = {TEXT("second"), 8}; return true;
	});
	CheckAssetPartition(*this, Changed);
	TestTrue(TEXT("Session change during synchronous publication stops remaining references"), Calls == 1 && Changed.Added == 1 && Changed.bOwnerChanged && Changed.Skipped == 4);
	Current = Target; Calls = 0;
	const auto Replaced = AdmitNativeAssetReferences(Assets, 0, Target, Validate, [&](const FString&, const FACPAssetReference&)
	{ ++Calls; ++Current.Generation; return true; });
	TestTrue(TEXT("Same-ID view generation replacement is stale"), Replaced.bOwnerChanged && Calls == 1 && Replaced.Skipped == 2);
	Current = Target; Calls = 0;
	const auto Mutated = AdmitNativeAssetReferences(Assets, 0, Target, Validate, [&](const FString&, const FACPAssetReference&)
	{ ++Calls; ++Target.Generation; Current = Target; return true; });
	TestTrue(TEXT("Caller mutation cannot change the helper's snapshot"), Mutated.bOwnerChanged && Calls == 1);
	Current = Target; Calls = 0;
	const auto Full = AdmitNativeAssetReferences(Assets, 0, Target, Validate, [&](const FString&, const FACPAssetReference&) { return ++Calls == 1; });
	CheckAssetPartition(*this, Full);
	TestTrue(TEXT("First rejected admission stops callbacks with accurate result"), Calls == 2 && Full.Added == 1 && Full.Rejected == 1 && Full.Skipped == 1 && Full.bAdmissionRejected);
	Current.SessionId.Reset(); Calls = 0;
	const auto Closed = AdmitNativeAssetReferences(Assets, 0, Target, Validate, [&](const FString&, const FACPAssetReference&) { ++Calls; return true; });
	TestTrue(TEXT("Closed owner is rejected before metadata inspection"), Calls == 0 && Closed.Inspected == 0 && Closed.bOwnerChanged && Closed.Skipped == 3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAssetReferenceDragTest, "NeoStack.NativeChat.Attachments.AssetReferenceDragRouting",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeAssetReferenceDragTest::RunTest(const FString&)
{
	TStrongObjectPtr<UCurveFloat> Object(NewObject<UCurveFloat>(GetTransientPackage(), NAME_None, RF_Transient));
	const FAssetData Asset(Object.Get());
	const FString ExpectedPath = Object->GetPathName();
	FNativeAttachmentTarget Current{TEXT("native-chat"), 1};
	int32 Captures = 0, Added = 0, Reports = 0;
	FNativeAssetReferenceIngressResult Report;
	FNativeAttachmentTarget ReportTarget;
	const auto Widget = SNew(SNativeAttachmentDropTarget)
		.CaptureTarget(FNativeAttachmentTargetCapture::CreateLambda([&] { ++Captures; return Current; }))
		.IsCurrent(FNativeAttachmentTargetValidation::CreateLambda([&](const FNativeAttachmentTarget& Value)
		{ return Value.SessionId == Current.SessionId && Value.Generation == Current.Generation; }))
		.OnAssetsCompleted(FNativeAssetReferenceIngressCompleted::CreateLambda([&](const FNativeAttachmentTarget& Owner, const FNativeAssetReferenceIngressResult& Result)
		{ ++Reports; Report = Result; ReportTarget = Owner; }))
		.AddAsset([&](const FString& Owner, const FACPAssetReference& Reference)
		{
			++Added;
			TestEqual(TEXT("Asset drop stays with selected owner"), Owner, FString(TEXT("native-chat")));
			TestEqual(TEXT("Actual asset metadata reaches receiver unchanged"), Reference.AssetPath, ExpectedPath);
			TestEqual(TEXT("Concrete fixture class is reported from metadata"), Reference.ClassName, FString(TEXT("CurveFloat")));
			TestEqual(TEXT("Concrete fixture class path remains exact"), Reference.ClassPath, FString(TEXT("/Script/Engine.CurveFloat")));
			return true;
		})
		[SNullWidget::NullWidget];
	const FGeometry Geometry;
	const FPointerEvent Pointer;
	const FDragDropEvent Drag(Pointer, FAssetReferenceDragFixture::New({Asset}, {TEXT("/Game/DoNotEnumerate")}));
	Widget->OnDragEnter(Geometry, Drag);
	TestTrue(TEXT("Actual explicit-asset drag is recognized"), Widget->OnDragOver(Geometry, Drag).IsEventHandled());
	TestTrue(TEXT("Actual mixed asset drop is handled"), Widget->OnDrop(Geometry, Drag).IsEventHandled());
	TestTrue(TEXT("One explicit asset added, folder only counted/skipped"), Captures == 1 && Added == 1 && Reports == 1 && Report.Added == 1 && Report.SkippedFolders == 1);
	TestFalse(TEXT("Consumed operation cannot be replayed"), Widget->OnDrop(Geometry, Drag).IsEventHandled());
	Widget->OnDragEnter(Geometry, Drag); ++Current.Generation;
	TestFalse(TEXT("Stale same-ID generation disables acceptance"), Widget->OnDragOver(Geometry, Drag).IsEventHandled());
	Widget->OnDrop(Geometry, Drag);
	TestTrue(TEXT("Drop does not recapture a changed view"), Captures == 2 && Added == 1 && Report.bOwnerChanged && ReportTarget.Generation == 1);
	Widget->OnDragEnter(Geometry, Drag); Current.SessionId.Reset();
	Widget->OnDrop(Geometry, Drag);
	TestTrue(TEXT("Closed selected chat cannot receive an old drag"), Added == 1 && Report.bOwnerChanged);
	Current = {TEXT("native-chat"), 3};
	const FDragDropEvent Folders(Pointer, FAssetReferenceDragFixture::New({}, {TEXT("/Game/DoNotEnumerate")}));
	Widget->OnDragEnter(Geometry, Folders);
	TestFalse(TEXT("Folder-only operation stays unhandled"), Widget->OnDrop(Geometry, Folders).IsEventHandled());
	Widget->OnDragEnter(Geometry, Drag);
	const FDragDropEvent Other(Pointer, FAssetReferenceDragFixture::New({Asset}));
	TestFalse(TEXT("Different operation cannot reuse another drag snapshot"), Widget->OnDrop(Geometry, Other).IsEventHandled());
	Widget->OnDragEnter(Geometry, Drag); Widget->OnDragLeave(Drag);
	TestFalse(TEXT("Leave releases owner and operation"), Widget->OnDrop(Geometry, Drag).IsEventHandled());
	return true;
}
}
#endif
