// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"

class FJsonObject;
class SWidget;
namespace NeoStackNativeChat
{
struct FNativeProjectLinkContext
{
	FString UserId, OrganizationId, DeviceId, WorkspaceId;
	bool bSignedIn = false, bOffline = false;
	bool IsAvailable() const;
	bool Matches(const FNativeProjectLinkContext& Other) const;
};
struct FNativeAccountProject { FString Id, Name; };
struct FNativeProjectCatalog
{
	TArray<TSharedPtr<FNativeAccountProject>> Projects;
	FString CurrentProjectId;
	bool bWorkspaceRegistered = false;
};
bool ParseNativeProjectCatalog(const TSharedPtr<FJsonObject>& Body, const FNativeProjectLinkContext& Context,
	FNativeProjectCatalog& Out, FString& Error);
/** The live link context (auth, org, device, workspace) the settings panel and
 *  the neostack_account tool both use, so they can never disagree. */
FNativeProjectLinkContext ReadNativeProjectLinkContext();

struct FNativeProjectLinkTransport
{
	using FCatalogDone = TFunction<void(bool, TSharedPtr<FJsonObject>, const FString&)>;
	using FLinkDone = TFunction<void(bool, const FString&)>;
	TFunction<FNativeProjectLinkContext()> ReadContext;
	TFunction<void(FCatalogDone)> Fetch;
	TFunction<void(const FString&, TFunction<bool()>, FLinkDone)> Link;
};
enum class ENativeProjectLinkStage : uint8 { Idle, Loading, Checking, Linking, Verifying };
struct FNativeProjectLinkState
{
	FNativeProjectCatalog Catalog;
	FString Selection; FText Status;
	ENativeProjectLinkStage Stage = ENativeProjectLinkStage::Idle;
	bool bHasSnapshot = false, bCurrentSnapshot = false, bUnconfirmed = false;
	bool IsPending() const { return Stage != ENativeProjectLinkStage::Idle; }
};

// All callbacks run on the game thread. This model owns neither credentials nor
// HTTP requests. The gateway owns those through completion/shutdown; weak model
// callbacks and dispatch eligibility reject results after a page closes.
class FNativeAccountProjects final : public TSharedFromThis<FNativeAccountProjects>
{
public:
	explicit FNativeAccountProjects(FNativeProjectLinkTransport InTransport);
	bool ObserveContext();
	bool Reload();
	bool Select(const FString& ProjectId);
	bool ApplySelection();
	bool CanApply() const;
	bool IsAvailable() const;
	void Timeout();
	void Shutdown();
	const FNativeProjectLinkState& GetState() const { return State; }
	FSimpleMulticastDelegate OnChanged;
private:
	bool IsCurrent(uint64 Ticket) const;
	void Fetch(ENativeProjectLinkStage Stage);
	void OnCatalog(uint64 Ticket, bool bOk, TSharedPtr<FJsonObject> Body, const FString& Error);
	void BeginLink();
	void Fail(FText Error, bool bUnconfirmed);
	FNativeProjectLinkTransport Transport;
	FNativeProjectLinkContext Context;
	FNativeProjectLinkState State;
	FString RequestedProjectId;
	uint64 Generation = 0;
	bool bClosed = false;
};

TSharedRef<SWidget> BuildNativeAccountProjectLinking(TFunction<void(TSharedRef<SWidget>)> AddDetails = {});
void RefreshNativeAccountProjectLinking(const TSharedRef<SWidget>& Widget);
void ShutdownNativeAccountProjectLinking(const TSharedRef<SWidget>& Widget);
#if WITH_DEV_AUTOMATION_TESTS
TSharedRef<SWidget> BuildNativeAccountProjectLinkingForTest(TSharedRef<FNativeAccountProjects> Model);
bool NativeAccountProjectLinkingHasTimerForTest(const TSharedRef<SWidget>& Widget);
#endif
}
