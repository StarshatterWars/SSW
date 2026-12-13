// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "NativeChat/NativeChatPreferenceWrites.h"
#include "NativeChat/NativeChatPreferencesSettings.h"

// NeoStack keeps its per-user, per-project preferences in its own small file.
// The engine's EditorPerProjectUserSettings.ini grows without bound, so
// preferences live in their own bounded file. The store adopts legacy keys once,
// keeps what it already holds, and its writes never touch the engine file.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeUserPreferenceStoreMigrationTest, "NeoStack.NativeChat.Preferences.UserStoreMigration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeUserPreferenceStoreMigrationTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	const FString Root = FPaths::ProjectSavedDir() / TEXT("NativeChat/Tests/UserPreferenceStore") / FGuid::NewGuid().ToString(EGuidFormats::Digits);
	IFileManager::Get().MakeDirectory(*Root, true);
	const FString Store = Root / TEXT("NeoStackAIUserPreferences.ini");
	TestTrue(TEXT("The production store sits beside the engine's per-project ini"),
		GEditorPerProjectIni.IsEmpty() || GetNativeUserPreferencePath() == FPaths::GetPath(GEditorPerProjectIni) / TEXT("NeoStackAIUserPreferences.ini"));

	// A legacy layer far over the bounded read limit: the migration reads it
	// from memory, never from disk, and adopts only NeoStack's own keys.
	FConfigFile Legacy;
	FString LegacyText = TEXT("[NeoStack.NativeChat]\nEnterToSend=True\nShowTerminal=False\nReadingTextSize=11\nLanguage=ja\n")
		TEXT("[/Script/NeoStackAI.NeoStackIntegrationUserSettings]\nDisabledIntegrationIds=(\"Water\")\n[/Script/UnrealEd.EditorPerProjectUserSettings]\n");
	for (int32 Index = 0; Index < 40000; ++Index) LegacyText += FString::Printf(TEXT("RecentlyOpenedAsset%d=/Game/Some/Very/Long/Asset/Path/That/Fills/The/Engine/File_%d\n"), Index, Index);
	TestTrue(TEXT("Fixture legacy layer exceeds the bounded read limit"), LegacyText.Len() > MaxNativePreferenceBytes);
	Legacy.ProcessInputFileContents(LegacyText, TEXT("Legacy.ini"));

	FString Error;
	TestTrue(TEXT("First run adopts the legacy keys"), MigrateNativeUserPreferences(Store, &Legacy, Error));
	TestTrue(TEXT("No migration error"), Error.IsEmpty());
	FString Written;
	TestTrue(TEXT("The store was written"), FFileHelper::LoadFileToString(Written, *Store));
	TestTrue(TEXT("The store holds the adopted chat keys"), Written.Contains(TEXT("EnterToSend=True")) && Written.Contains(TEXT("ShowTerminal=False")) && Written.Contains(TEXT("ReadingTextSize=11")) && Written.Contains(TEXT("Language=ja")));
	TestTrue(TEXT("The store holds the adopted integration overrides"), Written.Contains(TEXT("DisabledIntegrationIds=")));
	TestFalse(TEXT("The store never adopts the engine's own sections"), Written.Contains(TEXT("RecentlyOpenedAsset")));
	TestTrue(TEXT("The store stays far under the bounded limit"), Written.Len() < 4096);

	// A store value wins over a stale legacy value, and a run with nothing to
	// adopt leaves the file untouched.
	FConfigFile Newer; Newer.ProcessInputFileContents(TEXT("[NeoStack.NativeChat]\nEnterToSend=False\nShowStudio=False\n"), TEXT("Legacy.ini"));
	TestTrue(TEXT("Second migration succeeds"), MigrateNativeUserPreferences(Store, &Newer, Error));
	FString Again; FFileHelper::LoadFileToString(Again, *Store);
	TestTrue(TEXT("Existing store keys are kept"), Again.Contains(TEXT("EnterToSend=True")));
	TestTrue(TEXT("Keys the store lacked are adopted"), Again.Contains(TEXT("ShowStudio=False")));
	const FDateTime Stamp = IFileManager::Get().GetTimeStamp(*Store);
	TestTrue(TEXT("Nothing to adopt is a no-op"), MigrateNativeUserPreferences(Store, &Newer, Error));
	TestTrue(TEXT("A no-op migration does not rewrite the store"), IFileManager::Get().GetTimeStamp(*Store) == Stamp);
	TestTrue(TEXT("A missing legacy layer is not an error"), MigrateNativeUserPreferences(Store, nullptr, Error) && Error.IsEmpty());

	// Preference writes and loads through an explicit path use the store alone.
	FNativeChatPreferences Loaded;
	TestTrue(TEXT("The store loads"), LoadNativeChatPreferences(Loaded, Error, Store));
	TestTrue(TEXT("Adopted values are read back"), Loaded.bEnterToSend && !Loaded.bShowTerminal && !Loaded.bShowStudio && Loaded.ReadingTextSize == 11);
	TestTrue(TEXT("A checked write lands in the store"), SetNativeChatPreferenceChecked(ENativeChatPreference::ShowTerminal, true, Error, Store));
	TestTrue(TEXT("The written value reads back"), LoadNativeChatPreferences(Loaded, Error, Store) && Loaded.bShowTerminal);

	IFileManager::Get().DeleteDirectory(*Root, false, true);
	return true;
}
#endif
