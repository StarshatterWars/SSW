// Copyright 2026 Betide Studio. All Rights Reserved.

#include "EntitlementClient.h"

#include "Auth/LicenceLease.h"
#include "BuildVariant.h"
#include "Dom/JsonObject.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "NeoGatewayClient.h"
#include "NeoStackAuth.h"
#include "NeoStackAIModule.h"
#include "NeoTelemetry.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace EntitlementClientPrivate
{
	constexpr bool ResolveBinaryBuild()
	{
		// Compile-time (see BuildVariant.h); baked into the binary.
#if NEOSTACK_BUILD_VARIANT_BINARY
		return true;
#else
		return false;
#endif
	}

	// The reachability probe is re-run by the 300 s refresh ticker; treat a
	// result younger than this as current so Refresh() never stacks probes.
	constexpr double ProbeFreshSeconds = 240.0;

	TSharedPtr<FJsonObject> ParseJsonObject(const FString& Raw)
	{
		TSharedPtr<FJsonObject> Object;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Raw);
		if (!FJsonSerializer::Deserialize(Reader, Object))
		{
			return nullptr;
		}
		return Object;
	}

	// Map the normalized access result to the legacy enum consumers switch
	// on, keeping the reason. "fetch_failed" is synthesized client-side by
	// FNeoStackAuthManager when the backend can't be reached; "org_required"
	// when the session has no active organization; the server never
	// produces either.
	EEntitlementResult MapEntitlementJson(const FString& Json, FString& OutReason)
	{
		OutReason.Reset();
		const TSharedPtr<FJsonObject> Parsed = ParseJsonObject(Json);
		if (!Parsed.IsValid())
		{
			OutReason = TEXT("fetch_failed");
			return EEntitlementResult::NetworkError;
		}
		bool bEntitled = false;
		if (Parsed->TryGetBoolField(TEXT("entitled"), bEntitled) && bEntitled)
		{
			bool bOwnsLifetime = false;
			FString Plan;
			Parsed->TryGetBoolField(TEXT("ownsLifetimePlugin"), bOwnsLifetime);
			Parsed->TryGetStringField(TEXT("plan"), Plan);
			if (bOwnsLifetime && Plan == TEXT("free"))
			{
				return EEntitlementResult::Lifetime;
			}
			return EEntitlementResult::ActiveSubscription;
		}
		Parsed->TryGetStringField(TEXT("reason"), OutReason);
		return OutReason == TEXT("fetch_failed")
			? EEntitlementResult::NetworkError
			: EEntitlementResult::NotEntitled;
	}

	const TCHAR* EntitlementStatusForAnalytics(EEntitlementResult Result)
	{
		switch (Result)
		{
		case EEntitlementResult::Lifetime:
		case EEntitlementResult::ActiveSubscription:
			return TEXT("valid");
		case EEntitlementResult::NotEntitled:
			return TEXT("not_entitled");
		case EEntitlementResult::NetworkError:
			return TEXT("network_error");
		case EEntitlementResult::Unknown:
		default:
			return TEXT("unknown");
		}
	}

	const TCHAR* EntitlementKindForAnalytics(EEntitlementResult Result)
	{
		switch (Result)
		{
		case EEntitlementResult::Lifetime:
			return TEXT("lifetime");
		case EEntitlementResult::ActiveSubscription:
			return TEXT("subscription");
		case EEntitlementResult::NotEntitled:
			return TEXT("none");
		case EEntitlementResult::NetworkError:
			return TEXT("network_error");
		case EEntitlementResult::Unknown:
		default:
			return TEXT("unknown");
		}
	}

	const TCHAR* SourceForAnalytics(ELicenceSource Source)
	{
		switch (Source)
		{
		case ELicenceSource::Live: return TEXT("live");
		case ELicenceSource::Lease: return TEXT("lease");
		case ELicenceSource::Grace: return TEXT("grace");
		case ELicenceSource::SourceBuild: return TEXT("source_build");
		case ELicenceSource::None:
		default: return TEXT("none");
		}
	}

	void RecordCloudAuthState(EEntitlementResult Result, bool bBinaryBuild, const FEntitlementVerdict& Verdict)
	{
		const FNeoStackAuthState& Auth = FNeoStackAIModule::GetAuthManager().GetState();
		TSharedPtr<FJsonObject> Props = MakeShared<FJsonObject>();
		Props->SetStringField(TEXT("status"), EntitlementStatusForAnalytics(Result));
		Props->SetStringField(TEXT("entitlement"), EntitlementKindForAnalytics(Result));
		Props->SetBoolField(TEXT("signed_in"), Auth.Status == ENeoStackAuthStatus::SignedIn);
		Props->SetBoolField(TEXT("binary_build"), bBinaryBuild);
		Props->SetStringField(TEXT("source"), SourceForAnalytics(Verdict.Source));
		Props->SetStringField(TEXT("refusal"), FEntitlementClient::RefusalCodeToken(Verdict.Refusal));
		FNeoTelemetry::Get().Capture(TEXT("cloud_auth_state"), Props);
	}

