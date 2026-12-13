// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatOnboardingTestSupport.h"
#include "Tests/MCPGuidedCheckTestSupport.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace NeoStackNativeChat::OnboardingVerificationTests
{
// Owns an actual challenge service. Only transport admission and fixed tool facts
// are injected; no singleton server, clipboard, app, provider or editor tool runs.
struct FCase
{
	TSharedRef<FNativeOnboardingJourney> Journey = CreateNativeOnboardingJourney(OnboardingTests::Key());
	TSharedRef<NeoStackGuidedCheck::FService> Service = MakeShared<NeoStackGuidedCheck::FService>();
	TSharedPtr<FNativeOnboardingVerification> Helper;
	NeoStackGuidedCheck::FConnection Connection;
	FString Prompt, URL, Error;
	FGuid Challenge, Request;
	NeoStackGuidedCheck::EOperation Operation = NeoStackGuidedCheck::EOperation::VerifyConnection;
	int32 Copies = 0, Opens = 0;
	bool bCurrent = true, bConnected = true, bCopySucceeds = true, bOpenSucceeds = true;
	TFunction<void()> BeforeCurrent, AfterCopy;

	explicit FCase(bool bMakeHelper = true, ENativeOnboardingRoute Route = ENativeOnboardingRoute::CodexDesktop)
	{
		Journey->Choose(Route, Journey->Target());
		Journey->ObserveSetup(Journey->Target(), OnboardingTests::Ready(), false); Journey->Continue(Journey->Target());
		Connection = OnboardingTests::Proof(Journey->Target()).Connection; Connection.PluginVersion = TEXT("owned-fixture");
		Connection.ClientName = Connection.Family == NeoStackGuidedCheck::EClientFamily::Claude ? TEXT("claude-code") : TEXT("codex-mcp-client");
		NeoStackGuidedCheck::FGuidedStateTestAccess::Start(Service, Connection, [this](const NeoStackGuidedCheck::FConnection& C) { return bConnected && C.Matches(Connection); });
		if (bMakeHelper) Helper = FNativeOnboardingVerification::Create(Journey, CurrentAttribute(), IO());
	}
	~FCase()
	{
		BeforeCurrent = nullptr; AfterCopy = nullptr;
		if (Helper) Helper->Shutdown();
		Service->Shutdown();
	}
	TAttribute<bool> CurrentAttribute()
	{ return TAttribute<bool>::CreateLambda([this] { const auto Hook = BeforeCurrent; if (Hook) Hook(); return bCurrent; }); }
	bool Capture(const FString& Value)
	{
		Prompt = Value; Challenge.Invalidate();
		const int32 Begin = Value.Find(TEXT("{")), End = Value.Find(TEXT("}"));
		if (Begin == INDEX_NONE || End <= Begin) return false;
		TSharedPtr<FJsonObject> Args;
		return FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Value.Mid(Begin, End - Begin + 1)), Args)
			&& NeoStackGuidedCheck::ParseArguments(Args, Challenge, Operation);
	}
	FNativeOnboardingVerificationIO IO()
	{
		FNativeOnboardingVerificationIO Effects;
		Effects.GetService = [this] { return TSharedPtr<NeoStackGuidedCheck::FService>(Service); };
		Effects.Copy = [this](const FString& Value)
		{
			++Copies; const bool Valid = Capture(Value); const auto Hook = AfterCopy; if (Hook) Hook();
			return bCopySucceeds && Valid;
		};
		Effects.Open = [this](const FString& Value) { ++Opens; URL = Value; return bOpenSucceeds; };
		return Effects;
	}
	bool Reserve(TOptional<NeoStackGuidedCheck::FConnection> Source = {})
	{
		Request = FGuid::NewGuid();
		return NeoStackGuidedCheck::FGuidedStateTestAccess::Reserve(Service, Request, NeoStackGuidedCheck::FGuidedStateTestAccess::Arguments(Challenge, Operation),
			NeoStackGuidedCheck::FGuidedStateTestAccess::Context(Source ? Source.GetValue() : Connection), Error);
	}
	FToolResult Result() const
	{
		FToolResult R; R.bSuccess = true;
		const auto E = MakeShared<NeoStackGuidedCheck::FToolEvidence>(); E->ChallengeId = Challenge; E->Operation = Operation;
		E->Checks.LuaVersion = TEXT("Lua 5.4"); E->Checks.bHelpAvailable = E->Checks.bAssetReadAvailable = true;
		E->Level.WorldPackage = E->Level.CurrentLevelPackage = TEXT("/Game/OwnedEmptyLevel");
		R.GuidedEvidence = E; return R;
	}
	TSharedPtr<const NeoStackGuidedCheck::FProof> Complete() { return NeoStackGuidedCheck::FGuidedStateTestAccess::Complete(Service, Request, Result()); }
	bool Verify() { return Helper && Helper->Copy(Journey->Target()) && Reserve() && Complete().IsValid() && Journey->View().bProjectVerified; }
};
// Manual fixtures deliberately have no challenge service. Its getter is a
// counted tripwire; a manual copy must never consult it, even when unavailable.
struct FManualCase
{
	TSharedRef<FNativeOnboardingJourney> Journey = CreateNativeOnboardingJourney(OnboardingTests::Key());
	TSharedPtr<FNativeOnboardingVerification> Helper;
	FString Prompt; int32 Copies = 0, Opens = 0, ServiceAccesses = 0;
	bool bCurrent = true, bCopySucceeds = true;
	TFunction<void()> BeforeCurrent, AfterCopy;
	explicit FManualCase(ENativeOnboardingRoute Route, bool bMakeHelper = true)
	{
		Journey->Choose(Route, Journey->Target());
		if (Route == ENativeOnboardingRoute::ClaudeDesktopChat)
		{ NeoStackClaudeDesktop::FResult Package; Package.bPackageVerified = true; Journey->ObserveDesktopPackage(Journey->Target(), Package, false); }
		else Journey->ObserveSetup(Journey->Target(), OnboardingTests::Ready(), false);
		Journey->Continue(Journey->Target());
		if (bMakeHelper) Helper = FNativeOnboardingVerification::Create(Journey, CurrentAttribute(), IO());
	}
	~FManualCase() { BeforeCurrent = nullptr; AfterCopy = nullptr; if (Helper) Helper->Shutdown(); }
	TAttribute<bool> CurrentAttribute()
	{ return TAttribute<bool>::CreateLambda([this] { const auto Hook = BeforeCurrent; if (Hook) Hook(); return bCurrent; }); }
	FNativeOnboardingVerificationIO IO()
	{
		FNativeOnboardingVerificationIO Effects;
		Effects.GetService = [this]() -> TSharedPtr<NeoStackGuidedCheck::FService> { ++ServiceAccesses; return nullptr; };
		Effects.Copy = [this](const FString& Value) { ++Copies; Prompt = Value; const auto Hook = AfterCopy; if (Hook) Hook(); return bCopySucceeds; };
		Effects.Open = [this](const FString&) { ++Opens; return true; };
		return Effects;
	}
};
}
#endif
