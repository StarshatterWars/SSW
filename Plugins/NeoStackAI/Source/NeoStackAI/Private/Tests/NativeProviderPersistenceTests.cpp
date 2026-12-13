// Copyright 2026 Betide Studio. All Rights Reserved.
#include "Misc/AutomationTest.h"
#include "ACPSettings.h"
#include "AgentRuntime/SettingsPersistence.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/Guid.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "UObject/StrongObjectPtr.h"
#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeProviderPersistenceTest, "NeoStack.NativeChat.Settings.ProviderPersistence", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeProviderPersistenceTest::RunTest(const FString&)
{
	const FString Directory = FPaths::ProjectSavedDir() / TEXT("Automation/ProviderPersistence") / FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString Path = Directory / TEXT("providers.json");
	TStrongObjectPtr<UACPSettings> Settings(NewObject<UACPSettings>());
	Settings->ProviderPreferencesPathOverride = Path;
	// Only synthetic fixture values reach disk; never serialize inherited configuration.
	Settings->ChatProviders.Reset(); Settings->UserChatProviders.Reset();
	FChatProviderSettings Provider; Provider.ProviderId = TEXT("fixture"); Provider.ApiKey = TEXT("synthetic-test-key"); Settings->ChatProviders.Add(Provider);
	FUserChatProvider Custom; Custom.Id = TEXT("fixture"); Custom.DisplayName = TEXT("Fixture"); Custom.BaseUrl = TEXT("http://localhost:11434/v1");
	FChatModelEntry Model; Model.ModelId = TEXT("fixture-model"); Model.Description = TEXT("Preserved description"); Custom.StaticModels.Add(Model); Settings->UserChatProviders.Add(Custom);
	FString Error;
	TestTrue(TEXT("Absent snapshot permits legacy config fallback"), Settings->LoadProviderPreferencesChecked(Error, Path));
	TestTrue(TEXT("Absent snapshot leaves fallback values intact"), Settings->ChatProviders.Num() == 1 && Settings->ChatProviders[0].ProviderId == TEXT("fixture"));
	TestTrue(TEXT("Atomic initial snapshot succeeds"), Settings->SaveProviderPreferencesChecked(Error, Path));
	Settings->ChatProviders[0].ApiKey = TEXT("stale-config-value"); Settings->UserChatProviders.Reset();
	TestTrue(TEXT("Snapshot loads over stale config values"), Settings->LoadProviderPreferencesChecked(Error, Path));
	TestTrue(TEXT("Credential restored without printing it"), Settings->ChatProviders.Num() == 1 && Settings->ChatProviders[0].ApiKey == TEXT("synthetic-test-key"));
	TestTrue(TEXT("Model metadata roundtrips"), Settings->UserChatProviders.Num() == 1 && Settings->UserChatProviders[0].StaticModels.Num() == 1 && Settings->UserChatProviders[0].StaticModels[0].Description == TEXT("Preserved description"));
	TStrongObjectPtr<UACPSettings> Second(NewObject<UACPSettings>());
	Second->ChatProviders.Reset(); Second->UserChatProviders.Reset(); Second->ProviderPreferencesPathOverride = Path;
	TestTrue(TEXT("Second editor captures same revision"), Second->LoadProviderPreferencesChecked(Error, Path));
	Settings->UpdateUserChatProvider(TEXT("fixture"), [](FUserChatProvider& P) { P.DisplayName = TEXT("Latest name"); });
	TestTrue(TEXT("First editor change committed"), Settings->GetProviderPersistenceError().IsEmpty());
	Second->SetChatProviderApiKey(TEXT("fixture"), TEXT("stale-editor-key"));
	TestTrue(TEXT("Stale writer rejected with reload guidance"), Second->GetProviderPersistenceError().Contains(TEXT("Reload")));
	TestTrue(TEXT("Conflict rolls back stale live mutation"), Second->ChatProviders[0].ApiKey == TEXT("synthetic-test-key"));
	TestTrue(TEXT("Explicit reload recovers conflict"), Second->LoadProviderPreferencesChecked(Error, Path));
	TestTrue(TEXT("Reload includes other editor update"), Second->UserChatProviders[0].DisplayName == TEXT("Latest name"));
	Second->SetChatProviderApiKey(TEXT("fixture"), TEXT("synthetic-test-key"));
	TestTrue(TEXT("Retry after reload succeeds"), Second->GetProviderPersistenceError().IsEmpty());
	TestTrue(TEXT("Refresh first fixture revision"), Settings->LoadProviderPreferencesChecked(Error, Path));
	Settings->UpdateUserChatProvider(TEXT("missing"), [](FUserChatProvider&) {});
	TestFalse(TEXT("Missing mutation target reports failure"), Settings->GetProviderPersistenceError().IsEmpty());
	Settings->AddUserChatProviderModel(TEXT("fixture"), Model);
	TestTrue(TEXT("Duplicate model no-op clears unrelated old failure"), Settings->GetProviderPersistenceError().IsEmpty());
	FString Before; FFileHelper::LoadFileToString(Before, *Path);
	TestTrue(TEXT("Read-only fixture set"), FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*Path, true));
	Settings->SetChatProviderApiKey(TEXT("fixture"), TEXT("unsaved-fixture"));
	TestFalse(TEXT("Read-only snapshot reports failure"), Settings->GetProviderPersistenceError().IsEmpty());
	TestTrue(TEXT("Failed durability rolls back live credential"), Settings->ChatProviders[0].ApiKey == TEXT("synthetic-test-key"));
	FString After; FFileHelper::LoadFileToString(After, *Path); TestTrue(TEXT("Last good snapshot preserved"), Before == After);
	FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*Path, false);
	const FString Malformed = TEXT("{\"version\":1,\"providers\":[{}],\"customProviders\":[]}");
	FFileHelper::SaveStringToFile(Malformed, *Path);
	TestFalse(TEXT("Missing identity/schema rejected"), Settings->LoadProviderPreferencesChecked(Error, Path));
	TestFalse(TEXT("Malformed snapshot blocks mutation"), Settings->SaveProviderPreferencesChecked(Error, Path));
	FFileHelper::LoadFileToString(After, *Path); TestTrue(TEXT("Malformed snapshot is untouched"), After == Malformed);
	FFileHelper::SaveStringToFile(Before, *Path);
	TestTrue(TEXT("Repair followed by explicit reload clears block"), Settings->LoadProviderPreferencesChecked(Error, Path));
	FFileHelper::SaveStringToFile(TEXT("invalid-json-fixture"), *Path);
	TestFalse(TEXT("Corrupt snapshot cannot be overwritten"), Settings->SaveProviderPreferencesChecked(Error, Path));
	FFileHelper::LoadFileToString(After, *Path); TestTrue(TEXT("Corrupt evidence remains untouched"), After == TEXT("invalid-json-fixture"));
	IFileManager::Get().DeleteDirectory(*Directory, false, true);
	return true;
}
#endif