#if WITH_DEV_AUTOMATION_TESTS
	TFunction<int64()>& ClockOverride() { static TFunction<int64()> Clock; return Clock; }
	TOptional<FEntitlementVerdict>& VerdictOverride() { static TOptional<FEntitlementVerdict> Verdict; return Verdict; }
#endif
}

FEntitlementClient& FEntitlementClient::Get()
{
	static FEntitlementClient Instance;
	return Instance;
}

int64 FEntitlementClient::NowSeconds()
{
#if WITH_DEV_AUTOMATION_TESTS
	if (EntitlementClientPrivate::ClockOverride()) return EntitlementClientPrivate::ClockOverride()();
#endif
	return FDateTime::UtcNow().ToUnixTimestamp();
}

#if WITH_DEV_AUTOMATION_TESTS
void FEntitlementClient::SetClockForTest(TFunction<int64()> Clock) { EntitlementClientPrivate::ClockOverride() = MoveTemp(Clock); }
FEntitlementClient::FScopedOverride::FScopedOverride(const FEntitlementVerdict& Verdict) { EntitlementClientPrivate::VerdictOverride() = Verdict; }
FEntitlementClient::FScopedOverride::~FScopedOverride() { EntitlementClientPrivate::VerdictOverride().Reset(); }
#endif

// ── Refusal codes ────────────────────────────────────────────────────────

const TCHAR* FEntitlementClient::RefusalCodeToken(EEntitlementRefusal Refusal)
{
	switch (Refusal)
	{
	case EEntitlementRefusal::SignInRequired: return TEXT("sign_in_required");
	case EEntitlementRefusal::VerificationPending: return TEXT("verification_pending");
	case EEntitlementRefusal::OrgRequired: return TEXT("org_required");
	case EEntitlementRefusal::NotEntitled: return TEXT("not_entitled");
	case EEntitlementRefusal::OfflineNoLease: return TEXT("offline_no_lease");
	case EEntitlementRefusal::OfflineLeaseExpired: return TEXT("offline_lease_expired");
	case EEntitlementRefusal::VerificationLocked: return TEXT("verification_locked");
	case EEntitlementRefusal::None:
	default: return TEXT("");
	}
}

