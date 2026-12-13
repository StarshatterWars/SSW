// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatPreferencesSettings.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativePreferencesPersistenceTest, "NeoStack.NativeChat.Settings.ChatPreferencesPersistence", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativePreferencesPersistenceTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	const FString Directory = FPaths::ProjectSavedDir() / TEXT("Automation/ChatPreferences") / FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString Path = Directory / TEXT("EditorPerProjectUserSettings.ini");
	IFileManager::Get().MakeDirectory(*Directory, true);
	FString Error; FNativeChatPreferences Preferences;
	int32 Notifications = 0;
	const auto Handle = OnNativeChatPreferencesChanged().AddLambda([&Notifications] { ++Notifications; });
	TestTrue(TEXT("Absent file uses native defaults"), LoadNativeChatPreferences(Preferences, Error, Path));
	TestTrue(TEXT("Default preserves multiline composer and visible history"), !Preferences.bEnterToSend && Preferences.bShowHistory && Preferences.bShowStudio && Preferences.bShowTerminal);
	TestTrue(TEXT("Unrelated fixture written"), FFileHelper::SaveStringToFile(TEXT("[UnrelatedFixture]\nValue=keep-me\n"), *Path));
	TestTrue(TEXT("Enter preference persisted"), SetNativeChatPreferenceChecked(ENativeChatPreference::EnterToSend, true, Error, Path));
	TestTrue(TEXT("Independent history preference merges latest file"), SetNativeChatPreferenceChecked(ENativeChatPreference::ShowHistory, false, Error, Path));
	TestTrue(TEXT("Fresh load reflects both writes"), LoadNativeChatPreferences(Preferences, Error, Path) && Preferences.bEnterToSend && !Preferences.bShowHistory);
	TestTrue(TEXT("Optional tab visibility persists without changing native defaults"), SetNativeChatPreferenceChecked(ENativeChatPreference::ShowStudio, false, Error, Path)
		&& SetNativeChatPreferenceChecked(ENativeChatPreference::ShowTerminal, false, Error, Path)
		&& LoadNativeChatPreferences(Preferences, Error, Path) && !Preferences.bShowStudio && !Preferences.bShowTerminal);
	FConfigFile Disk; Disk.Read(Path); FString Other; bool Enter = false;
	TestTrue(TEXT("Engine config parser reads emitted preference"), Disk.GetBool(TEXT("NeoStack.NativeChat"), TEXT("EnterToSend"), Enter) && Enter);
	TestTrue(TEXT("Unrelated INI value preserved"), Disk.GetString(TEXT("UnrelatedFixture"), TEXT("Value"), Other) && Other == TEXT("keep-me"));
	TestEqual(TEXT("Default reading size stays unchanged"), Preferences.ReadingTextSize, 10);
	TestEqual(TEXT("Default code size stays unchanged"), Preferences.CodeTextSize, 9);
	TestTrue(TEXT("Both text sizes save together"), SetNativeChatTextSizesChecked(12, 11, Error, Path));
	TestTrue(TEXT("Size save preserves behavior preferences"), LoadNativeChatPreferences(Preferences, Error, Path)
		&& Preferences.ReadingTextSize == 12 && Preferences.CodeTextSize == 11 && Preferences.bEnterToSend && !Preferences.bShowHistory);
	TestFalse(TEXT("Out-of-range text size rejected"), SetNativeChatTextSizesChecked(13, 9, Error, Path));
	FString Before, After; FFileHelper::LoadFileToString(Before, *Path);
	TestTrue(TEXT("Read-only fixture established"), FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*Path, true));
	TestFalse(TEXT("Read-only write fails truthfully"), SetNativeChatPreferenceChecked(ENativeChatPreference::EnterToSend, false, Error, Path));
	TestFalse(TEXT("Read-only size reset fails without live application"), SetNativeChatTextSizesChecked(10, 9, Error, Path));
	TestFalse(TEXT("Failure explains why"), Error.IsEmpty());
	FFileHelper::LoadFileToString(After, *Path); TestEqual(TEXT("Failure preserves exact prior contents"), After, Before);
	TestTrue(TEXT("Reload still reflects last durable choice"), LoadNativeChatPreferences(Preferences, Error, Path) && Preferences.bEnterToSend);
	FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*Path, false);
	TestTrue(TEXT("Retry succeeds after write permission restored"), SetNativeChatPreferenceChecked(ENativeChatPreference::EnterToSend, false, Error, Path));
	TestTrue(TEXT("Reset restores only text size defaults"), SetNativeChatTextSizesChecked(10, 9, Error, Path)
		&& LoadNativeChatPreferences(Preferences, Error, Path) && Preferences.ReadingTextSize == 10 && Preferences.CodeTextSize == 9 && !Preferences.bShowHistory);
	FString Valid; FFileHelper::LoadFileToString(Valid, *Path);
	FFileHelper::SaveStringToFile(*(Valid + TEXT("\n[NeoStack.NativeChat]\nReadingTextSize=10.5\n")), *Path);
	TestFalse(TEXT("Fractional saved font size is not silently truncated"), LoadNativeChatPreferences(Preferences, Error, Path));
	TestEqual(TEXT("Failed font reload preserves previous caller value"), Preferences.ReadingTextSize, 10);
	const FString Invalid = TEXT("[NeoStack.NativeChat]\nEnterToSend=invalid\nShowHistory=False\n");
	FFileHelper::SaveStringToFile(Invalid, *Path);
	Preferences.bEnterToSend = true;
	TestFalse(TEXT("Invalid existing values block save"), SetNativeChatPreferenceChecked(ENativeChatPreference::ShowHistory, true, Error, Path));
	TestFalse(TEXT("Invalid existing values block reload"), LoadNativeChatPreferences(Preferences, Error, Path));
	TestTrue(TEXT("Failed reload does not overwrite caller's live preference"), Preferences.bEnterToSend);
	FFileHelper::LoadFileToString(After, *Path); TestEqual(TEXT("Malformed values preserved for repair"), After, Invalid);
	TestFalse(TEXT("Unknown preference refuses mutation"), SetNativeChatPreferenceChecked(static_cast<ENativeChatPreference>(255), true, Error, Path));
	TestEqual(TEXT("Isolated writes never notify actual chat surfaces"), Notifications, 0);
	OnNativeChatPreferencesChanged().Remove(Handle);
	IFileManager::Get().DeleteDirectory(*Directory, false, true);
	return true;
}
#endif
