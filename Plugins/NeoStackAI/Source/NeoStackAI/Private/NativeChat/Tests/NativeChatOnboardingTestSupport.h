// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatOnboarding.h"
#include "NativeChat/NativeChatOnboardingVerification.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"
namespace NeoStackNativeChat
{
struct FNativeOnboardingProofTestAccess
{
	static FGuid Owner() { return FGuid(0x12345678, 0x12345678, 0x12345678, 0x12345678); }
	static bool Publish(const TSharedRef<FNativeOnboardingJourney>& J, const FNativeOnboardingTarget& T, const NeoStackGuidedCheck::FProof& Proof)
	{
		if (!J->BeginGuidedAttempt(T, Owner(), Proof.ChallengeId, Proof.Operation)) return false;
		NeoStackGuidedCheck::FStatus Status; Status.State = NeoStackGuidedCheck::EState::Succeeded; Status.Proof = MakeShared<NeoStackGuidedCheck::FProof>(Proof);
		return J->ObserveGuidedAttempt(T, Owner(), Proof.ChallengeId, Status);
	}
	static void RetireCurrentOwner(const TSharedRef<FNativeOnboardingJourney>& J) { J->RetireGuidedOwner(J->GuidedOwner); }
};
}
namespace NeoStackNativeChat::OnboardingTests
{
inline NeoStackGuidedCheck::FProof Proof(const FNativeOnboardingTarget& T, NeoStackGuidedCheck::EOperation Operation = NeoStackGuidedCheck::EOperation::VerifyConnection,
	TOptional<NeoStackGuidedCheck::FConnection> Connection = {})
{
	using namespace NeoStackGuidedCheck;
	FProof P; P.ChallengeId = FGuid::NewGuid(); P.RequestId = FGuid::NewGuid(); P.Operation = Operation;
	if (Connection) P.Connection = Connection.GetValue();
	else
	{
		P.Connection.ServerGeneration = FGuid::NewGuid(); P.Connection.EditorInstanceId = FGuid::NewGuid(); P.Connection.ConnectionNonce = FGuid::NewGuid();
		P.Connection.SessionId = FGuid::NewGuid().ToString(EGuidFormats::Digits); P.Connection.CanonicalProject = T.Project.CanonicalProject;
		P.Connection.Family = NativeOnboardingExpectedFamily(T.Route); P.Connection.ClientName = TEXT("owned model fixture"); P.Connection.ClientVersion = TEXT("1");
	}
	P.Checks.LuaVersion = TEXT("Lua 5.4"); P.Checks.bHelpAvailable = P.Checks.bAssetReadAvailable = true;
	P.WorldPackage = P.CurrentLevelPackage = TEXT("/Game/OwnedFixtureLevel");
	return P;
}
inline NeoStackClientReadiness::FKey Key()
{
	NeoStackClientReadiness::FKey K; K.Environment = NeoStackClientReadiness::EEnvironment::Windows;
	K.CanonicalProject = TEXT("C:/owned-onboarding/ExampleProject"); K.ConfigurationRevision = 7; return K;
}
inline NeoStackClientConnection::FResult Ready()
{
	NeoStackClientConnection::FResult R; R.bCatalogAvailable = true; R.bBundledArtifactAvailable = R.bDesiredArtifactCurrent = true; R.bSkillsRequired = R.bSkillsReady = true;
	R.Installation.State = NeoStackClientConnectionInstall::EState::Unchanged;
	R.Installation.bEntryPresent = R.Installation.bOwnedEntryUnchanged = R.Installation.bArtifactVerified = R.Installation.bOwnershipRecorded = true;
	R.Installation.Message = FText::FromString(TEXT("Project setup is prepared.")); return R;
}
inline NeoStackClientReadiness::FSnapshot Found(FNativeOnboardingTarget T, ENativeOnboardingRoute Route)
{
	T.Route = Route; NeoStackClientReadiness::FSnapshot S; S.Key = NativeOnboardingDiscoveryKey(T); S.Generation = 1;
	S.Status = NeoStackClientReadiness::EStatus::Complete; S.Installation.State = NeoStackClientReadiness::EFileEvidence::Found;
	S.Installation.ExecutablePath = TEXT("C:/owned-onboarding/App.exe"); S.ObservedAtUtc = FDateTime(2026, 9, 8); return S;
}
inline TSharedPtr<SWidget> Find(const TSharedRef<SWidget>& Root, FName Tag, int32 Depth = 0)
{
	if (Depth > 32 || !Root->GetVisibility().IsVisible()) return {};
	if (Root->GetTag() == Tag) return Root;
	const auto Children = Root->GetChildren();
	for (int32 I = 0; I < Children->Num(); ++I) if (auto W = Find(Children->GetChildAt(I), Tag, Depth + 1)) return W;
	return {};
}
inline TSharedPtr<SButton> Button(const TSharedRef<SWidget>& Root, FName Tag) { return StaticCastSharedPtr<SButton>(Find(Root, Tag)); }
}
#endif
