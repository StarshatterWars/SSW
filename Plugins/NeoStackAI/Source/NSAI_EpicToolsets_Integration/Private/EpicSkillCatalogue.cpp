// Copyright 2026 Betide Studio. All Rights Reserved.

#include "EpicSkillCatalogue.h"

#if WITH_NSAI_EPICTOOLSETS_INTEGRATION

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "NeoStackAIModule.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace NSAIEpicSkillCatalogue
{
	const TCHAR* SourceId = TEXT("ue.agentskill");

	namespace
	{
		const TCHAR* IndexFileName = TEXT("index.json");
		const int32 MaxNameLength = 64;

		FString OneLine(FString Text)
		{
			Text.ReplaceInline(TEXT("\r\n"), TEXT(" "));
			Text.ReplaceInline(TEXT("\r"), TEXT(" "));
			Text.ReplaceInline(TEXT("\n"), TEXT(" "));
			Text.ReplaceInline(TEXT("\t"), TEXT(" "));
			while (Text.Contains(TEXT("  ")))
			{
				Text.ReplaceInline(TEXT("  "), TEXT(" "));
			}
			Text.TrimStartAndEndInline();
			return Text;
		}

		FString TrimToValidName(FString Name)
		{
			if (Name.Len() > MaxNameLength)
			{
				Name.LeftInline(MaxNameLength);
			}
			while (Name.EndsWith(TEXT("-")))
			{
				Name.LeftChopInline(1);
			}
			while (Name.StartsWith(TEXT("-")))
			{
				Name.RightChopInline(1);
			}
			return Name;
		}

		bool WriteTextFile(const FString& Path, const FString& Text)
		{
			return FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		}

		FString ResolveRoot(const FString& Root)
		{
			return Root.IsEmpty() ? GetDefaultRoot() : FPaths::ConvertRelativePathToFull(Root);
		}
	}

	FString GetDefaultRoot()
	{
		return FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("NeoStackAI"), TEXT("EpicSkills")));
	}

	FString SanitiseSkillName(const FString& ClassPath)
	{
		// "/Game/Skills/My Skill_C" -> "my-skill"; "/Script/EditorToolset.BlueprintBasicsSkill" -> "blueprintbasicsskill"
		FString ObjectName = ClassPath;
		int32 DotIndex = INDEX_NONE;
		if (ObjectName.FindLastChar(TEXT('.'), DotIndex))
		{
			ObjectName.RightChopInline(DotIndex + 1);
		}
		int32 SlashIndex = INDEX_NONE;
		if (ObjectName.FindLastChar(TEXT('/'), SlashIndex))
		{
			ObjectName.RightChopInline(SlashIndex + 1);
		}
		if (ObjectName.EndsWith(TEXT("_C")))
		{
			ObjectName.LeftChopInline(2);
		}

		FString Body;
		Body.Reserve(ObjectName.Len());
		bool bLastDash = true;
		for (TCHAR C : ObjectName)
		{
			TCHAR Lower = FChar::ToLower(C);
			const bool bKeep = (Lower >= 'a' && Lower <= 'z') || (Lower >= '0' && Lower <= '9');
			if (bKeep)
			{
				Body.AppendChar(Lower);
				bLastDash = false;
			}
			else if (!bLastDash)
			{
				Body.AppendChar(TEXT('-'));
				bLastDash = true;
			}
		}
		Body = TrimToValidName(Body);
		if (Body.IsEmpty())
		{
			Body = TEXT("skill");
		}
		return TrimToValidName(TEXT("epic-") + Body);
	}

	FString BuildSkillMdText(const NSAIEpicSkills::FSkillRecord& Record, const FString& Name)
	{
		FString Description = OneLine(Record.Description);
		if (Description.IsEmpty())
		{
			Description = FString::Printf(TEXT("Epic AgentSkill %s (no description provided by the asset)."), *Record.ClassName);
		}
		// Frontmatter values are quoted so ':' inside descriptions survives the key:value
		// split; ParseSkillMdText trims the quotes but does not unescape, so inner double
		// quotes become single quotes instead of being escaped.
		Description.ReplaceInline(TEXT("\""), TEXT("'"));

		FString Text;
		Text += TEXT("---\n");
		Text += FString::Printf(TEXT("name: %s\n"), *Name);
		Text += FString::Printf(TEXT("description: \"%s\"\n"), *Description);
		Text += TEXT("tags:\n  - epic\n  - agentskill\n");
		Text += TEXT("---\n\n");
		Text += FString::Printf(TEXT("# %s\n\n"), *Record.ClassName);
		Text += FString::Printf(TEXT("Read-only mirror of the Epic `UAgentSkill` `%s` (kind: %s, source: %s).\n"), *Record.Path, *Record.Kind, SourceId);
		Text += TEXT("Edit the Unreal asset (or its Python/C++ source) instead of this file; NeoStack regenerates it on import.\n");
		Text += TEXT("Read it live with `epic_skills():get(\"") + Record.Path + TEXT("\")`.\n\n");
		Text += TEXT("## Instructions\n\n");
		const FString& Body = Record.Prompt.IsEmpty() ? Record.Instructions : Record.Prompt;
		Text += Body.IsEmpty() ? FString(TEXT("_The skill asset has no instructions._\n")) : Body + TEXT("\n");
		if (!Record.Prompt.IsEmpty() && Record.Prompt != Record.Instructions)
		{
			Text += TEXT("\n## Raw instructions (before GeneratePrompt)\n\n");
			Text += Record.Instructions + TEXT("\n");
		}
		return Text;
	}

	TSharedPtr<FJsonObject> EntryToJson(const FCatalogueEntry& Entry)
	{
		TSharedPtr<FJsonObject> Json = MakeShared<FJsonObject>();
		Json->SetStringField(TEXT("name"), Entry.Name);
		Json->SetStringField(TEXT("path"), Entry.Path);
		Json->SetStringField(TEXT("kind"), Entry.Kind);
		Json->SetStringField(TEXT("description"), Entry.Description);
		Json->SetStringField(TEXT("skill_md"), Entry.SkillMdPath);
		Json->SetStringField(TEXT("source_id"), SourceId);
		Json->SetBoolField(TEXT("read_only"), true);
		Json->SetBoolField(TEXT("hidden_by_epic"), Entry.bHiddenByEpic);
		if (!Entry.HiddenReason.IsEmpty())
		{
			Json->SetStringField(TEXT("hidden_reason"), Entry.HiddenReason);
		}
		return Json;
	}

	bool ReadCatalogue(const FString& InRoot, TArray<FCatalogueEntry>& OutEntries, FString& OutError)
	{
		OutEntries.Reset();
		const FString Root = ResolveRoot(InRoot);
		const FString IndexPath = FPaths::Combine(Root, IndexFileName);
		if (!FPlatformFileManager::Get().GetPlatformFile().FileExists(*IndexPath))
		{
			return true;
		}
		FString Raw;
		if (!FFileHelper::LoadFileToString(Raw, *IndexPath))
		{
			OutError = FString::Printf(TEXT("Unable to read %s"), *IndexPath);
			return false;
		}
		TSharedPtr<FJsonObject> Index;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Raw);
		if (!FJsonSerializer::Deserialize(Reader, Index) || !Index.IsValid())
		{
			OutError = FString::Printf(TEXT("%s is not valid JSON"), *IndexPath);
			return false;
		}
		const TArray<TSharedPtr<FJsonValue>>* Skills = nullptr;
		if (!Index->TryGetArrayField(TEXT("skills"), Skills) || !Skills)
		{
			return true;
		}
		for (const TSharedPtr<FJsonValue>& Value : *Skills)
		{
			const TSharedPtr<FJsonObject> Object = Value.IsValid() && Value->Type == EJson::Object ? Value->AsObject() : nullptr;
			if (!Object.IsValid())
			{
				continue;
			}
			FCatalogueEntry Entry;
			Object->TryGetStringField(TEXT("name"), Entry.Name);
			Object->TryGetStringField(TEXT("path"), Entry.Path);
			Object->TryGetStringField(TEXT("kind"), Entry.Kind);
			Object->TryGetStringField(TEXT("description"), Entry.Description);
			Object->TryGetStringField(TEXT("skill_md"), Entry.SkillMdPath);
			Object->TryGetBoolField(TEXT("hidden_by_epic"), Entry.bHiddenByEpic);
			Object->TryGetStringField(TEXT("hidden_reason"), Entry.HiddenReason);
			if (!Entry.Name.IsEmpty())
			{
				OutEntries.Add(MoveTemp(Entry));
			}
		}
		return true;
	}

	bool ImportRecords(const TArray<NSAIEpicSkills::FSkillRecord>& Records, const FImportOptions& Options, FImportReport& OutReport)
	{
		OutReport = FImportReport();
		OutReport.Root = ResolveRoot(Options.Root);
		IFileManager& Files = IFileManager::Get();
		if (!Files.DirectoryExists(*OutReport.Root) && !Files.MakeDirectory(*OutReport.Root, /*Tree*/ true))
		{
			OutReport.Error = FString::Printf(TEXT("Unable to create %s"), *OutReport.Root);
			return false;
		}

		// Previous entries so pruning only touches directories this importer wrote.
		TArray<FCatalogueEntry> Previous;
		FString ReadError;
		ReadCatalogue(OutReport.Root, Previous, ReadError);

		TSet<FString> UsedNames;
		TArray<FCatalogueEntry> Entries;
		for (const NSAIEpicSkills::FSkillRecord& Record : Records)
		{
			if (Record.Path.IsEmpty())
			{
				OutReport.Skipped.Emplace(Record.ClassName, TEXT("empty_path"));
				continue;
			}
			if (Record.bHiddenByEpic && !Options.bIncludeHidden)
			{
				OutReport.Skipped.Emplace(Record.Path, Record.HiddenReason.IsEmpty() ? TEXT("hidden_by_epic") : Record.HiddenReason);
				continue;
			}
			FString Name = SanitiseSkillName(Record.Path);
			// Two assets can sanitise to the same name (/Game/A/Skill and /Game/B/Skill): suffix deterministically.
			if (UsedNames.Contains(Name))
			{
				int32 Suffix = 2;
				FString Candidate;
				do
				{
					Candidate = TrimToValidName(Name.Left(MaxNameLength - 4)) + FString::Printf(TEXT("-%d"), Suffix++);
				}
				while (UsedNames.Contains(Candidate) && Suffix < 1000);
				Name = Candidate;
			}
			UsedNames.Add(Name);

			const FString Dir = FPaths::Combine(OutReport.Root, Name);
			const FString SkillMdPath = FPaths::Combine(Dir, TEXT("SKILL.md"));
			if (!Files.DirectoryExists(*Dir) && !Files.MakeDirectory(*Dir, true))
			{
				OutReport.Skipped.Emplace(Record.Path, TEXT("mkdir_failed"));
				continue;
			}
			if (!WriteTextFile(SkillMdPath, BuildSkillMdText(Record, Name)))
			{
				OutReport.Skipped.Emplace(Record.Path, TEXT("write_failed"));
				continue;
			}
			FCatalogueEntry Entry;
			Entry.Name = Name;
			Entry.Path = Record.Path;
			Entry.Kind = Record.Kind;
			Entry.Description = OneLine(Record.Description);
			Entry.SkillMdPath = FPaths::ConvertRelativePathToFull(SkillMdPath);
			Entry.bHiddenByEpic = Record.bHiddenByEpic;
			Entry.HiddenReason = Record.HiddenReason;
			Entries.Add(MoveTemp(Entry));
		}

		if (Options.bPrune)
		{
			for (const FCatalogueEntry& Old : Previous)
			{
				if (UsedNames.Contains(Old.Name))
				{
					continue;
				}
				const FString OldDir = FPaths::Combine(OutReport.Root, Old.Name);
				if (Files.DirectoryExists(*OldDir) && Files.DeleteDirectory(*OldDir, /*RequireExists*/ false, /*Tree*/ true))
				{
					OutReport.Pruned.Add(Old.Name);
				}
			}
		}

		TSharedPtr<FJsonObject> Index = MakeShared<FJsonObject>();
		Index->SetNumberField(TEXT("version"), 1);
		Index->SetStringField(TEXT("source_id"), SourceId);
		Index->SetStringField(TEXT("generated_at"), FDateTime::UtcNow().ToIso8601());
		Index->SetStringField(TEXT("root"), OutReport.Root);
		TArray<TSharedPtr<FJsonValue>> SkillsJson;
		for (const FCatalogueEntry& Entry : Entries)
		{
			SkillsJson.Add(MakeShared<FJsonValueObject>(EntryToJson(Entry)));
		}
		Index->SetArrayField(TEXT("skills"), MoveTemp(SkillsJson));
		FString IndexText;
		const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&IndexText);
		FJsonSerializer::Serialize(Index.ToSharedRef(), Writer);
		if (!WriteTextFile(FPaths::Combine(OutReport.Root, IndexFileName), IndexText))
		{
			OutReport.Error = FString::Printf(TEXT("Unable to write %s"), *FPaths::Combine(OutReport.Root, IndexFileName));
			return false;
		}
		OutReport.Imported = MoveTemp(Entries);
		UE_LOG(LogNeoStackAI, Log, TEXT("EpicSkills: imported %d skill(s) into %s (%d skipped, %d pruned)"),
			OutReport.Imported.Num(), *OutReport.Root, OutReport.Skipped.Num(), OutReport.Pruned.Num());
		return true;
	}

	bool ImportAll(const FImportOptions& Options, FImportReport& OutReport)
	{
		NSAIEpicSkills::FListOptions ListOptions;
		ListOptions.bIncludeHidden = true; // hidden ones are reported as skipped with a reason
		TArray<NSAIEpicSkills::FSkillRecord> Records;
		NSAIEpicSkills::FSkillError Error;
		if (!NSAIEpicSkills::ListSkills(ListOptions, Records, Error))
		{
			OutReport = FImportReport();
			OutReport.Root = ResolveRoot(Options.Root);
			OutReport.Error = Error.Message;
			return false;
		}
		return ImportRecords(Records, Options, OutReport);
	}
}

#endif // WITH_NSAI_EPICTOOLSETS_INTEGRATION
