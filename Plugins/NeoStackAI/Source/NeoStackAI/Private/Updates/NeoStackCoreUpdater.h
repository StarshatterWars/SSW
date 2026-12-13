#pragma once
#include "CoreMinimal.h"

struct FNeoStackCoreUpdatePayload
{
    FString TargetPluginDir;
    FString ZipPath;
    FString PluginParentDir;
    FString LatestVersion;
    FString ExpectedSha256;
    FString ScriptDirectory;
};

class FNeoStackCoreUpdater
{
public:
    /** Prepares a bounded helper, then requests the normal save/veto-aware editor
     * close only after the helper reports ready. No installation mutation occurs
     * until OnShutdownPostPackagesSaved AND the exact owning process has exited. */
    static bool WriteAndLaunch(const FNeoStackCoreUpdatePayload& Payload, FString& OutError,
        TFunction<void(const FString&)> OnStopped = {});
    /** Release module-owned observers; unconfirmed attempts are canceled. */
    static void Shutdown();
    /** The in-process install used on Mac: stages and verifies the release on
     * a worker, requests the same save/veto-aware close, and swaps the plugin
     * directory during shutdown. Compiled everywhere, called on Mac. */
    static bool LaunchInPlace(const FNeoStackCoreUpdatePayload& Payload, const FString& Platform, FString& OutError,
        TFunction<void(const FString&)> OnStopped = {});
    /** Where an in-process install leaves its outcome for the next launch. */
    static FString LastInstallResultPath(const FString& ScriptDirectory);
    /** Pure filesystem validation, also used by tests. */
    static bool ValidateInstallation(const FString& Target, const FString& Parent, FString& OutError);
};
