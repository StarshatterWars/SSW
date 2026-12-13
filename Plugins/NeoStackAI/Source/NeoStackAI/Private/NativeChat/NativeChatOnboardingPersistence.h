// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "NativeChat/NativeChatOnboarding.h"

namespace NeoStackNativeChat
{
namespace OnboardingIntentStorage
{
constexpr int32 MaxRecordBytes = 24 * 1024;
struct FContext { FString ProjectDirectory, UserDirectory; };
enum class EResult : uint8 { Missing, Loaded, Saved, Conflict, Unavailable };
struct FResult
{
	EResult State = EResult::Unavailable;
	FString CanonicalProject;
	// Opaque digest of all observed record bytes, not just its serialized GUID.
	FString Revision;
	TOptional<FNativeOnboardingResume> Intent;
};
// Worker-only IO; the record is a strict flat, versioned format, not a config
// overlay. Project text is canonical UTF-8/base64; all other values are enums.
bool Encode(const FString& CanonicalProject, const FString& Revision, const FNativeOnboardingResume& Intent, FString& Out);
bool Decode(const FString& Text, const FString& CanonicalProject, FNativeOnboardingResume& Out, FString& Revision);
FResult Read(const FContext& Context);
FResult Write(const FContext& Context, const FString& ExpectedProject, const FString& ExpectedRevision, const FNativeOnboardingResume& Intent);
}

// One bounded serial worker and up to sixteen weak journey bindings. Only
// deliberate model intent events save; readiness events and panel teardown do
// not. Shutdown drains accepted intent before joining the owned worker.
class FNativeOnboardingPersistence : public TSharedFromThis<FNativeOnboardingPersistence>
{
public:
	static TSharedRef<FNativeOnboardingPersistence> Create(const NeoStackClientReadiness::FKey& Project, FString UserDirectory);
	~FNativeOnboardingPersistence();
	TSharedRef<FNativeOnboardingJourney> Open();
	void Shutdown();
private:
	friend struct FNativeOnboardingPersistenceTest;
	struct FImpl;
	FNativeOnboardingPersistence(const NeoStackClientReadiness::FKey& Project, FString UserDirectory);
	void Changed(uint64 Binding, const FNativeOnboardingResume& Intent);
	void Kick();
	bool Poll(float);
	void Complete(bool bPublish);
	void Notice(const FText& Text);
	TUniquePtr<FImpl> Impl;
};

// Production factories only. Explicit CreateNativeOnboardingJourney stays pure
// for fixtures and callers that intentionally want a temporary journey.
TSharedRef<FNativeOnboardingJourney> OpenPersistentNativeOnboardingJourney();
void ShutdownNativeOnboardingPersistence();
#if WITH_DEV_AUTOMATION_TESTS
struct FNativeOnboardingPersistenceTest
{
	// Holds only the next read before the actual bounded storage operation.
	static void BeforeRead(const TSharedRef<FNativeOnboardingPersistence>& Store, TFunction<void()> Hook);
	static bool Busy(const TSharedRef<FNativeOnboardingPersistence>& Store);
	static void Poll(const TSharedRef<FNativeOnboardingPersistence>& Store);
};
#endif
}
