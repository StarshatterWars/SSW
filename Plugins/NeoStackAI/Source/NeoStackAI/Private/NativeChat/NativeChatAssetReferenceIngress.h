// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "ACPAttachmentManager.h"
#include "AssetRegistry/AssetData.h"
#include "NativeChat/NativeChatAttachmentIngress.h"

namespace NeoStackNativeChat
{
struct FNativeAssetReferenceIngressResult
{
	int64 Total = 0, Skipped = 0;
	int32 Inspected = 0, Added = 0, Rejected = 0;
	int32 InvalidAssets = 0, Duplicates = 0, SkippedFolders = 0, CharactersInspected = 0;
	bool bOwnerChanged = false, bScanLimitReached = false, bAcceptanceLimitReached = false, bAdmissionRejected = false;
	FText Summary() const;
	FText Details() const;
};

// Borrowed explicit asset metadata only. FolderCount is counted without reading
// folder names or enumerating contents. No UObject lookup or asset tag copying.
// IsCurrent must be a pure check; Add may synchronously invoke UI callbacks.
FNativeAssetReferenceIngressResult AdmitNativeAssetReferences(const TArray<FAssetData>& Assets, int32 FolderCount,
	const FNativeAttachmentTarget& Target, TFunctionRef<bool(const FNativeAttachmentTarget&)> IsCurrent,
	TFunctionRef<bool(const FString&, const FACPAssetReference&)> Add);
FNativeAssetReferenceIngressResult AdmitNativeAssetReferences(const TArray<FAssetData>& Assets, int32 FolderCount,
	const FNativeAttachmentTarget& Target, TFunctionRef<bool(const FNativeAttachmentTarget&)> IsCurrent);
}
