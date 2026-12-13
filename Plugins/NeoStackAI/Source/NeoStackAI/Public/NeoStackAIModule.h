// Copyright 2025 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"
#include "ContentBrowserDelegates.h"

NEOSTACKAI_API DECLARE_LOG_CATEGORY_EXTERN(LogNeoStackAI, Log, All);

/** Plugin build fingerprint — used for crash reports and telemetry correlation.
 *  Format: (major << 24) | (minor << 16) | (patch << 8) | revision */
constexpr uint32 NSAI_BUILD_FINGERPRINT = (1 << 24) | (0 << 16) | (0 << 8) | 0x42;

class FToolBarBuilder;
class FMenuBuilder;
struct FAssetData;

/** State machine for the auto-update process */
enum class EPluginUpdateState : uint8
{
	None,               // No update activity
	Checking,           // HTTP request in flight to check version
	UpdateAvailable,    // Update found, waiting for user action
	Downloading,        // Zip file downloading from signed URL
	Downloaded,         // Zip saved to disk, ready to install
	Installing,         // Updater script launched, waiting for editor close
	Failed              // Something went wrong (see ErrorMessage)
};

/** Cached result of the plugin version check + download/install state */
struct NEOSTACKAI_API FPluginUpdateInfo
{
	bool bUpdateAvailable = false;
	bool bDownloadAvailable = false;  // Server has a file for this engine+platform
	FString LatestVersion;
	FString Changelog;
	bool bChecked = false;
	bool bDismissed = false;

	// Download/install state
	EPluginUpdateState State = EPluginUpdateState::None;
	FString DownloadUrl;        // Stable gateway download route (public)
	FString FileName;
	int64 FileSize = 0;
	FString Checksum;           // SHA-256 from server
	FString DownloadedVersion;  // Version string from download response
	FString DownloadedZipPath;  // Local path after download completes
	float DownloadProgress = 0.0f; // 0.0 to 1.0
	FString ErrorMessage;

};

class FNeoStackAuthManager;

class FNeoStackAIModule : public IModuleInterface
{
public:
	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	/** Clerk PKCE auth + gateway transport. Initialized during
	 *  StartupModule; safe to call any time after (lazily constructed). */
	static NEOSTACKAI_API FNeoStackAuthManager& GetAuthManager();

	/** Opens the Agent Chat window */
	void OpenAgentChatWindow();

	/** Access the cached update check result (populated async after startup) */
	static const FPluginUpdateInfo& GetUpdateInfo() { return CachedUpdateInfo; }
	static FPluginUpdateInfo& GetUpdateInfoMutable() { return CachedUpdateInfo; }

	/** Installed version, straight off the .uplugin descriptor — the exact
	 *  string the update check sends as `current`, so the panel and the
	 *  server can never disagree about what "installed" means. */
	static NEOSTACKAI_API FString GetCurrentPluginVersion();

	/** Fire async HTTP request to check for plugin updates.
	 *  `bManual` = the user pressed the button, so run even when the
	 *  automatic-startup-check preference is off. */
	static void CheckForPluginUpdate(bool bManual = false);

	/** Download the update zip from the gateway release feed (sha256-verified) */
	static void DownloadUpdate();

	/** Generate and launch the platform-specific updater script */
	static void InstallUpdate();

	/** Directory where update zips are cached */
	static FString GetUpdateCacheDir();

	/** Project-local runtime discovery file for external IDE ACP integrations */
	static FString GetProjectDiscoveryFilePath();
	/** Immutable for this loaded editor module; shared by discovery and live MCP receipts. */
	const FString& GetProjectDiscoveryInstanceId() const { return ProjectDiscoveryInstanceId; }

private:
	void RegisterMenus();
	void RegisterStatusBarIntegration();
	void UnregisterStatusBarIntegration();
	void RegisterNodeContextMenuExtension();
	void RegisterContentBrowserExtension();

	/** Content Browser menu extender for Blueprint assets */
	TSharedRef<FExtender> OnExtendContentBrowserAssetMenu(const TArray<FAssetData>& SelectedAssets);

	TSharedPtr<class FUICommandList> PluginCommands;

	/** Handle for Content Browser menu extender (for cleanup) */
	FDelegateHandle ContentBrowserExtenderHandle;

	static const FName EpicAIAssistantTabName;
	static FPluginUpdateInfo CachedUpdateInfo;

	/** Status bar panel drawer integration ("Ask AI" / "NeoStack"). */
	FDelegateHandle StatusBarPanelDrawerSummonHandle;
	bool bRegisteredEpicAIAssistantTabOverride = false;
	/** Sign-in → NeoStack Cloud model re-discovery (transition-guarded) */
	FDelegateHandle ModelRegistryAuthRefreshHandle;
	bool bModelRegistryWasSignedIn = false;

	/** Project-local runtime discovery for external IDE integrations */
	void WriteProjectDiscoveryFile();
	void RemoveProjectDiscoveryFile();
	FTSTicker::FDelegateHandle ProjectDiscoveryTickerHandle;
	FString ProjectDiscoveryInstanceId;
	FDateTime ProjectDiscoveryStartedAt;
};
