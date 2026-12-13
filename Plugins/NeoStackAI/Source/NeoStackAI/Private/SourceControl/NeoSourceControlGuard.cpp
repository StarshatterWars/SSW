#include "SourceControl/NeoSourceControlGuard.h"

#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "ISourceControlState.h"
#include "Misc/PackageName.h"
#include "SourceControlHelpers.h"
#include "UObject/Package.h"

FNeoSourceControlEditResult FNeoSourceControlEditResult::Allowed(
	const FString& InAction,
	const FString& InPackageName,
	const FString& InFilename,
	const FString& InProvider)
{
	FNeoSourceControlEditResult Result;
	Result.bSuccess = true;
	Result.Action = InAction;
	Result.PackageName = InPackageName;
	Result.Filename = InFilename;
	Result.Provider = InProvider;
	return Result;
}

FNeoSourceControlEditResult FNeoSourceControlEditResult::Blocked(
	const FString& InErrorCode,
	const FString& InMessage,
	const FString& InPackageName,
	const FString& InFilename,
	const FString& InProvider,
	const FString& InCheckedOutBy)
{
	FNeoSourceControlEditResult Result;
	Result.bSuccess = false;
	Result.Action = TEXT("blocked");
	Result.ErrorCode = InErrorCode;
	Result.Message = InMessage;
	Result.PackageName = InPackageName;
	Result.Filename = InFilename;
	Result.Provider = InProvider;
	Result.CheckedOutBy = InCheckedOutBy;
	return Result;
}

FNeoSourceControlEditResult FNeoSourceControlGuard::PreparePackageForEdit(UPackage* Package)
{
	if (!Package)
	{
		return FNeoSourceControlEditResult::Blocked(
			TEXT("invalid_package"),
			TEXT("The asset has no package."),
			FString(),
			FString());
	}

	const FString PackageName = Package->GetName();
	// PIE clones are runtime state, not checkout-controlled asset files. Use
	// the engine flag rather than trusting a caller-supplied package prefix.
	if (Package->HasAnyPackageFlags(PKG_PlayInEditor))
	{
		return FNeoSourceControlEditResult::Allowed(
			TEXT("pie_runtime_package"), PackageName, FString());
	}
	return PreparePackageNameForEdit(PackageName, Package->ContainsMap());
}

FNeoSourceControlEditResult FNeoSourceControlGuard::PreparePackageNameForEdit(
	const FString& PackageName,
	bool bContainsMap)
{
	FText InvalidReason;
	if (!FPackageName::IsValidLongPackageName(PackageName, true, &InvalidReason))
	{
		return FNeoSourceControlEditResult::Blocked(
			TEXT("invalid_package_name"),
			FString::Printf(
				TEXT("'%s' is not a valid long package name: %s"),
				*PackageName,
				*InvalidReason.ToString()),
			PackageName,
			FString());
	}

	FString Filename;
	const bool bPackageExists = FPackageName::DoesPackageExist(PackageName, &Filename);
	if (!bPackageExists)
	{
		if (!FPackageName::TryConvertLongPackageNameToFilename(
			PackageName, Filename,
			bContainsMap
				? FPackageName::GetMapPackageExtension()
				: FPackageName::GetAssetPackageExtension()))
		{
			return FNeoSourceControlEditResult::Blocked(
				TEXT("package_has_no_disk_path"),
				FString::Printf(TEXT("Package '%s' has no disk path; cannot prepare it for asset editing."), *PackageName),
				PackageName, FString());
		}
	}

	// This is the overwhelmingly common path. It is deliberately resolved
	// before accessing the provider so projects without source control pay no
	// network or provider-status cost.
	if (!ISourceControlModule::Get().IsEnabled())
	{
		return FNeoSourceControlEditResult::Allowed(
			TEXT("source_control_disabled"), PackageName, Filename);
	}

	ISourceControlProvider& Provider = ISourceControlModule::Get().GetProvider();
	const FString ProviderName = Provider.GetName().ToString();
	if (!Provider.UsesCheckout())
	{
		return FNeoSourceControlEditResult::Allowed(
			TEXT("checkout_not_required"), PackageName, Filename, ProviderName);
	}

	// A newly created package has no depot file to check out. Unreal marks it
	// for add after the first successful editor save.
	if (!bPackageExists)
	{
		return FNeoSourceControlEditResult::Allowed(
			TEXT("new_package"), PackageName, Filename, ProviderName);
	}

	if (!Provider.IsAvailable())
	{
		return FNeoSourceControlEditResult::Blocked(
			TEXT("source_control_unavailable"),
			FString::Printf(
				TEXT("Source control provider '%s' is unavailable; refusing to edit existing checkout-controlled asset '%s'."),
				*ProviderName,
				*PackageName),
			PackageName,
			Filename,
			ProviderName);
	}

	FSourceControlStatePtr State = Provider.GetState(Filename, EStateCacheUsage::ForceUpdate);
	if (!State.IsValid() || State->IsUnknown())
	{
		return FNeoSourceControlEditResult::Blocked(
			TEXT("source_control_state_unknown"),
			FString::Printf(
				TEXT("Could not determine source-control state for '%s'; refusing to edit it."),
				*PackageName),
			PackageName,
			Filename,
			ProviderName);
	}

	if (State->IsIgnored() || !State->IsSourceControlled())
	{
		return FNeoSourceControlEditResult::Allowed(
			TEXT("not_source_controlled"), PackageName, Filename, ProviderName);
	}

	if (State->IsCheckedOut() || State->IsAdded() || State->CanEdit())
	{
		return FNeoSourceControlEditResult::Allowed(
			TEXT("already_editable"), PackageName, Filename, ProviderName);
	}

	if (!State->IsCurrent())
	{
		return FNeoSourceControlEditResult::Blocked(
			TEXT("source_control_not_current"),
			FString::Printf(
				TEXT("Asset '%s' is not at the latest revision. Sync it before editing."),
				*PackageName),
			PackageName,
			Filename,
			ProviderName);
	}

	if (State->CanCheckout())
	{
		if (USourceControlHelpers::CheckOutFile(Filename, /*bSilent=*/true))
		{
			State = Provider.GetState(Filename, EStateCacheUsage::ForceUpdate);
			if (State.IsValid() && (State->IsCheckedOut() || State->IsAdded() || State->CanEdit()))
			{
				return FNeoSourceControlEditResult::Allowed(
					TEXT("checked_out"), PackageName, Filename, ProviderName);
			}
		}

		return FNeoSourceControlEditResult::Blocked(
			TEXT("source_control_checkout_failed"),
			FString::Printf(
				TEXT("Failed to check out '%s' from '%s'. %s"),
				*PackageName,
				*ProviderName,
				*USourceControlHelpers::LastErrorMsg().ToString()),
			PackageName,
			Filename,
			ProviderName);
	}

	FString CheckedOutBy;
	if (State->IsCheckedOutOther(&CheckedOutBy))
	{
		const FString Owner = CheckedOutBy.IsEmpty() ? TEXT("another workspace") : CheckedOutBy;
		return FNeoSourceControlEditResult::Blocked(
			TEXT("source_control_locked"),
			FString::Printf(
				TEXT("Asset '%s' is exclusively checked out by %s."),
				*PackageName,
				*Owner),
			PackageName,
			Filename,
			ProviderName,
			CheckedOutBy);
	}

	return FNeoSourceControlEditResult::Blocked(
		TEXT("source_control_checkout_unavailable"),
		FString::Printf(
			TEXT("Source control does not allow '%s' to be checked out in its current state."),
			*PackageName),
		PackageName,
		Filename,
		ProviderName);
}
