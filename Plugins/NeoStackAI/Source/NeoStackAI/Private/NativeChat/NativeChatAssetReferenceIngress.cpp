// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatAssetReferenceIngress.h"
#include "Misc/PackageName.h"

#define LOCTEXT_NAMESPACE "NativeAssetReferenceIngress"
namespace NeoStackNativeChat
{
namespace
{
bool SafeText(const FString& Text, int32 Limit, int32& Inspected)
{
	if (Text.IsEmpty() || Text.Len() > Limit) return false;
	for (const TCHAR Character : Text)
	{
		++Inspected;
		if (Character < TEXT(' ') || Character == TCHAR(127) || Character == TEXT('`')) return false;
	}
	return true;
}

bool ReadReference(const FAssetData& Asset, FACPAssetReference& Out, int32& CharactersInspected)
{
	if (!Asset.IsValid() || Asset.AssetClassPath.IsNull() || Asset.AssetClassPath.GetAssetName().IsNone()) return false;
	// FName's stored lengths are available without allocating strings or tags.
	if (Asset.AssetName.GetStringLength() > 1024 || Asset.PackageName.GetStringLength() > 2048
		|| Asset.AssetClassPath.GetAssetName().GetStringLength() > 1024
		|| Asset.AssetClassPath.GetPackageName().GetStringLength() > 1024) return false;
	Out.AssetPath = Asset.GetObjectPathString();
	Out.DisplayName = Asset.AssetName.ToString();
	Out.ClassName = Asset.AssetClassPath.GetAssetName().ToString();
	Out.ClassPath = Asset.AssetClassPath.ToString();
	return SafeText(Out.AssetPath, 4096, CharactersInspected) && Out.AssetPath.StartsWith(TEXT("/"))
		&& Out.AssetPath.Contains(TEXT(".")) && FPackageName::IsValidObjectPath(Out.AssetPath)
		&& SafeText(Out.DisplayName, 1024, CharactersInspected)
		&& SafeText(Out.ClassName, 1024, CharactersInspected) && SafeText(Out.ClassPath, 2048, CharactersInspected)
		&& Out.ClassPath.StartsWith(TEXT("/")) && FPackageName::IsValidObjectPath(Out.ClassPath);
}
}

FText FNativeAssetReferenceIngressResult::Summary() const
{
	return FText::Format(LOCTEXT("Summary", "Asset references added: {0} · Rejected: {1} · Skipped: {2}"),
		FText::AsNumber(Added), FText::AsNumber(Rejected), FText::AsNumber(Skipped));
}

FText FNativeAssetReferenceIngressResult::Details() const
{
	TArray<FString> Reasons;
	if (Added) Reasons.Add(LOCTEXT("AddedDetail", "References contain asset paths and class names. Asset contents and image pixels are not attached.").ToString());
	if (InvalidAssets) Reasons.Add(LOCTEXT("InvalidDetail", "Invalid or oversized asset metadata was rejected.").ToString());
	if (Duplicates) Reasons.Add(LOCTEXT("DuplicateDetail", "Repeated object paths were skipped using exact spelling.").ToString());
	if (SkippedFolders) Reasons.Add(LOCTEXT("FolderDetail", "Folders were skipped. Select individual assets to attach references.").ToString());
	if (bAdmissionRejected) Reasons.Add(LOCTEXT("AdmissionDetail", "An asset reference could not be added. A chat supports 12 attachments, including files still preparing; remove an attachment before retrying.").ToString());
	if (bOwnerChanged) Reasons.Add(LOCTEXT("OwnerDetail", "The chat changed or closed. Remaining references were not added.").ToString());
	if (bScanLimitReached) Reasons.Add(LOCTEXT("ScanDetail", "Only the first 64 asset candidates were inspected.").ToString());
	if (bAcceptanceLimitReached) Reasons.Add(LOCTEXT("CountDetail", "At most 12 unique asset references can be added in one batch.").ToString());
	return FText::FromString(FString::Join(Reasons, TEXT("\n")));
}

FNativeAssetReferenceIngressResult AdmitNativeAssetReferences(const TArray<FAssetData>& Assets, int32 FolderCount,
	const FNativeAttachmentTarget& Target, TFunctionRef<bool(const FNativeAttachmentTarget&)> IsCurrent,
	TFunctionRef<bool(const FString&, const FACPAssetReference&)> Add)
{
	check(IsInGameThread());
	FNativeAssetReferenceIngressResult Result;
	Result.SkippedFolders = FMath::Max(0, FolderCount);
	Result.Total = int64(Assets.Num()) + Result.SkippedFolders;
	const FNativeAttachmentTarget Owner = Target;
	TArray<FString> Seen;
	for (const FAssetData& Asset : Assets)
	{
		if (!Owner.IsSet() || !IsCurrent(Owner)) { Result.bOwnerChanged = true; break; }
		if (Result.Inspected == NativeAttachmentMaxCandidates) { Result.bScanLimitReached = true; break; }
		if (Result.Added == NativeAttachmentMaxAccepted) { Result.bAcceptanceLimitReached = true; break; }
		++Result.Inspected;
		FACPAssetReference Reference;
		if (!ReadReference(Asset, Reference, Result.CharactersInspected))
		{ ++Result.InvalidAssets; ++Result.Rejected; continue; }
		if (Seen.ContainsByPredicate([&](const FString& Path) { return Path.Equals(Reference.AssetPath, ESearchCase::CaseSensitive); }))
		{ ++Result.Duplicates; continue; }
		Seen.Add(Reference.AssetPath);
		const bool bAdded = Add(Owner.SessionId, Reference);
		if (bAdded) ++Result.Added;
		else { ++Result.Rejected; Result.bAdmissionRejected = true; }
		if (!IsCurrent(Owner)) Result.bOwnerChanged = true;
		if (!bAdded || Result.bOwnerChanged) break;
	}
	Result.Skipped = Result.Total - Result.Added - Result.Rejected;
	check(Result.Skipped >= 0 && Result.CharactersInspected <= 64 * 8192);
	return Result;
}

FNativeAssetReferenceIngressResult AdmitNativeAssetReferences(const TArray<FAssetData>& Assets, int32 FolderCount,
	const FNativeAttachmentTarget& Target, TFunctionRef<bool(const FNativeAttachmentTarget&)> IsCurrent)
{
	return AdmitNativeAssetReferences(Assets, FolderCount, Target, IsCurrent,
		[](const FString& Session, const FACPAssetReference& Reference)
		{ return FACPAttachmentManager::Get().AddAssetReference(Session, Reference); });
}
}
#undef LOCTEXT_NAMESPACE
