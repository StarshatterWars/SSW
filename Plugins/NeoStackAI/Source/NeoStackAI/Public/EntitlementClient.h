// Copyright 2025 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Delegates/Delegate.h"

/**
 * The licence verdict every gated surface asks: FNeoStackToolRegistry::Execute
 * (tools, MCP, native chat), the console commands, the update check, and the
 * composer status chip.
 *
 * Inputs, in order of authority:
 *   1. the live /api/access answer observed through FNeoStackAuthManager
 *      (signed in + plan, or a definite "no");
 *   2. the signed licence lease the gateway issued last time
 *      (Private/Auth/LicenceLease.h), honoured while the gateway is unreachable;
 *   3. a seven-day first-launch grace for a fresh install with no lease and
 *      no network, ended by the first live verdict of either kind.
 * Build variant 1 = packaged release, 0 = source build
 * (compile-time NEOSTACK_BUILD_VARIANT_BINARY); the inputs above apply to the
 * packaged release, while a source build resolves locally with no round-trip.
 *
 * Every refusal carries a machine-readable code (`neostack.entitlement.<code>:`
 * prefix on the tool output) so the agent can act on it with the
 * `neostack_account` tool instead of reading it aloud.
 */
enum class EEntitlementResult : uint8
{
	Unknown,           // Pre-check or in-flight
	Lifetime,          // lifetime licence (or a source build)
	ActiveSubscription,// signed in with an active paid plan
	NotEntitled,       // signed out, or the plan check says no
	NetworkError       // entitlement fetch failed (reason "fetch_failed")
};

/** Where the current "entitled" answer comes from. */
enum class ELicenceSource : uint8
{
	None,
	Live,
	Lease,
	Grace,
	SourceBuild,
};

/** Why tools are refused right now; None when they are not. */
enum class EEntitlementRefusal : uint8
{
	None,
	SignInRequired,
	VerificationPending,
	OrgRequired,
	NotEntitled,
	OfflineNoLease,
	OfflineLeaseExpired,
	VerificationLocked,
};

struct FEntitlementVerdict
{
	EEntitlementResult Result = EEntitlementResult::Unknown;
	bool bPending = false;
	ELicenceSource Source = ELicenceSource::None;
	EEntitlementRefusal Refusal = EEntitlementRefusal::None;
	/** "signed_out" | "org_required" | "fetch_failed" | a gateway reason | "" */
	FString Reason;
	int64 LeaseExpiresAt = 0;
	int64 GraceEndsAt = 0;
	bool bEntitled = false;
	/** The gateway could not be reached (auth resume, access fetch, or probe). */
	bool bUnreachable = false;
};

struct FEntitlementRefusalMessage
{
	FString Code;
	/** `neostack.entitlement.<code>: <text>` — what the agent and the user read. */
	FString Output;
};

/** The pure inputs of the verdict; see FEntitlementClient::Evaluate. */
struct FEntitlementEvaluateInputs
{
	bool bBinaryBuild = false;
	bool bChecked = false;
	bool bPending = false;
	EEntitlementResult Result = EEntitlementResult::Unknown;
	FString Reason;
	bool bSignedOut = true;
	bool bSigningIn = false;
	bool bUnreachable = false;
	bool bProbeUnreachable = false;
	bool bLeasePresent = false;
	bool bLeaseValid = false;
	int64 LeaseExpiresAt = 0;
	bool bGraceActive = false;
	int64 GraceEndsAt = 0;
};

DECLARE_MULTICAST_DELEGATE(FOnEntitlementResolved);
DECLARE_MULTICAST_DELEGATE(FOnEntitlementAccountChanged);

class NEOSTACKAI_API FEntitlementClient
{
public:
	static FEntitlementClient& Get();

	/** Fire the async HTTP request. One-shot per session. */
	void Check();

	/** Re-run the entitlement check after the startup one-shot has resolved. */
	void Refresh();

	/**
	 * True if the plugin should currently be allowed to operate: a live
	 * entitled verdict, else a valid lease, else an active first-launch grace.
	 * Source builds are always trusted. Callers that need to defer work past
	 * the in-flight window should register on OnResolved() instead of polling.
	 */
	bool IsEntitled() const;

	/** True while we're still waiting for the first response (binary builds
	 *  only — source builds skip the check and resolve synchronously). */
	bool IsCheckPending() const;

	/** Last raw classification from the server (or Unknown / NetworkError). */
	EEntitlementResult GetResult() const { return Result; }

	/** The full verdict, recomputed against the clock on every call. */
	FEntitlementVerdict GetVerdict() const;

