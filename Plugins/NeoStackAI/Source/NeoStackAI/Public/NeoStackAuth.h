// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "Containers/Ticker.h"
#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "HAL/CriticalSection.h"
#include "HttpFwd.h"
#include "Templates/UniquePtr.h"

namespace NeoStackAuthAsync { class FRequestOwner; }

// Clerk loopback-PKCE auth for the plugin (RFC 8252 / 7636). Semantics:
//   - refresh tokens are SINGLE-USE (rotation) and NEVER expire: every refresh
//     must persist the replacement before the new access token is exposed, or
//     the credential is bricked; refreshes are single-flight, and sign-out
//     revokes server-side (RFC 7009) because an unrevoked token is permanent.
//   - access tokens live ~24h; we still reuse for only 4 minutes (monotonic
//     clock, never JWT exp) so a revoked session can't linger.
//   - the loopback listener binds one of the FIXED registered ports
//     53685-53687 — Clerk redirect URIs are exact-match, no ephemeral ports.
//   - the active org rides the access token's flat `org_id` claim; profile
//     comes from /oauth/userinfo (the token response is tokens only).
//
// Session durability:
//   - CROSS-PROCESS SAFETY: the credential blob is shared by every editor
//     instance, so refresh holds a named system-wide mutex, re-reads the blob
//     first and ADOPTS a newer rotated token instead of burning a stale one.
//     `invalid_grant` only deletes the blob when the on-disk token matches the
//     one that actually failed (another instance's fresh credential survives).
//   - RESUME RETRY: a transient network failure during the silent resume keeps
//     the credential and retries with backoff instead of bouncing the user to
//     the browser sign-in.
//
// Threading: the public API and all delegate broadcasts are GAME THREAD only
// (the whole state machine runs there — no locks). The only worker thread is
// the loopback accept-wait; GetStateJsonThreadSafe() is the one cross-thread
// read, served from a mutex-guarded cached string.

struct FNeoStackAuthConfig
{
	// Production defaults are identical in source and packaged builds.
	FString ClerkFrontendApi;
	FString ClerkClientId;
	FString GatewayBaseUrl;
	// Environment is frozen at process startup. Development requires explicit
	// opt-in AND a complete endpoint/client tuple; stray env vars are ignored.
	static FNeoStackAuthConfig Resolve();
	static FNeoStackAuthConfig ResolveOverrides(bool bDevelopment, FString Frontend, FString Client, FString Gateway);
	// Never read an unscoped legacy credential into a different OAuth client.
	FString CredentialStoreKey() const;
};

enum class ENeoStackAuthStatus : uint8
{
	SignedOut,
	SigningIn,
	SignedIn,
};

struct FNeoStackUserProfile
{
	FString Id;
	FString Email;
	FString Name;
	FString PictureUrl;
};

struct FNeoStackAuthState
{
	ENeoStackAuthStatus Status = ENeoStackAuthStatus::SignedOut;
	FNeoStackUserProfile User;   // valid when SignedIn
	FString OrganizationId;      // may be empty (no org selected)
	FString EntitlementJson;     // normalized gateway access + usage result once fetched
	FString LastError;           // sticky message from the most recent failure
	// True when Status is SignedOut ONLY because NeoStack was unreachable
	// (silent resume exhausted its retries). The credential is still on disk
	// and a recovery ticker keeps trying, so this is not a real sign-out —
	// gates must not report a missing licence for a network fault.
	bool bUnreachable = false;
};

DECLARE_MULTICAST_DELEGATE(FOnNeoStackAuthStateChanged);

class NEOSTACKAI_API FNeoStackAuthManager
{
public:
	FNeoStackAuthManager();
	~FNeoStackAuthManager();

	// Load the persisted credential and, if present, silently resume the
	// session (refresh → SignedIn). Game thread.
	void Initialize();
	void Shutdown();

	const FNeoStackAuthState& GetState() const { return State; }
	FString GetStateJsonThreadSafe() const;

	// True when EntitlementJson says entitled === true (paid plan). Missing /
	// malformed / not-yet-fetched entitlement → false (locked until we know).
	// Game thread only.
	bool IsEntitled() const;

	// True while the initial resume / entitlement fetch hasn't settled yet, so
	// gates can say "verifying" instead of "denied". Game thread only.
	bool IsEntitlementPending() const;