FString FEntitlementClient::RefusalText(EEntitlementRefusal Refusal)
{
	switch (Refusal)
	{
	case EEntitlementRefusal::SignInRequired:
		return TEXT("NeoStack tools are paused because no NeoStack account is signed in on this editor. "
			"Call the neostack_account tool with action \"sign_in\" once, wait for it to finish, then retry "
			"the original call once. If that fails, tell the user to sign in from Settings > Account & usage.");

	case EEntitlementRefusal::VerificationPending:
		return TEXT("NeoStack is still verifying access for this editor session. "
			"No action is needed; retry the call in a few seconds.");

	case EEntitlementRefusal::OrgRequired:
		return TEXT("Your NeoStack account has no active organization for this editor. "
			"Call the neostack_account tool with action \"list_orgs\", ask the user which organization to use "
			"if there is more than one, then call it with \"select_org\", then retry the original call once.");

	case EEntitlementRefusal::NotEntitled:
		// The one case where the user genuinely has something to do.
		return TEXT("NeoStack access is unavailable. Sign in with NeoStack in your browser from "
			"Settings > Chat & Agents > Chat Providers > NeoStack Cloud. If you are already signed in, "
			"review your access and billing at https://neostack.dev/billing. "
			"If the user bought NeoStack AI or Agent Integration Kit on Fab, ask them for the Order ID on the "
			"Epic Games receipt (the letter A followed by 16 digits) and call the neostack_account tool with "
			"action \"verify_order\" and that exact id, once.");

	case EEntitlementRefusal::OfflineNoLease:
		// Deliberately says nothing about billing or signing in: the account
		// is fine, the network wasn't. Also tells an agent to stop, because
		// this is not something it can act on.
		return TEXT("NeoStack could not be reached to verify access, so tools are "
			"paused. Your account and licence are unaffected and the plugin is "
			"retrying automatically; this usually clears within a few minutes. "
			"Nothing to fix here; leave your account and licence settings as they are.");

	case EEntitlementRefusal::OfflineLeaseExpired:
		return TEXT("NeoStack could not be reached to verify access and the saved offline licence has "
			"expired, so tools are paused until the connection returns. Your account and licence are "
			"unaffected and the plugin is retrying automatically. Nothing to fix here; leave your account "
			"and licence settings as they are.");

	case EEntitlementRefusal::VerificationLocked:
		return TEXT("Order verification is temporarily locked after too many attempts. "
			"Do not retry; tell the user to try again later or upload the invoice on neostack.dev.");

	case EEntitlementRefusal::None:
	default:
		return TEXT("NeoStack has not finished resolving access for this editor session. "
			"No action is needed; this resolves on its own.");
	}
}

FEntitlementRefusalMessage FEntitlementClient::RefusalFor(EEntitlementRefusal Refusal)
{
	FEntitlementRefusalMessage Message;
	Message.Code = RefusalCodeToken(Refusal);
	Message.Output = Message.Code.IsEmpty()
		? RefusalText(Refusal)
		: FString::Printf(TEXT("neostack.entitlement.%s: %s"), *Message.Code, *RefusalText(Refusal));
	return Message;
}

FString FEntitlementClient::RefusalMessage(EEntitlementResult InResult, bool bPending)
{
	if (bPending)
	{
		return RefusalFor(EEntitlementRefusal::VerificationPending).Output;
	}
	switch (InResult)
	{
	case EEntitlementResult::NetworkError:
		return RefusalFor(EEntitlementRefusal::OfflineNoLease).Output;
	case EEntitlementResult::NotEntitled:
		return RefusalFor(EEntitlementRefusal::NotEntitled).Output;
	case EEntitlementResult::Unknown:
	case EEntitlementResult::Lifetime:
	case EEntitlementResult::ActiveSubscription:
	default:
		// Unresolved without a request in flight, or asked out of turn:
		// transient, not an accusation.
		return RefusalFor(EEntitlementRefusal::VerificationPending).Output;
	}
}

// ── The state machine ────────────────────────────────────────────────────

