// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "EditorSubsystem.h"
#include "ProjectIndexTypes.h"
#include "Templates/PimplPtr.h"
#include "ProjectIndexManager.generated.h"

// Operations belong to the subsystem. Workers own immutable plain data and
// never wait for a game-thread callback; settings pages only subscribe.
UCLASS()
class NEOSTACKAI_API UProjectIndexManager : public UEditorSubsystem
{
	GENERATED_BODY()
public:
	UProjectIndexManager();
	virtual ~UProjectIndexManager() override;
	static UProjectIndexManager& Get();
	using FIndexScope = NeoStackProjectIndex::FScope;
	using FIndexingSettings = NeoStackProjectIndex::FSettings;
	using FIndexingStatus = NeoStackProjectIndex::FStatus;
	using FScopeBreakdown = NeoStackProjectIndex::FBreakdown;

	NeoStackProjectIndex::FSettingsView GetSettingsView() const;
	FIndexingStatus GetStatus() const;
	// True means admitted, not persisted/completed. Observe OnChanged/status.
	bool ApplySettings(NeoStackProjectIndex::FSettingsEdit Edit, FString& Error);
	bool ReloadSettings(FString& Error);
	bool RequestBuild(FString& Error);
	bool RequestCancel(FString& Error);
	bool RequestClear(FString& Error);
	FSimpleMulticastDelegate OnChanged;

	// Existing bridge compatibility. Native controls use checked operations.
	FString GetSettingsJson() const;
	FString GetStatusJson() const;
	void SetProvider(const FString& Provider);
	void SetEndpointUrl(const FString& Url);
	void SetApiKey(const FString& Key);
	void SetModel(const FString& Model);
	void SetDimensions(int32 Dims);
	void SetAutoIndex(bool bEnabled);
	void SetScopeEnabled(const FString& ScopeKey, bool bEnabled);
	void StartIndexing();
	void ClearIndex();
	// Blocking synchronous queries are intentionally not offered; use the
	// asynchronous operations.
	FString Search(const FString& Query, int32 TopK = 10);
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

#if WITH_DEV_AUTOMATION_TESTS
	using FTestEmbeddingCompletion = TFunction<void(FString, bool)>;
	using FTestEmbeddingTransport = TFunction<void(const TArray<FString>&, int32, FTestEmbeddingCompletion)>;
	void InitializeForTest(const FString& OwnedIndexRoot, const FString& SourceProjectRoot);
	void SetEmbeddingTransportForTest(FTestEmbeddingTransport Transport);
	void TickForTest();
	int32 WatcherCountForTest() const;
	void EnableFixtureWatchersForTest();
#endif
private:
	struct FImpl;
	TPimplPtr<FImpl> Impl;
	void StartService(const FString& Root, const FString& ProjectDir, bool bFixture);
	void StopService();
	bool Tick(float Delta);
	void Wake();
	void Changed();
	void Finish(const FString& Error = FString(), bool bCommitted = false, bool bSucceeded = true);
	void StartPreparation();
	void StartEmbeddingBatch();
	void AcceptEmbeddingResponse(const FGuid& Lifetime, uint64 Generation, const FString& Response, bool bSuccess);
	void StartPublication();
	void StartWatcher();
	void StopWatcher();
	void OnWatchedChanges();
	void ApplyLegacy(NeoStackProjectIndex::FSettingsEdit Edit);
};
