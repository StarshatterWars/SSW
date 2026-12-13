// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativePluginSettings.h"
#include "NativeChat/NativeChatPreferenceWrites.h"
#include "ACPSettings.h"
#include "AgentRuntime/SettingsPersistence.h"
#include "Tools/UEToolsetsBridgePolicy.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UObject/StrongObjectPtr.h"

namespace NeoStackNativeChat
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativePluginSettingsPersistenceTest, "NeoStack.NativeChat.SettingsConsolidation.Persistence", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativePluginSettingsPersistenceTest::RunTest(const FString&)
{
	// GConfig caches files under their normalized path; an unnormalized key makes
	// UnloadFile a no-op and the second load replays the stale cache.
	const FString Root = FConfigCacheIni::NormalizeConfigIniPath(FPaths::ProjectSavedDir() / TEXT("NativeChat/Tests/PluginSettings") / FGuid::NewGuid().ToString(EGuidFormats::Digits));
	IFileManager::Get().MakeDirectory(*Root, true);
	const FPluginSettingFiles Files{Root / TEXT("NeoStackAI.ini"), TEXT("/Script/NeoStackAI.ACPSettings")};
	const auto Find = [](FName Name) -> const FPluginSetting& { return *NativePluginSettingCatalog().FindByPredicate([Name](const FPluginSetting& Field) { return Field.Key == Name; }); };
	FString Error;
	const FString Original = TEXT("[/Script/NeoStackAI.ACPSettings]\nbEnableAnalytics=False\nbUseBetaChannel=False\nCustomAgents=(AgentName=\"Preserved\")\n[Unrelated]\nValue=preserve\n");
	TestTrue(TEXT("Isolated legacy INI written"), NeoStackSettingsPersistence::WriteChecked(Files.Path, Original, Error));
	const auto Initial = ReadNativePluginSettingFile(Files);
	TestTrue(TEXT("Existing configuration loads without migration writes"), Initial.Error.IsEmpty());
	FString Before; FFileHelper::LoadFileToString(Before, *Files.Path);
	TestEqual(TEXT("Read leaves exact original bytes intact"), Before, Original);
	const auto& Beta = Find("bUseBetaChannel");
	TestTrue(TEXT("One setting can be saved"), WriteNativePluginSetting(Files, Beta, Initial.Values.FindRef(Beta.Key), TEXT("True"), Error));
	TestFalse(TEXT("A stale editor cannot overwrite the same changed setting"), WriteNativePluginSetting(Files, Beta, Initial.Values.FindRef(Beta.Key), TEXT("False"), Error));
	TestTrue(TEXT("Conflict gives reload recovery"), Error.Contains(TEXT("another editor")));
	const auto& Port = Find("MCPServerPort");
	TestTrue(TEXT("A different setting merges another editor's change"), WriteNativePluginSetting(Files, Port, {}, TEXT("8"), Error));
	FConfigFile File; TestTrue(TEXT("Fresh INI read"), ReadNativePreferenceIni(Files.Path, File, Error));
	bool BetaValue = false, Analytics = true; FString Other, Agent;
	TestTrue(TEXT("Concurrent beta change preserved"), File.GetBool(*Files.Section, TEXT("bUseBetaChannel"), BetaValue) && BetaValue);
	TestTrue(TEXT("Privacy choice preserved"), File.GetBool(*Files.Section, TEXT("bEnableAnalytics"), Analytics) && !Analytics);
	TestTrue(TEXT("Other sections preserved"), File.GetString(TEXT("Unrelated"), TEXT("Value"), Other) && Other == TEXT("preserve"));
	TestTrue(TEXT("Custom agent configuration preserved"), File.GetString(*Files.Section, TEXT("CustomAgents"), Agent) && Agent.Contains(TEXT("Preserved")));
	const auto& Allowed = Find("UEToolsetAllowedCalls");
	TestTrue(TEXT("The inherited policy really allows the sample tool"), UE::NeoStack::ToolsetsBridge::IsExecutionAllowed(
		TEXT("ToolsetRegistry.AgentSkillToolset.ListSkills"), GetDefault<UACPSettings>()->UEToolsetAllowedCalls, {}, nullptr));
	TestTrue(TEXT("Write explicit deny-all policy"), WriteNativePluginSetting(Files, Allowed, {}, TEXT(""), Error));
	TStrongObjectPtr<UACPSettings> Reloaded(NewObject<UACPSettings>());
	GConfig->UnloadFile(Files.Path); // Exercise a fresh disk load, not the earlier test cache.
	Reloaded->LoadConfig(UACPSettings::StaticClass(), *Files.Path);
	TestEqual(TEXT("Fresh UObject sees saved port"), Reloaded->MCPServerPort, 8);
	TestTrue(TEXT("Fresh UObject sees beta preference"), Reloaded->bUseBetaChannel);
	TestFalse(TEXT("Empty policy cannot restore inherited allowlist"), UE::NeoStack::ToolsetsBridge::IsExecutionAllowed(TEXT("ToolsetRegistry.AgentSkillToolset.ListSkills"), Reloaded->UEToolsetAllowedCalls, {}, nullptr));
	const auto& Path = Find("SharedRuntimeSidecarPath");
	const FString Executable = TEXT("C:/Example Project/bin/agent hostd.exe");
	TestTrue(TEXT("Path with spaces saves"), WriteNativePluginSetting(Files, Path, {}, Executable, Error));
	GConfig->UnloadFile(Files.Path); // Exercise a fresh disk load, not the earlier test cache.
	Reloaded->LoadConfig(UACPSettings::StaticClass(), *Files.Path);
	TestEqual(TEXT("Path roundtrips through Unreal config"), Reloaded->SharedRuntimeSidecarPath.FilePath, Executable);
	FString Saved; FFileHelper::LoadFileToString(Saved, *Files.Path);
	const auto Current = ReadNativePluginSettingFile(Files);
	TestFalse(TEXT("Invalid number cannot overwrite config"), WriteNativePluginSetting(Files, Port, Current.Values.FindRef(Port.Key), TEXT("99999"), Error));
	FString After; FFileHelper::LoadFileToString(After, *Files.Path); TestEqual(TEXT("Validation failure keeps file intact"), After, Saved);
	{
		FSystemWideCriticalSection Lock(TEXT("NeoStackAgentIssueReports"), FTimespan::Zero());
		TestTrue(TEXT("Simulated competing editor owns lock"), Lock.IsValid());
		// Windows mutexes may be recursive on one thread; cross-process conflicts are
		// covered by optimistic same-key comparison above, not a false lock assertion.
	}
	FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*Files.Path, true);
	TestFalse(TEXT("Read-only destination fails without publication"), WriteNativePluginSetting(Files, Port, Current.Values.FindRef(Port.Key), TEXT("9"), Error));
	FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*Files.Path, false);
	FFileHelper::LoadFileToString(After, *Files.Path); TestEqual(TEXT("Failed write preserves exact file"), After, Saved);
	GConfig->UnloadFile(Files.Path);
	IFileManager::Get().Delete(*Files.Path); IFileManager::Get().DeleteDirectory(*Root);
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativePluginSettingsCatalogTest, "NeoStack.NativeChat.SettingsConsolidation.Catalog", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativePluginSettingsCatalogTest::RunTest(const FString&)
{
	TestFalse(TEXT("Legacy Unreal Project Settings page is not auto-registered"), GetDefault<UACPSettings>()->SupportsAutoRegistration());
	TSet<FName> Keys; TStrongObjectPtr<UACPSettings> Draft(NewObject<UACPSettings>());
	for (const auto& Field : NativePluginSettingCatalog())
	{
		TestFalse(TEXT("Public settings exclude the private companion page"), Field.Page == TEXT("Capture"));
		TestFalse(TEXT("Each setting has exactly one native control"), Keys.Contains(Field.Key)); Keys.Add(Field.Key);
		FString Value = ReadNativePluginSetting(*Draft, Field), Error;
		TestTrue(*FString::Printf(TEXT("Default for %s is valid"), *Field.Key.ToString()), ValidateNativePluginSetting(Field, Value, Error));
		TestTrue(*FString::Printf(TEXT("%s has an actual canonical consumer field"), *Field.Key.ToString()), ApplyNativePluginSetting(*Draft, Field, Value));
	}
	for (FName Retired : {FName("bAutoDownloadUpdates"), FName("bEnableAIContentTelemetry"), FName("bAlwaysSendCrashLogs"), FName("bVerboseLogging")})
		TestFalse(TEXT("Unavailable/retired controls are excluded"), Keys.Contains(Retired));
	for (FName Required : {FName("bCheckForUpdates"), FName("bEnableAnalytics"), FName("bEnableCrashReporting"), FName("MCPServerPort"), FName("ChatHttpTimeoutSeconds"), FName("bEnableIDEConnection")})
		TestTrue(TEXT("Useful retained policies remain editable"), Keys.Contains(Required));
	return true;
}
}
#endif