FEntitlementVerdict FEntitlementClient::Evaluate(const FEntitlementEvaluateInputs& In)
{
	FEntitlementVerdict Verdict;
	Verdict.Result = In.Result;
	Verdict.Reason = In.Reason;
	Verdict.LeaseExpiresAt = In.LeaseExpiresAt;
	Verdict.GraceEndsAt = In.GraceEndsAt;

	// Row 0: a source build is trusted without any network round-trip.
	if (!In.bBinaryBuild)
	{
		Verdict.Source = ELicenceSource::SourceBuild;
		Verdict.bEntitled = true;
		return Verdict;
	}

	const bool bLiveEntitled = In.bChecked
		&& (In.Result == EEntitlementResult::Lifetime || In.Result == EEntitlementResult::ActiveSubscription);
	const bool bLiveDenied = In.bChecked && In.Result == EEntitlementResult::NotEntitled;
	const bool bUnreachable = In.bUnreachable
		|| (In.bSignedOut && In.bProbeUnreachable)
		|| (In.bChecked && In.Result == EEntitlementResult::NetworkError);
	Verdict.bUnreachable = bUnreachable;
	Verdict.bPending = !bLiveEntitled && !bLiveDenied && !bUnreachable && (In.bPending || !In.bChecked || In.bSigningIn);

	// Rows 4-7: a live verdict always wins over lease and grace. A refresh
	// in flight does not unseat the last answer: the 300 s ticker must never
	// turn an entitled user into "verifying" for the length of a round-trip.
	if (bLiveEntitled)
	{
		Verdict.Source = ELicenceSource::Live;
		Verdict.bEntitled = true;
		return Verdict;
	}
	// A denial stands too, except while the browser sign-in that may replace
	// it is open.
	if (bLiveDenied && !In.bSigningIn && !bUnreachable)
	{
		Verdict.Refusal = In.Reason == TEXT("signed_out") ? EEntitlementRefusal::SignInRequired
			: In.Reason == TEXT("org_required") ? EEntitlementRefusal::OrgRequired
			: EEntitlementRefusal::NotEntitled;
		return Verdict;
	}

	// Rows 1-3, 8-14: pending or unreachable, so the offline evidence decides.
	if (In.bLeaseValid)
	{
		Verdict.Source = ELicenceSource::Lease;
		Verdict.bEntitled = true;
		return Verdict;
	}
	if (In.bGraceActive)
	{
		Verdict.Source = ELicenceSource::Grace;
		Verdict.bEntitled = true;
		return Verdict;
	}
	if (bUnreachable)
	{
		Verdict.Refusal = In.bLeasePresent ? EEntitlementRefusal::OfflineLeaseExpired : EEntitlementRefusal::OfflineNoLease;
		return Verdict;
	}
	Verdict.bPending = true;
	Verdict.Refusal = EEntitlementRefusal::VerificationPending;
	return Verdict;
}

FEntitlementEvaluateInputs FEntitlementClient::CurrentInputs() const
{
	using namespace EntitlementClientPrivate;
	FEntitlementEvaluateInputs In;
	In.bBinaryBuild = ResolveBinaryBuild();
	In.bChecked = bChecked;
	In.Result = Result;
	In.Reason = Reason;
	const FNeoStackAuthManager& Auth = FNeoStackAIModule::GetAuthManager();
	const FNeoStackAuthState& State = Auth.GetState();
	In.bSignedOut = State.Status == ENeoStackAuthStatus::SignedOut;
	In.bSigningIn = State.Status == ENeoStackAuthStatus::SigningIn;
	In.bUnreachable = State.bUnreachable;
	In.bProbeUnreachable = bProbeUnreachable;
	// "Pending" means no answer yet, not "an answer is being refreshed".
	In.bPending = IsCheckPending() || In.bSigningIn
		|| (State.Status == ENeoStackAuthStatus::SignedIn && State.EntitlementJson.IsEmpty());
	const int64 Now = NowSeconds();
	In.bLeasePresent = bLeasePresent;
	// A lease is for one account: a different user signed in on the same OS
	// account does not inherit it.
	const bool bLeaseForThisUser = LeaseSubject.IsEmpty() || State.User.Id.IsEmpty() || LeaseSubject == State.User.Id;
	In.bLeaseValid = bLeaseValid && bLeaseForThisUser && LeaseExpiresAt + NeoStackLicenceLease::LeaseSkewSeconds > Now;
	In.LeaseExpiresAt = LeaseExpiresAt;
	NeoStackLicenceLease::FGraceRecord Grace;
	Grace.StartedAt = GraceStartedAt;
	Grace.EndedAt = GraceEndedAt;
	In.bGraceActive = bGracePresent && Grace.IsActive(Now);
	In.GraceEndsAt = bGracePresent ? Grace.EndsAt() : 0;
	return In;
}

