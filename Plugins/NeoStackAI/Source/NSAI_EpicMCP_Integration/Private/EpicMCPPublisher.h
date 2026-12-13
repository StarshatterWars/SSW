// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Publishes NeoStack tools into Epic's MCP server (IModelContextProtocolModule::AddTool)
// and keeps them alive across ModelContextProtocol.RefreshTools.

#pragma once

#ifndef WITH_NSAI_EPICMCP_INTEGRATION
#define WITH_NSAI_EPICMCP_INTEGRATION 0
#endif
#if WITH_NSAI_EPICMCP_INTEGRATION

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "IModelContextProtocolTool.h"
#include "Misc/Optional.h"
#include "Tools/NeoStackToolRegistry.h"

struct IModelContextProtocolResourceProvider;

/**
 * One NeoStack surface exposed as an Epic MCP tool. Two flavours:
 *  - registry adapter: RunAsync dispatches FNeoStackToolRegistry::Execute(RegistryToolName)
 *    so the call queues behind NeoStack's own MCP calls and inherits SEH/transaction wrapping,
 *    audit log and telemetry; OnComplete arrives on the game thread as Epic's server requires.
 *  - native: a game-thread lambda returning a complete MCP result (help, skills, integrations, status).
 */
class FNSAIPublishedTool final : public IModelContextProtocolTool
{
public:
	using FNativeRun = TFunction<FModelContextProtocolToolResult(const TSharedPtr<FJsonObject>& Params)>;

	static TSharedRef<FNSAIPublishedTool> MakeRegistryAdapter(
		const FString& SourceKey,
		const FString& PublishedName,
		const FString& RegistryToolName,
		const FString& Description,
		TSharedPtr<FJsonObject> InputSchema);

	static TSharedRef<FNSAIPublishedTool> MakeNative(
		const FString& SourceKey,
		const FString& PublishedName,
		const FString& Description,
		TSharedPtr<FJsonObject> InputSchema,
		TSharedPtr<FJsonObject> OutputSchema,
		FNativeRun Run);

	//~ IModelContextProtocolTool
	virtual FString GetName() const override { return Name; }
	virtual FString GetDescription() const override { return Description; }
	virtual TSharedPtr<FJsonObject> GetInputJsonSchema() const override;
	virtual TSharedPtr<FJsonObject> GetOutputJsonSchema() const override { return OutputSchema; }
	virtual void RunAsync(const FModelContextProtocolToolRequestId& RequestId, const TSharedPtr<FJsonObject>& Params, const FResultCallback& OnComplete) override;
	virtual void CancelAsync(const FModelContextProtocolToolRequestId& RequestId) override;
	//~ End IModelContextProtocolTool

	/** Settings key this tool was published from ("execute_script", "help", ...). */
	const FString& GetSourceKey() const { return SourceKey; }
	bool IsRegistryAdapter() const { return !RegistryToolName.IsEmpty(); }

private:
	FString SourceKey;
	FString Name;
	FString Description;
	FString RegistryToolName;
	TSharedPtr<FJsonObject> InputSchema;
	TSharedPtr<FJsonObject> OutputSchema;
	FNativeRun NativeRun;

	/** Request-id key -> registry handle, for CancelAsync. Game thread only. */
	TMap<FString, FNeoStackToolHandle> InFlight;
};

struct FEpicMCPPublishRejection
{
	FString Name;
	FString Reason;
};

/**
 * Owns the published tools and the skill resource provider. Session overrides let tests and
 * operators toggle publication without touching config; the configured default stays off.
 */
class FEpicMCPPublisher
{
public:
	static FEpicMCPPublisher& Get();

	/** Bind OnRefreshTools and apply the configured publication once. Safe to call more than once. */
	void Initialize();
	/** Unpublish everything, remove the resource provider and unbind delegates. */
	void Shutdown();
	/** True once the configured publication has been applied (requires Epic's module). */
	bool IsInitialized() const { return bInitialized; }

	/**
	 * Publish exactly the given source keys; an empty list publishes nothing (so callers can
	 * register the resource provider alone). Binds OnRefreshTools if needed so the tools
	 * survive ModelContextProtocol.RefreshTools even when Publish runs before Initialize.
	 * Returns the names that were added; names already published or rejected by Epic land in
	 * OutRejected with a reason.
	 */
	TArray<FString> Publish(const TArray<FString>& SourceKeys, TArray<FEpicMCPPublishRejection>& OutRejected);
	/** Publish the configured PublishedTools list (settings page). */
	TArray<FString> PublishConfigured(TArray<FEpicMCPPublishRejection>& OutRejected);
	/** Remove every published tool from Epic's module. Returns the count removed. */
	int32 Unpublish();

	bool IsPublished(const FString& PublishedName) const;
	bool OwnsToolName(const FString& ToolName) const { return IsPublished(ToolName); }
	TArray<FString> GetPublishedNames() const;
	int32 GetPublishedCount() const { return Published.Num(); }

	/** Register / remove the read-only neostack://skills provider. */
	bool RegisterSkillResourceProvider();
	bool UnregisterSkillResourceProvider();
	bool IsSkillResourceProviderRegistered() const { return SkillProvider.IsValid(); }

	/** Source keys this publisher knows how to build. */
	static TArray<FString> GetKnownSourceKeys();
	/** Published tool name for a source key ("execute_script" -> "neostack_execute_script"). */
	static FString PublishedNameForKey(const FString& SourceKey);

	/** Session-only override of the configured opt-in (tests, epic_mcp('publish')). */
	void SetSessionPublishOverride(TOptional<bool> Override) { SessionPublishOverride = Override; }
	bool IsPublishEnabled() const;

private:
	FEpicMCPPublisher() = default;

	TSharedPtr<FNSAIPublishedTool> BuildTool(const FString& SourceKey, FString& OutError) const;
	/** Bind OnRefreshTools once Epic's module exists. Returns false when it is not loaded. */
	bool EnsureRefreshBinding();
	void HandleRefreshTools();
	void BroadcastListChanged() const;

	bool bInitialized = false;
	FDelegateHandle RefreshHandle;
	TOptional<bool> SessionPublishOverride;
	TArray<TSharedRef<FNSAIPublishedTool>> Published;
	TSharedPtr<IModelContextProtocolResourceProvider> SkillProvider;
};

#endif // WITH_NSAI_EPICMCP_INTEGRATION
