// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Extensions/IntegrationProjectPreferences.h"
#include "Extensions/NeoStackExtensionProjectService.h"
#include "Extensions/NeoStackIntegrationTypes.h"
#include "NativeChat/NativeChatMaintenanceSettings.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

namespace
{
struct FPreferenceFileFixture
{
	FString Directory = FPaths::ProjectSavedDir() / TEXT("Automation/IntegrationDiskPreferences") / FGuid::NewGuid().ToString(EGuidFormats::Digits);
	FString Path = Directory / TEXT("Fixture.uproject");
	FPreferenceFileFixture() { IFileManager::Get().MakeDirectory(*Directory, true); }
	~FPreferenceFileFixture()
	{
		FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*Path, false);
		IFileManager::Get().Delete(*Path, false, false, true);
		// Only remove the now-empty fixture directory. Never recursively delete
		// unexpected files, a project folder, or the shared Automation directory.
		IFileManager::Get().DeleteDirectory(*Directory, false, false);
	}
	bool Save(const FString& Text) const
	{
		return FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	}
	FString ReadText() const
	{
		FString Text;
		FFileHelper::LoadFileToString(Text, *Path);
		return Text;
	}
	FString WithPlugin(bool bEnabled) const
	{
		return FString::Printf(TEXT("{\n\"FileVersion\":3,\"Description\":\"Fixture unchanged\",\"Plugins\":[{\"Name\":\"FixturePlugin\",\"Enabled\":%s},{\"Name\":\"OtherPlugin\",\"Enabled\":false}]}\n"), bEnabled ? TEXT("true") : TEXT("false"));
	}
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIntegrationDiskPreferencesTest, "NeoStack.NativeChat.Settings.IntegrationProjectPreferences.DiskReads",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FIntegrationDiskPreferencesTest::RunTest(const FString&)
{
	using namespace NeoStackIntegrations;
	FPreferenceFileFixture Fixture;
	if (!TestTrue(TEXT("Create isolated project descriptor"), Fixture.Save(Fixture.WithPlugin(false)))) return false;
	auto Initial = ReadProjectPreferences(Fixture.Path);
	if (!TestTrue(TEXT("Initial descriptor loads independently"), Initial.bSucceeded)) return false;
	FProjectDescriptor Cached;
	FText DescriptorError;
	if (!TestTrue(TEXT("Create an independent editor-cache fixture"), Cached.Load(Fixture.Path, DescriptorError))) return false;
	TestTrue(TEXT("External edit enables the fixture plugin"), Fixture.Save(Fixture.WithPlugin(true)));
	auto Enabled = ReadProjectPreferences(Fixture.Path);
	auto Preference = ResolveProjectPreference(Enabled, TEXT("FixturePlugin"), false, &Cached, false, false);
	TestTrue(TEXT("Disk enable wins over stale editor descriptor"), Enabled.bSucceeded && Preference.bEnabled && Preference.Source == EProjectPreferenceSource::ExplicitReference);
	TestFalse(TEXT("Reading disk never replaces cached plugin state"), Cached.Plugins[0].bEnabled);
	TestFalse(TEXT("Stale clean editor cache is not labeled unsaved user work"), Preference.bHasUnsavedEditorChange);
	Preference = ResolveProjectPreference(Enabled, TEXT("FixturePlugin"), false, &Cached, true, false);
	TestTrue(TEXT("Dirty editor preference is kept separate from the saved enable"), Preference.bEnabled && Preference.bHasUnsavedEditorChange && !Preference.bEditorEnabled && Preference.EditorSource == EProjectPreferenceSource::ExplicitReference);
	TestEqual(TEXT("Cached project fields are untouched by disk reads"), Cached.Description, FString(TEXT("Fixture unchanged")));
	FProjectDescriptor CachedEnabled = Cached;
	CachedEnabled.Plugins[0].bEnabled = true;
	Fixture.Save(Fixture.WithPlugin(false));
	auto Disabled = ReadProjectPreferences(Fixture.Path);
	Preference = ResolveProjectPreference(Disabled, TEXT("FixturePlugin"), true, &CachedEnabled, false, true);
	TestTrue(TEXT("External disable wins over a stale enabled cache"), Disabled.bSucceeded && !Preference.bEnabled && CachedEnabled.Plugins[0].bEnabled);
	const FString DefaultsOn = TEXT("{\"FileVersion\":3,\"DisableEnginePluginsByDefault\":false}");
	Fixture.Save(DefaultsOn);
	auto DefaultRead = ReadProjectPreferences(Fixture.Path);
	Preference = ResolveProjectPreference(DefaultRead, TEXT("FixturePlugin"), !DefaultRead.bDisableEnginePluginsByDefault, &CachedEnabled, true, true);
	TestTrue(TEXT("Removed explicit reference exposes plugin-default provenance"), DefaultRead.bSucceeded && Preference.Source == EProjectPreferenceSource::PluginDefault && Preference.bEnabled);
	TestTrue(TEXT("Unsaved explicit choice remains distinct even with the same enabled value"), Preference.bHasUnsavedEditorChange && Preference.EditorSource == EProjectPreferenceSource::ExplicitReference);
	TestEqual(TEXT("A read does not rewrite formatting or materialize default references"), Fixture.ReadText(), DefaultsOn);
	Fixture.Save(TEXT("{\"FileVersion\":3,\"DisableEnginePluginsByDefault\":true}"));
	DefaultRead = ReadProjectPreferences(Fixture.Path);
	Preference = ResolveProjectPreference(DefaultRead, TEXT("FixturePlugin"), !DefaultRead.bDisableEnginePluginsByDefault, &CachedEnabled, false, true);
	TestTrue(TEXT("External default-policy edit is visible without global cache reload"), Preference.Source == EProjectPreferenceSource::PluginDefault && !Preference.bEnabled);
	const FString PlatformsPath = Fixture.Directory / TEXT("Platforms");
	const FString OverlayPath = PlatformsPath / TEXT("FixtureUnregisteredPlatform");
	IFileManager::Get().MakeDirectory(*OverlayPath, true);
	const FString OverlayProject = TEXT("{\"FileVersion\":3,\"TargetPlatforms\":[\"FixtureUnregisteredPlatform\"],\"Plugins\":[{\"Name\":\"FixturePlugin\",\"Enabled\":true}]}");
	Fixture.Save(OverlayProject);
	const auto OverlayRead = ReadProjectPreferences(Fixture.Path);
	TestTrue(TEXT("Target platforms and unrelated platform overlays do not affect preference reads"), OverlayRead.bSucceeded && OverlayRead.Plugins.FindRef(TEXT("FixturePlugin")));
	TestEqual(TEXT("Preference reads do not normalize target-platform metadata"), Fixture.ReadText(), OverlayProject);
	// Source boundary: ReadProjectPreferences calls only the bounded JSON reader
	// and preference-field projection; it has no FProjectDescriptor::Read call or
	// directory visitor. These directories are fixture context, not scan timing.
	IFileManager::Get().DeleteDirectory(*OverlayPath, false, false);
	IFileManager::Get().DeleteDirectory(*PlatformsPath, false, false);
	for (const FString& Invalid : {
		FString(TEXT("not-json")),
		FString(TEXT("{\"FileVersion\":true}")),
		FString(TEXT("{\"FileVersion\":3.5}")),
		FString(TEXT("{\"FileVersion\":3,\"Plugins\":[{\"Name\":\"FixturePlugin\",\"Enabled\":\"true\"}]}")),
		FString(TEXT("{\"FileVersion\":3,\"Plugins\":[{\"Name\":\"FixturePlugin\",\"Enabled\":1}]}")),
		FString(TEXT("{\"FileVersion\":3,\"DisableEnginePluginsByDefault\":\"false\"}")),
		FString(TEXT("{\"FileVersion\":3,\"Plugins\":{}}")),
		FString(TEXT("{\"FileVersion\":3,\"Plugins\":[{\"Name\":\"FixturePlugin\",\"Enabled\":true},{\"Name\":\"fixtureplugin\",\"Enabled\":false}]}")) })
	{
		Fixture.Save(Invalid);
		const auto Rejected = ReadProjectPreferences(Fixture.Path);
		TestTrue(TEXT("Malformed preferences fail with actionable text"), !Rejected.bSucceeded && !Rejected.Error.IsEmpty());
		TestTrue(TEXT("Failure cannot substitute stale cache as saved state"), ResolveProjectPreference(Rejected, TEXT("FixturePlugin"), true, &CachedEnabled, false, true).Source == EProjectPreferenceSource::Unknown);
		TestEqual(TEXT("Malformed descriptor stays byte-for-byte unchanged"), Fixture.ReadText(), Invalid);
	}
	Fixture.Save(FString::ChrN(4 * 1024 * 1024 + 1, TEXT('x')));
	TestFalse(TEXT("Oversized descriptor is rejected before constructing its JSON tree"), ReadProjectPreferences(Fixture.Path).bSucceeded);
	FString TooManyPlugins = TEXT("{\"FileVersion\":3,\"Plugins\":[");
	for (int32 Index = 0; Index < 2049; ++Index)
	{
		if (Index > 0) TooManyPlugins += TEXT(",");
		TooManyPlugins += FString::Printf(TEXT("{\"Name\":\"Fixture%d\",\"Enabled\":false}"), Index);
	}
	TooManyPlugins += TEXT("]}");
	Fixture.Save(TooManyPlugins);
	TestFalse(TEXT("Plugin reference count is bounded independently of file size"), ReadProjectPreferences(Fixture.Path).bSucceeded);
	IFileManager::Get().Delete(*Fixture.Path, true, false, true);
	TestFalse(TEXT("Missing disk descriptor remains unknown"), ReadProjectPreferences(Fixture.Path).bSucceeded);
	TestFalse(TEXT("Directory paths are not project preference files"), ReadProjectPreferences(Fixture.Directory).bSucceeded);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIntegrationDiskWritesTest, "NeoStack.NativeChat.Settings.IntegrationProjectPreferences.CheckedWrites",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FIntegrationDiskWritesTest::RunTest(const FString&)
{
	using namespace NeoStackIntegrations;
	FPreferenceFileFixture Fixture;
	const TArray<FString> Names{TEXT("FixturePlugin")};
	const FString DisabledText = Fixture.WithPlugin(false), EnabledText = Fixture.WithPlugin(true);
	if (!TestTrue(TEXT("Create isolated writable descriptor"), Fixture.Save(DisabledText))) return false;
	FProjectDescriptor Cached;
	FText DescriptorError;
	if (!TestTrue(TEXT("Create an independent cache for checked reloads"), Cached.Load(Fixture.Path, DescriptorError))) return false;
	int32 Reloads = 0;
	auto Reload = [&](const FString& Path)
	{
		++Reloads;
		FText ReloadError;
		// Match IProjectManager::LoadProjectFile: parse a fresh descriptor,
		// then replace the cache only on success. UE 5.8's ReadArray appends
		// plugin entries when Load is reused on an already populated object.
		FProjectDescriptor Next;
		if (!Next.Load(Path, ReloadError)) return false;
		Cached = MoveTemp(Next);
		return true;
	};
	Fixture.Save(EnabledText); // External edit; the editor's fixture cache remains false.
	auto Result = WriteProjectPreferences(Fixture.Path, Names, true, [] { return false; }, Reload);
	TestTrue(TEXT("Already-saved enable is a successful no-op"), Result.bSucceeded && !Result.bChanged && !Result.bCommitted);
	TestEqual(TEXT("No-op does not reload the editor descriptor"), Reloads, 0);
	TestFalse(TEXT("No-op leaves the stale in-memory object untouched"), Cached.Plugins[0].bEnabled);
	TestEqual(TEXT("No-op does not rewrite disk bytes"), Fixture.ReadText(), EnabledText);
	TestTrue(TEXT("Next independent snapshot sees the saved enable"), ReadProjectPreferences(Fixture.Path).Plugins.FindRef(TEXT("FixturePlugin")));
	Fixture.Save(DisabledText);
	Result = WriteProjectPreferences(Fixture.Path, Names, false, [] { return false; }, Reload);
	TestTrue(TEXT("Already-saved disable also preserves bytes and cache"), Result.bSucceeded && !Result.bChanged && Reloads == 0 && Fixture.ReadText() == DisabledText);
	Result = WriteProjectPreferences(Fixture.Path, Names, true, [] { return true; }, Reload);
	TestTrue(TEXT("Dirty editor state refuses mutation before write or cache reload"), !Result.bSucceeded && !Result.bCommitted && Result.Error.Contains(TEXT("unsaved project settings")) && Reloads == 0);
	TestEqual(TEXT("Dirty admission preserves disk"), Fixture.ReadText(), DisabledText);
	Result = WriteProjectPreferences(Fixture.Path, Names, true, [] { return false; }, Reload);
	TestTrue(TEXT("Changed preference commits and performs one checked reload"), Result.bSucceeded && Result.bChanged && Result.bCommitted && Reloads == 1 && Cached.Plugins[0].bEnabled);
	TestTrue(TEXT("Unrelated plugin preference survives changed write"), Cached.Plugins.Num() == 2 && Cached.Plugins[1].Name == TEXT("OtherPlugin") && !Cached.Plugins[1].bEnabled);
	TestEqual(TEXT("Unrelated project description survives changed write"), Cached.Description, FString(TEXT("Fixture unchanged")));
	Fixture.Save(DisabledText);
	int32 DirtyChecks = 0;
	Result = WriteProjectPreferences(Fixture.Path, Names, true, [&] { return ++DirtyChecks >= 2; }, Reload);
	TestTrue(TEXT("Editor becoming dirty before commit prevents replacement"), !Result.bSucceeded && !Result.bCommitted && Reloads == 1);
	TestEqual(TEXT("Pre-commit dirty check preserves the old file"), Fixture.ReadText(), DisabledText);
	DirtyChecks = 0;
	Result = WriteProjectPreferences(Fixture.Path, Names, true, [&] { return ++DirtyChecks >= 3; }, Reload);
	TestTrue(TEXT("Post-commit dirty state is reported without overwriting editor memory"), !Result.bSucceeded && Result.bCommitted && Reloads == 1 && Result.Error.Contains(TEXT("in-memory descriptor was preserved")));
	Fixture.Save(DisabledText);
	DirtyChecks = 0;
	bool bRemovedPreparedSibling = false;
	Result = WriteProjectPreferences(Fixture.Path, Names, true, [&]
	{
		if (++DirtyChecks == 2)
		{
			// The second admission check runs after preparing and validating the
			// sibling. Remove only this fixture's owned source to force the real
			// OS rename to fail. A delete-then-move implementation loses the target.
			TArray<FString> PreparedFiles;
			IFileManager::Get().FindFiles(PreparedFiles, *(Fixture.Path + TEXT(".neostack-integrations-*.tmp")), true, false);
			if (PreparedFiles.Num() == 1)
			{
				bRemovedPreparedSibling = IFileManager::Get().Delete(*(Fixture.Directory / PreparedFiles[0]), true, false, true);
			}
		}
		return false;
	}, Reload);
	TestTrue(TEXT("Actual replacement failure was injected after temporary validation"), bRemovedPreparedSibling);
	TestTrue(TEXT("Failed platform replacement cannot claim a commit or reload"), !Result.bSucceeded && !Result.bCommitted && Reloads == 1 && Result.Error.Contains(TEXT("previous project file was preserved")));
	TestEqual(TEXT("Failed replacement preserves the original project bytes"), Fixture.ReadText(), DisabledText);
	Fixture.Save(DisabledText);
	Result = WriteProjectPreferences(Fixture.Path, Names, true, [] { return false; }, [&](const FString&) { ++Reloads; return false; });
	TestTrue(TEXT("Reload failure distinguishes committed disk from unavailable cache refresh"), !Result.bSucceeded && Result.bCommitted && Result.Error.Contains(TEXT("saved but could not be reloaded")));
	TestTrue(TEXT("Reload failure does not erase the committed preference"), ReadProjectPreferences(Fixture.Path).Plugins.FindRef(TEXT("FixturePlugin")));
	Fixture.Save(DisabledText);
	TestTrue(TEXT("Read-only fixture established"), FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*Fixture.Path, true));
	const int32 PriorReloads = Reloads;
	Result = WriteProjectPreferences(Fixture.Path, Names, true, [] { return false; }, Reload);
	TestTrue(TEXT("Read-only target refuses changed write"), !Result.bSucceeded && !Result.bCommitted && Reloads == PriorReloads);
	TestEqual(TEXT("Read-only target remains unchanged"), Fixture.ReadText(), DisabledText);
	FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*Fixture.Path, false);
	Fixture.Save(TEXT("{broken}"));
	Result = WriteProjectPreferences(Fixture.Path, Names, true, [] { return false; }, Reload);
	TestTrue(TEXT("Malformed project cannot be repaired by silently overwriting it"), !Result.bSucceeded && !Result.bCommitted && Reloads == PriorReloads);
	TestEqual(TEXT("Malformed write failure preserves source"), Fixture.ReadText(), FString(TEXT("{broken}")));
	TArray<FString> TemporaryFiles;
	IFileManager::Get().FindFiles(TemporaryFiles, *(Fixture.Directory / TEXT("*.tmp")), true, false);
	TestEqual(TEXT("Checked write failures clean up their owned temporary files"), TemporaryFiles.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIntegrationPreferenceProjectionTest, "NeoStack.NativeChat.Settings.IntegrationProjectPreferences.Projection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FIntegrationPreferenceProjectionTest::RunTest(const FString&)
{
	using namespace NeoStackIntegrations;
	using namespace NeoStackNativeChat;
	FNeoStackManagedExtension Extension;
	Extension.bCanToggle = true;
	Extension.bProjectPreferencesKnown = true;
	FNeoStackExtensionDependency Dependency;
	Dependency.Name = TEXT("FixturePlugin"); Dependency.bInstalled = true;
	Dependency.ProjectPreferenceSource = EProjectPreferenceSource::ExplicitReference;
	Extension.Dependencies.Add(Dependency);
	FNeoStackIntegrationRuntimeStatus Runtime;
	Runtime.State = ENeoStackIntegrationState::BackingPluginDisabled;
	auto Controls = ProjectNativeIntegrationControls(Extension, &Runtime);
	TestTrue(TEXT("Known saved disable admits an enable action"), Controls.bCanEditPluginPreferences && Controls.PluginsToEnable.Num() == 1);
	Extension.bEditorProjectDirty = true;
	Extension.Dependencies[0].bHasUnsavedEditorPreference = true;
	Extension.Dependencies[0].bEditorPreferenceEnabled = true;
	Extension.Dependencies[0].EditorPreferenceSource = EProjectPreferenceSource::ExplicitReference;
	Controls = ProjectNativeIntegrationControls(Extension, &Runtime);
	TestTrue(TEXT("Unsaved editor enable stays separate from the saved disk disable"), Controls.Status.ToString().Contains(TEXT("Disabled in project: FixturePlugin.")) && Controls.Status.ToString().Contains(TEXT("Unsaved in editor: FixturePlugin (enabled).")));
	TestTrue(TEXT("Dirty editor blocks plugin writes while leaving independent automatic-use policy available"), !Controls.bCanEditPluginPreferences && Controls.PluginsToEnable.IsEmpty() && Controls.bCanToggle);
	Extension.bEditorProjectDirty = false;
	Extension.Dependencies[0].bHasUnsavedEditorPreference = false;
	Extension.Dependencies[0].ProjectPreferenceSource = EProjectPreferenceSource::PluginDefault;
	Extension.Dependencies[0].bEnabled = true; Extension.bActiveInSession = true;
	Controls = ProjectNativeIntegrationControls(Extension, &Runtime);
	TestTrue(TEXT("Running implicit plugin is not falsely treated as explicitly disabled"), Controls.Status.ToString().StartsWith(TEXT("Active in this session")) && Controls.Status.ToString().Contains(TEXT("not enabled by default")) && !Controls.Status.ToString().Contains(TEXT("Disabled after restart")) && Controls.PluginsToEnable.IsEmpty());
	Extension.bActiveInSession = false; Extension.Dependencies[0].bEnabled = false;
	Extension.Dependencies[0].bEnabledInProject = true;
	Controls = ProjectNativeIntegrationControls(Extension, &Runtime);
	TestTrue(TEXT("Default policy alone does not promise activation or offer a redundant enable"), Controls.Status.ToString().Contains(TEXT("enabled by default")) && !Controls.bRestartPending && Controls.PluginsToEnable.IsEmpty());
	Extension.bProjectPreferencesKnown = false;
	Extension.ProjectPreferencesError = TEXT("Fix the malformed .uproject file, then Refresh.");
	Controls = ProjectNativeIntegrationControls(Extension, &Runtime);
	TestTrue(TEXT("Unreadable preferences remain unknown with recovery guidance"), Controls.Status.ToString().Contains(TEXT("Saved plugin preferences are unknown")) && Controls.Status.ToString().Contains(Extension.ProjectPreferencesError));
	TestTrue(TEXT("Unknown preferences never silently reuse stale defaults as saved facts"), !Controls.Status.ToString().Contains(TEXT("Uses plugin defaults")) && !Controls.bCanEditPluginPreferences && !Controls.bRestartPending && Controls.PluginsToEnable.IsEmpty());
	return true;
}
#endif