FEntitlementVerdict FEntitlementClient::GetVerdict() const
{
	using namespace EntitlementClientPrivate;
#if WITH_DEV_AUTOMATION_TESTS
	if (VerdictOverride().IsSet()) return VerdictOverride().GetValue();
#endif
	return Evaluate(CurrentInputs());
}

bool FEntitlementClient::IsEntitled() const
{
	return GetVerdict().bEntitled;
}

FEntitlementRefusalMessage FEntitlementClient::CurrentRefusal() const
{
	return RefusalFor(GetVerdict().Refusal);
}

bool FEntitlementClient::IsCheckPending() const
{
	// Source builds resolve synchronously in Check(), so this only ever
	// fires for binary builds while the session resume / plan fetch is
	// still settling.
	return bRequestStarted && !bChecked;
}

FDelegateHandle FEntitlementClient::WhenResolved(TFunction<void()> Callback)
{
	if (bChecked)
	{
		// Already resolved — invoke synchronously so latecomers don't miss
		// the one-shot event.
		Callback();
		return FDelegateHandle();
	}
	return OnResolved.AddLambda(MoveTemp(Callback));
}

void FEntitlementClient::RemoveWhenResolved(FDelegateHandle Handle)
{
	if (Handle.IsValid())
	{
		OnResolved.Remove(Handle);
	}
}

// ── Offline state: lease and grace ───────────────────────────────────────

void FEntitlementClient::LoadOfflineState()
{
	using namespace EntitlementClientPrivate;
	if (!ResolveBinaryBuild()) return;
	bOfflineStateLoaded = true;

	FString Token;
	bLeasePresent = NeoStackLicenceLease::LoadLease(Token);
	bLeaseValid = false;
	LeaseExpiresAt = 0;
	LeaseSubject.Reset();
	if (bLeasePresent)
	{
		NeoStackLicenceLease::FLicenceLease Lease;
		const auto Verify = NeoStackLicenceLease::VerifyToken(Token, NeoStackLicenceLease::ClientKey(), FString(), NowSeconds(), Lease);
		if (Verify == NeoStackLicenceLease::ELeaseVerify::Ok)
		{
			bLeaseValid = true;
			LeaseExpiresAt = Lease.ExpiresAt;
			LeaseSubject = Lease.Sub;
		}
		else if (Verify == NeoStackLicenceLease::ELeaseVerify::Expired)
		{
			LeaseExpiresAt = Lease.ExpiresAt;
		}
		else
		{
			// Anything but expiry means the file is not ours to honour.
			UE_LOG(LogNeoStackAI, Warning, TEXT("[NSAI] Ignoring the saved licence lease (%s)."),
				NeoStackLicenceLease::LeaseVerifyName(Verify));
			NeoStackLicenceLease::DeleteLease();
			bLeasePresent = false;
		}
	}

	NeoStackLicenceLease::FGraceRecord Grace;
	bGracePresent = NeoStackLicenceLease::LoadGrace(Grace);
	if (!bGracePresent && !bLeasePresent)
	{
		// A fresh install: open the seven-day window now. It closes on the
		// first live verdict, whichever way that goes.
		Grace.StartedAt = NowSeconds();
		Grace.EndedAt = 0;
		bGracePresent = NeoStackLicenceLease::SaveGrace(Grace);
	}
	GraceStartedAt = Grace.StartedAt;
	GraceEndedAt = Grace.EndedAt;
}

void FEntitlementClient::EndGrace()
{
	if (!bGracePresent || GraceEndedAt > 0) return;
	GraceEndedAt = NowSeconds();
	NeoStackLicenceLease::FGraceRecord Grace;
	Grace.StartedAt = GraceStartedAt;
	Grace.EndedAt = GraceEndedAt;
	NeoStackLicenceLease::SaveGrace(Grace);
}

