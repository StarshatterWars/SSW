// Copyright 2025-2026 Betide Studio. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Lua/LuaBindingRegistry.h"
#include "Misc/AutomationTest.h"
#include "UserPreferencesSubsystem.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FLuaCreateAssetDiscoveryTest,
	"NeoStack.Lua.Discovery.CreateAssetIsCore",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLuaCreateAssetDiscoveryTest::RunTest(const FString& Parameters)
{
	const TArray<FLuaBinding>& Bindings = FLuaBindingRegistry::Get().GetAll();
	const FLuaBinding* CreateAssetBinding = Bindings.FindByPredicate(
		[](const FLuaBinding& Binding)
		{
			return Binding.Name == TEXT("CreateAsset");
		});
	const FLuaBinding* LegacyBinding = Bindings.FindByPredicate(
		[](const FLuaBinding& Binding)
		{
			return Binding.Name == TEXT("CreateBlueprint");
		});

	TestNotNull(TEXT("CreateAsset is the registered Lua domain"), CreateAssetBinding);
	TestNull(TEXT("No stale CreateBlueprint Lua domain is registered"), LegacyBinding);

	const FString Description = FLuaBindingRegistry::Get().BuildDescription();
	TestTrue(TEXT("Core tool description includes create_asset signature"),
		Description.Contains(TEXT("create_asset(path, type, options?)")));
	TestTrue(TEXT("Core tool description includes list_asset_types signature"),
		Description.Contains(TEXT("list_asset_types()")));

	const int32 AdditionalDomainsIndex = Description.Find(TEXT("Additional domains available"));
	if (AdditionalDomainsIndex != INDEX_NONE)
	{
		const FString AdditionalDomains = Description.Mid(AdditionalDomainsIndex);
		TestFalse(TEXT("CreateAsset is not relegated to the additional-domain name list"),
			AdditionalDomains.Contains(TEXT("CreateAsset")));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FSystemPromptCreateAssetMigrationTest,
	"NeoStack.Preferences.SystemPrompt.MigratesCreateBlueprintDiscovery",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSystemPromptCreateAssetMigrationTest::RunTest(const FString& Parameters)
{
	FString LegacyPrompt =
		TEXT("custom prefix\n")
		TEXT("- help('CreateBlueprint') — shows create_asset signatures, options, and supported types\n")
		TEXT("custom suffix");

	TestTrue(TEXT("Legacy product guidance is migrated"),
		UUserPreferencesSubsystem::MigrateLegacySystemPromptAppend(LegacyPrompt));
	TestTrue(TEXT("User text before the legacy line is preserved"),
		LegacyPrompt.StartsWith(TEXT("custom prefix\n")));
	TestTrue(TEXT("User text after the legacy line is preserved"),
		LegacyPrompt.EndsWith(TEXT("\ncustom suffix")));
	TestTrue(TEXT("Replacement guidance points directly to create_asset"),
		LegacyPrompt.Contains(TEXT("- create_asset(path, type, opts?)")));
	TestFalse(TEXT("Legacy CreateBlueprint lookup is removed"),
		LegacyPrompt.Contains(TEXT("help('CreateBlueprint')")));

	FString CustomPrompt = TEXT("Use my custom asset workflow.");
	const FString OriginalCustomPrompt = CustomPrompt;
	TestFalse(TEXT("Unrelated custom prompts are not reported as migrated"),
		UUserPreferencesSubsystem::MigrateLegacySystemPromptAppend(CustomPrompt));
	TestEqual(TEXT("Unrelated custom prompts remain byte-for-byte unchanged"),
		CustomPrompt, OriginalCustomPrompt);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