	// Re-fetch gateway access and weekly usage (paywall "Check again"). Game thread.
	// Completion broadcasts OnStateChanged when the JSON updates.
	void RefreshEntitlement();

	// Begin the loopback-PKCE flow (opens the system browser). No-op while a
	// sign-in is already in flight. Game thread.
	void SignIn();

	// Best-effort server-side revoke, then clear local credential + state.
	// Game thread.
	void SignOut();

	// The org every gateway request acts in. The token pins whichever org was
	// active in the browser at sign-in, so the user may override it
	// (validated server-side). Empty override = the token's own claim.
	// Game thread.
	FString GetActiveOrgId() const
	{
		return ActiveOrgOverride.IsEmpty() ? State.OrganizationId : ActiveOrgOverride;
	}
	// Exact persisted override. Empty means follow the token claim.
	FString GetActiveOrgOverride() const { return ActiveOrgOverride; }
	// Persists the choice and broadcasts OnStateChanged — the gateway client
	// reconnects its sockets and the device link re-announces on that signal.
	void SetActiveOrgOverride(const FString& OrgId);

	// Supply a live bearer to native callers. Completion is on the game
	// thread; callers should request again periodically while active.
	void GetBearer(TFunction<void(bool bOk, const FString& TokenOrError)> Done, bool bForceRefresh = false)
	{
		EnsureBearer(MoveTemp(Done), bForceRefresh);
	}

	// Synchronous read of the cached access token — non-empty only while it is
	// inside the reuse window (mirrors EnsureBearer's AccessTokenTtlSeconds; no
	// refresh is attempted). Sync call paths (chat-provider auth headers) must
	// warm the token with GetBearer() first, then read this. Game thread only.
	FString GetCachedBearer() const
	{
		const bool bFresh = !AccessToken.IsEmpty() &&
			(FPlatformTime::Seconds() - AccessTokenObtainedAt) < 4.0 * 60.0;
		return bFresh ? AccessToken : FString();
	}

	// Broadcast on the game thread after every state transition.
	FOnNeoStackAuthStateChanged OnStateChanged;

private:
	friend class FNeoStackAuthManagerLifetimeTest;
	struct FPendingLogin;
	struct FLoginWork;
	bool bInitialized = false;
	bool bShutdown = false;
	FDelegateHandle PreExitHandle;
	TSharedPtr<NeoStackAuthAsync::FRequestOwner> HttpRequests;
	TUniquePtr<FLoginWork> LoginWork;
	FTSTicker::FDelegateHandle LoginTicker;
	uint64 LoginAttempt = 0;
#if WITH_DEV_AUTOMATION_TESTS
	TFunction<bool(const FString&)> PersistForTest;
	TFunction<bool(const FHttpRequestRef&)> HttpDispatchForTest;
	TFunction<void()> StartLoginForTest;
	TFunction<void(const FString&, TFunction<void(int32, TSharedPtr<FJsonObject>, const FString&)>)> AuthenticateForTest;
#endif

	FNeoStackAuthConfig Config;
	FNeoStackAuthState State;

	// Token slot (game thread only).
	FString AccessToken;
	double AccessTokenObtainedAt = 0.0; // FPlatformTime::Seconds
	FString RefreshToken;
	// Bumped by install/clear so async completions from a superseded session
	// (raced logout / new login) discard their results.
	uint64 Generation = 0;

	// User-chosen org override (empty = follow the token's claim). Persisted
	// with the credential; never touched by token refreshes.
	FString ActiveOrgOverride;

	// Single-flight refresh: callbacks queued while one is in flight.
	bool bRefreshInFlight = false;
	uint64 RefreshOperation = 1;
	uint64 CredentialLockOwner = 0;
	TArray<TFunction<void(bool, const FString&)>> RefreshWaiters;

	// Cross-process serialization of {read blob → refresh → persist blob}.
	// Held from just before the refresh HTTP call until its completion has
	// persisted the rotated token (acquire and release both on the game
	// thread — Windows named-mutex ownership is per-thread).
	TUniquePtr<FSystemWideCriticalSection> CredentialLock;
	FTSTicker::FDelegateHandle LockRetryTicker;