void FEntitlementClient::IngestLeaseFromAccess(const FString& NormalizedJson)
{
	using namespace EntitlementClientPrivate;
	if (!ResolveBinaryBuild()) return;
	const TSharedPtr<FJsonObject> Parsed = ParseJsonObject(NormalizedJson);
	const TSharedPtr<FJsonObject>* Access = nullptr;
	const TSharedPtr<FJsonObject>* LeaseObject = nullptr;
	FString Token;
	if (Parsed.IsValid() && Parsed->TryGetObjectField(TEXT("access"), Access) && Access && Access->IsValid()
		&& (*Access)->TryGetObjectField(TEXT("lease"), LeaseObject) && LeaseObject && LeaseObject->IsValid())
	{
		(*LeaseObject)->TryGetStringField(TEXT("token"), Token);
	}
	if (Token.IsEmpty())
	{
		// An entitled answer with no lease attached (signing key not set on
		// the gateway, a proxy dropping the client-key header): the saved
		// lease is bounded by its own expiry, so it stays. Only a denial
		// removes it (HandleResponse).
		return;
	}
	NeoStackLicenceLease::FLicenceLease Lease;
	const FString UserId = FNeoStackAIModule::GetAuthManager().GetState().User.Id;
	const auto Verify = NeoStackLicenceLease::VerifyToken(Token, NeoStackLicenceLease::ClientKey(), UserId, NowSeconds(), Lease);
	if (Verify != NeoStackLicenceLease::ELeaseVerify::Ok)
	{
		const FString Line = FString::Printf(TEXT("lease rejected: %s"), NeoStackLicenceLease::LeaseVerifyName(Verify));
		if (Line != LastLeaseLog)
		{
			LastLeaseLog = Line;
			UE_LOG(LogNeoStackAI, Warning, TEXT("[NSAI] The gateway's licence lease was not accepted (%s); running on live checks only."),
				NeoStackLicenceLease::LeaseVerifyName(Verify));
		}
		return;
	}
	if (NeoStackLicenceLease::SaveLease(Token))
	{
		bLeasePresent = true;
		bLeaseValid = true;
		LeaseExpiresAt = Lease.ExpiresAt;
		LeaseSubject = Lease.Sub;
		LastLeaseLog.Reset();
	}
}

void FEntitlementClient::ForgetLease()
{
	NeoStackLicenceLease::DeleteLease();
	bLeasePresent = false;
	bLeaseValid = false;
	LeaseExpiresAt = 0;
	LeaseSubject.Reset();
	BroadcastAccountChanged();
}

void FEntitlementClient::ProbeGateway()
{
	using namespace EntitlementClientPrivate;
	if (!ResolveBinaryBuild() || bProbeInFlight) return;
	const FNeoStackAuthState& State = FNeoStackAIModule::GetAuthManager().GetState();
	// Only the case the auth manager cannot tell apart: no credential, so it
	// never went to the network. Everything else already knows reachability.
	if (State.Status != ENeoStackAuthStatus::SignedOut || State.bUnreachable) return;
	if (bLeaseValid) return;
	if (ProbeCompletedAt > 0.0 && FPlatformTime::Seconds() - ProbeCompletedAt < ProbeFreshSeconds) return;

	bProbeInFlight = true;
	const TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
	Request->SetURL(FNeoGatewayClient::GatewayUrl() + TEXT("/health"));
	Request->SetVerb(TEXT("GET"));
	Request->SetTimeout(10.0f);
	Request->OnProcessRequestComplete().BindLambda([](FHttpRequestPtr, FHttpResponsePtr Response, bool bConnected)
	{
		FEntitlementClient& Self = FEntitlementClient::Get();
		Self.bProbeInFlight = false;
		Self.ProbeCompletedAt = FPlatformTime::Seconds();
		// Any HTTP answer at all means the gateway is there; only a failure
		// to connect counts as unreachable.
		const bool bUnreachable = !bConnected || !Response.IsValid() || Response->GetResponseCode() <= 0;
		if (bUnreachable != Self.bProbeUnreachable)
		{
			Self.bProbeUnreachable = bUnreachable;
			UE_LOG(LogNeoStackAI, Log, TEXT("[NSAI] Gateway reachability probe: %s."),
				bUnreachable ? TEXT("unreachable") : TEXT("reachable"));
			Self.BroadcastAccountChanged();
		}
	});
	// A request that cannot start completes through the same delegate with
	// bConnected == false (FHttpRequestCommon::FinishRequestNotInHttpManager),
	// which is the offline case; nothing to add here.
	Request->ProcessRequest();
}

