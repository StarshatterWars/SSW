// Copyright 2025 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ACPTypes.h"

class AActor;
class UEdGraphNode;
class UBlueprint;
class UTexture2D;
struct FACPClipboardImageCapture;
struct FAttachmentPreparationResult;
class FAttachmentPreparationCancellation;

/** Bounded metadata only. No UObject or serialized asset contents are retained. */
struct FACPAssetReference
{
	FString AssetPath;
	FString DisplayName;
	FString ClassName;
	FString ClassPath;
};

DECLARE_MULTICAST_DELEGATE_OneParam(FOnAttachmentsChanged, const FString& /* SessionId */);
DECLARE_MULTICAST_DELEGATE_TwoParams(FOnAttachmentRejected, const FString& /* SessionId */, const FString& /* Message */);

/**
 * Singleton manager for context attachments.
 * Stores attachments selected from Blueprint nodes, Content Browser, or file picker.
 * Attachments are cleared after being sent with a prompt.
 */
class NEOSTACKAI_API FACPAttachmentManager
{
public:
	/** Get the singleton instance */
	static FACPAttachmentManager& Get();

	/** Add a text reference without loading or inspecting the asset. */
	bool AddAssetReference(const FString& SessionId, const FACPAssetReference& Reference);

	/**
	 * Add any UObject as context.
	 * Serializes the object's class, path, and editable properties.
	 * For Actors and Blueprints, prefer AddActorContext() and AddBlueprintAsset().
	 */
	void AddObjectContext(const FString& SessionId, const UObject* Object);

	/**
	 * Add an Actor from the level as context.
	 * Serializes the actor's class, transform, components, and key properties.
	 */
	void AddActorContext(const FString& SessionId, const AActor* Actor);

	/**
	 * Add a node from a Blueprint graph as context.
	 * Serializes the node with full detail including pins and connections.
	 */
	void AddNodeFromGraph(const FString& SessionId, const UEdGraphNode* Node);

	/**
	 * Add a Blueprint asset as context.
	 * Serializes the blueprint structure overview.
	 */
	void AddBlueprintAsset(const FString& SessionId, const UBlueprint* Blueprint);

	/**
	 * Add an image from a file path.
	 * Loads and encodes the image as base64.
	 */
	void AddImageFromFile(const FString& SessionId, const FString& FilePath);

	/**
	 * Add a generic file attachment from disk (pdf/txt/json/etc.).
	 * Extracts text when possible for prompt context.
	 */
	void AddFileFromPath(const FString& SessionId, const FString& FilePath);

	/**
	 * Add a generic file attachment from encoded bytes (JS drag-drop path).
	 * Extracts text when possible for prompt context.
	 */
	void AddFileFromEncodedData(const FString& SessionId, const TArray<uint8>& EncodedData, const FString& MimeType, const FString& DisplayName);

	/**
	 * Add an image from a Texture2D asset.
	 * Encodes the texture as base64.
	 */
	void AddImageFromTexture(const FString& SessionId, const UTexture2D* Texture);

	/**
	 * Add an image from raw BGRA pixel data (e.g. from clipboard on Windows).
	 * Encodes to PNG internally via FImageUtils::PNGCompressImageArray().
	 */
	void AddImageFromRawData(const FString& SessionId, const TArray<FColor>& PixelData, int32 Width, int32 Height, const FString& DisplayName = TEXT("Pasted Image"));

	/**
	 * Add an image from already-encoded PNG/JPEG data (e.g. from clipboard on macOS).
	 * Skips re-encoding — goes straight to base64.
	 */
	void AddImageFromEncodedData(const FString& SessionId, const TArray<uint8>& EncodedData, const FString& MimeType, int32 Width, int32 Height, const FString& DisplayName = TEXT("Pasted Image"));

	/** Queue disk/clipboard ingestion on a worker; completion is applied on the game thread. */
	bool QueueImageFromFile(const FString& SessionId, const FString& FilePath);
	bool QueueFileFromPath(const FString& SessionId, const FString& FilePath);
	bool QueueImageFromRawData(const FString& SessionId, TArray<FColor> PixelData, int32 Width, int32 Height, const FString& DisplayName = TEXT("Pasted Image"));
	bool QueueImageFromEncodedData(const FString& SessionId, TArray<uint8> EncodedData, const FString& DisplayName = TEXT("Pasted Image"));
	bool QueueCapturedClipboardImage(const FString& SessionId, FACPClipboardImageCapture&& Capture, const FString& DisplayName = TEXT("Pasted Image"));

