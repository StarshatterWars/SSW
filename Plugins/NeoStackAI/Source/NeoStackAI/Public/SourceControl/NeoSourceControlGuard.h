#pragma once

#include "CoreMinimal.h"

class UPackage;

/**
 * Structured result from NeoStack's transparent source-control edit gate.
 *
 * The gate is intentionally provider-agnostic. Providers that do not use a
 * checkout workflow (and projects with source control disabled) take a local
 * fast path; checkout providers are refreshed and verified before mutation.
 */
struct NEOSTACKAI_API FNeoSourceControlEditResult
{
	bool bSuccess = false;
	FString Action;
	FString ErrorCode;
	FString Message;
	FString PackageName;
	FString Filename;
	FString Provider;
	FString CheckedOutBy;

	static FNeoSourceControlEditResult Allowed(
		const FString& InAction,
		const FString& InPackageName,
		const FString& InFilename,
		const FString& InProvider = FString());

	static FNeoSourceControlEditResult Blocked(
		const FString& InErrorCode,
		const FString& InMessage,
		const FString& InPackageName,
		const FString& InFilename,
		const FString& InProvider = FString(),
		const FString& InCheckedOutBy = FString());
};

class NEOSTACKAI_API FNeoSourceControlGuard
{
public:
	/**
	 * Make an existing package editable when the active provider requires
	 * checkout. New packages and providers without checkout are allowed without
	 * any source-control operation.
	 */
	static FNeoSourceControlEditResult PreparePackageForEdit(UPackage* Package);

	/**
	 * Preflight a destination package name before an engine operation creates
	 * or overwrites the package in memory. This is required for batch APIs whose
	 * first mutation happens inside engine code before a UPackage is returned.
	 */
	static FNeoSourceControlEditResult PreparePackageNameForEdit(
		const FString& PackageName,
		bool bContainsMap = false);
};