// ── Lifecycle ────────────────────────────────────────────────────────────

void FEntitlementClient::Check()
{
	using namespace EntitlementClientPrivate;
	if (bRequestStarted) return;
	bRequestStarted = true;
	bRequestInFlight = true;

	if (!bOfflineStateLoaded) LoadOfflineState();

	// Source/full build: trusted immediately, but still observe the auth
	// state so the account panel reflects sign-in and plan changes.
	if (!ResolveBinaryBuild())
	{
		HandleResponse(EEntitlementResult::Lifetime);
	}

	BindAuthObserver();
	EvaluateFromAuthState();
	ProbeGateway();
}

void FEntitlementClient::Refresh()
{
	if (!bRequestStarted)
	{
		Check();
		return;
	}
	ProbeGateway();
	// Re-run the plan check on the live session; completion arrives through
	// OnStateChanged → EvaluateFromAuthState. Signed-out sessions have
	// nothing to refresh — the observer already resolved them.
	FNeoStackAIModule::GetAuthManager().RefreshEntitlement();
	// Lease and grace expire on the clock; make sure listeners re-read.
	BroadcastAccountChanged();
}

void FEntitlementClient::BindAuthObserver()
{
	if (AuthStateChangedHandle.IsValid())
	{
		return;
	}
	AuthStateChangedHandle = FNeoStackAIModule::GetAuthManager().OnStateChanged.AddLambda([]()
	{
		FEntitlementClient::Get().EvaluateFromAuthState();
	});
}

void FEntitlementClient::EvaluateFromAuthState()
{
	using namespace EntitlementClientPrivate;
	FNeoStackAuthManager& Auth = FNeoStackAIModule::GetAuthManager();
	const FNeoStackAuthState& State = Auth.GetState();

	// Still signing in / resuming / fetching the plan — stay pending. The
	// resume retry loop eventually lands on SignedIn or SignedOut, so this
	// always resolves. Listeners still hear about it: the chip shows
	// "Signing in" and the lease keeps tools running meanwhile.
	if (State.Status == ENeoStackAuthStatus::SigningIn)
	{
		BroadcastAccountChanged();
		return;
	}
	if (State.Status == ENeoStackAuthStatus::SignedIn && State.EntitlementJson.IsEmpty())
	{
		BroadcastAccountChanged();
		return;
	}

	// Source builds: Result stays Lifetime; only the account JSON
	// and the change broadcast flow through so the UI stays truthful.
	if (!ResolveBinaryBuild())
	{
		const FString NewJson = State.Status == ENeoStackAuthStatus::SignedIn ? State.EntitlementJson : FString();
		if (NewJson != CachedAccountJson)
		{
			CachedAccountJson = NewJson;
			BroadcastAccountChanged();
		}
		return;
	}

	if (State.Status == ENeoStackAuthStatus::SignedOut)
	{
		// Signed out because we couldn't REACH NeoStack is not the same as
		// signed out. The credential is still on disk and the auth manager is
		// still retrying, so this is a network fault — classify it as one so
		// the tool gate does not report a missing licence.
		if (State.bUnreachable)
		{
			if (!bChecked || Result != EEntitlementResult::NetworkError)
			{
				HandleResponse(EEntitlementResult::NetworkError, nullptr, TEXT("fetch_failed"));
			}
			return;
		}
		if (!bChecked || Result != EEntitlementResult::NotEntitled || Reason != TEXT("signed_out"))
		{
			UE_LOG(LogNeoStackAI, Log,
				TEXT("[NSAI] Binary build requires a NeoStack sign-in; the agent can start it with neostack_account."));
			HandleResponse(EEntitlementResult::NotEntitled, nullptr, TEXT("signed_out"));
		}
		return;
	}

	// SignedIn with a plan verdict.
	FString LiveReason;
	const EEntitlementResult Mapped = MapEntitlementJson(State.EntitlementJson, LiveReason);
	HandleResponse(Mapped, &State.EntitlementJson, LiveReason);
}