	/** Stop admission, cancel queued preparation and join its callable/result
	 * destruction before ImageWrapper and this module can unload. GT only. */
	void Shutdown();
#if WITH_DEV_AUTOMATION_TESTS
	/** Controlled plain-data work through the real ownership/admission path. */
	bool QueuePreparationForTest(const FString& SessionId, int64 InputBytes,
		TFunctionRef<TUniqueFunction<FAttachmentPreparationResult(const FAttachmentPreparationCancellation&)>()> Factory);
	bool PrepareSynchronousAttachmentForTest(const FString& SessionId, TFunctionRef<FACPContextAttachment()> Prepare);
#endif

	/**
	 * Remove an attachment by its ID.
	 */
	void RemoveAttachment(const FString& SessionId, const FGuid& AttachmentId);
	void RemoveAttachments(const FString& SessionId, const TArray<FGuid>& AttachmentIds);
	void RestoreAttachments(const FString& SessionId, const TArray<FACPContextAttachment>& Attachments);

	/**
	 * Clear all attachments.
	 */
	void ClearAllAttachments(const FString& SessionId);

	/**
	 * Get the current list of attachments.
	 */
	const TArray<FACPContextAttachment>& GetAttachments(const FString& SessionId) const;

	/**
	 * Get the number of current attachments.
	 */
	int32 GetAttachmentCount(const FString& SessionId) const { return GetAttachments(SessionId).Num(); }

	/**
	 * Check if there are any attachments.
	 */
	bool HasAttachments(const FString& SessionId) const { return GetAttachmentCount(SessionId) > 0; }

	/** Worker ingestion reservations still awaiting game-thread completion. Game thread only. */
	int32 GetPendingAttachmentCount(const FString& SessionId) const { return PendingAttachmentAddsBySession.FindRef(SessionId); }
	bool HasPendingAttachments(const FString& SessionId) const { return GetPendingAttachmentCount(SessionId) > 0; }

	/**
	 * Check if there are any image attachments with base64 data.
	 * Used to determine if image capability should be enabled.
	 */
	bool HasImageAttachments(const FString& SessionId) const;

	/**
	 * Serialize all attachments for inclusion in a prompt.
	 * Returns an array of JSON content blocks.
	 */
	TArray<TSharedPtr<FJsonValue>> SerializeForPrompt(const FString& SessionId) const;
	static TArray<TSharedPtr<FJsonValue>> SerializeForPrompt(const TArray<FACPContextAttachment>& Attachments);

	/**
	 * Serialize all attachments as a markdown string for text-only APIs.
	 */
	FString SerializeAsMarkdown(const FString& SessionId) const;
	static FString SerializeAsMarkdown(const TArray<FACPContextAttachment>& Attachments);

	/** Delegate broadcast when attachments or their pending preparation count change. */
	FOnAttachmentsChanged OnAttachmentsChanged;
	FOnAttachmentRejected OnAttachmentRejected;

private:
	friend class FNativeChatPendingAttachmentTest;
	friend class FAttachmentManagerOwnershipTest;
	friend class FAttachmentCapacityTest;
	friend class FAttachmentReferenceSerializationTest;
	FACPAttachmentManager();
	~FACPAttachmentManager();

	// Non-copyable
	FACPAttachmentManager(const FACPAttachmentManager&) = delete;
	FACPAttachmentManager& operator=(const FACPAttachmentManager&) = delete;

	/** Per-session attachment lists. Sessions are isolated even when shown side-by-side. */
	TMap<FString, TArray<FACPContextAttachment>> AttachmentsBySession;
	TMap<FString, int32> PendingAttachmentAddsBySession;
	TMap<FString, uint64> AttachmentQueueGenerationBySession;
	uint64 NextAttachmentQueueGeneration = 0;

	struct FSynchronousAttachmentScope;
	bool ReserveQueuedAttachment(const FString& SessionId, uint64& OutGeneration, bool bNotify = true);
	bool ReleaseAttachmentReservation(const FString& SessionId, uint64 Generation);
	bool FinishQueuedAttachment(const FString& SessionId, uint64 Generation, TSharedPtr<FACPContextAttachment> Attachment, const FString& Error = FString());
	bool QueuePreparation(const FString& SessionId, int64 InputBytes,
		TFunctionRef<TUniqueFunction<FAttachmentPreparationResult(const FAttachmentPreparationCancellation&)>()> Factory);
	bool PollPreparation(float DeltaTime);
#if WITH_DEV_AUTOMATION_TESTS
	bool DrainPreparationForTest();
	bool HasPreparationTickerForTest() const;
#endif
	struct FQueueState;
	TSharedPtr<FQueueState> QueueState;
	bool bShuttingDown = false;

	/** Broadcast that attachments changed */
	void BroadcastChange(const FString& SessionId);
};
