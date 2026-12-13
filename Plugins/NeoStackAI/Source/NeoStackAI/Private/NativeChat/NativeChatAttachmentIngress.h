// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Widgets/SCompoundWidget.h"

class FDragDropOperation;
struct FACPAssetReference;

namespace NeoStackNativeChat
{
struct FNativeAssetReferenceIngressResult;
struct FNativeAttachmentTarget
{
	FString SessionId;
	uint64 Generation = 0;
	bool IsSet() const { return !SessionId.IsEmpty(); }
};

struct FNativeAttachmentIngressResult
{
	int32 Total = 0, Inspected = 0, Accepted = 0, Rejected = 0, Skipped = 0;
	int32 PathCharactersInspected = 0;
	// Subsets of Rejected/Skipped, not additional items in the partition above.
	int32 InvalidPaths = 0, UnsupportedImages = 0, Duplicates = 0;
	bool bOwnerChanged = false, bScanLimitReached = false, bAcceptanceLimitReached = false, bQueueRejected = false;
	FText Summary() const;
	FText Details() const;
};

inline constexpr int32 NativeAttachmentMaxCandidates = 64;
inline constexpr int32 NativeAttachmentMaxPathCharacters = 4096;
inline constexpr int32 NativeAttachmentMaxAccepted = 12;

using FNativeAttachmentPathQueue = TFunction<bool(const FString& SessionId, const FString& Path, bool bImage)>;
using FNativeAssetReferenceAdd = TFunction<bool(const FString& SessionId, const FACPAssetReference& Reference)>;

// Borrowed Paths must remain valid and unchanged through callbacks (the picker
// owns its local array; a drop owns its operation). Inputs are inspected within
// explicit count/character limits. IsCurrent is a pure owner check.
// Queue may notify arbitrary UI callbacks; owner identity
// is checked again afterward. The first queue rejection stops this batch.
FNativeAttachmentIngressResult AdmitNativeAttachmentPaths(const TArray<FString>& Paths,
	const FNativeAttachmentTarget& Target, TFunctionRef<bool(const FNativeAttachmentTarget&)> IsCurrent,
	TFunctionRef<bool(const FString&, const FString&, bool)> Queue);
FNativeAttachmentIngressResult AdmitNativeAttachmentPaths(const TArray<FString>& Paths,
	const FNativeAttachmentTarget& Target, TFunctionRef<bool(const FNativeAttachmentTarget&)> IsCurrent);

DECLARE_DELEGATE_RetVal(FNativeAttachmentTarget, FNativeAttachmentTargetCapture);
DECLARE_DELEGATE_RetVal_OneParam(bool, FNativeAttachmentTargetValidation, const FNativeAttachmentTarget&);
DECLARE_DELEGATE_TwoParams(FNativeAttachmentIngressCompleted, const FNativeAttachmentTarget&, const FNativeAttachmentIngressResult&);
DECLARE_DELEGATE_TwoParams(FNativeAssetReferenceIngressCompleted, const FNativeAttachmentTarget&, const FNativeAssetReferenceIngressResult&);

// External files and explicit asset references. This receiver performs no
// recursive enumeration, UObject load, disk stat or timer. UE may have loaded
// assets earlier when constructing its drag operation.
class SNativeAttachmentDropTarget final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeAttachmentDropTarget) {}
		SLATE_DEFAULT_SLOT(FArguments, Content)
		SLATE_EVENT(FNativeAttachmentTargetCapture, CaptureTarget)
		SLATE_EVENT(FNativeAttachmentTargetValidation, IsCurrent)
		SLATE_EVENT(FNativeAttachmentIngressCompleted, OnCompleted)
		SLATE_EVENT(FNativeAssetReferenceIngressCompleted, OnAssetsCompleted)
		SLATE_ARGUMENT(FNativeAttachmentPathQueue, QueuePath)
		SLATE_ARGUMENT(FNativeAssetReferenceAdd, AddAsset)
	SLATE_END_ARGS()
	void Construct(const FArguments& Args);
	void OnDragEnter(const FGeometry& Geometry, const FDragDropEvent& Event) override;
	void OnDragLeave(const FDragDropEvent& Event) override;
	FReply OnDragOver(const FGeometry& Geometry, const FDragDropEvent& Event) override;
	FReply OnDrop(const FGeometry& Geometry, const FDragDropEvent& Event) override;

private:
	bool IsMatchingDrag(const FDragDropEvent& Event) const;
	bool IsTargetCurrent() const;
	void ResetDrag();
	void ShowOutline(bool bShow);
	FNativeAttachmentTargetCapture CaptureTarget;
	FNativeAttachmentTargetValidation IsCurrent;
	FNativeAttachmentIngressCompleted OnCompleted;
	FNativeAssetReferenceIngressCompleted OnAssetsCompleted;
	FNativeAttachmentPathQueue QueuePath;
	FNativeAssetReferenceAdd AddAsset;
	TOptional<FNativeAttachmentTarget> DragTarget;
	TWeakPtr<FDragDropOperation> DragOperation;
	TSharedPtr<SWidget> Outline;
	FSlateRoundedBoxBrush OutlineBrush{FLinearColor::Transparent};
};
}
