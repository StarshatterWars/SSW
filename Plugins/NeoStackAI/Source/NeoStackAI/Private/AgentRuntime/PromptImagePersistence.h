// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "ACPTypes.h"
#include "NativeChat/NativeChatBackgroundJobs.h"
#include "Containers/Ticker.h"
class FACPSessionManager;
class FNeoStackChatStore;
class IImageWrapperModule;

namespace NeoStackPromptImages
{
class FPersistence
{
public:
	FPersistence(FACPSessionManager& InManager, FNeoStackChatStore& InStore, IImageWrapperModule& InImages, FString InRoot);
	~FPersistence();
	// Called with canonical session ownership held. Bytes are shared, never copied.
	TSharedPtr<FACPImageSidecarPublication, ESPMode::ThreadSafe> Queue(const FString& SessionId, int32 MessageIndex,
		const FGuid& MessageId, const FACPToolResultImage& Image, EACPUserImageSaveState* OutState = nullptr, int32 PartIndex = 0);
	// Shares the same worker/capacity with sidecar writes. The JSON pin stays in
	// the GT pending record until drain/join; no default shared refcounts cross threads.
	bool QueueAssistantCapture(const FACPAssistantImageIdentity& Identity, const FACPAssistantImageSource& Source,
		const TSharedRef<TAtomic<bool>, ESPMode::ThreadSafe>& Eligibility);
	void Shutdown();
	bool Poll(float);
#if WITH_DEV_AUTOMATION_TESTS
	int32 PendingForTest() const { return Pending.Num() + Captures.Num(); }
	TFunction<void(const NeoStackNativeChat::FBackgroundJobCancellation&)> BeforeCommitForTest;
#endif
private:
	struct FPending
	{
		FString SessionId; int32 MessageIndex = INDEX_NONE, PartIndex = 0; FGuid MessageId, AttachmentId;
		TSharedPtr<FACPImageSidecarPublication, ESPMode::ThreadSafe> Publication;
		TFuture<TOptional<bool>> Future;
	};
	struct FCapture
	{
		FACPAssistantImageIdentity Identity;
		TSharedPtr<FJsonValue> SourcePin;
		TSharedPtr<TAtomic<bool>, ESPMode::ThreadSafe> Eligibility;
		TFuture<TOptional<FACPToolResultImage>> Future;
	};
	TArray<FCapture> Captures;
	FACPSessionManager& Manager;
	FNeoStackChatStore& Store;
	IImageWrapperModule& Images;
	FString Root;
	NeoStackNativeChat::FNativeChatBackgroundJobs Jobs;
	NeoStackNativeChat::FBackgroundJobScope Scope;
	TArray<FPending> Pending;
	FTSTicker::FDelegateHandle Ticker;
	bool bStopped = false;
};
TSharedPtr<FACPImageSidecarPublication, ESPMode::ThreadSafe> QueuePersistence(const FString& SessionId, int32 MessageIndex,
	const FGuid& MessageId, const FACPToolResultImage& Image, EACPUserImageSaveState* OutState = nullptr, int32 PartIndex = 0);
bool QueueAssistantCapture(const FACPAssistantImageIdentity& Identity, const FACPAssistantImageSource& Source,
	const TSharedRef<TAtomic<bool>, ESPMode::ThreadSafe>& Eligibility);
void ShutdownPersistence();
/** GT shutdown pump: consumes accepted work without creating a service or cancelling it. */
bool PollPersistence();
}
