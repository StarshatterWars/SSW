// Copyright 2026 Betide Studio. All Rights Reserved.
#include "AgentRuntime/CustomAgentDraftPersistence.h"

#include "AgentRuntime/SettingsPersistence.h"
#include "HAL/FileManager.h"
#include "HAL/CriticalSection.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/OutputDevice.h"
#include "Misc/SecureHash.h"
#include "UObject/UnrealType.h"

namespace NeoStackCustomAgents
{
namespace
{
constexpr int32 MaxFileBytes = 4 * 1024 * 1024;
constexpr int32 MaxDraftCharacters = 256 * 1024;
constexpr int32 MaxPropertyCharacters = 64 * 1024;
const TCHAR* SectionName = TEXT("/Script/NeoStackAI.ACPSettings");

bool ContainsNull(const FString& Text)
{
	for (int32 Index = 0; Index < Text.Len(); ++Index) if (!Text[Index]) return true;
	return false;
}

bool MapsEqual(const TMap<FString, FString>& Left, const TMap<FString, FString>& Right)
{
	if (Left.Num() != Right.Num()) return false;
	for (const auto& Pair : Left)
	{
		bool bMatched = false;
		for (const auto& Other : Right)
		{
			if (Pair.Key.Equals(Other.Key, ESearchCase::CaseSensitive))
			{
				if (!Pair.Value.Equals(Other.Value, ESearchCase::CaseSensitive)) return false;
				bMatched = true; break;
			}
		}
		if (!bMatched) return false;
	}
	return true;
}

bool AgentsEqual(const FACPAgentSettingsEntry& Left, const FACPAgentSettingsEntry& Right)
{
	if (!Left.AgentName.Equals(Right.AgentName, ESearchCase::CaseSensitive)
		|| !Left.ExecutablePath.FilePath.Equals(Right.ExecutablePath.FilePath, ESearchCase::CaseSensitive)
		|| !Left.WorkingDirectory.Path.Equals(Right.WorkingDirectory.Path, ESearchCase::CaseSensitive)
		|| !Left.ApiKey.Equals(Right.ApiKey, ESearchCase::CaseSensitive)
		|| !Left.ModelId.Equals(Right.ModelId, ESearchCase::CaseSensitive)
		|| Left.Arguments.Num() != Right.Arguments.Num() || !MapsEqual(Left.EnvironmentVariables, Right.EnvironmentVariables)) return false;
	for (int32 Index = 0; Index < Left.Arguments.Num(); ++Index)
		if (!Left.Arguments[Index].Equals(Right.Arguments[Index], ESearchCase::CaseSensitive)) return false;
	return true;
}

struct FOwnedLine
{
	FString Key;
	FString Value;
	TCHAR Operation = 0;
	bool bUnsupportedCommand = false;
};

// A sink is required because reflected ImportText can otherwise log values.
class FSilentImportErrors final : public FOutputDevice
{
public:
	bool bFailed = false;
	void Serialize(const TCHAR*, ELogVerbosity::Type, const FName&) override { bFailed = true; }
};

bool ReadText(const FString& Path, FString& Text, FString& Revision, FString& Error, int64* RemainingBytes = nullptr)
{
	Text.Reset(); Revision.Reset();
	if (Path.IsEmpty()) { Error = TEXT("A settings file location is unavailable. Reopen NeoStack settings → Advanced."); return false; }
	auto& Files = IFileManager::Get();
	if (Files.DirectoryExists(*Path)) { Error = TEXT("A settings file location is a directory. Check the configuration paths."); return false; }
	TUniquePtr<FArchive> Reader(Files.CreateFileReader(*Path, FILEREAD_Silent));
	if (!Reader)
	{
		if (!Files.FileExists(*Path)) { Revision = TEXT("missing"); return true; }
		Error = TEXT("A settings file cannot be read. Check file permissions, then Reload."); return false;
	}
	const int64 Size = Reader->TotalSize();
	if (Size < 0 || Size > MaxFileBytes) { Error = TEXT("Settings files must stay within the 4 MiB read limit."); return false; }
	if (RemainingBytes)
	{
		if (Size > *RemainingBytes) { Error = TEXT("The active config hierarchy exceeds the checked editor's 8 MiB aggregate read limit."); return false; }
		*RemainingBytes -= Size;
	}
	TArray<uint8> Bytes;
	Bytes.SetNumUninitialized(static_cast<int32>(Size));
	if (Size) Reader->Serialize(Bytes.GetData(), Size);
	if (Reader->IsError() || !Reader->Close()) { Error = TEXT("A settings file read did not finish. Reload to retry."); return false; }
	FSHAHash Hash;
	const uint8 Empty = 0;
	FSHA1::HashBuffer(Bytes.IsEmpty() ? &Empty : Bytes.GetData(), Bytes.Num(), Hash.Hash);
	Revision = Hash.ToString();
	if (Size) FFileHelper::BufferToString(Text, Bytes.GetData(), Bytes.Num());
	if (ContainsNull(Text)) { Error = TEXT("A settings file contains unsupported null characters."); return false; }
	return true;
}

bool IsSection(const FString& Line, FString& Name)
{
	const FString Trimmed = Line.TrimStartAndEnd();
	if (Trimmed.StartsWith(TEXT("[")) && Trimmed.EndsWith(TEXT("]")))
	{
		Name = Trimmed.Mid(1, Trimmed.Len() - 2).TrimStartAndEnd();
		return true;
	}
	return false;
}

bool ParseOwnedLine(const FString& Line, FOwnedLine& Out)
{
	FString Left;
	if (!Line.Split(TEXT("="), &Left, &Out.Value)) return false;
	Left.TrimStartAndEndInline();
	if (Left.IsEmpty() || Left.StartsWith(TEXT(";")) || Left.StartsWith(TEXT("#"))) return false;
	Out.Operation = 0;
	Out.bUnsupportedCommand = false;
	if (Left[0] == TEXT('~')) { Out.bUnsupportedCommand = true; Left.RightChopInline(1); }
	if (Left.IsEmpty()) return false;
	if (Left[0] == TEXT('@') || Left[0] == TEXT('*') || Left[0] == TEXT('^'))
	{ Out.bUnsupportedCommand = true; Left.RightChopInline(1); }
	if (Left.IsEmpty()) return false;
	if (Left[0] == TEXT('+') || Left[0] == TEXT('-') || Left[0] == TEXT('.') || Left[0] == TEXT('!'))
	{
		Out.Operation = Left[0]; Left.RightChopInline(1);
	}
	if (!Left.Equals(TEXT("CustomAgents"), ESearchCase::IgnoreCase)
		&& !Left.Equals(TEXT("AgentPathOverrides"), ESearchCase::IgnoreCase)) return false;
	Out.Key = Left; Out.Value.TrimStartAndEndInline();
	return true;
}

bool PropertyTextSafe(const FString& Text)
{
	if (Text.Len() > MaxPropertyCharacters) return false;
	int32 Depth = 0;
	bool bQuoted = false, bEscaped = false;
	for (const TCHAR Char : Text)
	{
		if (!Char || Char == TEXT('\r') || Char == TEXT('\n')) return false;
		if (bEscaped) { bEscaped = false; continue; }
		if (bQuoted && Char == TEXT('\\')) { bEscaped = true; continue; }
		if (Char == TEXT('"')) { bQuoted = !bQuoted; continue; }
		if (!bQuoted)
		{
			if (Char == TEXT('(') && ++Depth > 16) return false;
			if (Char == TEXT(')') && --Depth < 0) return false;
		}
	}
	return !bQuoted && !bEscaped && Depth == 0;
}

bool SimpleIniSyntax(const FString& Text, FString& Error)
{
	// UE supports escaped-EOL and {...} multiline values. Refuse those files
	// rather than mistaking continuation contents for settings keys/sections.
	TArray<FString> Lines;
	Text.ParseIntoArrayLines(Lines, false);
	for (const FString& Line : Lines)
	{
		const FString Trimmed = Line.TrimStartAndEnd();
		if (Trimmed.StartsWith(TEXT(";")) || Trimmed.StartsWith(TEXT("#")) || Trimmed.StartsWith(TEXT("//")))
		{
			if (Trimmed.Contains(TEXT("{")) || Trimmed.Contains(TEXT("}")) || Trimmed.EndsWith(TEXT("\\")))
			{ Error = TEXT("A config comment uses an unsupported multiline delimiter. Resolve that format before saving; the file is unchanged."); return false; }
			continue;
		}
		if (Trimmed.StartsWith(TEXT("[")) && (!Trimmed.EndsWith(TEXT("]")) || Trimmed.Contains(TEXT("//"))))
		{
			Error = TEXT("This settings file uses ambiguous section/comment syntax. Resolve that format before saving; the file is unchanged.");
			return false;
		}
		if (Trimmed.StartsWith(TEXT("[")) && (Line.IsEmpty() || Line[0] != TEXT('[')
			|| !Trimmed.Mid(1, Trimmed.Len() - 2).Equals(Trimmed.Mid(1, Trimmed.Len() - 2).TrimStartAndEnd(), ESearchCase::CaseSensitive)))
		{
			Error = TEXT("This settings file uses noncanonical section whitespace. Resolve that format before saving; the file is unchanged.");
			return false;
		}
		bool bQuoted = false, bEscaped = false;
		int32 Braces = 0;
		for (int32 Index = 0; Index < Line.Len(); ++Index)
		{
			const TCHAR Char = Line[Index];
			if (bEscaped) { bEscaped = false; continue; }
			if (bQuoted && Char == TEXT('\\')) { bEscaped = true; continue; }
			if (Char == TEXT('"')) { bQuoted = !bQuoted; continue; }
			if (!bQuoted)
			{
				if (Char == TEXT('/') && Index + 1 < Line.Len() && Line[Index + 1] == TEXT('/')) break;
				if (Char == TEXT('{') || Char == TEXT('}')) ++Braces;
			}
		}
		if (Braces != 0 || Trimmed.EndsWith(TEXT("\\")))
		{
			Error = TEXT("This settings file uses multiline INI values that the checked draft editor cannot safely rewrite. Keep the file unchanged and resolve that format before saving.");
			return false;
		}
	}
	return true;
}

bool Consumed(const TCHAR* End, const FSilentImportErrors& Errors)
{
	if (!End || Errors.bFailed) return false;
	while (*End && FChar::IsWhitespace(*End)) ++End;
	return *End == 0;
}

const FMapProperty* OverrideProperty()
{
	return FindFProperty<FMapProperty>(FACPCustomAgentDraft::StaticStruct(), TEXT("AgentPathOverrides"));
}

bool ExportLines(const FACPCustomAgentDraft& Draft, const FString& Newline, FString& Out, FString& Error)
{
	if (!ValidateDraft(Draft, Error)) return false;
	Out = TEXT("!CustomAgents=ClearArray") + Newline;
	for (const FACPAgentSettingsEntry& Agent : Draft.CustomAgents)
	{
		FString Value;
		FACPAgentSettingsEntry::StaticStruct()->ExportText(Value, &Agent, nullptr, nullptr, PPF_SerializedAsImportText, nullptr);
		if (!PropertyTextSafe(Value)) { Error = TEXT("One custom adapter exceeds the safe property-text limit."); return false; }
		Out += TEXT("+CustomAgents=") + Value + Newline;
	}
	FString MapText;
	OverrideProperty()->ExportTextItem_Direct(MapText, &Draft.AgentPathOverrides, nullptr, nullptr, PPF_SerializedAsImportText);
	if (!PropertyTextSafe(MapText)) { Error = TEXT("Executable overrides exceed the safe property-text limit."); return false; }
	Out += TEXT("AgentPathOverrides=") + MapText + Newline;
	return true;
}

bool CheckAdditionalSources(const FDraftFiles& Files, FString& Revision, FString& Error)
{
	TArray<FString> Paths = Files.AdditionalPaths;
	if (Files.CollectAdditionalPaths && !Files.CollectAdditionalPaths(Paths, Error)) return false;
	if (Paths.Num() > 64) { Error = TEXT("The active config hierarchy exceeds the checked editor's 64-source limit."); return false; }
	Paths.Sort();
	FString Signature;
	int64 RemainingBytes = 8 * 1024 * 1024;
	for (const FString& Path : Paths)
	{
		if (FPaths::IsSamePath(Path, Files.DefaultsPath) || FPaths::IsSamePath(Path, Files.GeneratedPath)) continue;
		FString Text, Hash;
		if (!ReadText(Path, Text, Hash, Error, &RemainingBytes)) return false;
		// Additional sources are never flattened. Refuse owned fields even when
		// they currently equal the default: the next edit could be shadowed.
		FACPCustomAgentDraft Ignored;
		bool bAgents = false, bOverrides = false;
		if (!ReadDraftIni(Text, false, Ignored, bAgents, bOverrides, Error) || bAgents || bOverrides)
		{
			Error = TEXT("Custom-agent fields also come from an additional config layer: ") + Path
				+ TEXT(". This editor cannot safely flatten that source. Resolve its custom-agent fields before reloading and saving.");
			return false;
		}
		Signature += Path + TEXT("\n") + Hash + TEXT("\n");
	}
	FSHAHash Hash;
	FSHA1::HashBuffer(*Signature, Signature.Len() * sizeof(TCHAR), Hash.Hash);
	Revision = Hash.ToString();
	return true;
}
}

bool ValidateDraft(const FACPCustomAgentDraft& Draft, FString& Error)
{
	Error.Reset();
	if (Draft.CustomAgents.Num() > 128 || Draft.AgentPathOverrides.Num() > 128)
	{
		Error = TEXT("Use at most 128 custom adapters and 128 executable overrides."); return false;
	}
	int64 Characters = 0;
	auto Count = [&](const FString& Value, int32 Limit = 8192)
	{
		Characters += Value.Len();
		return Value.Len() <= Limit && Characters <= MaxDraftCharacters && !ContainsNull(Value);
	};
	TSet<FString> Names;
	for (const auto& Agent : Draft.CustomAgents)
	{
		const FString Name = Agent.AgentName.TrimStartAndEnd();
		if (Name.IsEmpty() || Agent.ExecutablePath.FilePath.TrimStartAndEnd().IsEmpty() || Names.Contains(Name.ToLower()))
		{
			Error = TEXT("Every custom adapter needs a unique name and an executable. Complete or remove empty rows."); return false;
		}
		Names.Add(Name.ToLower());
		if (!Count(Agent.AgentName, 128) || !Count(Agent.ExecutablePath.FilePath, 4096) || !Count(Agent.WorkingDirectory.Path, 4096)
			|| !Count(Agent.ApiKey) || !Count(Agent.ModelId) || Agent.Arguments.Num() > 64 || Agent.EnvironmentVariables.Num() > 128)
		{
			Error = TEXT("A custom adapter exceeds the supported field or collection limits."); return false;
		}
		for (const auto& Argument : Agent.Arguments)
			if (!Count(Argument)) { Error = TEXT("Custom adapter arguments exceed the supported size limit."); return false; }
		for (const auto& Pair : Agent.EnvironmentVariables)
		{
			if (Pair.Key.IsEmpty() || Pair.Key.Contains(TEXT("=")) || !Count(Pair.Key, 256) || !Count(Pair.Value))
			{ Error = TEXT("Environment names must be nonempty without '=', and values must fit the supported size limit."); return false; }
		}
	}
	for (const auto& Pair : Draft.AgentPathOverrides)
	{
		if (Pair.Key.TrimStartAndEnd().IsEmpty() || !Count(Pair.Key, 128) || !Count(Pair.Value, 4096))
		{ Error = TEXT("Each executable override needs a registry ID and must fit the supported size limit."); return false; }
	}
	return true;
}

bool DraftsEqual(const FACPCustomAgentDraft& Left, const FACPCustomAgentDraft& Right)
{
	// Reflected FString Identical uses operator==, which is case insensitive.
	// Launch arguments, environment values and POSIX paths are not.
	if (Left.CustomAgents.Num() != Right.CustomAgents.Num() || !MapsEqual(Left.AgentPathOverrides, Right.AgentPathOverrides)) return false;
	for (int32 Index = 0; Index < Left.CustomAgents.Num(); ++Index)
		if (!AgentsEqual(Left.CustomAgents[Index], Right.CustomAgents[Index])) return false;
	return true;
}

bool ReadDraftIni(const FString& Contents, bool bGenerated, FACPCustomAgentDraft& Out,
	bool& bHasAgents, bool& bHasOverrides, FString& Error)
{
	Out = {}; bHasAgents = bHasOverrides = false; Error.Reset();
	if (Contents.Len() > MaxFileBytes) { Error = TEXT("Settings text exceeds the safe read limit."); return false; }
	if (!SimpleIniSyntax(Contents, Error)) return false;
	TArray<FString> Lines;
	Contents.ParseIntoArrayLines(Lines, false);
	bool bInSection = false;
	for (const auto& Line : Lines)
	{
		FString Section;
		if (IsSection(Line, Section)) { bInSection = Section.Equals(SectionName, ESearchCase::IgnoreCase); continue; }
		FOwnedLine Owned;
		if (!bInSection || !ParseOwnedLine(Line, Owned)) continue;
		if (Owned.bUnsupportedCommand) { Error = TEXT("Custom-agent fields use unsupported INI metadata or packaging commands. Resolve that source before saving."); return false; }
		if (!PropertyTextSafe(Owned.Value)) { Error = TEXT("Owned settings contain unsupported or oversized property text. Resolve the configuration before saving."); return false; }
		if (Owned.Key.Equals(TEXT("CustomAgents"), ESearchCase::IgnoreCase))
		{
			bHasAgents = true;
			if (!bGenerated && !Owned.Operation)
			{ Error = TEXT("Default custom-agent arrays must use explicit array commands. Resolve unprefixed default values before saving."); return false; }
			if (bGenerated && Owned.Operation)
			{ Error = TEXT("Saved custom adapters use unsupported array commands instead of generated values. Resolve that override before saving."); return false; }
			if (Owned.Operation == TEXT('!')) { Out.CustomAgents.Reset(); continue; }
			FACPAgentSettingsEntry Entry;
			FSilentImportErrors Errors;
			if (!Consumed(FACPAgentSettingsEntry::StaticStruct()->ImportText(*Owned.Value, &Entry, nullptr,
				PPF_SerializedAsImportText, &Errors, TEXT("custom adapter")), Errors))
			{ Error = TEXT("Custom adapter settings could not be decoded. Resolve the configuration before saving."); return false; }
			if (Owned.Operation == TEXT('-'))
			{
				Out.CustomAgents.RemoveAll([&](const FACPAgentSettingsEntry& Candidate)
				{ return AgentsEqual(Candidate, Entry); });
			}
			else
			{
				// Generated files store one unprefixed line per array element.
				// Default '+' syntax is unique-add, '.' is explicit append.
				const bool bDuplicate = Owned.Operation == TEXT('+') && Out.CustomAgents.ContainsByPredicate([&](const FACPAgentSettingsEntry& Candidate)
				{ return AgentsEqual(Candidate, Entry); });
				if (!bDuplicate) Out.CustomAgents.Add(MoveTemp(Entry));
				if (Out.CustomAgents.Num() > 128) { Error = TEXT("Custom adapter configuration exceeds 128 entries."); return false; }
			}
		}
		else
		{
			if (bGenerated && bHasOverrides) { Error = TEXT("Saved executable overrides contain repeated map values. Resolve that source before saving."); return false; }
			bHasOverrides = true;
			if (Owned.Operation) { Error = TEXT("Executable override settings use unsupported map commands. Resolve the configuration before saving."); return false; }
			FSilentImportErrors Errors;
			Out.AgentPathOverrides.Reset();
			if (!Consumed(OverrideProperty()->ImportText_Direct(*Owned.Value, &Out.AgentPathOverrides, nullptr,
				PPF_SerializedAsImportText, &Errors), Errors))
			{ Error = TEXT("Executable override settings could not be decoded. Resolve the configuration before saving."); return false; }
		}
	}
	return ValidateDraft(Out, Error);
}

bool BuildDraftIni(const FString& Existing, const FACPCustomAgentDraft& Draft, FString& Out, FString& Error)
{
	if (Existing.Len() > MaxFileBytes) { Error = TEXT("Settings text exceeds the safe read limit."); return false; }
	if (!SimpleIniSyntax(Existing, Error)) return false;
	const FString Newline = Existing.Contains(TEXT("\r\n")) ? TEXT("\r\n") : TEXT("\n");
	FString Replacement;
	if (!ExportLines(Draft, Newline, Replacement, Error)) return false;
	Out.Reset();
	bool bInSection = false, bFoundSection = false, bInserted = false;
	int32 Position = 0;
	while (Position < Existing.Len())
	{
		const int32 Start = Position;
		while (Position < Existing.Len() && Existing[Position] != TEXT('\n')) ++Position;
		if (Position < Existing.Len()) ++Position;
		const FString OriginalLine = Existing.Mid(Start, Position - Start);
		FString Section;
		if (IsSection(OriginalLine, Section))
		{
			if (bInSection && !bInserted) { Out += Replacement; bInserted = true; }
			bInSection = Section.Equals(SectionName, ESearchCase::IgnoreCase);
			bFoundSection |= bInSection;
		}
		FOwnedLine Owned;
		if (bInSection && ParseOwnedLine(OriginalLine, Owned))
		{
			if (Owned.bUnsupportedCommand) { Error = TEXT("Custom-agent fields use unsupported INI metadata or packaging commands. Resolve that source before saving."); return false; }
			if (Owned.Value.EndsWith(TEXT("\\"))) { Error = TEXT("An owned setting uses a multiline continuation. Resolve it before saving."); return false; }
			continue;
		}
		Out += OriginalLine;
	}
	if (!bInserted)
	{
		if (!Out.IsEmpty() && !Out.EndsWith(TEXT("\n"))) Out += Newline;
		if (!bFoundSection) Out += FString::Printf(TEXT("[%s]"), SectionName) + Newline;
		Out += Replacement;
	}
	return true;
}

FDraftBaseline ReadDraftBaseline(const FDraftFiles& Files)
{
	FDraftBaseline Result;
	FString Text;
	Result.bValid = ReadText(Files.DefaultsPath, Text, Result.DefaultsRevision, Result.Error)
		&& ReadText(Files.GeneratedPath, Text, Result.GeneratedRevision, Result.Error)
		&& CheckAdditionalSources(Files, Result.AdditionalRevision, Result.Error);
	return Result;
}

bool ReadDraftFiles(const FDraftFiles& Files, FACPCustomAgentDraft& Out, FDraftBaseline& Baseline, FString& Error)
{
	Baseline = {};
	FString Defaults, Generated;
	if (!ReadText(Files.DefaultsPath, Defaults, Baseline.DefaultsRevision, Error)
		|| !ReadText(Files.GeneratedPath, Generated, Baseline.GeneratedRevision, Error)
		|| !CheckAdditionalSources(Files, Baseline.AdditionalRevision, Error)) return false;
	FACPCustomAgentDraft Result, Shadow;
	bool bAgents = false, bOverrides = false;
	if (!ReadDraftIni(Defaults, false, Result, bAgents, bOverrides, Error)
		|| !ReadDraftIni(Generated, true, Shadow, bAgents, bOverrides, Error)) return false;
	if (bAgents) Result.CustomAgents = MoveTemp(Shadow.CustomAgents);
	if (bOverrides) Result.AgentPathOverrides = MoveTemp(Shadow.AgentPathOverrides);
	Out = MoveTemp(Result);
	Baseline.bValid = true;
	return true;
}

bool RefreshDraftCache(FConfigFile& Cache, const FACPCustomAgentDraft& Draft, FString& Error)
{
	FString Lines;
	if (!ExportLines(Draft, TEXT("\n"), Lines, Error)) return false;
	FConfigFile Prepared;
	Prepared.CombineFromBuffer(FString::Printf(TEXT("[%s]\n"), SectionName) + Lines, TEXT("custom-agent-draft"));
	TArray<FString> Agents;
	FString Overrides;
	Prepared.GetArray(SectionName, TEXT("CustomAgents"), Agents);
	if (!Prepared.GetString(SectionName, TEXT("AgentPathOverrides"), Overrides))
	{ Error = TEXT("The verified custom configuration could not refresh its in-memory cache."); return false; }
	const bool bWasDirty = Cache.Dirty;
	Cache.SetArray(SectionName, TEXT("CustomAgents"), Agents);
	Cache.SetString(SectionName, TEXT("AgentPathOverrides"), *Overrides);
	Cache.Dirty = bWasDirty;
	return true;
}

FDraftSaveResult SaveDraftChecked(const FDraftFiles& Files, const FDraftBaseline& Expected,
	const FACPCustomAgentDraft& Draft, TFunction<bool(const FString&, const FString&)> Replace)
{
	FDraftSaveResult Result;
	if (!Expected.bValid) { Result.Error = TEXT("Settings were not loaded successfully. Reload before saving."); return Result; }
	if (FPaths::IsSamePath(Files.DefaultsPath, Files.GeneratedPath))
	{ Result.Error = TEXT("Default and generated settings must have separate file locations."); return Result; }
	FSystemWideCriticalSection PluginLock(TEXT("NeoStackAgentIssueReports"), FTimespan::Zero());
	if (!PluginLock.IsValid()) { Result.Error = TEXT("Another editor is saving plugin settings. Retry shortly."); return Result; }
	const FString LockPath = FPaths::ConvertRelativePathToFull(Files.DefaultsPath).ToLower();
	FSHAHash LockHash;
	FSHA1::HashBuffer(*LockPath, LockPath.Len() * sizeof(TCHAR), LockHash.Hash);
	FSystemWideCriticalSection Lock(TEXT("NeoStackCustomAgents-") + LockHash.ToString(), FTimespan::Zero());
	if (!Lock.IsValid()) { Result.Error = TEXT("Another editor is saving custom agents. Your draft is retained; try again."); return Result; }
	FString Defaults, Generated;
	if (!ReadText(Files.DefaultsPath, Defaults, Result.Baseline.DefaultsRevision, Result.Error)
		|| !ReadText(Files.GeneratedPath, Generated, Result.Baseline.GeneratedRevision, Result.Error)
		|| !CheckAdditionalSources(Files, Result.Baseline.AdditionalRevision, Result.Error)) return Result;
	if (Result.Baseline.DefaultsRevision != Expected.DefaultsRevision || Result.Baseline.GeneratedRevision != Expected.GeneratedRevision
		|| Result.Baseline.AdditionalRevision != Expected.AdditionalRevision)
	{ Result.Error = TEXT("Settings changed on disk since this draft was opened. Your draft is retained; Reload before saving again."); return Result; }
	FString Candidate;
	if (!BuildDraftIni(Defaults, Draft, Candidate, Result.Error)) return Result;
	FACPCustomAgentDraft Verified, Shadow;
	bool bAgents = false, bOverrides = false;
	if (!ReadDraftIni(Candidate, false, Verified, bAgents, bOverrides, Result.Error) || !DraftsEqual(Verified, Draft))
	{ Result.Error = TEXT("The custom configuration did not survive serialization. Previous settings were preserved."); return Result; }
	if (!ReadDraftIni(Generated, true, Shadow, bAgents, bOverrides, Result.Error))
	{ Result.Error += TEXT(" Check the custom-agent fields in ") + Files.GeneratedPath + TEXT(". Neither file was changed."); return Result; }
	if (!bAgents) Shadow.CustomAgents = Draft.CustomAgents;
	if (!bOverrides) Shadow.AgentPathOverrides = Draft.AgentPathOverrides;
	if (!DraftsEqual(Shadow, Draft))
	{
		Result.Error = TEXT("Saved/Config overrides would replace these custom-agent or executable-override values at startup. Resolve those fields in ")
			+ Files.GeneratedPath + TEXT(", then Reload. Your draft and both files are unchanged.");
		return Result;
	}
	Result.Baseline.bValid = true;
	if (Candidate.Equals(Defaults, ESearchCase::CaseSensitive)) { Result.bSucceeded = true; return Result; }
	auto& Manager = IFileManager::Get();
	if (Manager.FileExists(*Files.DefaultsPath) && Manager.IsReadOnly(*Files.DefaultsPath))
	{ Result.Error = TEXT("Default agent settings are read-only. Check out the file or make it writable, then retry."); return Result; }
	if (!Manager.MakeDirectory(*FPaths::GetPath(Files.DefaultsPath), true))
	{ Result.Error = TEXT("The default settings directory is unavailable. Previous settings were preserved."); return Result; }
	const FString Temporary = Files.DefaultsPath + TEXT(".") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".tmp");
	FString Written, WrittenRevision;
	if (!FFileHelper::SaveStringToFile(Candidate, *Temporary, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)
		|| !ReadText(Temporary, Written, WrittenRevision, Result.Error) || !Written.Equals(Candidate, ESearchCase::CaseSensitive))
	{
		Manager.Delete(*Temporary, false, true);
		Result.Error = TEXT("Could not verify the custom-agent settings write. Previous settings were preserved."); return Result;
	}
	const FDraftBaseline BeforeCommit = ReadDraftBaseline(Files);
	if (!BeforeCommit.bValid || BeforeCommit.DefaultsRevision != Expected.DefaultsRevision || BeforeCommit.GeneratedRevision != Expected.GeneratedRevision
		|| BeforeCommit.AdditionalRevision != Expected.AdditionalRevision)
	{
		Manager.Delete(*Temporary, false, true);
		Result.Error = TEXT("Settings changed while preparing the save. Your draft and current files are preserved; Reload before retrying."); return Result;
	}
	if (!Replace) Replace = NeoStackSettingsPersistence::ReplacePreparedSibling;
	if (!Replace(Files.DefaultsPath, Temporary))
	{
		Manager.Delete(*Temporary, false, true);
		Result.Error = TEXT("Could not replace the default settings file. Previous settings and your draft were preserved."); return Result;
	}
	Result.Baseline.DefaultsRevision = WrittenRevision;
	Result.bSucceeded = Result.bChanged = true;
	return Result;
}
}
