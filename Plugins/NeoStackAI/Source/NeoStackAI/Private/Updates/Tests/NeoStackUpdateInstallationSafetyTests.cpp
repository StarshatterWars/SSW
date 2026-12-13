#include "Updates/NeoStackCoreUpdater.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoStackUpdateInstallationSafety,
    "NeoStack.NativeChat.Updates.InstallationSafety",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNeoStackUpdateInstallationSafety::RunTest(const FString&)
{
    const FString Root = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(),
        TEXT("Automation/UpdateInstallationSafety"), FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    const FString Target = FPaths::Combine(Root, TEXT("NeoStackAI"));
    IFileManager::Get().MakeDirectory(*Target, true);
    FFileHelper::SaveStringToFile(TEXT("{\"Version\":1}"), *FPaths::Combine(Target, TEXT("NeoStackAI.uplugin")));
    FString Error;
#if PLATFORM_WINDOWS || PLATFORM_MAC
    TestTrue(TEXT("Physical installed copy is allowed"), FNeoStackCoreUpdater::ValidateInstallation(Target, Root, Error));
#else
    TestFalse(TEXT("Unverified platforms use explicit manual installation"), FNeoStackCoreUpdater::ValidateInstallation(Target, Root, Error));
#endif
    TestFalse(TEXT("Parent mismatch cannot redirect replacement"), FNeoStackCoreUpdater::ValidateInstallation(Target, FPaths::GetPath(Root), Error));
    TestFalse(TEXT("An arbitrary folder is not an installed plugin"), FNeoStackCoreUpdater::ValidateInstallation(Root, FPaths::GetPath(Root), Error));
    TestFalse(TEXT("Missing descriptor cannot be replaced"), FNeoStackCoreUpdater::ValidateInstallation(FPaths::Combine(Root, TEXT("missing/NeoStackAI")), FPaths::Combine(Root, TEXT("missing")), Error));
    TestTrue(TEXT("Validation leaves original descriptor untouched"), FPaths::FileExists(FPaths::Combine(Target, TEXT("NeoStackAI.uplugin"))));

    // A Fab install: the launcher names the folder after the listing, not the plugin.
    const FString Engine = FPaths::Combine(Root, TEXT("Engine"));
    const FString Marketplace = FPaths::Combine(Engine, TEXT("Plugins/Marketplace"));
    const FString FabTarget = FPaths::Combine(Marketplace, TEXT("NeoStac1a2b3c4d5e6fV4"));
    IFileManager::Get().MakeDirectory(*FabTarget, true);
    FFileHelper::SaveStringToFile(TEXT("{\"Version\":1}"), *FPaths::Combine(FabTarget, TEXT("NeoStackAI.uplugin")));
    TestFalse(TEXT("A renamed folder needs an engine that owns it"), FNeoStackCoreUpdater::ValidateInstallation(FabTarget, Marketplace, Error));
    FFileHelper::SaveStringToFile(TEXT("{}"), *FPaths::Combine(Engine, TEXT("Build/Build.version")));
#if PLATFORM_WINDOWS || PLATFORM_MAC
    TestTrue(TEXT("A launcher install under Engine/Plugins/Marketplace is allowed"), FNeoStackCoreUpdater::ValidateInstallation(FabTarget, Marketplace, Error));
#endif
    const FString ProjectRenamed = FPaths::Combine(Root, TEXT("Plugins/NeoStac1a2b3c4d5e6fV4"));
    IFileManager::Get().MakeDirectory(*ProjectRenamed, true);
    FFileHelper::SaveStringToFile(TEXT("{\"Version\":1}"), *FPaths::Combine(ProjectRenamed, TEXT("NeoStackAI.uplugin")));
    TestFalse(TEXT("A renamed folder outside the launcher layout is refused"), FNeoStackCoreUpdater::ValidateInstallation(ProjectRenamed, FPaths::GetPath(ProjectRenamed), Error));
    const FString OtherPlugin = FPaths::Combine(Marketplace, TEXT("Other0000000000V1"));
    IFileManager::Get().MakeDirectory(*OtherPlugin, true);
    TestFalse(TEXT("Another Marketplace plugin is never a target"), FNeoStackCoreUpdater::ValidateInstallation(OtherPlugin, Marketplace, Error));
    // Leave the unique fixture directory in place; no recursive cleanup is needed.
    return true;
}
#endif
