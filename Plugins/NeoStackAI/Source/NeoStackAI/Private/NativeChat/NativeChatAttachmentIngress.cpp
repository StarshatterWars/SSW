// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatAttachmentIngress.h"
#include "NativeChat/NativeChatAssetReferenceIngress.h"

#include "ACPAttachmentManager.h"
#include "Input/DragAndDrop.h"
#include "DragAndDrop/AssetDragDropOp.h"
#include "Misc/Paths.h"
#include "Styling/StyleColors.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SOverlay.h"

#define LOCTEXT_NAMESPACE "NativeAttachmentIngress"

namespace NeoStackNativeChat
{
namespace
{
bool IsUnsupportedImageExtension(const FString& Extension)
{
	static constexpr const TCHAR* Extensions[] = {
		TEXT("bmp"), TEXT("webp"), TEXT("gif"), TEXT("tif"), TEXT("tiff"), TEXT("exr"), TEXT("hdr"),
		TEXT("ico"), TEXT("icns"), TEXT("tga"), TEXT("dds"), TEXT("psd"), TEXT("avif"), TEXT("heic"),
		TEXT("heif"), TEXT("svg"), TEXT("pcx"), TEXT("pnm"), TEXT("ppm"), TEXT("pgm"), TEXT("pbm"),
		TEXT("jxl"), TEXT("jp2"), TEXT("j2k")};
	for (const TCHAR* Candidate : Extensions)
		if (Extension.Equals(Candidate, ESearchCase::CaseSensitive)) return true;
	return false;
}
}

FText FNativeAttachmentIngressResult::Summary() const
{
	return FText::Format(LOCTEXT("Summary", "Queued: {0} · Rejected: {1} · Skipped: {2}"),
		FText::AsNumber(Accepted), FText::AsNumber(Rejected), FText::AsNumber(Skipped));
}

FText FNativeAttachmentIngressResult::Details() const
{
	TArray<FString> Reasons;
	if (Accepted) Reasons.Add(LOCTEXT("QueuedDetail", "Queued files are still being prepared; unreadable files can fail afterward.").ToString());
	if (InvalidPaths) Reasons.Add(LOCTEXT("InvalidDetail", "Empty paths, paths over 4096 characters, and paths containing control characters were rejected.").ToString());
	if (UnsupportedImages) Reasons.Add(LOCTEXT("UnsupportedImagesDetail", "Unsupported image files were rejected. Convert them to PNG or JPEG before attaching them.").ToString());
	if (Duplicates) Reasons.Add(LOCTEXT("DuplicateDetail", "Repeated paths were skipped using exact spelling.").ToString());
	if (bQueueRejected) Reasons.Add(LOCTEXT("CapacityDetail", "The attachment queue declined a file. Remaining files were not submitted; wait for current preparation to finish before retrying.").ToString());
	if (bOwnerChanged) Reasons.Add(LOCTEXT("OwnerDetail", "The chat changed or closed. Remaining files were not submitted.").ToString());
	if (bScanLimitReached) Reasons.Add(LOCTEXT("ScanDetail", "Only the first 64 file candidates were inspected. Remaining files were skipped.").ToString());
	if (bAcceptanceLimitReached) Reasons.Add(LOCTEXT("CountDetail", "At most 12 unique files can be queued in one batch. Remaining files were skipped.").ToString());
	return FText::FromString(FString::Join(Reasons, TEXT("\n")));
}

FNativeAttachmentIngressResult AdmitNativeAttachmentPaths(const TArray<FString>& Paths,
	const FNativeAttachmentTarget& Target, TFunctionRef<bool(const FNativeAttachmentTarget&)> IsCurrent,
	TFunctionRef<bool(const FString&, const FString&, bool)> Queue)
{
	check(IsInGameThread());
	FNativeAttachmentIngressResult Result;
	Result.Total = Paths.Num();
	const FNativeAttachmentTarget Owner = Target;
	// FString's default set equality is case-insensitive. Keep at most twelve
	// accepted spellings and compare explicitly, including on case-sensitive disks.
	TArray<FString> Seen;
	for (int32 Index = 0; Index < Paths.Num(); ++Index)
	{
		if (!Owner.IsSet() || !IsCurrent(Owner)) { Result.bOwnerChanged = true; break; }
		if (Result.Inspected == NativeAttachmentMaxCandidates) { Result.bScanLimitReached = true; break; }
		if (Result.Accepted == NativeAttachmentMaxAccepted) { Result.bAcceptanceLimitReached = true; break; }
		++Result.Inspected;
		const FString& Path = Paths[Index];
		bool bValid = !Path.IsEmpty() && Path.Len() <= NativeAttachmentMaxPathCharacters;
		// No path normalization or filesystem work: preserve the user's exact path.
		for (int32 Character = 0; bValid && Character < Path.Len(); ++Character)
		{
			++Result.PathCharactersInspected;
			bValid = Path[Character] >= TEXT(' ') && Path[Character] != TCHAR(127);
		}
		if (!bValid) { ++Result.InvalidPaths; ++Result.Rejected; continue; }
		if (Seen.ContainsByPredicate([&Path](const FString& Previous)
			{ return Previous.Equals(Path, ESearchCase::CaseSensitive); }))
		{
			++Result.Duplicates; continue;
		}
		const FString Extension = FPaths::GetExtension(Path).ToLower();
		if (IsUnsupportedImageExtension(Extension))
		{
			++Result.UnsupportedImages; ++Result.Rejected; continue;
		}
		Seen.Add(Path);
		const bool bImage = Extension == TEXT("png") || Extension == TEXT("jpg") || Extension == TEXT("jpeg");
		const bool bAccepted = Queue(Owner.SessionId, Path, bImage);
		if (bAccepted) ++Result.Accepted;
		else { ++Result.Rejected; Result.bQueueRejected = true; }
		// Queue callbacks may switch/close the selected chat or replace its view.
		if (!IsCurrent(Owner)) Result.bOwnerChanged = true;
		if (!bAccepted || Result.bOwnerChanged) break;
	}
	Result.Skipped = Result.Total - Result.Accepted - Result.Rejected;
	check(Result.Skipped >= 0 && Result.Inspected <= NativeAttachmentMaxCandidates);
	return Result;
}

FNativeAttachmentIngressResult AdmitNativeAttachmentPaths(const TArray<FString>& Paths,
	const FNativeAttachmentTarget& Target, TFunctionRef<bool(const FNativeAttachmentTarget&)> IsCurrent)
{
	return AdmitNativeAttachmentPaths(Paths, Target, IsCurrent, [](const FString& Session, const FString& Path, bool bImage)
	{
		return bImage ? FACPAttachmentManager::Get().QueueImageFromFile(Session, Path)
			: FACPAttachmentManager::Get().QueueFileFromPath(Session, Path);
	});
}

void SNativeAttachmentDropTarget::Construct(const FArguments& Args)
{
	CaptureTarget = Args._CaptureTarget;
	IsCurrent = Args._IsCurrent;
	OnCompleted = Args._OnCompleted;
	OnAssetsCompleted = Args._OnAssetsCompleted;
	QueuePath = Args._QueuePath;
	AddAsset = Args._AddAsset;
	OutlineBrush = FSlateRoundedBoxBrush(FLinearColor::Transparent, 12.0f, FStyleColors::Primary, 1.0f);
	ChildSlot
	[
		SNew(SOverlay)
		+ SOverlay::Slot()[Args._Content.Widget]
		+ SOverlay::Slot()
		[
			SAssignNew(Outline, SBorder).Tag("NativeChat.FileDropOutline")
			.Padding(0).BorderImage(&OutlineBrush).Visibility(EVisibility::Collapsed)
		]
	];
}

void SNativeAttachmentDropTarget::ShowOutline(bool bShow)
{
	Outline->SetVisibility(bShow ? EVisibility::HitTestInvisible : EVisibility::Collapsed);
}

void SNativeAttachmentDropTarget::ResetDrag()
{
	DragTarget.Reset(); DragOperation.Reset(); ShowOutline(false);
}

bool SNativeAttachmentDropTarget::IsTargetCurrent() const
{
	return DragTarget.IsSet() && DragTarget->IsSet() && IsCurrent.IsBound() && IsCurrent.Execute(*DragTarget);
}

bool SNativeAttachmentDropTarget::IsMatchingDrag(const FDragDropEvent& Event) const
{
	if (DragOperation.Pin() != Event.GetOperation()) return false;
	if (const auto Assets = Event.GetOperationAs<FAssetDragDropOp>()) return Assets->HasAssets();
	const auto Files = Event.GetOperationAs<FExternalDragOperation>();
	// GetFiles itself ensures HasFiles in UE5.8, so never call it for NewText.
	return Files && Files->HasFiles() && !Files->GetFiles().IsEmpty();
}

void SNativeAttachmentDropTarget::OnDragEnter(const FGeometry&, const FDragDropEvent& Event)
{
	ResetDrag();
	if (!CaptureTarget.IsBound()) return;
	const auto Files = Event.GetOperationAs<FExternalDragOperation>();
	const auto Assets = Event.GetOperationAs<FAssetDragDropOp>();
	if (!(Assets && Assets->HasAssets()) && !(Files && Files->HasFiles() && !Files->GetFiles().IsEmpty())) return;
	const auto KeepAlive = SharedThis(this);
	DragTarget = CaptureTarget.Execute();
	DragOperation = Event.GetOperation();
	ShowOutline(IsTargetCurrent());
}

void SNativeAttachmentDropTarget::OnDragLeave(const FDragDropEvent&) { ResetDrag(); }

FReply SNativeAttachmentDropTarget::OnDragOver(const FGeometry&, const FDragDropEvent& Event)
{
	const bool bAllowed = IsMatchingDrag(Event) && IsTargetCurrent();
	ShowOutline(bAllowed);
	return bAllowed ? FReply::Handled() : FReply::Unhandled();
}

FReply SNativeAttachmentDropTarget::OnDrop(const FGeometry&, const FDragDropEvent& Event)
{
	const auto KeepAlive = SharedThis(this);
	if (!IsMatchingDrag(Event) || !DragTarget.IsSet()) { ResetDrag(); return FReply::Unhandled(); }
	const auto Target = *DragTarget;
	const auto Files = Event.GetOperationAs<FExternalDragOperation>();
	const auto Assets = Event.GetOperationAs<FAssetDragDropOp>();
	ResetDrag();
	const auto Validate = [this](const FNativeAttachmentTarget& Expected)
	{ return IsCurrent.IsBound() && IsCurrent.Execute(Expected); };
	if (Assets)
	{
		const auto Result = AddAsset
			? AdmitNativeAssetReferences(Assets->GetAssets(), Assets->GetAssetPaths().Num(), Target, Validate, AddAsset)
			: AdmitNativeAssetReferences(Assets->GetAssets(), Assets->GetAssetPaths().Num(), Target, Validate);
		OnAssetsCompleted.ExecuteIfBound(Target, Result);
		return FReply::Handled();
	}
	const auto Result = QueuePath
		? AdmitNativeAttachmentPaths(Files->GetFiles(), Target, Validate, QueuePath)
		: AdmitNativeAttachmentPaths(Files->GetFiles(), Target, Validate);
	OnCompleted.ExecuteIfBound(Target, Result);
	return FReply::Handled();
}
}
#undef LOCTEXT_NAMESPACE
