// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "AgentRuntime/CustomAgentDraftEditor.h"
#include "AgentRuntime/CustomAgentDraftPersistence.h"
#include "AgentRuntime/SettingsPersistence.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Widgets/SWidget.h"

namespace NeoStackCustomAgents
{
namespace
{
const TCHAR* TestSection = TEXT("/Script/NeoStackAI.ACPSettings");

struct FFixtureFiles
{
	FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("NativeChat/Tests/CustomAgentDraft") / FGuid::NewGuid().ToString(EGuidFormats::Digits));
	FDraftFiles Files{Root / TEXT("DefaultNeoStackAI.ini"), Root / TEXT("SavedNeoStackAI.ini")};
	~FFixtureFiles()
	{
		TArray<FString> Found;
		IFileManager::Get().FindFiles(Found, *(Root / TEXT("*")), true, false);
		for (const auto& Name : Found) IFileManager::Get().Delete(*(Root / Name), false, true);
		IFileManager::Get().DeleteDirectory(*Root, false, false);
	}
	bool Write(const FString& Path, const FString& Text)
	{
		IFileManager::Get().MakeDirectory(*Root, true);
		return FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	}
	FString Read(const FString& Path) const
	{
		FString Text; FFileHelper::LoadFileToString(Text, *Path); return Text;
	}
};

FACPCustomAgentDraft MakeDraft()
{
	FACPCustomAgentDraft Draft;
	auto& Agent = Draft.CustomAgents.AddDefaulted_GetRef();
	Agent.AgentName = TEXT("Fixture adapter");
	Agent.ExecutablePath.FilePath = TEXT("C:/fixture/adapter.exe");
	Agent.Arguments = {TEXT("--stdio"), TEXT("two words"), TEXT(""), TEXT("quote\"value"), TEXT("line\nbreak")};
	Agent.EnvironmentVariables.Add(TEXT("DUMMY_TOKEN"), TEXT("fixture-value-not-a-real-secret"));
	Agent.EnvironmentVariables.Add(TEXT("EMPTY"), TEXT(""));
	Agent.WorkingDirectory.Path = TEXT("C:/fixture/stored-only");
	Agent.ApiKey = TEXT("fixture-unused-key"); Agent.ModelId = TEXT("fixture-unused-model");
	Draft.AgentPathOverrides.Add(TEXT("fixture-extra"), TEXT("C:/fixture/acp.exe"));
	return Draft;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCustomAgentDraftPersistenceTest,
	"NeoStack.NativeChat.Settings.CustomAgentDraft.CheckedPersistence",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCustomAgentDraftPersistenceTest::RunTest(const FString&)
{
	FFixtureFiles Fixture;
	const FString Existing = TEXT("; preserved header\r\n[/Script/Other.Settings]\r\nOtherArray=one\r\nOtherArray=two\r\n")
		TEXT("[/Script/NeoStackAI.ACPSettings]\r\n; preserved comment\r\nUnknownFutureKey=keep-this\r\n")
		TEXT("AgentPathOverrides=()\r\n[/Script/Tail.Settings]\r\nEnabled=True\r\n");
	if (!TestTrue(TEXT("Create isolated settings file"), Fixture.Write(Fixture.Files.DefaultsPath, Existing))) return false;
	const auto Draft = MakeDraft();
	const FDraftBaseline Before = ReadDraftBaseline(Fixture.Files);
	TestTrue(TEXT("Missing generated file is a valid baseline"), Before.bValid);
	const FDraftSaveResult Saved = SaveDraftChecked(Fixture.Files, Before, Draft);
	if (!TestTrue(TEXT("Checked custom configuration commits"), Saved.bSucceeded && Saved.bChanged))
	{ AddError(Saved.Error); return false; }
	const FString Text = Fixture.Read(Fixture.Files.DefaultsPath);
	TestTrue(TEXT("Unrelated sections, array lines and comments survive exactly"), Text.StartsWith(TEXT("; preserved header\r\n[/Script/Other.Settings]\r\nOtherArray=one\r\nOtherArray=two\r\n"))
		&& Text.Contains(TEXT("; preserved comment\r\nUnknownFutureKey=keep-this\r\n"))
		&& Text.EndsWith(TEXT("[/Script/Tail.Settings]\r\nEnabled=True\r\n")));
	TestFalse(TEXT("Saving defaults never creates a generated override file"), IFileManager::Get().FileExists(*Fixture.Files.GeneratedPath));
	FACPCustomAgentDraft Loaded;
	FDraftBaseline Reloaded;
	FString Error;
	TestTrue(TEXT("Standalone restart-shaped read succeeds"), ReadDraftFiles(Fixture.Files, Loaded, Reloaded, Error));
	TestTrue(TEXT("Arguments, environment, legacy values and overrides all roundtrip"), DraftsEqual(Loaded, Draft));
	// Independent engine INI interpretation proves the serialized '+' / clear
	// syntax is understood by UE, not merely by our owned-field reader.
	FConfigFile EngineConfig;
	EngineConfig.CombineFromBuffer(Text, Fixture.Files.DefaultsPath);
	TArray<FString> Array;
	TestEqual(TEXT("Engine INI loader sees one custom adapter"), EngineConfig.GetArray(TestSection, TEXT("CustomAgents"), Array), 1);
	FString Map;
	TestTrue(TEXT("Engine INI loader sees the executable override map"), EngineConfig.GetString(TestSection, TEXT("AgentPathOverrides"), Map)
		&& Map.Contains(TEXT("fixture-extra")));
	EngineConfig.SetString(TEXT("Unrelated"), TEXT("DirtyDraft"), TEXT("preserve"));
	EngineConfig.Dirty = false;
	TestTrue(TEXT("In-memory owned cache refresh succeeds"), RefreshDraftCache(EngineConfig, Draft, Error));
	TestFalse(TEXT("Cache refresh does not schedule a new generated-file write"), EngineConfig.Dirty);
	EngineConfig.Dirty = true;
	FACPCustomAgentDraft Empty;
	TestTrue(TEXT("Cache can clear the adapter array"), RefreshDraftCache(EngineConfig, Empty, Error));
	TestTrue(TEXT("Cache preserves existing unrelated dirty work"), EngineConfig.Dirty
		&& EngineConfig.GetString(TEXT("Unrelated"), TEXT("DirtyDraft"), Map) && Map == TEXT("preserve"));
	Array.Reset();
	TestEqual(TEXT("Cache clear removes previous adapter values"), EngineConfig.GetArray(TestSection, TEXT("CustomAgents"), Array), 0);
	int32 Replacements = 0;
	const FDraftSaveResult Noop = SaveDraftChecked(Fixture.Files, Saved.Baseline, Draft,
		[&](const FString&, const FString&) { ++Replacements; return false; });
	TestTrue(TEXT("Verified no-op succeeds without replacement"), Noop.bSucceeded && !Noop.bChanged && Replacements == 0);
	FACPCustomAgentDraft CaseChanged = Draft;
	CaseChanged.CustomAgents[0].Arguments[0] = TEXT("--STDIO");
	CaseChanged.CustomAgents[0].EnvironmentVariables[TEXT("DUMMY_TOKEN")] = TEXT("FIXTURE-VALUE-NOT-A-REAL-SECRET");
	const auto CaseSaved = SaveDraftChecked(Fixture.Files, Noop.Baseline, CaseChanged);
	TestFalse(TEXT("Draft comparison distinguishes case-only launch data"), DraftsEqual(Draft, CaseChanged));
	TestTrue(TEXT("Case-only launch changes are real writes, not no-ops"), CaseSaved.bSucceeded && CaseSaved.bChanged);
	FACPCustomAgentDraft CaseLoaded;
	FDraftBaseline CaseBaseline;
	TestTrue(TEXT("Case-only argument and environment values persist exactly"), ReadDraftFiles(Fixture.Files, CaseLoaded, CaseBaseline, Error)
		&& CaseLoaded.CustomAgents.Num() == 1 && CaseLoaded.CustomAgents[0].Arguments.Num() > 0
		&& CaseLoaded.CustomAgents[0].Arguments[0].Equals(TEXT("--STDIO"), ESearchCase::CaseSensitive)
		&& CaseLoaded.CustomAgents[0].EnvironmentVariables.FindRef(TEXT("DUMMY_TOKEN")).Equals(TEXT("FIXTURE-VALUE-NOT-A-REAL-SECRET"), ESearchCase::CaseSensitive));
	const auto Restored = SaveDraftChecked(Fixture.Files, CaseSaved.Baseline, Draft);
	TestTrue(TEXT("Restore initial fixture values through the same checked path"), Restored.bSucceeded);
	FACPCustomAgentDraft Changed = Draft;
	Changed.CustomAgents[0].Arguments.Add(TEXT("new-argument"));
	const FDraftSaveResult Refused = SaveDraftChecked(Fixture.Files, Restored.Baseline, Changed,
		[&](const FString& Target, const FString& Prepared)
		{
			++Replacements;
			TestEqual(TEXT("Original remains readable at replacement boundary"), Fixture.Read(Target), Text);
			TestTrue(TEXT("Verified replacement sibling exists"), IFileManager::Get().FileExists(*Prepared));
			return false;
		});
	TestFalse(TEXT("Replacement failure is reported"), Refused.bSucceeded);
	TestEqual(TEXT("Replacement failure leaves original contents intact"), Fixture.Read(Fixture.Files.DefaultsPath), Text);
	TArray<FString> Temps;
	IFileManager::Get().FindFiles(Temps, *(Fixture.Root / TEXT("*.tmp")), true, false);
	TestEqual(TEXT("Failed save cleans up only its temporary sibling"), Temps.Num(), 0);
	TestTrue(TEXT("External fixture edit succeeds"), Fixture.Write(Fixture.Files.DefaultsPath, Text + TEXT("; external edit\r\n")));
	const auto Stale = SaveDraftChecked(Fixture.Files, Noop.Baseline, Changed);
	TestTrue(TEXT("Stale baseline refuses to overwrite an external edit"), !Stale.bSucceeded && Stale.Error.Contains(TEXT("changed on disk")));
	TestTrue(TEXT("External edit is preserved"), Fixture.Read(Fixture.Files.DefaultsPath).EndsWith(TEXT("; external edit\r\n")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCustomAgentDraftShadowTest,
	"NeoStack.NativeChat.Settings.CustomAgentDraft.ShadowConflictsAndLimits",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCustomAgentDraftShadowTest::RunTest(const FString&)
{
	FFixtureFiles Fixture;
	auto Draft = MakeDraft();
	FString Defaults, Error;
	if (!TestTrue(TEXT("Prepare initial default settings"), BuildDraftIni(FString(), Draft, Defaults, Error)
		&& Fixture.Write(Fixture.Files.DefaultsPath, Defaults))) return false;
	FACPCustomAgentDraft Shadow = Draft;
	Shadow.CustomAgents[0].Arguments = {TEXT("old-generated-value")};
	FString Generated;
	BuildDraftIni(FString(), Shadow, Generated, Error);
	Generated.ReplaceInline(TEXT("!CustomAgents=ClearArray\n"), TEXT(""));
	Generated.ReplaceInline(TEXT("+CustomAgents="), TEXT("CustomAgents="));
	if (!TestTrue(TEXT("Create isolated stale generated override"), Fixture.Write(Fixture.Files.GeneratedPath, Generated))) return false;
	const auto Baseline = ReadDraftBaseline(Fixture.Files);
	const auto Conflict = SaveDraftChecked(Fixture.Files, Baseline, Draft);
	TestTrue(TEXT("Stale Saved/Config values block the entire save"), !Conflict.bSucceeded && Conflict.Error.Contains(TEXT("Saved/Config overrides"))
		&& Conflict.Error.Contains(Fixture.Files.GeneratedPath));
	TestEqual(TEXT("Default file survives shadow rejection"), Fixture.Read(Fixture.Files.DefaultsPath), Defaults);
	TestEqual(TEXT("Generated file survives shadow rejection"), Fixture.Read(Fixture.Files.GeneratedPath), Generated);
	TestFalse(TEXT("Shadow error reveals no private values"), Conflict.Error.Contains(TEXT("fixture-value-not-a-real-secret")));
	FACPCustomAgentDraft Loaded;
	FDraftBaseline Reloaded;
	TestTrue(TEXT("Standalone read reports actual generated value"), ReadDraftFiles(Fixture.Files, Loaded, Reloaded, Error)
		&& Loaded.CustomAgents.Num() == 1 && Loaded.CustomAgents[0].Arguments.Num() == 1 && Loaded.CustomAgents[0].Arguments[0] == TEXT("old-generated-value"));
	const auto Matching = SaveDraftChecked(Fixture.Files, Reloaded, Shadow);
	TestTrue(TEXT("Matching generated values do not falsely block a defaults save"), Matching.bSucceeded);
	TestEqual(TEXT("Matching generated file still is not rewritten"), Fixture.Read(Fixture.Files.GeneratedPath), Generated);
	FACPCustomAgentDraft CaseOnlyShadow = Shadow;
	CaseOnlyShadow.CustomAgents[0].Arguments[0] = TEXT("OLD-GENERATED-VALUE");
	const auto CaseConflict = SaveDraftChecked(Fixture.Files, Matching.Baseline, CaseOnlyShadow);
	TestTrue(TEXT("A case-only generated override conflict is still a real startup conflict"), !CaseConflict.bSucceeded
		&& CaseConflict.Error.Contains(TEXT("Saved/Config overrides")));
	FString GeneratedCommands;
	BuildDraftIni(FString(), Shadow, GeneratedCommands, Error);
	Fixture.Write(Fixture.Files.GeneratedPath, GeneratedCommands);
	FConfigFile EngineGenerated;
	EngineGenerated.Read(Fixture.Files.GeneratedPath);
	TArray<FString> GeneratedArray;
	TestEqual(TEXT("Independent generated-file engine read does not treat default array commands as owned array values"),
		EngineGenerated.GetArray(TestSection, TEXT("CustomAgents"), GeneratedArray), 0);
	bool bGeneratedAgents = false, bGeneratedOverrides = false;
	TestFalse(TEXT("Generated command syntax is refused rather than claiming a false restart value"),
		ReadDraftIni(GeneratedCommands, true, Loaded, bGeneratedAgents, bGeneratedOverrides, Error));
	Fixture.Write(Fixture.Files.GeneratedPath, TEXT("[/Script/NeoStackAI.ACPSettings]\nCustomAgents=(AgentName=\"broken\"\n"));
	const auto Malformed = SaveDraftChecked(Fixture.Files, ReadDraftBaseline(Fixture.Files), Draft);
	TestFalse(TEXT("Malformed shadow is refused before reflected import can recurse"), Malformed.bSucceeded);
	bool bAgents = false, bOverrides = false;
	TestFalse(TEXT("Excessively nested property text is rejected"), ReadDraftIni(
		TEXT("[/Script/NeoStackAI.ACPSettings]\nCustomAgents=") + FString::ChrN(40, TEXT('(')) + FString::ChrN(40, TEXT(')')),
		true, Loaded, bAgents, bOverrides, Error));
	FACPCustomAgentDraft Invalid = Draft;
	const FACPAgentSettingsEntry Duplicate = Invalid.CustomAgents[0];
	Invalid.CustomAgents.Add(Duplicate);
	TestFalse(TEXT("Duplicate names are rejected without applying a partial list"), ValidateDraft(Invalid, Error));
	Invalid = Draft; Invalid.CustomAgents[0].EnvironmentVariables.Add(TEXT("BAD=NAME"), TEXT("dummy"));
	TestFalse(TEXT("Invalid environment names are diagnosed before persistence"), ValidateDraft(Invalid, Error));
	Invalid = Draft; Invalid.CustomAgents[0].Arguments.Init(TEXT("arg"), 65);
	TestFalse(TEXT("Argument count has an explicit bound"), ValidateDraft(Invalid, Error));
	FString Rewritten;
	TestFalse(TEXT("Unknown multiline values cannot be mistaken for owned keys and rewritten"), BuildDraftIni(
		TEXT("[/Script/NeoStackAI.ACPSettings]\nUnknown={\nCustomAgents=inside-unknown-value\n}\n"), Draft, Rewritten, Error));
	const FString CommentedSection = TEXT("[/Script/NeoStackAI.ACPSettings]\nAgentPathOverrides=()\n")
		TEXT("[Other] // a valid engine section comment\nCustomAgents=not-owned\n");
	FConfigFile EngineComments;
	EngineComments.CombineFromBuffer(CommentedSection, TEXT("fixture-default.ini"));
	FString OtherValue;
	TestTrue(TEXT("Independent engine parser assigns commented section's key to Other"),
		EngineComments.GetString(TEXT("Other"), TEXT("CustomAgents"), OtherValue) && OtherValue == TEXT("not-owned"));
	TestFalse(TEXT("Ambiguous raw section/comment syntax is refused instead of deleting Other's key"),
		BuildDraftIni(CommentedSection, Draft, Rewritten, Error));
	const FString IndentedSection = TEXT("[/Script/NeoStackAI.ACPSettings]\nAgentPathOverrides=()\n  [Other]\nCustomAgents=still-in-original-section\n");
	FConfigFile EngineWhitespace;
	EngineWhitespace.CombineFromBuffer(IndentedSection, TEXT("fixture-default.ini"));
	TestTrue(TEXT("Independent engine parser does not recognize an indented section header"),
		EngineWhitespace.GetString(TestSection, TEXT("CustomAgents"), OtherValue) && OtherValue == TEXT("still-in-original-section"));
	TestFalse(TEXT("Indented section syntax is refused instead of changing ownership"), BuildDraftIni(IndentedSection, Draft, Rewritten, Error));
	TestFalse(TEXT("Whitespace inside section names is not silently normalized"), BuildDraftIni(
		TEXT("[ /Script/NeoStackAI.ACPSettings ]\nAgentPathOverrides=()\n"), Draft, Rewritten, Error));
	TestFalse(TEXT("Packaging aliases cannot bypass owned-field source checks"), ReadDraftIni(
		TEXT("[/Script/NeoStackAI.ACPSettings]\n~AgentPathOverrides=()\n"), false, Loaded, bAgents, bOverrides, Error));
	TestFalse(TEXT("Default unprefixed array semantics are not confused with generated array-add semantics"),
		ReadDraftIni(TEXT("[/Script/NeoStackAI.ACPSettings]\nCustomAgents=(AgentName=\"Fixture\",ExecutablePath=(FilePath=\"fixture.exe\"))\n"),
			false, Loaded, bAgents, bOverrides, Error));
	FFixtureFiles Layered;
	FString LayerDefaults;
	BuildDraftIni(FString(), Draft, LayerDefaults, Error);
	Layered.Write(Layered.Files.DefaultsPath, LayerDefaults);
	const FString PlatformPath = Layered.Root / TEXT("WindowsNeoStackAI.ini");
	Layered.Files.AdditionalPaths.Add(PlatformPath);
	Layered.Write(PlatformPath, TEXT("[Other]\nPreserve=1\n"));
	const FDraftBaseline LayerBaseline = ReadDraftBaseline(Layered.Files);
	TestTrue(TEXT("An unrelated platform config is a valid checked source"), LayerBaseline.bValid);
	Layered.Write(PlatformPath, TEXT("[/Script/NeoStackAI.ACPSettings]\nAgentPathOverrides=()\n"));
	const auto LayerRefused = SaveDraftChecked(Layered.Files, LayerBaseline, Draft);
	TestTrue(TEXT("New higher-priority owned fields refuse save even without generated overrides"), !LayerRefused.bSucceeded
		&& LayerRefused.Error.Contains(PlatformPath));
	TestEqual(TEXT("Layer refusal preserves defaults"), Layered.Read(Layered.Files.DefaultsPath), LayerDefaults);
	TestFalse(TEXT("Reload cannot silently drop a contributing platform layer"), ReadDraftFiles(Layered.Files, Loaded, Reloaded, Error));
	Layered.Files.AdditionalPaths.Reset();
	Layered.Files.CollectAdditionalPaths = [](TArray<FString>&, FString& Reason)
	{ Reason = TEXT("A dynamic source owns custom-agent settings."); return false; };
	TestFalse(TEXT("Unavailable or dynamically owned source hierarchy prevents checked admission"), ReadDraftBaseline(Layered.Files).bValid);
	Layered.Files.CollectAdditionalPaths = {};
	for (int32 Index = 0; Index < 65; ++Index) Layered.Files.AdditionalPaths.Add(Layered.Root / FString::Printf(TEXT("layer-%d.ini"), Index));
	const auto TooMany = ReadDraftBaseline(Layered.Files);
	TestTrue(TEXT("Additional source count is bounded before opening files"), !TooMany.bValid && TooMany.Error.Contains(TEXT("64-source")));
	Layered.Files.AdditionalPaths.Reset();
	const FString LargeUnrelated = TEXT("; unrelated bounded data ") + FString::ChrN(3 * 1024 * 1024, TEXT('x'));
	for (int32 Index = 0; Index < 3; ++Index)
	{
		const FString Path = Layered.Root / FString::Printf(TEXT("large-%d.ini"), Index);
		Layered.Write(Path, LargeUnrelated); Layered.Files.AdditionalPaths.Add(Path);
	}
	const auto TooLarge = ReadDraftBaseline(Layered.Files);
	TestTrue(TEXT("Aggregate source bytes are refused before the next oversized read"), !TooLarge.bValid && TooLarge.Error.Contains(TEXT("8 MiB aggregate")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCustomAgentDraftEditorTest,
	"NeoStack.NativeChat.Settings.CustomAgentDraft.DetachedEditor",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCustomAgentDraftEditorTest::RunTest(const FString&)
{
	FFixtureFiles Fixture;
	FACPCustomAgentDraft Live = MakeDraft();
	FString Original, Error;
	if (!TestTrue(TEXT("Prepare isolated editor settings"), BuildDraftIni(FString(), Live, Original, Error)
		&& Fixture.Write(Fixture.Files.DefaultsPath, Original))) return false;
	TSharedPtr<SWidget> Widget = BuildCustomAgentDraftEditorForTest(Fixture.Files, Live);
	TestTrue(TEXT("Actual structure details view has no UObject target for automatic settings writes"),
		CustomAgentDraftDetailsAreDetachedForTest(Widget.ToSharedRef()));
	const FACPCustomAgentDraft Before = Live;
	FACPCustomAgentDraft Edited = Live;
	Edited.CustomAgents[0].Arguments.Add(TEXT("unsaved-value"));
	SetCustomAgentDraftForTest(Widget.ToSharedRef(), Edited);
	TestTrue(TEXT("Editing the real detached widget leaves current configuration unchanged"), DraftsEqual(Live, Before));
	TestEqual(TEXT("Editing does not trigger Project Settings autosave"), Fixture.Read(Fixture.Files.DefaultsPath), Original);
	TestFalse(TEXT("Draft widget needs no active polling timer"), CustomAgentDraftHasTimerForTest(Widget.ToSharedRef()));
	TestTrue(TEXT("Explicit save commits through checked persistence"), SaveCustomAgentDraftForTest(Widget.ToSharedRef()));
	TestTrue(TEXT("Live configuration only changes after verified save"), DraftsEqual(Live, Edited));
	TestTrue(TEXT("Saved status promises restart rather than a runtime acknowledgement"), GetCustomAgentDraftStatusForTest(Widget.ToSharedRef()).Contains(TEXT("next editor start")));
	const FString Saved = Fixture.Read(Fixture.Files.DefaultsPath);
	Edited.CustomAgents[0].Arguments.Add(TEXT("later-draft"));
	SetCustomAgentDraftForTest(Widget.ToSharedRef(), Edited);
	Live.CustomAgents[0].AgentName = TEXT("Changed in another form");
	TestFalse(TEXT("Stale editor target prevents a save"), SaveCustomAgentDraftForTest(Widget.ToSharedRef()));
	TestTrue(TEXT("Rejected editor save retains the unsaved draft"), DraftsEqual(GetCustomAgentDraftForTest(Widget.ToSharedRef()), Edited));
	TestEqual(TEXT("Rejected editor save preserves disk"), Fixture.Read(Fixture.Files.DefaultsPath), Saved);
	Widget.Reset();
	TestEqual(TEXT("Closing an unsaved draft performs no late save"), Fixture.Read(Fixture.Files.DefaultsPath), Saved);
	// A live CDO can predate an external file edit even before this form opens.
	// Draft and file revisions must be captured from the same checked read.
	Live = Before;
	Widget = BuildCustomAgentDraftEditorForTest(Fixture.Files, Live);
	const FACPCustomAgentDraft Opened = GetCustomAgentDraftForTest(Widget.ToSharedRef());
	TestTrue(TEXT("New form reads newer disk configuration instead of stale live values"),
		Opened.CustomAgents.Num() == 1 && Opened.CustomAgents[0].Arguments.Contains(TEXT("unsaved-value")));
	TestTrue(TEXT("Saving newly opened form does not restore stale live configuration"), SaveCustomAgentDraftForTest(Widget.ToSharedRef()));
	TestEqual(TEXT("External newer disk contents remain intact after form opens and saves"), Fixture.Read(Fixture.Files.DefaultsPath), Saved);
	Widget.Reset();
	return true;
}
}
#endif
