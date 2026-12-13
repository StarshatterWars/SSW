// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NeoStackAuth.h"
#include "Auth/LicenceLease.h"
#include "Interfaces/IHttpRequest.h"
#include "Dom/JsonObject.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoStackProductionDefaultsTest, "NeoStack.NativeChat.Auth.ProductionDefaults",
 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNeoStackProductionDefaultsTest::RunTest(const FString&)
{
 const auto Production = FNeoStackAuthConfig::ResolveOverrides(false, FString(), FString(), FString());
 TestEqual(TEXT("Every build defaults to production Clerk"), Production.ClerkFrontendApi, FString(TEXT("https://clerk.neostack.dev")));
 TestEqual(TEXT("Every build uses the production plugin OAuth client"), Production.ClerkClientId, FString(TEXT("KHysI5D09oNi1qAN")));
 TestEqual(TEXT("Every build defaults to production gateway"), Production.GatewayBaseUrl, FString(TEXT("https://gateway.neostack.dev")));
 const auto Stray = FNeoStackAuthConfig::ResolveOverrides(false, TEXT("https://dev.example"), TEXT("dev-client"), TEXT("http://localhost:9000"));
 TestEqual(TEXT("Stray overrides cannot change production without opt-in"), Stray.CredentialStoreKey(), Production.CredentialStoreKey());
 const auto Partial = FNeoStackAuthConfig::ResolveOverrides(true, TEXT("https://dev.example"), TEXT("dev-client"), FString());
 TestEqual(TEXT("Incomplete development tuple does not mix auth and gateway"), Partial.CredentialStoreKey(), Production.CredentialStoreKey());
 const auto Dev = FNeoStackAuthConfig::ResolveOverrides(true, TEXT(" https://dev.example/ "), TEXT(" dev-client "), TEXT(" http://localhost:9000/ "));
 TestEqual(TEXT("Explicit complete development setup is available"), Dev.GatewayBaseUrl, FString(TEXT("http://localhost:9000")));
 TestNotEqual(TEXT("Development cannot read production credential storage"), Dev.CredentialStoreKey(), Production.CredentialStoreKey());
 TestNotEqual(TEXT("Legacy unscoped storage is never resumed across deployments"), Production.CredentialStoreKey(), FString(TEXT("credential-nsai")));
 auto OtherClient = Dev; OtherClient.ClerkClientId = TEXT("another-client");
 TestNotEqual(TEXT("Different OAuth clients cannot rotate each other's refresh tokens"), OtherClient.CredentialStoreKey(), Dev.CredentialStoreKey());
 auto OtherGateway = Dev; OtherGateway.GatewayBaseUrl = TEXT("http://localhost:9001");
 TestNotEqual(TEXT("Different gateways have isolated credentials"), OtherGateway.CredentialStoreKey(), Dev.CredentialStoreKey());
 return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoStackAuthManagerLifetimeTest, "NeoStack.NativeChat.Auth.ManagerLifetime",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNeoStackAuthManagerLifetimeTest::RunTest(const FString&)
{
	using FTokenDone = TFunction<void(int32, TSharedPtr<FJsonObject>, const FString&)>;
	const auto Tokens = [](const TCHAR* Access, const TCHAR* Refresh)
	{
		auto Body = MakeShared<FJsonObject>();
		Body->SetStringField(TEXT("access_token"), Access);
		Body->SetStringField(TEXT("refresh_token"), Refresh);
		return Body;
	};
	const auto ParseSavedRefresh = [&](const FString& Json)
	{
		TSharedPtr<FJsonObject> Body;
		FString Value;
		if (FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Body) && Body)
			Body->TryGetStringField(TEXT("refreshToken"), Value);
		return Value;
	};
	// These managers are never initialized: no credential reads, browser,
	// real named mutex, network dispatch, device-link or credential deletion.
	{
		TArray<FTokenDone> TokenCompletions;
		FNeoStackAuthManager Manager;
		Manager.HttpDispatchForTest = [](const FHttpRequestRef&) { return false; };
		Manager.AuthenticateForTest = [&](const FString&, FTokenDone Done) { TokenCompletions.Add(MoveTemp(Done)); };
		int32 Saves = 0, OldWaiters = 0, NewWaiters = 0;
		Manager.PersistForTest = [&](const FString& Json)
		{
			++Saves;
			TestEqual(TEXT("Interactive replacement persists the new refresh token"), ParseSavedRefresh(Json), FString(TEXT("synthetic-interactive-refresh")));
			TestEqual(TEXT("No old waiter ran before persistence"), OldWaiters, 0);
			return true;
		};
		Manager.RefreshToken = TEXT("synthetic-old-refresh");
		Manager.bRefreshInFlight = true;
		const uint64 OldOperation = Manager.RefreshOperation;
		Manager.CredentialLockOwner = OldOperation; // Identity only; no OS mutex.
		Manager.EnsureBearer([&](bool bOk, const FString& Value)
		{
			++OldWaiters;
			TestTrue(TEXT("Superseded waiter succeeds only after checked installation"), bOk && Saves == 1);
			TestEqual(TEXT("Waiter receives the interactive bearer"), Value, FString(TEXT("synthetic-interactive-access")));
			// A consumer starts a separate operation during publication. Put it
			// in flight before calling the real admission API so no disk is read.
			++Manager.RefreshOperation;
			Manager.CredentialLockOwner = Manager.RefreshOperation;
			Manager.bRefreshInFlight = true;
			Manager.bResuming = true;
			Manager.AccessToken.Empty();
			Manager.EnsureBearer([&](bool, const FString&) { ++NewWaiters; });
		});
		Manager.bResuming = true;
		Manager.AttemptResume(); // Its stale waiter must not clear a later resume.
		Manager.SendRefreshRequest(Manager.Generation, OldOperation, false);
		if (!TestEqual(TEXT("Actual refresh pipeline reaches synthetic dispatcher"), TokenCompletions.Num(), 1)) return false;
		Manager.InstallTokens(Tokens(TEXT("synthetic-interactive-access"), TEXT("synthetic-interactive-refresh")));
		TestEqual(TEXT("Interactive sign-in resolves old refresh waiter exactly once"), OldWaiters, 1);
		TestEqual(TEXT("Reentrant waiter is retained in its own operation"), Manager.RefreshWaiters.Num(), 1);
		TestTrue(TEXT("Reentrant operation remains in flight"), Manager.bRefreshInFlight);
		TestTrue(TEXT("Old resume callback cannot clear the new resume owner"), Manager.bResuming);
		const uint64 NewOperation = Manager.RefreshOperation;
		auto StaleCompletion = MoveTemp(TokenCompletions[0]);
		StaleCompletion(200, Tokens(TEXT("stale-access"), TEXT("stale-refresh")), FString());
		TestEqual(TEXT("Stale refresh cannot overwrite interactive credential"), Manager.RefreshToken, FString(TEXT("synthetic-interactive-refresh")));
		TestEqual(TEXT("Stale refresh cannot persist again"), Saves, 1);
		TestEqual(TEXT("Stale refresh cannot release a newer operation's lock"), Manager.CredentialLockOwner, NewOperation);
		TestEqual(TEXT("Stale refresh cannot complete new waiters"), NewWaiters, 0);
		Manager.FinishRefresh(NewOperation, false, TEXT("synthetic-failure"));
		TestEqual(TEXT("New operation independently completes its waiter"), NewWaiters, 1);
		Manager.ReleaseCredentialLock(NewOperation);
		TestEqual(TEXT("Exact lock owner can retire its identity"), Manager.CredentialLockOwner, uint64(0));
	}
	{
		FNeoStackAuthManager Manager;
		Manager.HttpDispatchForTest = [](const FHttpRequestRef&) { return false; };
		int32 Saves = 0, Calls = 0;
		Manager.PersistForTest = [&](const FString&) { ++Saves; return false; };
		Manager.RefreshToken = TEXT("synthetic-original");
		Manager.bRefreshInFlight = true;
		Manager.EnsureBearer([&](bool bOk, const FString& Value)
		{
			++Calls;
			TestFalse(TEXT("Failed interactive persistence never releases a successful bearer"), bOk);
			TestTrue(TEXT("Persistence error is actionable"), Value.Contains(TEXT("Could not save")));
			TestEqual(TEXT("Persistence attempted before failure delivery"), Saves, 1);
		});
		Manager.InstallTokens(Tokens(TEXT("synthetic-not-published"), TEXT("synthetic-unsaved-replacement")));
		TestEqual(TEXT("Old waiter fails once instead of hanging"), Calls, 1);
		TestTrue(TEXT("Failed save leaves no active bearer or refresh wait"), Manager.AccessToken.IsEmpty() && !Manager.bRefreshInFlight && Manager.RefreshWaiters.IsEmpty());
		TestTrue(TEXT("Failed save is not signed-in success"), Manager.State.Status == ENeoStackAuthStatus::SignedOut);
		TestEqual(TEXT("New rotating token remains in memory for recovery"), Manager.RefreshToken, FString(TEXT("synthetic-unsaved-replacement")));
	}
	{
		FTokenDone Completion;
		FNeoStackAuthManager Manager;
		Manager.AuthenticateForTest = [&](const FString&, FTokenDone Done) { Completion = MoveTemp(Done); };
		Manager.PersistForTest = [&](const FString& Json)
		{
			TestEqual(TEXT("Refresh save attempts the rotated credential"), ParseSavedRefresh(Json), FString(TEXT("synthetic-rotated")));
			return false;
		};
		Manager.RefreshToken = TEXT("synthetic-before-rotation");
		Manager.bRefreshInFlight = true;
		int32 Calls = 0;
		Manager.EnsureBearer([&](bool bOk, const FString& Value)
		{
			++Calls;
			TestTrue(TEXT("Refresh persistence refusal is failure with reason"), !bOk && Value.Contains(TEXT("Could not save")));
		});
		Manager.SendRefreshRequest(Manager.Generation, Manager.RefreshOperation, false);
		if (!TestTrue(TEXT("Refresh dispatcher receives operation"), bool(Completion))) return false;
		Completion(200, Tokens(TEXT("synthetic-hidden-bearer"), TEXT("synthetic-rotated")), FString());
		TestEqual(TEXT("Failed rotation save completes once"), Calls, 1);
		TestTrue(TEXT("Unsaved access token is not exposed"), Manager.AccessToken.IsEmpty());
		TestEqual(TEXT("New refresh token is not replaced with consumed old token"), Manager.RefreshToken, FString(TEXT("synthetic-rotated")));
	}
	{
		TArray<FTokenDone> Completions;
		FNeoStackAuthManager Manager;
		Manager.AuthenticateForTest = [&](const FString&, FTokenDone Done) { Completions.Add(MoveTemp(Done)); };
		int32 Saves = 0;
		Manager.PersistForTest = [&](const FString&) { ++Saves; return true; };
		Manager.ExchangeCode(TEXT("synthetic-code"), TEXT("synthetic-verifier"), TEXT("http://127.0.0.1/callback"));
		if (!TestEqual(TEXT("First exchange admitted through real pipeline"), Completions.Num(), 1)) return false;
		const uint64 OriginalGeneration = Manager.Generation;
		Manager.CancelPendingLogin(); // A second sign-in supersedes the first attempt.
		auto Stale = MoveTemp(Completions[0]);
		Stale(200, Tokens(TEXT("stale-access"), TEXT("stale-refresh")), FString());
		TestEqual(TEXT("Attempt supersession need not change account generation"), Manager.Generation, OriginalGeneration);
		TestEqual(TEXT("Stale same-generation exchange cannot persist tokens"), Saves, 0);
		TestTrue(TEXT("Stale exchange leaves token slot untouched"), Manager.AccessToken.IsEmpty() && Manager.RefreshToken.IsEmpty());
		Manager.ExchangeCode(TEXT("new-code"), TEXT("new-verifier"), TEXT("http://127.0.0.1/callback"));
		if (!TestEqual(TEXT("Second synthetic exchange admitted"), Completions.Num(), 2)) return false;
		auto AfterShutdown = MoveTemp(Completions[1]);
		Manager.Shutdown();
		AfterShutdown(200, Tokens(TEXT("late-access"), TEXT("late-refresh")), FString());
		TestEqual(TEXT("Late exchange after shutdown cannot persist"), Saves, 0);
	}
	{
		FNeoStackAuthManager Manager;
		Manager.RefreshToken = TEXT("synthetic-queued");
		Manager.bRefreshInFlight = true;
		int32 Rejected = 0, Released = 0;
		TSharedPtr<int32> Marker = MakeShared<int32>(1);
		const TWeakPtr<int32> WeakMarker = Marker;
		for (int32 Index = 0; Index < 64; ++Index)
			Manager.EnsureBearer([Marker, &Released](bool, const FString&) { ++Released; });
		Manager.EnsureBearer([&](bool bOk, const FString& Reason)
		{
			++Rejected;
			TestTrue(TEXT("Over-capacity waiter receives honest refusal"), !bOk && Reason.Contains(TEXT("Too many")));
		});
		TestEqual(TEXT("Pending bearer consumers are bounded"), Manager.RefreshWaiters.Num(), 64);
		TestEqual(TEXT("Excess consumer is rejected once"), Rejected, 1);
		Marker.Reset();
		Manager.Shutdown();
		TestFalse(TEXT("Shutdown drops retained consumer captures"), WeakMarker.IsValid());
		TestEqual(TEXT("Shutdown does not invoke stopped consumers"), Released, 0);
		Manager.EnsureBearer([&](bool, const FString&) { ++Released; });
		TestEqual(TEXT("Stopped manager refuses late consumer without callback"), Released, 0);
	}
	{
		FNeoStackAuthManager Manager;
		int32 ListenerStarts = 0;
		Manager.StartLoginForTest = [&] { ++ListenerStarts; };
		const uint64 BeforeGeneration = Manager.Generation, BeforeAttempt = Manager.LoginAttempt;
		const auto Observer = Manager.OnStateChanged.AddLambda([&]
		{
			if (Manager.State.Status == ENeoStackAuthStatus::SigningIn) Manager.ClearSlot();
		});
		Manager.SetState([](FNeoStackAuthState& State) { State.Status = ENeoStackAuthStatus::SigningIn; });
		Manager.StartLoginAfterStateChange(BeforeGeneration, BeforeAttempt);
		TestEqual(TEXT("Observer-cleared sign-in cannot start a listener"), ListenerStarts, 0);
		Manager.OnStateChanged.Remove(Observer);
		const uint64 CurrentGeneration = Manager.Generation, CurrentAttempt = Manager.LoginAttempt;
		Manager.StartLoginAfterStateChange(CurrentGeneration, CurrentAttempt);
		TestEqual(TEXT("Current transition reaches intercepted listener"), ListenerStarts, 1);
		Manager.CancelPendingLogin();
		Manager.StartLoginAfterStateChange(CurrentGeneration, CurrentAttempt);
		TestEqual(TEXT("Superseded same-generation transition cannot start a listener"), ListenerStarts, 1);
	}
	{
		FNeoStackAuthManager Manager;
		Manager.HttpDispatchForTest = [](const FHttpRequestRef&) { return false; };
		Manager.PersistForTest = [](const FString&) { return true; };
		Manager.RefreshToken = TEXT("synthetic-old-session");
		Manager.bRefreshInFlight = true;
		Manager.CredentialLockOwner = Manager.RefreshOperation;
		uint64 ReplacementOperation = 0;
		Manager.EnsureBearer([&](bool bOk, const FString&)
		{
			TestFalse(TEXT("Cleared session notifies old waiter of failure"), bOk);
			TestEqual(TEXT("Old lock identity is retired before waiter runs"), Manager.CredentialLockOwner, uint64(0));
			Manager.InstallTokens(Tokens(TEXT("replacement-access"), TEXT("replacement-refresh")));
			ReplacementOperation = ++Manager.RefreshOperation;
			Manager.CredentialLockOwner = ReplacementOperation;
			Manager.bRefreshInFlight = true;
		});
		const uint64 ClearedGeneration = Manager.Generation + 1;
		const uint64 ClearedAttempt = Manager.LoginAttempt;
		Manager.ClearSlot(); // Same shared signout boundary, without deleting a real credential.
		Manager.PublishSignedOutAfterClear(ClearedGeneration, ClearedAttempt);
		TestTrue(TEXT("Old signout cannot reset replacement login"), Manager.State.Status == ENeoStackAuthStatus::SignedIn);
		TestEqual(TEXT("Old signout cannot release replacement lock identity"), Manager.CredentialLockOwner, ReplacementOperation);
		TestEqual(TEXT("Replacement credential survives old publication"), Manager.RefreshToken, FString(TEXT("replacement-refresh")));
	}
	{
		FNeoStackAuthManager Manager;
		const uint64 ClearedGeneration = Manager.Generation + 1;
		const uint64 ClearedAttempt = Manager.LoginAttempt;
		Manager.RefreshWaiters.Add([&](bool, const FString&)
		{
			Manager.CancelPendingLogin(); // New browser attempt identity, without opening a browser.
			Manager.SetState([](FNeoStackAuthState& State) { State.Status = ENeoStackAuthStatus::SigningIn; });
		});
		Manager.ClearSlot();
		Manager.PublishSignedOutAfterClear(ClearedGeneration, ClearedAttempt);
		TestEqual(TEXT("New pending browser attempt need not change account generation"), Manager.Generation, ClearedGeneration);
		TestTrue(TEXT("Old signout cannot overwrite a same-generation replacement attempt"), Manager.State.Status == ENeoStackAuthStatus::SigningIn);
	}
	{
		FNeoStackAuthManager Manager;
		Manager.PersistForTest = [](const FString&) { return true; };
		int32 ProfileDispatches = 0;
		uint64 ClearedEntitlementGeneration = 0;
		Manager.HttpDispatchForTest = [&](const FHttpRequestRef&)
		{
			++ProfileDispatches;
			Manager.ClearSlot();
			Manager.SetState([](FNeoStackAuthState& State) { State = FNeoStackAuthState(); });
			ClearedEntitlementGeneration = Manager.EntitlementRequestGeneration;
			return false; // Simulates an inline callback changing account ownership.
		};
		Manager.InstallTokens(Tokens(TEXT("synthetic-profile-access"), TEXT("synthetic-profile-refresh")));
		TestEqual(TEXT("Profile boundary exercised through owned request dispatch"), ProfileDispatches, 1);
		TestEqual(TEXT("Post-profile continuation cannot start entitlement for a cleared session"), Manager.EntitlementRequestGeneration, ClearedEntitlementGeneration);
		TestTrue(TEXT("Post-profile continuation leaves replacement state intact"), Manager.State.Status == ENeoStackAuthStatus::SignedOut && Manager.State.LastError.IsEmpty());
	}
	{
		FNeoStackAuthManager Manager;
		Manager.AccessToken = TEXT("synthetic-fresh-resume");
		Manager.AccessTokenObtainedAt = FPlatformTime::Seconds();
		Manager.bResuming = true;
		uint64 ClearedEntitlementGeneration = 0;
		Manager.OnStateChanged.AddLambda([&]
		{
			if (Manager.State.Status != ENeoStackAuthStatus::SignedIn) return;
			Manager.ClearSlot();
			Manager.SetState([](FNeoStackAuthState& NewState) { NewState = FNeoStackAuthState(); });
			ClearedEntitlementGeneration = Manager.EntitlementRequestGeneration;
		});
		Manager.AttemptResume(); // Fresh synthetic bearer avoids all persistence/HTTP.
		TestEqual(TEXT("Resume state callback cannot start entitlement after clearing ownership"), Manager.EntitlementRequestGeneration, ClearedEntitlementGeneration);
		TestTrue(TEXT("Resume does not overwrite the observer's signed-out state"), Manager.State.Status == ENeoStackAuthStatus::SignedOut && Manager.State.LastError.IsEmpty());
	}
	{
		FNeoStackAuthManager Manager;
		Manager.RefreshToken = TEXT("synthetic-initial-resume");
		Manager.bRefreshInFlight = true; // Admission would queue without reading disk.
		Manager.OnStateChanged.AddLambda([&]
		{
			if (Manager.State.Status == ENeoStackAuthStatus::SigningIn) Manager.Shutdown();
		});
		Manager.BeginResumeWithState([](FNeoStackAuthState& State) { State.Status = ENeoStackAuthStatus::SigningIn; });
		TestTrue(TEXT("Initial-resume state observer may stop the manager"), Manager.bShutdown);
		TestFalse(TEXT("Stopped initial resume cannot resurrect its pending flag"), Manager.bResuming);
		TestTrue(TEXT("Stopped initial resume queues no bearer consumer"), Manager.RefreshWaiters.IsEmpty());
	}
	{
		FNeoStackAuthManager Manager;
		Manager.RefreshToken = TEXT("synthetic-recovery");
		Manager.bRefreshInFlight = true;
		Manager.State.bUnreachable = true;
		const uint64 OriginalGeneration = Manager.Generation;
		Manager.OnStateChanged.AddLambda([&]
		{
			if (Manager.State.Status != ENeoStackAuthStatus::SigningIn) return;
			Manager.CancelPendingLogin(); // Models a new browser identity, no browser launch.
			Manager.bResuming = false;
		});
		// The same helper is called by initial resume and the recovery ticker.
		Manager.BeginResumeWithState([](FNeoStackAuthState& State) { State.Status = ENeoStackAuthStatus::SigningIn; });
		TestEqual(TEXT("Browser supersession can preserve account generation"), Manager.Generation, OriginalGeneration);
		TestTrue(TEXT("Recovery broadcast cannot launch old resume after browser supersession"), Manager.RefreshWaiters.IsEmpty() && !Manager.bResuming);
	}
	{
		FTokenDone Completion;
		FNeoStackAuthManager Manager;
		Manager.RefreshToken = TEXT("synthetic-delayed-resume");
		Manager.bRefreshInFlight = true;
		Manager.PersistForTest = [](const FString&) { return true; };
		Manager.AuthenticateForTest = [&](const FString&, FTokenDone Done) { Completion = MoveTemp(Done); };
		Manager.BeginResumeWithState([](FNeoStackAuthState& State) { State.Status = ENeoStackAuthStatus::SigningIn; });
		TestEqual(TEXT("Actual resume awaits one deferred bearer"), Manager.RefreshWaiters.Num(), 1);
		Manager.SendRefreshRequest(Manager.Generation, Manager.RefreshOperation, false);
		if (!TestTrue(TEXT("Deferred refresh reached synthetic token dispatcher"), bool(Completion))) return false;
		const uint64 OriginalGeneration = Manager.Generation;
		const uint64 BeforeEntitlement = Manager.EntitlementRequestGeneration;
		Manager.CancelPendingLogin();
		Manager.bResuming = false;
		Completion(200, Tokens(TEXT("synthetic-refreshed-access"), TEXT("synthetic-refreshed-slot")), FString());
		TestEqual(TEXT("No interactive token installation occurred yet"), Manager.Generation, OriginalGeneration);
		TestTrue(TEXT("Old refresh cannot replace the active browser's SigningIn state"), Manager.State.Status == ENeoStackAuthStatus::SigningIn);
		TestEqual(TEXT("Superseded resume cannot launch entitlement"), Manager.EntitlementRequestGeneration, BeforeEntitlement);
		TestFalse(TEXT("Superseded resume remains retired"), Manager.bResuming);
	}
	{
		FNeoStackAuthManager Manager;
		Manager.State.Status = ENeoStackAuthStatus::SignedIn;
		Manager.ActiveOrgOverride = TEXT("synthetic-org-a");
		Manager.AccessToken = TEXT("synthetic-fresh-access");
		Manager.AccessTokenObtainedAt = FPlatformTime::Seconds();
		int32 Dispatches = 0;
		Manager.HttpDispatchForTest = [&](const FHttpRequestRef&) { return ++Dispatches != 1; };
		bool bReplaced = false;
		Manager.OnStateChanged.AddLambda([&]
		{
			if (bReplaced || Manager.State.LastError.IsEmpty()) return;
			bReplaced = true;
			Manager.ActiveOrgOverride = TEXT("synthetic-org-b"); // No real preference persistence.
			Manager.FetchEntitlement(Manager.Generation);
		});
		Manager.FetchEntitlement(Manager.Generation);
		TestTrue(TEXT("Failed access broadcast starts a new owned request"), bReplaced && Dispatches == 2 && Manager.bEntitlementFetchPending);
		TestEqual(TEXT("Old failure cannot increment retry count for the new organization"), Manager.EntitlementRetryAttempt, 0);
		TestFalse(TEXT("Old failure cannot schedule a retry over replacement access work"), Manager.EntitlementRetryTicker.IsValid());
	}
	{
		FNeoStackAuthManager Manager;
		Manager.bRefreshInFlight = true;
		Manager.AccessToken = TEXT("stable-published-value");
		int32 Calls = 0;
		Manager.RefreshWaiters.Add([&](bool bOk, const FString& Value)
		{
			++Calls;
			Manager.AccessToken = TEXT("mutated-during-callback");
			TestTrue(TEXT("First waiter keeps an owned stable value"), bOk && Value == TEXT("stable-published-value"));
			Manager.Shutdown();
		});
		Manager.RefreshWaiters.Add([&](bool, const FString&) { ++Calls; });
		Manager.FinishRefresh(Manager.RefreshOperation, true, Manager.AccessToken);
		TestEqual(TEXT("Reentrant shutdown stops remaining detached callbacks"), Calls, 1);
		TestTrue(TEXT("Detached list does not reappear after shutdown"), Manager.RefreshWaiters.IsEmpty());
	}
	{
		// A signed-in session with no organization is a picker problem, not a
		// network fault: the reason says so, nothing is sent, nothing retries.
		FNeoStackAuthManager Manager;
		int32 Dispatches = 0;
		Manager.HttpDispatchForTest = [&](const FHttpRequestRef&) { ++Dispatches; return false; };
		Manager.State.Status = ENeoStackAuthStatus::SignedIn;
		Manager.State.User.Id = TEXT("user_test");
		Manager.State.OrganizationId.Empty();
		Manager.ActiveOrgOverride.Empty();
		Manager.FetchEntitlement(Manager.Generation);
		TestEqual(TEXT("No access request is sent without an organization"), Dispatches, 0);
		TestTrue(TEXT("Missing organization is reported as org_required"), Manager.State.EntitlementJson.Contains(TEXT("\"reason\":\"org_required\"")));
		TestFalse(TEXT("Missing organization is not dressed up as fetch_failed"), Manager.State.EntitlementJson.Contains(TEXT("fetch_failed")));
		TestFalse(TEXT("Missing organization does not schedule a retry"), Manager.EntitlementRetryTicker.IsValid());
		TestFalse(TEXT("Missing organization is not a pending fetch"), Manager.bEntitlementFetchPending);
	}
	{
		// The access request identifies this install so the gateway can bind
		// a licence lease to it.
		FNeoStackAuthManager Manager;
		FString ClientKeyHeader;
		Manager.HttpDispatchForTest = [&](const FHttpRequestRef& Request) { ClientKeyHeader = Request->GetHeader(TEXT("x-neostack-client-key")); return false; };
		Manager.State.Status = ENeoStackAuthStatus::SignedIn;
		Manager.State.User.Id = TEXT("user_test");
		Manager.ActiveOrgOverride = TEXT("synthetic-org");
		Manager.AccessToken = TEXT("synthetic-fresh-access");
		Manager.AccessTokenObtainedAt = FPlatformTime::Seconds();
		Manager.FetchEntitlement(Manager.Generation);
		TestEqual(TEXT("The access request carries the install's client key"), ClientKeyHeader, NeoStackLicenceLease::ClientKey());
		TestEqual(TEXT("The client key is a hex sha256"), ClientKeyHeader.Len(), 64);
	}
	return true;
}
#endif
