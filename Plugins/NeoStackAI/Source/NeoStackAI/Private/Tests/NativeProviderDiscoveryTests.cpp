// Copyright 2026 Betide Studio. All Rights Reserved.
#include "Chat/ChatModelRegistry.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace
{
class FDiscoveryFixtureHandle : public IChatStreamHandle
{
public:
	void Cancel() override {}
	bool IsActive() const override { return false; }
};

class FDiscoveryFixtureProvider : public IChatProvider
{
public:
	FString GetId() const override { return TEXT("native_discovery_fixture"); }
	FString GetDisplayName() const override { return TEXT("Discovery fixture"); }
	FString GetDescription() const override { return FString(); }
	FChatProviderCapabilities GetCapabilities() const override { return {}; }
	bool ValidateConfig(FString&) const override { return true; }
	bool SupportsModelDiscovery() const override { return bDiscovery; }
	TArray<FChatModelInfo> GetStaticModels() const override { return Models(TEXT("static")); }
	void DiscoverModelsAsync(TFunction<void(TArray<FChatModelInfo>, FString)> Callback) override
	{
		Callbacks.Add(MoveTemp(Callback));
	}
	TSharedRef<IChatStreamHandle> StreamCompletion(const FChatRequest&, TSharedRef<IChatEventSink>) override
	{
		return MakeShared<FDiscoveryFixtureHandle>();
	}
	void Complete(int32 Index, const FString& Model)
	{
		auto Callback = MoveTemp(Callbacks[Index]);
		Callback(Model.IsEmpty() ? TArray<FChatModelInfo>() : Models(Model), FString());
	}
	TArray<FChatModelInfo> Models(const FString& Id) const
	{
		FChatModelInfo Model; Model.ProviderId = GetId(); Model.ModelId = Id;
		return {Model};
	}
	TArray<TFunction<void(TArray<FChatModelInfo>, FString)>> Callbacks;
	bool bDiscovery = true;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeProviderDiscoveryRevisionTest,
	"NeoStack.NativeChat.Settings.ProviderDiscoveryRevision",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeProviderDiscoveryRevisionTest::RunTest(const FString&)
{
	// Isolated registry and controlled callbacks: no credentials, HTTP or global
	// provider state participates, and every callback finishes before destruction.
	FChatModelRegistry Registry;
	const auto Provider = MakeShared<FDiscoveryFixtureProvider>();
	const FString Id = Provider->GetId();
	const auto FirstModel = [&Registry, &Id]() { const auto Models = Registry.GetModels(Id); return Models.IsEmpty() ? FString() : Models[0].ModelId; };
	auto Registration = Registry.RegisterOwnedProvider(TEXT("fixture"), Provider);
	int32 Notifications = 0;
	Registry.OnChanged.AddLambda([&Notifications](const FChatModelRegistryChange&) { ++Notifications; });
	Registry.RefreshProvider(Id);
	Registry.RefreshProvider(Id);
	TestEqual(TEXT("Ordinary refresh coalesces an active request"), Provider->Callbacks.Num(), 1);
	Registry.RefreshProvider(Id, true);
	TestEqual(TEXT("New settings starts a replacement request"), Provider->Callbacks.Num(), 2);
	const int32 BeforeOldResponse = Notifications;
	TestTrue(TEXT("Replacement discovery is pending"), Registry.GetDiscoveryStatus(Id).bPending);
	Provider->Complete(0, TEXT("old-endpoint"));
	TestEqual(TEXT("Stale response produces no notification"), Notifications, BeforeOldResponse);
	TestEqual(TEXT("Stale response preserves fresh static fallback"), FirstModel(), FString(TEXT("static")));
	Provider->Complete(1, TEXT("current-endpoint"));
	TestEqual(TEXT("Current response is committed"), FirstModel(), FString(TEXT("current-endpoint")));
	TestEqual(TEXT("Only current response notifies"), Notifications, BeforeOldResponse + 1);
	TestTrue(TEXT("Current discovery reports success"), Registry.GetDiscoveryStatus(Id).bHasCompleted && Registry.GetDiscoveryStatus(Id).bSucceeded && !Registry.GetDiscoveryStatus(Id).bPending);

	Registry.RefreshProvider(Id);
	Registry.UnregisterProvider(Registration.RegistrationId);
	Registration = Registry.RegisterOwnedProvider(TEXT("fixture"), Provider);
	Registry.RefreshProvider(Id);
	const int32 BeforeStale = Notifications;
	Provider->Complete(2, TEXT("removed-provider"));
	TestEqual(TEXT("Removed instance cannot notify its replacement"), Notifications, BeforeStale);
	TestEqual(TEXT("Removed instance cannot seed replacement cache"), Registry.GetModels(Id).Num(), 0);
	Provider->Complete(3, TEXT("replacement"));
	TestEqual(TEXT("Replacement response arrives"), FirstModel(), FString(TEXT("replacement")));

	Registry.RefreshProvider(Id);
	Provider->Complete(4, FString());
	TestEqual(TEXT("Successful empty discovery clears obsolete models"), Registry.GetModels(Id).Num(), 0);
	Registry.RefreshProvider(Id);
	Registry.Shutdown();
	const int32 BeforeShutdownResponse = Notifications;
	Provider->Complete(5, TEXT("after-shutdown"));
	TestEqual(TEXT("Shutdown response cannot restore models"), Registry.GetModels(Id).Num(), 0);
	TestEqual(TEXT("Shutdown response cannot notify"), Notifications, BeforeShutdownResponse);
	Provider->bDiscovery = false;
	Registry.RegisterOwnedProvider(TEXT("fixture"), Provider);
	const int32 BeforeStaticRefresh = Notifications;
	Registry.RefreshProvider(Id, true);
	TestEqual(TEXT("Static configuration change notifies consumers"), Notifications, BeforeStaticRefresh + 1);
	TestEqual(TEXT("Static configuration seeds current models"), FirstModel(), FString(TEXT("static")));
	TestFalse(TEXT("Static-only provider is not left pending"), Registry.GetDiscoveryStatus(Id).bPending);
	Registry.Shutdown();
	return true;
}
#endif
