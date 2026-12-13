// Copyright 2026 Betide Studio. All Rights Reserved.
#include "Skills/SkillInstallStore.h"
#include "AgentRuntime/SettingsPersistence.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#else
#include <sys/stat.h>
#include <sys/file.h>
#include <fcntl.h>
#include <unistd.h>
#include <cerrno>
#endif
#define UI UI_ST
THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END
#undef UI

namespace NeoStackSkillStore
{
namespace
{
constexpr int32 MaxFile = 512 * 1024, MaxManifest = 1024 * 1024, MaxJournal = 3 * MaxManifest;
constexpr int32 MaxFiles = 512, MaxPackages = 128, MaxRunBytes = 8 * 1024 * 1024;
const FString Missing = TEXT("-");
bool NeverCancel() { return false; }
bool Same(const FString& A, const FString& B) { return A.Equals(B, ESearchCase::CaseSensitive); }
bool Hex(const FString& Value, int32 Count)
{
	if (Value.Len() != Count) return false;
	for (TCHAR C : Value) if (!((C >= '0' && C <= '9') || (C >= 'a' && C <= 'f'))) return false;
	return true;
}
bool Fingerprint(const FString& Value) { return Same(Value, Missing) || Hex(Value, 64); }
bool Guid(const FString& Value)
{
	FGuid Parsed;
	return Value.Len() == 32 && FGuid::ParseExact(Value, EGuidFormats::Digits, Parsed) && Parsed.IsValid();
}
bool RelativeFile(const FString& Value)
{
	if (Value.IsEmpty() || Value.Len() > 200 || Value.StartsWith(TEXT("/")) || Value.EndsWith(TEXT("/"))) return false;
	TArray<FString> Parts; Value.ParseIntoArray(Parts, TEXT("/"), false);
	if (Parts.Num() > 6) return false;
	for (const FString& Part : Parts)
	{
		if (Part.IsEmpty() || Part.Len() > 64 || Part == TEXT(".") || Part == TEXT("..") || Part.EndsWith(TEXT("."))) return false;
		for (TCHAR C : Part) if (!((C >= 'a' && C <= 'z') || (C >= 'A' && C <= 'Z') || (C >= '0' && C <= '9') || C == '-' || C == '_' || C == '.')) return false;
		const FString Stem = FPaths::GetBaseFilename(Part).ToUpper();
		if (Stem == TEXT("CON") || Stem == TEXT("PRN") || Stem == TEXT("AUX") || Stem == TEXT("NUL")
			|| (Stem.Len() == 4 && (Stem.StartsWith(TEXT("COM")) || Stem.StartsWith(TEXT("LPT"))) && Stem[3] >= '1' && Stem[3] <= '9')) return false;
	}
	return true;
}
bool Canonical(const FString& Input, FString& Out)
{
	if (Input.IsEmpty() || Input.Len() > 4096 || FPaths::IsRelative(Input)) return false;
	for (TCHAR C : Input) if (C < 0x20 || C == 0x7f) return false;
	Out = Input; FPaths::NormalizeFilename(Out);
	if (!FPaths::CollapseRelativeDirectories(Out)) return false;
	FPaths::NormalizeDirectoryName(Out);
#if PLATFORM_WINDOWS
	return Out.Len() > 3 && FChar::IsAlpha(Out[0]) && Out[1] == ':' && Out[2] == '/';
#else
	return Out.StartsWith(TEXT("/"));
#endif
}
enum class EPresence { Missing, File, Directory, Error };
EPresence Presence(const FString& Path)
{
	EPresence Last = EPresence::Error;
#if PLATFORM_WINDOWS
	const int32 Begin = 3;
#else
	const int32 Begin = 1;
#endif
	for (int32 I = Begin; I <= Path.Len(); ++I)
	{
		if (I != Path.Len() && Path[I] != '/') continue;
		const FString Part = Path.Left(I);
#if PLATFORM_WINDOWS
		const DWORD Attr = ::GetFileAttributesW(*Part);
		if (Attr == INVALID_FILE_ATTRIBUTES)
		{
			const DWORD Error = ::GetLastError();
			if (Error != ERROR_FILE_NOT_FOUND && Error != ERROR_PATH_NOT_FOUND) return EPresence::Error;
			Last = EPresence::Missing; continue;
		}
		if (Attr & FILE_ATTRIBUTE_REPARSE_POINT) return EPresence::Error;
		Last = (Attr & FILE_ATTRIBUTE_DIRECTORY) ? EPresence::Directory : EPresence::File;
#else
		struct stat Stat;
		if (::lstat(TCHAR_TO_UTF8(*Part), &Stat) != 0)
		{
			if (errno != ENOENT) return EPresence::Error;
			Last = EPresence::Missing; continue;
		}
		if (S_ISLNK(Stat.st_mode)) return EPresence::Error;
		Last = S_ISREG(Stat.st_mode) ? EPresence::File : S_ISDIR(Stat.st_mode) ? EPresence::Directory : EPresence::Error;
#endif
		if (I < Path.Len() && Last != EPresence::Directory) return EPresence::Error;
	}
	return Last;
}
TArray<uint8> Utf8(const FString& Text)
{
	FTCHARToUTF8 Data(*Text, Text.Len()); TArray<uint8> Out;
	Out.Append(reinterpret_cast<const uint8*>(Data.Get()), Data.Length()); return Out;
}
FString Digest(const TArray<uint8>& Data)
{
	uint8 Hash[SHA256_DIGEST_LENGTH]; SHA256(Data.GetData(), Data.Num(), Hash);
	return BytesToHex(Hash, SHA256_DIGEST_LENGTH).ToLower();
}
bool Read(const FString& Path, int32 Limit, TArray<uint8>& Bytes, FString& Sha, TFunctionRef<bool()> Cancel, bool bSource = false)
{
	Bytes.Reset(); Sha = Missing;
	// Shipping plugin roots can themselves be mounted through an engine junction.
	// Target/receipt roots never receive this source-only exception.
	const EPresence State = bSource ? (IFileManager::Get().FileExists(*Path) ? EPresence::File : EPresence::Error) : Presence(Path);
	if (State == EPresence::Missing) return !Cancel();
	if (State != EPresence::File || Cancel()) return false;
	TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*Path, FILEREAD_Silent));
	if (!Reader || Reader->TotalSize() < 0 || Reader->TotalSize() > Limit) return false;
	Bytes.SetNumUninitialized(int32(Reader->TotalSize()));
	for (int32 At = 0; At < Bytes.Num();)
	{
		if (Cancel()) return false;
		const int32 Count = FMath::Min(16384, Bytes.Num() - At); Reader->Serialize(Bytes.GetData() + At, Count); At += Count;
		if (Reader->IsError()) return false;
	}
	if (!Reader->Close() || Reader->IsError() || Cancel()) return false;
	Sha = Digest(Bytes); return true;
}
bool EnsureParent(const FString& Path)
{
	const FString Parent = FPaths::GetPath(Path);
	const auto Prior = Presence(Parent);
	return (Prior == EPresence::Directory || (Prior == EPresence::Missing && IFileManager::Get().MakeDirectory(*Parent, true)))
		&& Presence(Parent) == EPresence::Directory;
}
struct FLock
{
#if PLATFORM_WINDOWS
	HANDLE Handle = INVALID_HANDLE_VALUE;
	~FLock() { if (Handle != INVALID_HANDLE_VALUE) ::CloseHandle(Handle); }
#else
	int Handle = -1;
	~FLock() { if (Handle >= 0) { ::flock(Handle, LOCK_UN); ::close(Handle); } }
#endif
	bool Acquire(const FString& Path)
	{
		if (!EnsureParent(Path) || (Presence(Path) != EPresence::Missing && Presence(Path) != EPresence::File)) return false;
#if PLATFORM_WINDOWS
		Handle = ::CreateFileW(*Path, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
		return Handle != INVALID_HANDLE_VALUE;
#else
		Handle = ::open(TCHAR_TO_UTF8(*Path), O_CREAT | O_RDWR | O_NOFOLLOW, S_IRUSR | S_IWUSR);
		return Handle >= 0 && ::flock(Handle, LOCK_EX | LOCK_NB) == 0;
#endif
	}
};
bool DeleteKnown(const FString& Path, const FString& Expected, int32 Limit)
{
	TArray<uint8> Bytes; FString Sha;
	return Read(Path, Limit, Bytes, Sha, NeverCancel) && (Same(Sha, Missing)
		|| (Same(Sha, Expected) && IFileManager::Get().Delete(*Path, true, false, true)));
}
bool Prepare(const FString& Path, const TArray<uint8>& Bytes)
{
	if (!EnsureParent(Path) || Presence(Path) != EPresence::Missing) return false;
	TUniquePtr<FArchive> Writer(IFileManager::Get().CreateFileWriter(*Path, FILEWRITE_NoReplaceExisting | FILEWRITE_Silent));
	if (!Writer) return false;
	if (!Bytes.IsEmpty()) Writer->Serialize(const_cast<uint8*>(Bytes.GetData()), Bytes.Num());
	Writer->Flush(); const bool Ok = Writer->Close() && !Writer->IsError(); Writer.Reset();
	TArray<uint8> Verified; FString Sha;
	return Ok && Read(Path, FMath::Max(MaxFile, MaxJournal), Verified, Sha, NeverCancel) && Verified == Bytes;
}
FString Json(const TSharedRef<FJsonObject>& Object)
{
	FString Out; const auto Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
	return FJsonSerializer::Serialize(Object, Writer) ? Out : FString();
}
// Our receipts have a fixed schema and generated JSON. Requiring exact compact
// round-trip bytes (apart from external whitespace) rejects duplicate keys,
// malformed UTF8, relaxed UE grammar, and numeric/string normalization before
// trusting the DOM. Valid but noncanonical edited receipts are preserved/refused.
bool Parse(const TArray<uint8>& Bytes, TSharedPtr<FJsonObject>& Out)
{
	if (Bytes.IsEmpty()) return false;
	FUTF8ToTCHAR Converted(reinterpret_cast<const ANSICHAR*>(Bytes.GetData()), Bytes.Num());
	const FString Text(Converted.Length(), Converted.Get());
	int32 Depth = 0, Nodes = 0; bool InString = false, Escape = false; TArray<uint8> Compact;
	for (uint8 C : Bytes)
	{
		if (!InString && (C == ' ' || C == '\r' || C == '\n' || C == '\t')) continue;
		Compact.Add(C);
		if (InString) { if (Escape) Escape = false; else if (C == '\\') Escape = true; else if (C == '"') InString = false; continue; }
		if (C == '"') { InString = true; if (++Nodes > 32768) return false; }
		if (C == '{' || C == '[') { if (++Depth > 12 || ++Nodes > 32768) return false; }
		if (C == '}' || C == ']') { if (--Depth < 0) return false; }
	}
	if (InString || Depth || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Out) || !Out) return false;
	return Utf8(Json(Out.ToSharedRef())) == Compact;
}
bool Str(const FJsonObject& Object, const TCHAR* Key, FString& Out, int32 Limit = 256)
{
	const auto V = Object.TryGetField(Key);
	if (!V || V->Type != EJson::String || !V->TryGetString(Out) || Out.Len() > Limit) return false;
	for (TCHAR C : Out) if (C < 0x20 || C == 0x7f) return false;
	return true;
}
FString FileKey(const FFile& File) { return File.Target / File.Name / File.Relative; }
FString PackageKey(const FPackage& Package) { return Package.Target / Package.Name; }
struct FManifest : FSnapshot { FString Project, Owner, Sha = Missing; };
bool ValidTarget(const FString& Target) { return Same(Target, TEXT("claude")) || Same(Target, TEXT("agents")); }
FString Serialize(const FManifest& State)
{
	auto Root = MakeShared<FJsonObject>(); Root->SetNumberField(TEXT("version"), 2);
	Root->SetStringField(TEXT("project"), State.Project); Root->SetStringField(TEXT("owner"), State.Owner);
	TArray<TSharedPtr<FJsonValue>> Packages;
	for (const auto& P : State.Packages)
	{
		auto Row = MakeShared<FJsonObject>(); Row->SetStringField(TEXT("target"), P.Target); Row->SetStringField(TEXT("name"), P.Name);
		Row->SetStringField(TEXT("sourceId"), P.SourceId); Row->SetStringField(TEXT("sourceVersion"), P.SourceVersion);
		TArray<TSharedPtr<FJsonValue>> Files; for (const auto& R : P.Files) Files.Add(MakeShared<FJsonValueString>(R));
		Row->SetArrayField(TEXT("files"), Files); Packages.Add(MakeShared<FJsonValueObject>(Row));
	}
	Root->SetArrayField(TEXT("packages"), Packages);
	TArray<TSharedPtr<FJsonValue>> Files;
	for (const auto& F : State.Files)
	{
		auto Row = MakeShared<FJsonObject>(); Row->SetStringField(TEXT("target"), F.Target); Row->SetStringField(TEXT("name"), F.Name);
		Row->SetStringField(TEXT("relative"), F.Relative); Row->SetStringField(TEXT("written"), F.Written);
		Row->SetStringField(TEXT("upstream"), F.Upstream); Row->SetStringField(TEXT("conflict"), F.Conflict); Row->SetBoolField(TEXT("kept"), F.bKept);
		Files.Add(MakeShared<FJsonValueObject>(Row));
	}
	Root->SetArrayField(TEXT("files"), Files); return Json(Root);
}
bool Decode(const TArray<uint8>& Bytes, const FString& Project, FManifest& Out, bool AllowLegacy)
{
	TSharedPtr<FJsonObject> Root;
	if (!Parse(Bytes, Root)) return false;
	double Version = 0; if (!Root->HasTypedField<EJson::Number>(TEXT("version")) || !Root->TryGetNumberField(TEXT("version"), Version)) return false;
	if (Version == 1 && AllowLegacy)
	{
		const TSharedPtr<FJsonObject>* Skills = nullptr;
		if (Root->Values.Num() != 2 || !Root->TryGetObjectField(TEXT("skills"), Skills) || !Skills || !*Skills || (*Skills)->Values.Num() > 64) return false;
		Out.bLegacy = true;
		for (const auto& Pair : (*Skills)->Values)
		{
			const FString Name(*Pair.Key);
			if (!ValidName(Name) || !Pair.Value || Pair.Value->Type != EJson::Object) return false;
			const auto Row = Pair.Value->AsObject(); FString Source, VersionText;
			if (!Str(*Row, TEXT("sourceId"), Source) || !Str(*Row, TEXT("sourceVersion"), VersionText)) return false;
			for (const FString Target : {FString(TEXT("claude")), FString(TEXT("agents"))})
			{
				const auto Existing = Presence(TargetPath(Project, Target, Name, TEXT("SKILL.md")));
				if (Existing == EPresence::Error || Existing == EPresence::Directory) return false;
				if (Existing == EPresence::File) Out.Packages.Add({Target, Name, Source, VersionText, {TEXT("SKILL.md")}});
			}
		}
		return true; // Legacy written digests cannot certify either destination.
	}
	if (Version != 2 || Root->Values.Num() != 5 || !Str(*Root, TEXT("project"), Out.Project, 4096) || !Same(Out.Project, Project)
		|| !Str(*Root, TEXT("owner"), Out.Owner, 32) || !Guid(Out.Owner)) return false;
	const TArray<TSharedPtr<FJsonValue>> *Packages = nullptr, *Files = nullptr;
	if (!Root->TryGetArrayField(TEXT("packages"), Packages) || !Root->TryGetArrayField(TEXT("files"), Files)
		|| Packages->Num() > MaxPackages || Files->Num() > MaxFiles) return false;
	TSet<FString> PackageKeys, FileKeys;
	for (const auto& Value : *Packages)
	{
		if (!Value || Value->Type != EJson::Object) return false;
		const auto Row = Value->AsObject(); FPackage P; const TArray<TSharedPtr<FJsonValue>>* Paths = nullptr;
		if (Row->Values.Num() != 5 || !Str(*Row, TEXT("target"), P.Target) || !ValidTarget(P.Target)
			|| !Str(*Row, TEXT("name"), P.Name) || !ValidName(P.Name) || !Str(*Row, TEXT("sourceId"), P.SourceId) || P.SourceId.IsEmpty()
			|| !Str(*Row, TEXT("sourceVersion"), P.SourceVersion) || !Row->TryGetArrayField(TEXT("files"), Paths) || Paths->IsEmpty() || Paths->Num() > 32) return false;
		TSet<FString> Seen;
		for (const auto& Path : *Paths) { FString R; if (!Path || !Path->TryGetString(R) || !RelativeFile(R) || Seen.Contains(R.ToLower())) return false; Seen.Add(R.ToLower()); P.Files.Add(R); }
		if (!P.Files.ContainsByPredicate([](const FString& Path) { return Same(Path, TEXT("SKILL.md")); }) || PackageKeys.Contains(PackageKey(P))) return false;
		PackageKeys.Add(PackageKey(P)); Out.Packages.Add(MoveTemp(P));
	}
	for (const auto& Value : *Files)
	{
		if (!Value || Value->Type != EJson::Object) return false;
		const auto Row = Value->AsObject(); FFile F;
		if (Row->Values.Num() != 7 || !Str(*Row, TEXT("target"), F.Target) || !ValidTarget(F.Target)
			|| !Str(*Row, TEXT("name"), F.Name) || !ValidName(F.Name) || !Str(*Row, TEXT("relative"), F.Relative) || !RelativeFile(F.Relative)
			|| !Str(*Row, TEXT("written"), F.Written) || !Fingerprint(F.Written) || !Str(*Row, TEXT("upstream"), F.Upstream) || !Fingerprint(F.Upstream)
			|| !Str(*Row, TEXT("conflict"), F.Conflict) || (!F.Conflict.IsEmpty() && !Hex(F.Conflict, 64)) || !Row->HasTypedField<EJson::Boolean>(TEXT("kept")) || !Row->TryGetBoolField(TEXT("kept"), F.bKept)
			|| FileKeys.Contains(FileKey(F).ToLower())) return false;
		if (!Out.Packages.ContainsByPredicate([&](const FPackage& P) { return P.Target == F.Target && P.Name == F.Name && P.Files.Contains(F.Relative); })) return false;
		FileKeys.Add(FileKey(F).ToLower()); Out.Files.Add(MoveTemp(F));
	}
	return true;
}
bool Load(const FString& Project, FManifest& Out)
{
	Out = {}; Out.Project = Project; TArray<uint8> Bytes;
	if (!Read(ManifestPath(Project), MaxManifest, Bytes, Out.Sha, NeverCancel)) return false;
	Out.bExists = !Same(Out.Sha, Missing);
	if (Out.bExists && !Decode(Bytes, Project, Out, true)) return false;
	Out.bValid = true; return true;
}
bool WriteManifest(const FString& Project, const FString& Expected, const FString& Text)
{
	const auto Bytes = Utf8(Text); if (Bytes.IsEmpty() || Bytes.Num() > MaxManifest) return false;
	TArray<uint8> Prior; FString Sha;
	if (!Read(ManifestPath(Project), MaxManifest, Prior, Sha, NeverCancel) || !Same(Sha, Expected)) return false;
	FString Error;
	if (!NeoStackSettingsPersistence::WriteChecked(ManifestPath(Project), Text, Error)) return false;
	return Read(ManifestPath(Project), MaxManifest, Prior, Sha, NeverCancel) && Prior == Bytes;
}
bool Save(FManifest& State)
{
	if (State.Owner.IsEmpty()) State.Owner = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	State.bLegacy = false; const FString Text = Serialize(State);
	if (!WriteManifest(State.Project, State.Sha, Text)) return false;
	State.Sha = Digest(Utf8(Text)); State.bExists = true; return true;
}

