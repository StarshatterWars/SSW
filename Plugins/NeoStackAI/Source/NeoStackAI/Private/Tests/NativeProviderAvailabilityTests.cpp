// Copyright 2026 Betide Studio. All Rights Reserved.
#include "Misc/AutomationTest.h"
#include "ACPAgentManager.h"
#include "ACPSettings.h"
#include "Async/Async.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeProviderAvailabilityTest, "NeoStack.NativeChat.Settings.ProviderAvailability",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeProviderAvailabilityTest::RunTest(const FString&)
{
	const FString Directory = FPaths::ProjectSavedDir() / TEXT("Automation/ProviderAvailability") / FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString Path = Directory / TEXT("providers.json");
	ON_SCOPE_EXIT
	{
		FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*Path, false);
		IFileManager::Get().DeleteDirectory(*Directory, false, true);
	};
	TStrongObjectPtr<UACPSettings> Settings(NewObject<UACPSettings>());
	Settings->ProviderPreferencesPathOverride = Path;
	Settings->ChatProviders.Reset(); Settings->UserChatProviders.Reset();
	FString Error;
	if (!TestTrue(TEXT("Create isolated empty provider snapshot"), Settings->SaveProviderPreferencesChecked(Error))) return false;
	int32 Publications = 0;
	{
		// This is the production subscription and cached manager path, with startup
		// disabled and only synthetic settings. Never initialize account/runtime/model services.
		FACPAgentManager Manager(false, Settings.Get());
		const FACPAgentConfig Initial = Settings->GetLocalChatAgentConfig();
		Manager.AddAgentConfig(Initial);
		FACPAgentConfig Registry; Registry.AgentName = TEXT("Registry fixture"); Registry.RegistryId = TEXT("fixture-registry");
		FACPAgentConfig Custom; Custom.AgentName = TEXT("Custom fixture"); Custom.ExecutablePath = TEXT("fixture.exe");
		FACPAgentConfig Cloud; Cloud.AgentName = TEXT("NeoStack Cloud"); Cloud.GatewayProviderId = TEXT("neostack"); Cloud.bIsBuiltIn = true;
		Manager.AddAgentConfig(Registry); Manager.AddAgentConfig(Custom); Manager.AddAgentConfig(Cloud);
		Manager.ConfiguredCustomNames.Add(Custom.AgentName);
		Manager.RegisterSession(TEXT("fixture-session"), Custom.AgentName);
		auto CachedLocal = [&]()
		{
			// New chat consumes this copy-out API, not settings or a model registry snapshot.
			const auto Configs = Manager.GetAllAgentConfigs();
			const auto* Found = Configs.FindByPredicate([&](const FACPAgentConfig& Row) { return Row.AgentName == Initial.AgentName; });
			TestNotNull(TEXT("Local agent stays in New chat's cached list"), Found);
			return Found ? *Found : FACPAgentConfig();
		};
		auto CheckStatus = [&](EACPAgentStatus Expected)
		{ TestTrue(TEXT("Cached New chat readiness matches committed providers"), CachedLocal().Status == Expected); };
		bool bCheckLocks = true;
		Manager.OnConfigurationChanged.AddLambda([&]
		{
			++Publications;
			TestTrue(TEXT("Configuration notification runs on game thread"), IsInGameThread());
			const auto Cached = CachedLocal();
			const auto Current = Settings->GetLocalChatAgentConfig();
			TestTrue(TEXT("Observer sees the new status and key already published"), Cached.Status == Current.Status && Cached.ApiKey == Current.ApiKey);
			if (bCheckLocks)
			{
				bCheckLocks = false;
				const bool LocksReleased = Async(EAsyncExecution::Thread, [&Manager]
				{
					const bool ConfigUnlocked = Manager.ConfigLock.TryLock();
					if (ConfigUnlocked) Manager.ConfigLock.Unlock();
					FSystemWideCriticalSection FileLock(TEXT("NeoStackProviderPreferences"), FTimespan::Zero());
					return ConfigUnlocked && FileLock.IsValid();
				}).Get();
				TestTrue(TEXT("Both manager and persistence locks are released before notification"), LocksReleased);
			}
		});
		CheckStatus(EACPAgentStatus::MissingApiKey);
		Settings->SetChatProviderApiKey(TEXT("openrouter"), TEXT("synthetic-first-key"));
		TestTrue(TEXT("First key saves through the real provider setter"), Settings->GetProviderPersistenceError().IsEmpty());
		CheckStatus(EACPAgentStatus::Available);
		TestEqual(TEXT("First provider publishes without catalog refresh or restart"), Publications, 1);
		TestTrue(TEXT("Legacy cached key updates without printing it"), CachedLocal().ApiKey == TEXT("synthetic-first-key"));
		Settings->SetChatProviderApiKey(TEXT("openrouter"), TEXT("synthetic-replacement"));
		TestEqual(TEXT("Key replacement also updates the cache"), Publications, 2);
		const uint64 BeforeNoop = Manager.GetConfigurationGeneration();
		Settings->SetChatProviderApiKey(TEXT("openrouter"), TEXT("synthetic-replacement"));
		TestEqual(TEXT("Unchanged readiness and key do not notify again"), Publications, 2);
		TestEqual(TEXT("Unchanged save does not invalidate a prepared custom apply"), Manager.GetConfigurationGeneration(), BeforeNoop);
		TestTrue(TEXT("Make isolated snapshot read-only"), FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*Path, true));
		Settings->SetChatProviderApiKey(TEXT("openrouter"), FString());
		TestFalse(TEXT("Failed key removal reports persistence failure"), Settings->GetProviderPersistenceError().IsEmpty());
		CheckStatus(EACPAgentStatus::Available);
		TestEqual(TEXT("Failed save cannot publish transient readiness"), Publications, 2);
		TestTrue(TEXT("Failed save preserves the prior cached credential"), CachedLocal().ApiKey == TEXT("synthetic-replacement"));
		FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*Path, false);
		Settings->SetChatProviderApiKey(TEXT("openrouter"), FString());
		CheckStatus(EACPAgentStatus::MissingApiKey);
		TestEqual(TEXT("Removing the last key publishes unavailable"), Publications, 3);
		TestTrue(TEXT("Removing the key also clears its cached copy"), CachedLocal().ApiKey.IsEmpty());

		TStrongObjectPtr<UACPSettings> Second(NewObject<UACPSettings>());
		Second->ChatProviders.Reset(); Second->UserChatProviders.Reset(); Second->ProviderPreferencesPathOverride = Path;
		TestTrue(TEXT("Second isolated editor observes current snapshot"), Second->LoadProviderPreferencesChecked(Error));
		Second->SetChatProviderApiKey(TEXT("openrouter"), TEXT("synthetic-external-key"));
		TestEqual(TEXT("Another settings instance cannot update this manager"), Publications, 3);
		TestTrue(TEXT("Explicit reload observes external provider change"), Settings->LoadProviderPreferencesChecked(Error));
		CheckStatus(EACPAgentStatus::Available);
		TestEqual(TEXT("Reload publishes current readiness"), Publications, 4);
		Second->SetChatProviderApiKey(TEXT("openrouter"), FString());
		Settings->SetChatProviderApiKey(TEXT("openrouter"), TEXT("synthetic-stale-writer"));
		TestTrue(TEXT("Stale writer receives reload guidance"), Settings->GetProviderPersistenceError().Contains(TEXT("Reload")));
		TestEqual(TEXT("Stale save cannot publish an uncommitted key"), Publications, 4);
		TestTrue(TEXT("Stale writer retains last observed cached key"), CachedLocal().ApiKey == TEXT("synthetic-external-key"));
		TestTrue(TEXT("Reload accepts externally removed key"), Settings->LoadProviderPreferencesChecked(Error));
		CheckStatus(EACPAgentStatus::MissingApiKey);
		TestEqual(TEXT("Reload can revoke readiness"), Publications, 5);

		const FString CustomId = Settings->CreateUserChatProvider(TEXT("Local fixture"), TEXT("http://127.0.0.1:1/v1"));
		TestFalse(TEXT("Synthetic custom provider saves"), CustomId.IsEmpty());
		TestEqual(TEXT("Provider still requiring a key does not change readiness"), Publications, 5);
		Settings->UpdateUserChatProvider(CustomId, [](FUserChatProvider& Row) { Row.bRequiresApiKey = false; });
		CheckStatus(EACPAgentStatus::Available);
		TestEqual(TEXT("Keyless provider becomes available without a request"), Publications, 6);
		Settings->SetChatProviderEnabled(CustomId, false);
		CheckStatus(EACPAgentStatus::MissingApiKey);
		Settings->SetChatProviderEnabled(CustomId, true);
		CheckStatus(EACPAgentStatus::Available);
		TestEqual(TEXT("Enable and disable publish both transitions"), Publications, 8);
		const uint64 BeforeMetadata = Manager.GetConfigurationGeneration();
		Settings->UpdateUserChatProvider(CustomId, [](FUserChatProvider& Row) { Row.DisplayName = TEXT("Renamed fixture"); });
		TestEqual(TEXT("Unrelated provider metadata leaves custom-apply generation intact"), Manager.GetConfigurationGeneration(), BeforeMetadata);
		Settings->DeleteUserChatProvider(CustomId);
		CheckStatus(EACPAgentStatus::MissingApiKey);
		TestEqual(TEXT("Deleting the last ready provider revokes availability"), Publications, 9);
		TestTrue(TEXT("Registry, custom, and Cloud entries survive every provider mutation"), Manager.HasAgentConfig(Registry.AgentName)
			&& Manager.HasAgentConfig(Custom.AgentName) && Manager.HasAgentConfig(Cloud.AgentName) && Manager.GetAllAgentConfigs().Num() == 4);
		TestTrue(TEXT("Custom ownership is preserved"), Manager.ConfiguredCustomNames.Contains(Custom.AgentName));
		TestEqual(TEXT("Active session ownership is preserved"), Manager.GetSessionAgent(TEXT("fixture-session")), Custom.AgentName);
		TestTrue(TEXT("Manager is subscribed only while alive"), Settings->OnChatProviderConfigurationChanged.IsBound());
	}
	TestFalse(TEXT("Manager destruction removes its raw settings delegate"), Settings->OnChatProviderConfigurationChanged.IsBound());
	Settings->SetChatProviderApiKey(TEXT("openrouter"), TEXT("synthetic-after-close"));
	TestTrue(TEXT("Settings remain usable after manager destruction"), Settings->GetProviderPersistenceError().IsEmpty());
	TestEqual(TEXT("Destroyed manager receives no provider notification"), Publications, 9);
	return true;
}
#endif
