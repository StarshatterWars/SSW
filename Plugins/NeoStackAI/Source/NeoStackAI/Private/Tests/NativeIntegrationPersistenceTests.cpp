// Copyright 2026 Betide Studio. All Rights Reserved.
#include "Extensions/NeoStackIntegrationSettings.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "UObject/StrongObjectPtr.h"
#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeIntegrationPersistenceTest, "NeoStack.NativeChat.Settings.IntegrationPersistence", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeIntegrationPersistenceTest::RunTest(const FString&)
{
	const FString Directory = FPaths::ProjectSavedDir() / TEXT("Automation/IntegrationPersistence") / FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString Path = Directory / TEXT("EditorPerProjectUserSettings.ini");
	IFileManager::Get().MakeDirectory(*Directory, true);
	FFileHelper::SaveStringToFile(TEXT("[UnrelatedFixture]\nValue=keep-me\n"), *Path);
	TStrongObjectPtr<UNeoStackIntegrationUserSettings> First(NewObject<UNeoStackIntegrationUserSettings>()), Second(NewObject<UNeoStackIntegrationUserSettings>());
	First->DisabledIntegrationIds.Reset(); Second->DisabledIntegrationIds.Reset(); FString Error;
	TestTrue(TEXT("First targeted override persisted"), First->SetDisabledChecked(TEXT("fixture.first"), true, Error, Path));
	TestTrue(TEXT("Second stale instance merges latest disk set"), Second->SetDisabledChecked(TEXT("fixture.second"), true, Error, Path));
	TestTrue(TEXT("Both selections preserved"), Second->IsDisabled(TEXT("fixture.first")) && Second->IsDisabled(TEXT("fixture.second")));
	TestFalse(TEXT("First editor remains stale before refresh"), First->IsDisabled(TEXT("fixture.second")));
	TestTrue(TEXT("Checked refresh reads other editor changes"), First->ReloadChecked(Error, Path));
	TestTrue(TEXT("Refresh includes other editor selection"), First->IsDisabled(TEXT("fixture.second")));
	FConfigFile Disk; Disk.Read(Path); FString Other;
	TestTrue(TEXT("Unrelated INI settings remain"), Disk.GetString(TEXT("UnrelatedFixture"), TEXT("Value"), Other) && Other == TEXT("keep-me"));
	GConfig->LoadFile(Path);
	First->ReloadConfig(UNeoStackIntegrationUserSettings::StaticClass(), *Path);
	GConfig->UnloadFile(Path);
	TestTrue(TEXT("UE config reload reads emitted set"), First->IsDisabled(TEXT("fixture.first")) && First->IsDisabled(TEXT("fixture.second")));
	FString Before, After; FFileHelper::LoadFileToString(Before, *Path);
	TestTrue(TEXT("Read-only fixture established"), FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*Path, true));
	TestFalse(TEXT("Read-only save refused"), First->SetDisabledChecked(TEXT("fixture.first"), false, Error, Path));
	TestTrue(TEXT("Failure leaves live desired state unchanged"), First->IsDisabled(TEXT("fixture.first")));
	FFileHelper::LoadFileToString(After, *Path); TestTrue(TEXT("Failure preserves previous file"), Before == After);
	FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*Path, false);
	TestTrue(TEXT("Retry removes only requested ID"), First->SetDisabledChecked(TEXT("fixture.first"), false, Error, Path));
	TestTrue(TEXT("Other editor selection survives removal"), !First->IsDisabled(TEXT("fixture.first")) && First->IsDisabled(TEXT("fixture.second")));
	const FString Invalid = TEXT("[/Script/NeoStackAI.NeoStackIntegrationUserSettings]\nDisabledIntegrationIds=not-a-set\n");
	FFileHelper::SaveStringToFile(Invalid, *Path);
	TestFalse(TEXT("Refresh reports malformed overrides"), First->ReloadChecked(Error, Path));
	TestFalse(TEXT("Refresh gives actionable error"), Error.IsEmpty());
	TestTrue(TEXT("Failed refresh retains last known set"), First->IsDisabled(TEXT("fixture.second")));
	TestFalse(TEXT("Malformed set is preserved"), First->SetDisabledChecked(TEXT("fixture.third"), true, Error, Path));
	FFileHelper::LoadFileToString(After, *Path); TestTrue(TEXT("Malformed file remains untouched"), After == Invalid);
	FFileHelper::SaveStringToFile(TEXT("[UnrelatedFixture]\nValue=keep-me\n"), *Path);
	TestTrue(TEXT("Refresh accepts an externally removed override key"), First->ReloadChecked(Error, Path));
	TestTrue(TEXT("Removed key clears stale desired state"), First->DisabledIntegrationIds.IsEmpty());
	TestTrue(TEXT("Stale writer accepts removed key"), Second->SetDisabledChecked(TEXT("fixture.third"), true, Error, Path));
	TestTrue(TEXT("Stale writer does not resurrect externally removed IDs"), Second->DisabledIntegrationIds.Num() == 1 && Second->IsDisabled(TEXT("fixture.third")));
	IFileManager::Get().Delete(*Path);
	TestTrue(TEXT("Missing user file refreshes to no overrides"), Second->ReloadChecked(Error, Path));
	TestTrue(TEXT("Deleted file clears previous selection"), Second->DisabledIntegrationIds.IsEmpty());
	TestFalse(TEXT("Refresh never recreates missing settings file"), IFileManager::Get().FileExists(*Path));
	IFileManager::Get().DeleteDirectory(*Directory, false, true);
	return true;
}
#endif