enum class EStage : uint8 { JournalPrepared, BeforeFileReplace, AfterFileReplace, AfterManifestReplace };
using FContinue = TFunctionRef<bool(EStage)>;
struct FJournal
{
	FString Id, Target, Name, Relative, BeforeFile, AfterFile, BeforeManifest, AfterManifest, Sha;
};
FString JournalPath(const FString& Project) { return Project / TEXT(".neostack/skills-journal.json"); }
FString PreparedPath(const FString& Project, const FJournal& J)
{ return TargetPath(Project, J.Target, J.Name, J.Relative) + TEXT(".neostack-") + J.Id + TEXT(".tmp"); }
FString JournalText(const FJournal& J, const FString& Project)
{
	auto O = MakeShared<FJsonObject>(); O->SetNumberField(TEXT("version"), 1);
	O->SetStringField(TEXT("project"), Project); O->SetStringField(TEXT("id"), J.Id);
	O->SetStringField(TEXT("target"), J.Target); O->SetStringField(TEXT("name"), J.Name); O->SetStringField(TEXT("relative"), J.Relative);
	O->SetStringField(TEXT("beforeFile"), J.BeforeFile); O->SetStringField(TEXT("afterFile"), J.AfterFile);
	O->SetStringField(TEXT("beforeManifest"), J.BeforeManifest); O->SetStringField(TEXT("afterManifest"), J.AfterManifest);
	return Json(O);
}
bool ReadJournal(const FString& Project, FJournal& J)
{
	TArray<uint8> Bytes;
	if (!Read(JournalPath(Project), MaxJournal, Bytes, J.Sha, NeverCancel)) return false;
	if (Same(J.Sha, Missing)) return true;
	TSharedPtr<FJsonObject> O; double Version = 0; FString RecordedProject; FManifest After;
	if (!Parse(Bytes, O) || O->Values.Num() != 10 || !O->HasTypedField<EJson::Number>(TEXT("version")) || !O->TryGetNumberField(TEXT("version"), Version) || Version != 1
		|| !Str(*O, TEXT("project"), RecordedProject, 4096) || !Same(RecordedProject, Project)
		|| !Str(*O, TEXT("id"), J.Id, 32) || !Guid(J.Id)
		|| !Str(*O, TEXT("target"), J.Target) || !ValidTarget(J.Target) || !Str(*O, TEXT("name"), J.Name) || !ValidName(J.Name)
		|| !Str(*O, TEXT("relative"), J.Relative) || !RelativeFile(J.Relative)
		|| !Str(*O, TEXT("beforeFile"), J.BeforeFile) || !Fingerprint(J.BeforeFile)
		|| !Str(*O, TEXT("afterFile"), J.AfterFile) || !Fingerprint(J.AfterFile) || Same(J.BeforeFile, J.AfterFile)
		|| !Str(*O, TEXT("beforeManifest"), J.BeforeManifest) || !Fingerprint(J.BeforeManifest)
		|| !Str(*O, TEXT("afterManifest"), J.AfterManifest, MaxManifest) || !Decode(Utf8(J.AfterManifest), Project, After, false)) return false;
	const FFile* Record = After.Files.FindByPredicate([&](const FFile& F) { return F.Target == J.Target && F.Name == J.Name && F.Relative == J.Relative; });
	return Same(J.AfterFile, Missing) ? Record == nullptr : Record && Same(Record->Written, J.AfterFile);
}
bool Cleanup(const FString& Project, const FJournal& J)
{
	return (Same(J.AfterFile, Missing) || DeleteKnown(PreparedPath(Project, J), J.AfterFile, MaxFile))
		&& DeleteKnown(JournalPath(Project), J.Sha, MaxJournal);
}
bool Recover(FManifest& State, FNeoStackSkillSyncReport& Report)
{
	FJournal J;
	if (!ReadJournal(State.Project, J)) { Report.bRecoveryRequired = true; Report.Errors.Add(TEXT("Skill recovery journal is unreadable or invalid; files were preserved.")); return false; }
	if (Same(J.Sha, Missing)) return true;
	TArray<uint8> Current; FString CurrentSha;
	if (!Read(TargetPath(State.Project, J.Target, J.Name, J.Relative), MaxFile, Current, CurrentSha, NeverCancel))
	{ Report.bRecoveryRequired = true; Report.Errors.Add(TEXT("Skill recovery target cannot be read safely.")); return false; }
	const FString AfterSha = Digest(Utf8(J.AfterManifest));
	if (Same(CurrentSha, J.AfterFile) && (Same(State.Sha, J.BeforeManifest) || Same(State.Sha, AfterSha)))
	{
		if ((!Same(State.Sha, AfterSha) && !WriteManifest(State.Project, State.Sha, J.AfterManifest)) || !Cleanup(State.Project, J))
		{ Report.bRecoveryRequired = true; Report.Errors.Add(TEXT("Skill file committed; ownership recovery remains pending.")); return false; }
		const FString Project = State.Project;
		return Load(Project, State);
	}
	if (Same(CurrentSha, J.BeforeFile) && Same(State.Sha, J.BeforeManifest) && Cleanup(State.Project, J)) return true;
	Report.bRecoveryRequired = true; Report.Errors.Add(TEXT("Skill files changed during interrupted setup; recovery preserved those changes.")); return false;
}
bool Begin(const FString& Project, FManifest& State, FLock& Lock, FNeoStackSkillSyncReport& Report, TFunctionRef<bool()> Cancel)
{
	FString Root;
	if (!Canonical(Project, Root) || Presence(Root) != EPresence::Directory)
	{ Report.Errors.Add(TEXT("Skill setup requires an accessible project without linked target paths.")); return false; }
	if (Cancel()) { Report.bCancelled = true; return false; }
	if (!Lock.Acquire(Root / TEXT(".neostack/skills-writer.lock")))
	{ Report.Errors.Add(TEXT("Another skill operation owns this project, or its directory is unavailable.")); return false; }
	if (!Load(Root, State)) { Report.Errors.Add(TEXT("Skill ownership manifest is invalid; existing files were preserved.")); return false; }
	return Recover(State, Report);
}
bool CommitFile(FManifest& State, FManifest After, const FFile& Key, const FString& Before,
	const TArray<uint8>* Bytes, FNeoStackSkillSyncReport& Report, TFunctionRef<bool()> Cancel, FContinue Continue)
{
	if (Cancel()) { Report.bCancelled = true; return false; }
	if (After.Owner.IsEmpty()) After.Owner = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	After.bLegacy = false;
	FJournal J; J.Id = FGuid::NewGuid().ToString(EGuidFormats::Digits); J.Target = Key.Target; J.Name = Key.Name; J.Relative = Key.Relative;
	J.BeforeFile = Before; J.AfterFile = Bytes ? Digest(*Bytes) : Missing; J.BeforeManifest = State.Sha; J.AfterManifest = Serialize(After);
	if (Same(J.BeforeFile, J.AfterFile))
	{
		if (!Save(After)) { Report.Errors.Add(TEXT("Skill ownership could not be saved.")); return false; }
		State = MoveTemp(After); return true;
	}
	if (Utf8(J.AfterManifest).Num() > MaxManifest || (Bytes && !Prepare(PreparedPath(State.Project, J), *Bytes)))
	{ Report.Errors.Add(TEXT("Skill replacement could not be prepared safely.")); return false; }
	FString Error; const FString Text = JournalText(J, State.Project); J.Sha = Digest(Utf8(Text));
	if (!NeoStackSettingsPersistence::WriteChecked(JournalPath(State.Project), Text, Error))
	{ if (Bytes) DeleteKnown(PreparedPath(State.Project, J), J.AfterFile, MaxFile); Report.Errors.Add(TEXT("Skill recovery journal could not be saved.")); return false; }
	if (!Continue(EStage::JournalPrepared) || !Continue(EStage::BeforeFileReplace))
	{ Report.bRecoveryRequired = true; return false; }
	if (Cancel())
	{ Report.bCancelled = true; Report.bRecoveryRequired = !Cleanup(State.Project, J); return false; }
	TArray<uint8> Observed; FString ObservedSha; FManifest Current;
	const FString Path = TargetPath(State.Project, J.Target, J.Name, J.Relative);
	if (!Read(Path, MaxFile, Observed, ObservedSha, Cancel) || !Same(ObservedSha, Before)
		|| !Load(State.Project, Current) || !Same(Current.Sha, State.Sha) || IFileManager::Get().IsReadOnly(*Path))
	{ Report.bRecoveryRequired = !Cleanup(State.Project, J); Report.Errors.Add(TEXT("Skill files changed after preparation; current files were preserved.")); return false; }
	if (Cancel()) { Report.bCancelled = true; Report.bRecoveryRequired = !Cleanup(State.Project, J); return false; }
	const bool Written = Bytes ? NeoStackSettingsPersistence::ReplacePreparedSibling(Path, PreparedPath(State.Project, J))
		: DeleteKnown(Path, Before, MaxFile);
	if (!Written) { Report.bRecoveryRequired = !Cleanup(State.Project, J); Report.Errors.Add(TEXT("Skill file replacement failed; check setup before retrying.")); return false; }
	// The file commit wins over cancellation. Finish its ownership; never restore
	// a whole old file over edits made after this operation's checked replacement.
	if (!Continue(EStage::AfterFileReplace) || !Read(Path, MaxFile, Observed, ObservedSha, NeverCancel) || !Same(ObservedSha, J.AfterFile)
		|| !WriteManifest(State.Project, State.Sha, J.AfterManifest))
	{ Report.bRecoveryRequired = true; Report.Errors.Add(TEXT("Skill file committed; its ownership receipt needs recovery.")); return false; }
	After.Sha = Digest(Utf8(J.AfterManifest)); After.bExists = true; State = MoveTemp(After);
	if (!Continue(EStage::AfterManifestReplace) || !Cleanup(State.Project, J))
	{ Report.bRecoveryRequired = true; Report.Errors.Add(TEXT("Skill ownership committed; journal cleanup remains pending.")); return false; }
	return true;
}
struct FSource { FPackage Package; TArray<TArray<uint8>> Bytes; TArray<FString> Digests; };
bool Admit(const FString& Target, const TArray<FNeoStackSkillPackage>& Input, TArray<FSource>& Out, TFunctionRef<bool()> Cancel)
{
	if (!ValidTarget(Target) || Input.Num() > MaxPackages) return false;
	TSet<FString> Names; int32 Total = 0, Count = 0;
	for (const auto& P : Input)
	{
		FString SourcePath;
		if (!ValidName(P.Skill.Name) || Names.Contains(P.Skill.Name) || P.Skill.SourceId.IsEmpty() || P.Skill.SourceId.Len() > 256
			|| P.Skill.SourceVersion.Len() > 256 || !Canonical(P.Skill.SkillMdAbsPath, SourcePath)
			|| !Same(FPaths::GetCleanFilename(SourcePath), TEXT("SKILL.md")) || P.RelativeFiles.IsEmpty() || P.RelativeFiles.Num() > 32
			|| !P.RelativeFiles.ContainsByPredicate([](const FString& Path) { return Same(Path, TEXT("SKILL.md")); })) return false;
		for (const FString* Metadata : {&P.Skill.SourceId, &P.Skill.SourceVersion})
			for (TCHAR C : *Metadata) if (C < 0x20 || C == 0x7f) return false;
		Names.Add(P.Skill.Name); FSource Source; Source.Package = {Target, P.Skill.Name, P.Skill.SourceId, P.Skill.SourceVersion, P.RelativeFiles};
		TSet<FString> Seen;
		for (const auto& Relative : P.RelativeFiles)
		{
			if (!RelativeFile(Relative) || Seen.Contains(Relative.ToLower()) || ++Count > MaxFiles) return false;
			Seen.Add(Relative.ToLower()); TArray<uint8> Bytes; FString Sha;
			if (!Read(FPaths::GetPath(SourcePath) / Relative, MaxFile, Bytes, Sha, Cancel, true)) return false;
			Total += Bytes.Num(); if (Total > MaxRunBytes) return false;
			Source.Bytes.Add(MoveTemp(Bytes)); Source.Digests.Add(MoveTemp(Sha));
		}
		Out.Add(MoveTemp(Source));
	}
	return true;
}
void PutFile(FManifest& State, const FFile& File)
{
	if (FFile* Existing = State.Files.FindByPredicate([&](const FFile& F) { return Same(FileKey(F), FileKey(File)); })) *Existing = File;
	else State.Files.Add(File);
}
FNeoStackSkillSyncReport Run(const FString& Project, ENeoStackSkillTarget Target, const TArray<FNeoStackSkillPackage>& Packages,
	TFunctionRef<bool()> Cancel, FContinue Continue, bool OnlyEnrolled = false, bool RemoveObsolete = false)
{
	FNeoStackSkillSyncReport Report; TArray<FSource> Sources;
	if (!Admit(TargetKey(Target), Packages, Sources, Cancel))
	{ Report.bCancelled = Cancel(); if (!Report.bCancelled) Report.Errors.Add(TEXT("The selected skill package is unavailable or exceeds supported limits.")); return Report; }
	FLock Lock; FManifest State;
	if (!Begin(Project, State, Lock, Report, Cancel)) return Report;
	for (const auto& Source : Sources)
	{
		if (RemoveObsolete && State.Packages.ContainsByPredicate([&](const FPackage& P)
			{ return Same(PackageKey(P), PackageKey(Source.Package)) && Same(P.SourceId, Source.Package.SourceId); }))
		{
			// Preserve the normal writer's case-alias refusal before pruning could
			// remove the old path which establishes that alias.
			for (const auto& P : State.Packages) if (Same(PackageKey(P), PackageKey(Source.Package)))
				for (const auto& Relative : Source.Package.Files)
					if (P.Files.ContainsByPredicate([&](const FString& Old) { return Old.Equals(Relative, ESearchCase::IgnoreCase) && !Same(Old, Relative); }))
					{ Report.Errors.Add(TEXT("A selected skill path changes the casing of an enrolled path; existing files were preserved.")); return Report; }
			const auto PriorFiles = State.Files;
			for (const auto& File : PriorFiles)
			{
				if (!Same(File.Target, Source.Package.Target) || !Same(File.Name, Source.Package.Name)
					|| Source.Package.Files.ContainsByPredicate([&](const FString& Relative) { return Same(Relative, File.Relative); })) continue;
				if (Cancel()) { Report.bCancelled = true; return Report; }
				TArray<uint8> Current; FString Sha;
				if (!Read(TargetPath(State.Project, File.Target, File.Name, File.Relative), MaxFile, Current, Sha, Cancel))
				{ Report.Errors.Add(TEXT("An obsolete skill file could not be read safely; it was preserved.")); return Report; }
				if (File.bKept || !File.Conflict.IsEmpty() || (!Same(Sha, Missing) && !Same(Sha, File.Written)))
				{ ++Report.UserEditsKept; continue; }
				FManifest After = State;
				After.Files.RemoveAll([&](const FFile& F) { return Same(FileKey(F), FileKey(File)); });
				for (auto& P : After.Packages) if (Same(PackageKey(P), PackageKey(Source.Package)))
					P.Files.RemoveAll([&](const FString& Relative) { return Same(Relative, File.Relative); });
				if (!Same(Sha, Missing))
				{
					if (!CommitFile(State, MoveTemp(After), File, Sha, nullptr, Report, Cancel, Continue)) return Report;
					++Report.OrphansRemoved;
				}
				else
				{
					if (!Save(After)) { Report.Errors.Add(TEXT("Obsolete skill ownership could not be retired.")); return Report; }
					State = MoveTemp(After);
				}
			}
			// An interrupted installation can enroll a path before writing its
			// receipt. An absent obsolete enrollment needs no file mutation.
			FManifest After = State; bool Changed = false;
			for (auto& P : After.Packages) if (Same(PackageKey(P), PackageKey(Source.Package)))
				Changed |= P.Files.RemoveAll([&](const FString& Relative)
				{
					return !Source.Package.Files.ContainsByPredicate([&](const FString& R) { return Same(R, Relative); })
						&& !After.Files.ContainsByPredicate([&](const FFile& F)
							{ return Same(F.Target, P.Target) && Same(F.Name, P.Name) && Same(F.Relative, Relative); });
				}) > 0;
			if (Cancel()) { Report.bCancelled = true; return Report; }
			if (Changed && !Save(After)) { Report.Errors.Add(TEXT("Obsolete skill enrollment could not be retired.")); return Report; }
			if (Changed) State = MoveTemp(After);
		}
		FManifest Enrolled = State;
		const FPackage* ExistingEnrollment = State.Packages.FindByPredicate([&](const FPackage& P) { return Same(PackageKey(P), PackageKey(Source.Package)); });
		if (OnlyEnrolled && !ExistingEnrollment) continue;
		if (auto* P = Enrolled.Packages.FindByPredicate([&](const FPackage& P) { return Same(PackageKey(P), PackageKey(Source.Package)); }))
		{
			if (!Same(P->SourceId, Source.Package.SourceId)) { Report.Errors.Add(TEXT("Another source owns this skill enrollment; it was preserved.")); return Report; }
			// Existing support files remain enrolled until explicit removal; a
			// smaller new allowlist cannot silently delete a user's files.
			P->SourceVersion = Source.Package.SourceVersion;
			for (const auto& Relative : Source.Package.Files)
			{
				// FString equality ignores case. Reject aliases before AddUnique can
				// hide them from the file receipts' case-sensitive identity checks.
				const FString* ExistingPath = P->Files.FindByPredicate([&](const FString& Path) { return Path.Equals(Relative, ESearchCase::IgnoreCase); });
				if (ExistingPath && !Same(*ExistingPath, Relative))
				{ Report.Errors.Add(TEXT("A selected skill path changes the casing of an enrolled path; existing files were preserved.")); return Report; }
				if (!OnlyEnrolled) P->Files.AddUnique(Relative);
			}
			TSet<FString> EnrolledPaths;
			for (const auto& Relative : P->Files) EnrolledPaths.Add(Relative.ToLower());
			if (P->Files.Num() > 32 || EnrolledPaths.Num() != P->Files.Num())
			{ Report.Errors.Add(TEXT("The combined skill file list exceeds supported limits or contains conflicting paths; existing files were preserved.")); return Report; }
		}
		else Enrolled.Packages.Add(Source.Package);
		if (Enrolled.Packages.Num() > MaxPackages) { Report.Errors.Add(TEXT("Skill enrollment limit reached.")); return Report; }
		for (int32 I = 0; I < Source.Package.Files.Num(); ++I)
		{
			if (OnlyEnrolled && !Enrolled.Packages.ContainsByPredicate([&](const FPackage& P) { return Same(PackageKey(P), PackageKey(Source.Package)) && P.Files.Contains(Source.Package.Files[I]); })) continue;
			if (Cancel()) { Report.bCancelled = true; return Report; }
			FFile Next; Next.Target = Source.Package.Target; Next.Name = Source.Package.Name; Next.Relative = Source.Package.Files[I];
			const FFile* Prior = State.Files.FindByPredicate([&](const FFile& F) { return Same(FileKey(F), FileKey(Next)); });
			if (Prior) Next = *Prior; else Next.Written = Missing;
			TArray<uint8> Current; FString CurrentSha;
			if (!Read(TargetPath(State.Project, Next.Target, Next.Name, Next.Relative), MaxFile, Current, CurrentSha, Cancel))
			{ Report.Errors.Add(TEXT("An installed skill file is unreadable; it was preserved.")); return Report; }
			const FString NewSha = Digest(Source.Bytes[I]);
			const bool Clean = Prior && !Prior->bKept && Same(CurrentSha, Prior->Written) && !Same(CurrentSha, Missing);
			const bool Fresh = !Prior && Same(CurrentSha, Missing);
			FManifest After = State; After.Packages = Enrolled.Packages;
			if (Fresh || Clean)
			{
				Next.Written = NewSha; Next.Upstream = NewSha; Next.Conflict.Empty(); Next.bKept = false; PutFile(After, Next);
				if (After.Files.Num() > MaxFiles || !CommitFile(State, MoveTemp(After), Next, CurrentSha, &Source.Bytes[I], Report, Cancel, Continue)) return Report;
				if (Fresh) ++Report.Installed; else if (Same(CurrentSha, NewSha)) ++Report.NoOp; else ++Report.Updated;
			}
			else
			{
				const bool UpstreamChanged = !Prior || !Same(Prior->Upstream, NewSha);
				if (UpstreamChanged)
				{
					const FString Cache = ConflictPath(State.Project, NewSha); TArray<uint8> Existing; FString ExistingSha;
					if (!Read(Cache, MaxFile, Existing, ExistingSha, Cancel)
						|| (Same(ExistingSha, Missing) ? !Prepare(Cache, Source.Bytes[I]) : !Same(ExistingSha, NewSha)))
					{ Report.Errors.Add(TEXT("The upstream skill could not be retained for review.")); return Report; }
					Next.Conflict = NewSha;
				}
				Next.Upstream = NewSha; PutFile(After, Next);
				if (After.Files.Num() > MaxFiles || !Save(After)) { Report.Errors.Add(TEXT("Skill conflict ownership could not be recorded.")); return Report; }
				State = MoveTemp(After);
				if (!Next.Conflict.IsEmpty()) ++Report.Conflicts; else ++Report.UserEditsKept;
			}
		}
	}
	return Report;
}
} // namespace