	/** Pure state machine (inputs listed in FEntitlementInputs). */
	static FEntitlementVerdict Evaluate(const FEntitlementEvaluateInputs& In);

	/** The wire token for a refusal, e.g. "sign_in_required"; empty for None. */
	static const TCHAR* RefusalCodeToken(EEntitlementRefusal Refusal);
	/** The human/agent sentence for a refusal. */
	static FString RefusalText(EEntitlementRefusal Refusal);
	/** Code + prefixed output for a refusal. */
	static FEntitlementRefusalMessage RefusalFor(EEntitlementRefusal Refusal);
	/** What the gate returns right now. Refusal None yields an empty Code. */
	FEntitlementRefusalMessage CurrentRefusal() const;

	/**
	 * Legacy refusal text by raw result. Pure and static so it can be tested
	 * without a live session: only a real NotEntitled verdict may send someone
	 * to billing or sign-in; every other state must read as transient.
	 */
	static FString RefusalMessage(EEntitlementResult InResult, bool bPending);

	/** Convenience wrapper over the live verdict. */
	FString CurrentRefusalMessage() const { return CurrentRefusal().Output; }

	/** True once the HTTP call has resolved one way or another. */
	bool HasChecked() const { return bChecked; }

	/**
	 * Fires exactly once when bChecked flips true. Subscribers added after
	 * resolution are invoked synchronously before this returns so deferred work
	 * can register at any point without missing the event. Returns a removable
	 * handle when queued; returns an invalid handle when invoked synchronously.
	 */
	FDelegateHandle WhenResolved(TFunction<void()> Callback);

	/** Remove a queued WhenResolved callback. Safe to call with an invalid handle. */
	void RemoveWhenResolved(FDelegateHandle Handle);

	/** Last normalized access result JSON (empty when never fetched). */
	const FString& GetCachedAccountJson() const { return CachedAccountJson; }

	/** Fires whenever account cache or entitlement resolution changes (including refresh). */
	FOnEntitlementAccountChanged& OnAccountChanged() { return AccountChanged; }

	/** Forget the saved lease (explicit sign-out). */
	void ForgetLease();

#if WITH_DEV_AUTOMATION_TESTS
	/** Inject a clock (unix seconds) for lease/grace evaluation. Unset = wall clock. */
	static void SetClockForTest(TFunction<int64()> Clock);
	/** Force the verdict every gate consults while alive. */
	struct NEOSTACKAI_API FScopedOverride
	{
		explicit FScopedOverride(const FEntitlementVerdict& Verdict);
		~FScopedOverride();
	};
#endif

private:
	FEntitlementClient() = default;

	void HandleResponse(EEntitlementResult InResult, const FString* HttpBody = nullptr, const FString& InReason = FString());
	void BroadcastAccountChanged();

	/** Subscribe (once) to FNeoStackAuthManager::OnStateChanged. */
	void BindAuthObserver();
	/** Map the current auth state to a result; resolves/updates when definitive. */
	void EvaluateFromAuthState();

	/** Read the saved lease and grace record into memory. */
	void LoadOfflineState();
	/** Take the lease the gateway returned in the normalized access JSON. */
	void IngestLeaseFromAccess(const FString& NormalizedJson);
	/** Close the grace window after the first live verdict. */
	void EndGrace();
	/** GET /health to tell "signed out" from "cannot reach the gateway". */
	void ProbeGateway();
	FEntitlementEvaluateInputs CurrentInputs() const;
	static int64 NowSeconds();

	bool bRequestStarted = false; // one-shot guard; flips true when Check() fires
	bool bRequestInFlight = false; // true while an HTTP request is outstanding
	bool bChecked = false;        // flips true once a response (or its synthetic equivalent) arrives
	EEntitlementResult Result = EEntitlementResult::Unknown;
	FString Reason;
	// Last result surfaced via UE_LOG. The 300 s refresh ticker must only log
	// on a state change, so compare against this before emitting.
	EEntitlementResult LastLoggedResult = EEntitlementResult::Unknown;
	FOnEntitlementResolved OnResolved;
	FOnEntitlementAccountChanged AccountChanged;
	FString CachedAccountJson;
	FDelegateHandle AuthStateChangedHandle;

	// Offline state (binary builds only).
	bool bOfflineStateLoaded = false;
	bool bLeasePresent = false;
	bool bLeaseValid = false;
	int64 LeaseExpiresAt = 0;
	FString LeaseSubject;
	bool bGracePresent = false;
	int64 GraceStartedAt = 0;
	int64 GraceEndedAt = 0;
	bool bProbeInFlight = false;
	bool bProbeUnreachable = false;
	double ProbeCompletedAt = 0.0;
	FString LastLeaseLog;
};
