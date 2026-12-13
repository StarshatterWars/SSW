// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "Skills/NeoStackSkillInstaller.h"

namespace NeoStackSkillStore
{
struct FFile
{
	FString Target, Name, Relative, Written, Upstream, Conflict;
	bool bKept = false;
};
struct FPackage
{
	FString Target, Name, SourceId, SourceVersion;
	TArray<FString> Files;
};
struct FSnapshot
{
	bool bValid = false, bExists = false, bLegacy = false;
	FString Error;
	TArray<FPackage> Packages;
	TArray<FFile> Files;
};
FString TargetKey(ENeoStackSkillTarget Target);
FString TargetPath(const FString& Project, const FString& Target, const FString& Name, const FString& Relative);
FString ConflictPath(const FString& Project, const FString& Sha);
FString ManifestPath(const FString& Project);
FSnapshot Inspect(const FString& Project);
bool ReadBody(const FString& Path, FString& Body, bool Source = false);
FString FileDigest(const FString& Path, bool& bReadable, bool& bExists);
// Worker-only, read-only snapshot using the exact Sync package/path admission.
// At most 512 files / 8 MiB source bytes; no partial digest set is published.
struct FSourceFileDigest { FString Name, Relative, Sha256; };
bool ReadSourceDigests(ENeoStackSkillTarget Target, const TArray<FNeoStackSkillPackage>& Packages,
	TArray<FSourceFileDigest>& Out, TFunctionRef<bool()> Cancel);
bool ValidName(const FString& Name);
FNeoStackSkillSyncReport Sync(const FString& Project, ENeoStackSkillTarget Target,
	const TArray<FNeoStackSkillPackage>& Packages, TFunctionRef<bool()> Cancel);
// Explicit Connect/Update only: also retire unchanged owned files removed from
// the selected canonical allowlist. Ordinary/background sync retains them.
FNeoStackSkillSyncReport SyncCurrent(const FString& Project, ENeoStackSkillTarget Target,
	const TArray<FNeoStackSkillPackage>& Packages, TFunctionRef<bool()> Cancel);
FNeoStackSkillSyncReport SyncEnrolled(const FString& Project, const TArray<FNeoStackSkill>& Sources,
	TFunctionRef<bool()> Cancel);
FNeoStackSkillSyncReport Resolve(const FString& Project, ENeoStackSkillTarget Target,
	const FString& Name, const FString& Mode, TFunctionRef<bool()> Cancel);
FNeoStackSkillSyncReport Remove(const FString& Project, ENeoStackSkillTarget Target,
	const TArray<FString>& Names, TFunctionRef<bool()> Cancel,
	const TArray<FNeoStackSkillPackage>* MatchingSources = nullptr);
#if WITH_DEV_AUTOMATION_TESTS
enum class ECheckpoint : uint8 { JournalPrepared, BeforeFileReplace, AfterFileReplace, AfterManifestReplace };
FNeoStackSkillSyncReport SyncForTest(const FString& Project, ENeoStackSkillTarget Target,
	const TArray<FNeoStackSkillPackage>& Packages, TFunctionRef<bool()> Cancel,
	TFunctionRef<bool(ECheckpoint)> Continue);
FNeoStackSkillSyncReport RemoveForTest(const FString& Project, ENeoStackSkillTarget Target,
	const TArray<FString>& Names, TFunctionRef<bool(ECheckpoint)> Continue);
#endif
}