FString TargetKey(ENeoStackSkillTarget Target)
{ return Target == ENeoStackSkillTarget::ClaudeCode ? TEXT("claude") : Target == ENeoStackSkillTarget::SharedAgents ? TEXT("agents") : TEXT(""); }
FString TargetPath(const FString& Project, const FString& Target, const FString& Name, const FString& Relative)
{ return Project / (Target == TEXT("claude") ? TEXT(".claude/skills") : TEXT(".agents/skills")) / Name / Relative; }
FString ManifestPath(const FString& Project) { return Project / TEXT(".neostack/skills-manifest.json"); }
FString ConflictPath(const FString& Project, const FString& Sha) { return Project / TEXT(".neostack/skill-conflicts") / (Sha + TEXT(".source")); }
bool ValidName(const FString& Name)
{
	if (Name.IsEmpty() || Name.Len() > 64 || Name[0] == '-' || Name.EndsWith(TEXT("-"))) return false;
	for (TCHAR C : Name) if (!((C >= 'a' && C <= 'z') || (C >= '0' && C <= '9') || C == '-')) return false;
	return RelativeFile(Name);
}
FSnapshot Inspect(const FString& Project)
{
	FString Root; FManifest State;
	if (!Canonical(Project, Root) || Presence(Root) != EPresence::Directory || !Load(Root, State))
	{ State.bValid = false; State.Error = TEXT("Skill ownership is unavailable or invalid."); }
	return State;
}
bool ReadBody(const FString& Path, FString& Body, bool Source)
{
	TArray<uint8> Bytes; FString Sha;
	if (!Read(Path, MaxFile, Bytes, Sha, NeverCancel, Source) || Same(Sha, Missing)) return false;
	FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Bytes.GetData()), Bytes.Num()); Body = FString(Text.Length(), Text.Get()); return true;
}
FString FileDigest(const FString& Path, bool& bReadable, bool& bExists)
{
	TArray<uint8> Bytes; FString Sha; bReadable = Read(Path, MaxFile, Bytes, Sha, NeverCancel); bExists = bReadable && !Same(Sha, Missing); return Sha;
}
bool ReadSourceDigests(ENeoStackSkillTarget Target, const TArray<FNeoStackSkillPackage>& Packages,
	TArray<FSourceFileDigest>& Out, TFunctionRef<bool()> Cancel)
{
	Out.Reset(); TArray<FSource> Sources;
	if (!Admit(TargetKey(Target), Packages, Sources, Cancel) || Cancel()) return false;
	for (const auto& Source : Sources)
		for (int32 I = 0; I < Source.Package.Files.Num(); ++I)
			Out.Add({Source.Package.Name, Source.Package.Files[I], Source.Digests[I]});
	return true;
}
FNeoStackSkillSyncReport Sync(const FString& Project, ENeoStackSkillTarget Target, const TArray<FNeoStackSkillPackage>& Packages, TFunctionRef<bool()> Cancel)
{ return Run(Project, Target, Packages, Cancel, [](EStage) { return true; }); }
FNeoStackSkillSyncReport SyncCurrent(const FString& Project, ENeoStackSkillTarget Target, const TArray<FNeoStackSkillPackage>& Packages, TFunctionRef<bool()> Cancel)
{ return Run(Project, Target, Packages, Cancel, [](EStage) { return true; }, false, true); }
FNeoStackSkillSyncReport Resolve(const FString& Project, ENeoStackSkillTarget Target, const FString& Name, const FString& Mode, TFunctionRef<bool()> Cancel)
{
	FNeoStackSkillSyncReport Report;
	if (!ValidName(Name) || TargetKey(Target).IsEmpty() || (Mode != TEXT("take-new") && Mode != TEXT("keep-user")))
	{ Report.Errors.Add(TEXT("Invalid skill conflict resolution.")); return Report; }
	FLock Lock; FManifest State; if (!Begin(Project, State, Lock, Report, Cancel)) return Report;
	const auto Files = State.Files;
	for (const auto& File : Files)
	{
		if (File.Target != TargetKey(Target) || File.Name != Name || File.Conflict.IsEmpty()) continue;
		if (Cancel()) { Report.bCancelled = true; return Report; }
		FManifest After = State; FFile Next = File;
		Next.Conflict.Empty();
		if (Mode == TEXT("keep-user"))
		{
			Next.bKept = true; PutFile(After, Next);
			if (!Save(After)) { Report.Errors.Add(TEXT("Keep-user decision could not be saved.")); return Report; }
			State = MoveTemp(After); ++Report.UserEditsKept; continue;
		}
		TArray<uint8> Bytes, Current; FString Sha, Baseline;
		if (!Read(ConflictPath(State.Project, File.Conflict), MaxFile, Bytes, Sha, Cancel) || !Same(Sha, File.Conflict)
			|| !Read(TargetPath(State.Project, File.Target, File.Name, File.Relative), MaxFile, Current, Baseline, Cancel))
		{ Report.Errors.Add(TEXT("Skill conflict changed or is unreadable; it was preserved.")); return Report; }
		Next.Written = Sha; Next.Upstream = Sha; Next.bKept = false; PutFile(After, Next);
		if (!CommitFile(State, MoveTemp(After), Next, Baseline, &Bytes, Report, Cancel, [](EStage) { return true; })) return Report;
		++Report.Updated;
	}
	return Report;
}
static FNeoStackSkillSyncReport RemoveImpl(const FString& Project, ENeoStackSkillTarget Target, const TArray<FString>& Names, TFunctionRef<bool()> Cancel,
	const TArray<FNeoStackSkillPackage>* MatchingSources, FContinue Continue)
{
	FNeoStackSkillSyncReport Report;
	if (Names.Num() > MaxPackages || TargetKey(Target).IsEmpty()) { Report.Errors.Add(TEXT("Invalid selected skill removal.")); return Report; }
	for (const auto& Name : Names) if (!ValidName(Name)) { Report.Errors.Add(TEXT("Invalid skill name for removal.")); return Report; }
	FLock Lock; FManifest State; if (!Begin(Project, State, Lock, Report, Cancel)) return Report;
	TArray<FString> SelectedNames = Names;
	// Connection removal may only retire its own bundled source. Match after
	// journal recovery, under the same lock as removal, including first installs.
	if (MatchingSources) SelectedNames.RemoveAll([&](const FString& Name)
	{
		return !State.Packages.ContainsByPredicate([&](const FPackage& P)
		{
			return P.Target == TargetKey(Target) && P.Name == Name && MatchingSources->ContainsByPredicate(
				[&](const FNeoStackSkillPackage& Source) { return Source.Skill.Name == Name && Source.Skill.SourceId == P.SourceId; });
		});
	});
	auto Files = State.Files;
	// Keep the required entrypoint enrolled until every support file is retired.
	Files.StableSort([](const FFile& A, const FFile& B) { return A.Relative != TEXT("SKILL.md") && B.Relative == TEXT("SKILL.md"); });
	for (const auto& File : Files)
	{
		if (File.Target != TargetKey(Target) || !SelectedNames.Contains(File.Name)) continue;
		if (Cancel()) { Report.bCancelled = true; return Report; }
		TArray<uint8> Current; FString Sha;
		if (!Read(TargetPath(State.Project, File.Target, File.Name, File.Relative), MaxFile, Current, Sha, Cancel))
		{ Report.Errors.Add(TEXT("A skill file could not be read safely for removal.")); return Report; }
		FManifest After = State;
		After.Files.RemoveAll([&](const FFile& F) { return Same(FileKey(F), FileKey(File)); });
		for (auto& P : After.Packages) if (P.Target == File.Target && P.Name == File.Name) P.Files.Remove(File.Relative);
		// An interrupted install can enroll support paths before writing them.
		// Retire those unwritten paths with the final actual file receipt, so a
		// removal journal never contains an entrypoint-less package.
		After.Packages.RemoveAll([&](const FPackage& P)
		{
			return P.Target == File.Target && P.Name == File.Name
				&& !After.Files.ContainsByPredicate([&](const FFile& F) { return F.Target == P.Target && F.Name == P.Name; });
		});
		if (!File.bKept && !Same(Sha, Missing) && Same(Sha, File.Written))
		{
			if (!CommitFile(State, MoveTemp(After), File, Sha, nullptr, Report, Cancel, Continue)) return Report;
			++Report.OrphansRemoved;
		}
		else
		{
			if (!Save(After)) { Report.Errors.Add(TEXT("Skill removal ownership could not be recorded.")); return Report; }
			State = MoveTemp(After); if (!Same(Sha, Missing)) ++Report.OrphansKept;
		}
	}
	FManifest After = State;
	After.Packages.RemoveAll([&](const FPackage& P) { return P.Target == TargetKey(Target) && SelectedNames.Contains(P.Name); });
	if (After.Packages.Num() != State.Packages.Num() && !Save(After)) Report.Errors.Add(TEXT("Skill unenrollment could not be saved."));
	return Report;
}
FNeoStackSkillSyncReport Remove(const FString& Project, ENeoStackSkillTarget Target, const TArray<FString>& Names, TFunctionRef<bool()> Cancel,
	const TArray<FNeoStackSkillPackage>* MatchingSources)
{ return RemoveImpl(Project, Target, Names, Cancel, MatchingSources, [](EStage) { return true; }); }
FNeoStackSkillSyncReport SyncEnrolled(const FString& Project, const TArray<FNeoStackSkill>& Sources, TFunctionRef<bool()> Cancel)
{
	FNeoStackSkillSyncReport Report; FString Root;
	if (!Canonical(Project, Root) || Presence(Root) != EPresence::Directory)
	{ Report.Errors.Add(TEXT("Skill ownership is unavailable or invalid.")); return Report; }
	// Truly fresh projects stay read-only. A first file commit can have a journal
	// without a manifest; recover it under the writer lock before reading enrollment.
	if (Presence(ManifestPath(Root)) == EPresence::Missing && Presence(JournalPath(Root)) == EPresence::Missing) return Report;
	FManifest State;
	{
		FLock Lock;
		if (!Begin(Root, State, Lock, Report, Cancel)) return Report;
	}
	if (!State.bExists) return Report; // Uncommitted preparation does not opt in.
	for (const auto Target : {ENeoStackSkillTarget::ClaudeCode, ENeoStackSkillTarget::SharedAgents})
	{
		TArray<FNeoStackSkillPackage> Packages;
		for (const auto& P : State.Packages)
		{
			if (P.Target != TargetKey(Target)) continue;
			const auto* Source = Sources.FindByPredicate([&](const FNeoStackSkill& S) { return S.Name == P.Name && S.SourceId == P.SourceId; });
			if (Source) Packages.Add({*Source, P.Files});
			else ++Report.OrphansKept; // Missing source is not proof that removal was requested.
		}
		if (Packages.IsEmpty()) continue;
		const auto Part = Run(Project, Target, Packages, Cancel, [](EStage) { return true; }, true);
		Report.Installed += Part.Installed; Report.Updated += Part.Updated; Report.NoOp += Part.NoOp;
		Report.UserEditsKept += Part.UserEditsKept; Report.Conflicts += Part.Conflicts; Report.Errors.Append(Part.Errors);
		Report.bCancelled |= Part.bCancelled; Report.bRecoveryRequired |= Part.bRecoveryRequired;
		if (Report.bCancelled || Report.bRecoveryRequired || !Report.Errors.IsEmpty()) break;
	}
	return Report;
}
#if WITH_DEV_AUTOMATION_TESTS
FNeoStackSkillSyncReport SyncForTest(const FString& Project, ENeoStackSkillTarget Target, const TArray<FNeoStackSkillPackage>& Packages,
	TFunctionRef<bool()> Cancel, TFunctionRef<bool(ECheckpoint)> Continue)
{ return Run(Project, Target, Packages, Cancel, [&](EStage Stage) { return Continue(static_cast<ECheckpoint>(Stage)); }); }
FNeoStackSkillSyncReport RemoveForTest(const FString& Project, ENeoStackSkillTarget Target, const TArray<FString>& Names,
	TFunctionRef<bool(ECheckpoint)> Continue)
{ return RemoveImpl(Project, Target, Names, NeverCancel, nullptr, [&](EStage Stage) { return Continue(static_cast<ECheckpoint>(Stage)); }); }
#endif
} // namespace NeoStackSkillStore