	// Silent-resume retry (transient failures only; invalid_grant is terminal).
	FTSTicker::FDelegateHandle ResumeRetryTicker;
	int32 ResumeRetryAttempt = 0;
	bool bResuming = false;
	// Slow recovery once the fast retries above are exhausted.
	FTSTicker::FDelegateHandle ResumeRecoveryTicker;
	// Backoff for a failed /api/access fetch.
	FTSTicker::FDelegateHandle EntitlementRetryTicker;
	int32 EntitlementRetryAttempt = 0;

	// True while the initial post-sign-in entitlement fetch is outstanding.
	bool bEntitlementFetchPending = false;
	// Supersedes stale access/usage callbacks after refreshes or org switches.
	uint64 EntitlementRequestGeneration = 0;

	TSharedPtr<FPendingLogin> PendingLogin;

	mutable FCriticalSection StateJsonLock;
	FString CachedStateJson;

	void SetState(TFunction<void(FNeoStackAuthState&)> Mutate);
	void RebuildStateJson();

	void StartLoginListener();
	void StartLoginAfterStateChange(uint64 ExpectedGeneration, uint64 ExpectedAttempt);
	void PublishSignedOutAfterClear(uint64 ClearedGeneration, uint64 ExpectedAttempt);
	void CancelPendingLogin();
	bool PollLogin();
	void SendOwnedRequest(const FHttpRequestRef& Request,
		TFunction<void(FHttpRequestPtr, FHttpResponsePtr, bool)> Done);
	void OnLoginCode(uint64 LoginGeneration, bool bOk, const FString& CodeOrError);
	void ExchangeCode(const FString& Code, const FString& Verifier, const FString& RedirectUri);
	void InstallTokens(const TSharedPtr<FJsonObject>& Body);
	// Display-only org claim read (no signature check — the gateway verifies).
	static FString OrgIdFromAccessToken(const FString& InAccessToken);
	// GET /oauth/userinfo → State.User; best-effort, re-persists on success.
	void FetchUserProfile(uint64 SessionGeneration);
	void ResumePersistedSession();
	void BeginResumeWithState(TFunction<void(FNeoStackAuthState&)> Mutate);
	// One silent-resume attempt: refresh the credential and go SignedIn, or
	// hand the failure to ScheduleResumeRetry. Shared by the initial resume,
	// the fast retry ticker, and the slow recovery ticker.
	void AttemptResume();
	void ScheduleResumeRetry(const FString& LastError);
	// Keep trying, slowly, after the fast retries are spent — the credential
	// is still good, we just could not reach NeoStack.
	void ScheduleResumeRecovery();
	// Re-fetch /api/access after a transient failure, with backoff.
	void ScheduleEntitlementRetry();
	void CancelResumeRetry();
	void AfterSignedIn();

	// Hand a currently-valid bearer to Done (refreshing if stale). Game thread.
	void EnsureBearer(TFunction<void(bool bOk, const FString& TokenOrError)> Done, bool bForceRefresh = false);
	// Refresh pipeline: acquire the cross-process lock (retrying briefly),
	// adopt any newer on-disk token, then send the rotation request.
	void AcquireLockAndRefresh(uint64 RefreshGeneration, uint64 Operation, int32 LockAttempt);
	void SendRefreshRequest(uint64 RefreshGeneration, uint64 Operation, bool bRetriedAfterAdopt);
	void FinishRefresh(uint64 Operation, bool bOk, const FString& TokenOrError);
	void DispatchRefreshWaiters(TArray<TFunction<void(bool, const FString&)>>&& Waiters,
		uint64 CompletedGeneration, bool bOk, const FString& TokenOrError);
	// True if the on-disk blob holds a different (newer) refresh token than
	// memory; adopts it into RefreshToken when found.
	bool AdoptDiskCredentialIfNewer();
	void ReleaseCredentialLock(uint64 ExpectedOperation = 0);

	void RequestAuthenticate(const FString& FormBody, TFunction<void(int32 Status, TSharedPtr<FJsonObject> Body, const FString& RawBody)> Done);

	bool PersistCredential(bool bInteractiveLock = false) const;
	void ClearSlot();

	// Fetch and normalize /api/access plus /api/usage from the gateway.
	void FetchEntitlement(uint64 SessionGeneration);
};