void FEntitlementClient::BroadcastAccountChanged()
{
	AccountChanged.Broadcast();
}

void FEntitlementClient::HandleResponse(EEntitlementResult InResult, const FString* HttpBody, const FString& InReason)
{
	using namespace EntitlementClientPrivate;
	bRequestInFlight = false;
	Result = InResult;
	Reason = InReason;
	bChecked = true;

	if (HttpBody && !HttpBody->IsEmpty())
	{
		CachedAccountJson = *HttpBody;
	}
	else if (InResult == EEntitlementResult::NotEntitled)
	{
		CachedAccountJson.Empty();
	}

	const bool bBinaryBuild = ResolveBinaryBuild();
	// Only surface log lines on a state transition, so the warning is not
	// repeated on every refresh. Positive transitions (e.g. user signed in
	// and the plan check passed) still log so the user gets confirmation.
	const bool bChanged = (InResult != LastLoggedResult);

	switch (InResult)
	{
	case EEntitlementResult::Lifetime:
	case EEntitlementResult::ActiveSubscription:
		if (bChanged)
		{
			UE_LOG(LogNeoStackAI, Log, TEXT("[NSAI] Entitlement verified: %s."),
				InResult == EEntitlementResult::Lifetime ? (bBinaryBuild ? TEXT("lifetime licence") : TEXT("source build")) : TEXT("active plan"));
		}
		// A live "yes" carries the renewed lease and closes the grace window.
		if (bBinaryBuild && HttpBody)
		{
			IngestLeaseFromAccess(*HttpBody);
			EndGrace();
		}
		break;

	case EEntitlementResult::NotEntitled:
		if (bChanged)
		{
			UE_LOG(LogNeoStackAI, Warning,
				TEXT("[NSAI] No active entitlement (binary=%s, reason=%s). %s"),
				bBinaryBuild ? TEXT("true") : TEXT("false"), *InReason,
				bBinaryBuild
					? TEXT("The agent can sign in or verify a Fab order with neostack_account.")
					: TEXT("Source build — continuing without restrictions."));
		}
		if (bBinaryBuild && HttpBody)
		{
			// A "no" from the gateway itself also closes grace. A signed-in
			// account with no plan loses the lease too; a missing
			// organization does not, since that is a picker problem, not a
			// licence problem. The synthetic signed-out verdict (no
			// credential, nothing sent) touches neither: Evaluate decides
			// between sign_in_required and grace by reachability.
			EndGrace();
			if (InReason != TEXT("org_required") && bLeasePresent)
			{
				NeoStackLicenceLease::DeleteLease();
				bLeasePresent = false;
				bLeaseValid = false;
				LeaseExpiresAt = 0;
			}
		}
		break;

	case EEntitlementResult::NetworkError:
		if (bChanged)
		{
			UE_LOG(LogNeoStackAI, Warning,
				TEXT("[NSAI] Couldn't verify entitlement (network, binary=%s). Running %s."),
				bBinaryBuild ? TEXT("true") : TEXT("false"),
				bBinaryBuild ? (bLeaseValid ? TEXT("on the saved licence lease") : TEXT("in limited mode")) : TEXT("normally (source build)"));
		}
		break;

	case EEntitlementResult::Unknown:
		// Defensive: don't fire OnResolved on Unknown — keep things in a
		// pending state. Caller should always pass a definitive value.
		bChecked = false;
		return;
	}

	LastLoggedResult = InResult;
	RecordCloudAuthState(InResult, bBinaryBuild, GetVerdict());

	// Fire one-shot resolution callbacks for features that need to wait.
	// Move-clear so subsequent registrations go through the synchronous
	// path in WhenResolved().
	FOnEntitlementResolved Local = MoveTemp(OnResolved);
	OnResolved.Clear();
	Local.Broadcast();
	BroadcastAccountChanged();
}
