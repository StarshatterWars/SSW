// Copyright 2026 Betide Studio. All Rights Reserved.

#include "NeoStackAuth.h"
#include "NeoStackUrl.h"
#include "NeoTelemetry.h"

#include "Auth/AuthRequestOwner.h"
#include "Auth/LoginListenerWorker.h"
#include "Misc/CoreDelegates.h"
#include "Misc/SecureHash.h"
#include "GenericPlatform/GenericPlatformHttp.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "IPAddress.h"
#include "Misc/Base64.h"
#include "Auth/LicenceLease.h"
#include "EntitlementClient.h"
#include "NeoStackAuthCrypto.h"
#include "NeoStackAIModule.h"
#include "NeoStackDeviceLink.h"
#include "NeoGatewayClient.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

namespace NeoStackAuthManagerPrivate
{
	// Reuse an access token for 4 minutes. Clerk access tokens live ~24h, but
	// the short reuse window keeps a revoked session from lingering; monotonic
	// clock so wall-clock skew can't make a dead token look fresh.
	constexpr double AccessTokenTtlSeconds = 4.0 * 60.0;
	// Clerk redirect URIs are exact-match; these three loopback ports are
	// registered for the plugin's OAuth application.
	constexpr int32 RedirectPorts[] = { 53685, 53686, 53687 };
	const TCHAR* OAuthScopes = TEXT("profile email offline_access user:org:read");

	// Cross-process credential lock: try every 0.5s; another instance holds it
	// only for the duration of one refresh round-trip, so 20 tries (~10s)
	// outlasts any healthy holder. Past that we proceed unlocked (best effort)
	// rather than wedging sign-in forever behind a stuck peer.
	constexpr float LockRetrySeconds = 0.5f;
	constexpr int32 MaxLockAttempts = 20;

	// Silent-resume retry backoff: 5s doubling to a 60s cap. After the cap'd
	// attempts (~5 minutes of trying) we surface SignedOut but KEEP the
	// credential and flag the state unreachable.
	constexpr int32 MaxResumeAttempts = 8;

	// …and then keep trying at this interval for as long as the editor is
	// open, so a network outage during startup does not cost the whole
	// session.
	constexpr double ResumeRecoverySeconds = 300.0;

	// /api/access backoff: 4s doubling to a 32s cap, five attempts (~1 minute).
	constexpr int32 MaxEntitlementRetries = 5;

	FString UrlEncode(const FString& Value)
	{
		return FGenericPlatformHttp::UrlEncode(Value);
	}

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

	FString SerializeJson(const TSharedRef<FJsonObject>& Object)
	{
		FString Out;
		const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
			TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
		FJsonSerializer::Serialize(Object, Writer);
		return Out;
	}

	FString PlanNameFor(const FString& Tier, bool bOwnsLifetime)
	{
		if (Tier == TEXT("trial")) return TEXT("NeoStack Trial");
		if (Tier == TEXT("pro")) return TEXT("NeoStack Pro");
		if (Tier == TEXT("comp")) return TEXT("Complimentary");
		if (bOwnsLifetime) return TEXT("Lifetime");
		return TEXT("Free");
	}

	FString SerializeJsonValue(const TSharedPtr<FJsonValue>& Value)
	{
		if (!Value.IsValid())
		{
			return TEXT("null");
		}
		FString Out;
		const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
			TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
		FJsonSerializer::Serialize(Value.ToSharedRef(), TEXT(""), Writer);
		return Out;
	}


}

FNeoStackAuthConfig FNeoStackAuthConfig::ResolveOverrides(bool bDevelopment, FString Frontend, FString Client, FString Gateway)
{
	FNeoStackAuthConfig Config;
	Config.ClerkFrontendApi = TEXT("https://clerk.neostack.dev");
	Config.ClerkClientId = TEXT("KHysI5D09oNi1qAN");
	Config.GatewayBaseUrl = TEXT("https://gateway.neostack.dev");
	Frontend.TrimStartAndEndInline(); Client.TrimStartAndEndInline(); Gateway.TrimStartAndEndInline();
	if (bDevelopment && !Frontend.IsEmpty() && !Client.IsEmpty() && !Gateway.IsEmpty())
	{
		Frontend.RemoveFromEnd(TEXT("/")); Gateway.RemoveFromEnd(TEXT("/"));
		Config.ClerkFrontendApi = MoveTemp(Frontend);
		Config.ClerkClientId = MoveTemp(Client);
		Config.GatewayBaseUrl = MoveTemp(Gateway);
	}
	return Config;
}

FNeoStackAuthConfig FNeoStackAuthConfig::Resolve()
{
	static const FNeoStackAuthConfig Config = ResolveOverrides(
		FPlatformMisc::GetEnvironmentVariable(TEXT("NEOSTACK_DEVELOPMENT")).TrimStartAndEnd() == TEXT("1"),
		FPlatformMisc::GetEnvironmentVariable(TEXT("NEOSTACK_CLERK_FRONTEND_API")),
		FPlatformMisc::GetEnvironmentVariable(TEXT("NEOSTACK_CLERK_CLIENT_ID")),
		FPlatformMisc::GetEnvironmentVariable(TEXT("NEOSTACK_GATEWAY_URL")));
	return Config;
}

FString FNeoStackAuthConfig::CredentialStoreKey() const
{
	// Public deployment identity, not a token. Hashing keeps filenames bounded
	// and isolates custom development deployments as well as production.
	return TEXT("credential-nsai-") + FMD5::HashAnsiString(*(ClerkFrontendApi + TEXT("\n") + ClerkClientId + TEXT("\n") + GatewayBaseUrl));
}

// The manager retains only small attempt metadata. Listener ownership moves
// into the joined worker before browser launch; no worker captures this manager.
struct FNeoStackAuthManager::FPendingLogin
{
	FString Verifier, State, RedirectUri;
	int32 Port = 0;
	uint64 Generation = 0, Attempt = 0;
	TSharedRef<TAtomic<bool>, ESPMode::ThreadSafe> Eligibility = MakeShared<TAtomic<bool>, ESPMode::ThreadSafe>(true);
};
struct FNeoStackAuthManager::FLoginWork
{
	NeoStackAuthAsync::FLoginListenerWorker Worker;
	TFuture<NeoStackAuthAsync::FLoginListenerResult> Future;
};

FNeoStackAuthManager::FNeoStackAuthManager()
	: Config(FNeoStackAuthConfig::Resolve())
{
	RebuildStateJson();
}

FNeoStackAuthManager::~FNeoStackAuthManager() { Shutdown(); }

void FNeoStackAuthManager::Initialize()
{
	check(IsInGameThread());
	if (bInitialized || bShutdown) return;
	bInitialized = true;
	PreExitHandle = FCoreDelegates::OnPreExit.AddRaw(this, &FNeoStackAuthManager::Shutdown);
	ResumePersistedSession();
}

void FNeoStackAuthManager::Shutdown()
{
	if (bShutdown) return;
	check(IsInGameThread());
	bShutdown = true;
	++Generation;
	++RefreshOperation;
	++EntitlementRequestGeneration;
	FCoreDelegates::OnPreExit.Remove(PreExitHandle);
	PreExitHandle.Reset();
	CancelPendingLogin();
	CancelResumeRetry();
	if (LockRetryTicker.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(LockRetryTicker);
		LockRetryTicker.Reset();
	}
	// Consumers may already have stopped. Release captures without invoking
	// callbacks, and unbind HTTP before asking the engine to cancel requests.
	RefreshWaiters.Reset();
	bRefreshInFlight = false;
	bResuming = false;
	bEntitlementFetchPending = false;
	if (HttpRequests) { HttpRequests->Shutdown(); HttpRequests.Reset(); }
	if (LoginWork) { LoginWork->Worker.Shutdown(); LoginWork.Reset(); }
	ReleaseCredentialLock();
}

void FNeoStackAuthManager::SendOwnedRequest(const FHttpRequestRef& Request,
	TFunction<void(FHttpRequestPtr, FHttpResponsePtr, bool)> Done)
{
	check(IsInGameThread());
	if (bShutdown) return;
	if (!HttpRequests) HttpRequests = MakeShared<NeoStackAuthAsync::FRequestOwner>();
	const auto Owner = HttpRequests;
#if WITH_DEV_AUTOMATION_TESTS
	Owner->Send(Request, MoveTemp(Done), HttpDispatchForTest);
#else
	Owner->Send(Request, MoveTemp(Done));
#endif
}

void FNeoStackAuthManager::CancelPendingLogin()
{
	++LoginAttempt;
	if (PendingLogin) PendingLogin->Eligibility->Store(false);
	PendingLogin.Reset();
	if (LoginTicker.IsValid()) { FTSTicker::RemoveTicker(LoginTicker); LoginTicker.Reset(); }
	if (LoginWork) LoginWork->Future = {};
}

bool FNeoStackAuthManager::PollLogin()
{
	check(IsInGameThread());
	if (bShutdown || !PendingLogin || !LoginWork || !LoginWork->Future.IsValid()) return false;
	if (!LoginWork->Future.IsReady()) return true;
	const auto Attempt = PendingLogin;
	auto Result = LoginWork->Future.Consume();
	PendingLogin.Reset();
	LoginTicker.Reset();
	if (!Attempt->Eligibility->Load() || Attempt->Attempt != LoginAttempt || Attempt->Generation != Generation) return false;
	// The future owns only bounded result strings. Socket/callable retirement
	// remains on the joined worker even after this result has been consumed.
	if (Result.bCompleted && Result.bOk) ExchangeCode(Result.CodeOrError, Attempt->Verifier, Attempt->RedirectUri);
	else if (Result.bCompleted) OnLoginCode(Attempt->Generation, false, Result.CodeOrError);
	return false;
}

FString FNeoStackAuthManager::GetStateJsonThreadSafe() const
{
	FScopeLock Lock(&StateJsonLock);
	return CachedStateJson;
}

void FNeoStackAuthManager::SetState(TFunction<void(FNeoStackAuthState&)> Mutate)
{
	if (bShutdown) return;
	check(IsInGameThread());
	Mutate(State);
	RebuildStateJson();
	OnStateChanged.Broadcast();
}

void FNeoStackAuthManager::RebuildStateJson()
{
	using namespace NeoStackAuthManagerPrivate;
	const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	switch (State.Status)
	{
		case ENeoStackAuthStatus::SignedOut: Root->SetStringField(TEXT("status"), TEXT("signedOut")); break;
		case ENeoStackAuthStatus::SigningIn: Root->SetStringField(TEXT("status"), TEXT("signingIn")); break;
		case ENeoStackAuthStatus::SignedIn:  Root->SetStringField(TEXT("status"), TEXT("signedIn")); break;
	}
	// Include the profile whenever it's known (also during a silent resume's
	// signingIn phase, so the UI can show "resuming" instead of a login form).
	if (!State.User.Email.IsEmpty())
	{
		const TSharedRef<FJsonObject> User = MakeShared<FJsonObject>();
		User->SetStringField(TEXT("id"), State.User.Id);
		User->SetStringField(TEXT("email"), State.User.Email);
		User->SetStringField(TEXT("name"), State.User.Name);
		User->SetStringField(TEXT("pictureUrl"), State.User.PictureUrl);
		Root->SetObjectField(TEXT("user"), User);
	}
	if (!State.OrganizationId.IsEmpty())
	{
		Root->SetStringField(TEXT("organizationId"), State.OrganizationId);
	}
	// The org requests actually act in (override, else the token's claim) —
	// what the UI must DISPLAY. The override exists so a stale token org is
	// never applied silently.
	const FString ActiveOrg = GetActiveOrgId();
	if (!ActiveOrg.IsEmpty())
	{
		Root->SetStringField(TEXT("activeOrgId"), ActiveOrg);
	}
	if (!State.EntitlementJson.IsEmpty())
	{
		if (const TSharedPtr<FJsonObject> Entitlement = ParseJsonObject(State.EntitlementJson))
		{
			Root->SetObjectField(TEXT("entitlement"), Entitlement);
		}
	}
	if (!State.LastError.IsEmpty())
	{
		Root->SetStringField(TEXT("error"), State.LastError);
	}
	// Lets the panel say "reconnecting to NeoStack" instead of rendering a
	// sign-in form to someone whose credential is fine.
	if (State.bUnreachable)
	{
		Root->SetBoolField(TEXT("unreachable"), true);
	}

	const FString Json = SerializeJson(Root);
	FScopeLock Lock(&StateJsonLock);
	CachedStateJson = Json;
}

void FNeoStackAuthManager::SignIn()
{
	if (bShutdown) return;
	check(IsInGameThread());
	// A real browser flow in flight wins; but a stuck silent resume (e.g. the
	// network never came back) must not block a user-initiated sign-in.
	if (State.Status == ENeoStackAuthStatus::SigningIn && !bResuming)
	{
		return;
	}
	CancelResumeRetry();
	bResuming = false;
	FNeoTelemetry::Get().Capture(TEXT("sign_in_started"));
	const uint64 SignInGeneration = Generation;
	const uint64 SignInAttempt = LoginAttempt;
	SetState([](FNeoStackAuthState& S)
	{
		S.Status = ENeoStackAuthStatus::SigningIn;
		S.bUnreachable = false;
		S.LastError.Empty();
	});
	StartLoginAfterStateChange(SignInGeneration, SignInAttempt);
}

void FNeoStackAuthManager::StartLoginAfterStateChange(uint64 ExpectedGeneration, uint64 ExpectedAttempt)
{
	if (bShutdown || Generation != ExpectedGeneration || LoginAttempt != ExpectedAttempt
		|| State.Status != ENeoStackAuthStatus::SigningIn || bResuming) return;
	StartLoginListener();
}

void FNeoStackAuthManager::StartLoginListener()
{
	using namespace NeoStackAuthManagerPrivate;
	if (bShutdown) return;
#if WITH_DEV_AUTOMATION_TESTS
	if (StartLoginForTest) { StartLoginForTest(); return; }
#endif
	// Supersede the exact attempt without creating an untracked worker.
	CancelPendingLogin();

	if (Config.ClerkClientId.IsEmpty())
	{
		SetState([](FNeoStackAuthState& S)
		{
			S.Status = ENeoStackAuthStatus::SignedOut;
			S.LastError = TEXT("This build has no sign-in application configured.");
		});
		return;
	}

	ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	if (!Sockets)
	{
		SetState([](FNeoStackAuthState& S)
		{
			S.Status = ENeoStackAuthStatus::SignedOut;
			S.LastError = TEXT("The sign-in socket service is unavailable. Try again after the editor has finished starting.");
		});
		return;
	}
	const auto Login = MakeShared<FPendingLogin>();
	auto Input = MakeUnique<NeoStackAuthAsync::FLoginListenerInput>();
	Input->Sockets = Sockets;

	// Loopback only (never triggers the Windows firewall prompt). The FIXED
	// registered ports go first — the known-good path, and normal to find
	// occupied (another editor instance mid-login). If none binds — Hyper-V/
	// WSL2 can reserve the whole block inside the Windows dynamic range —
	// fall back to an OS-assigned ephemeral port. Clerk matches loopback
	// redirect URIs port-independently (RFC 8252 §7.3) against the registered
	// port-less http://127.0.0.1/callback, so any port completes the flow.
	const auto TryBind = [Sockets](int32 Port, int32& OutBoundPort) -> FSocket*
	{
		FSocket* Listener = Sockets->CreateSocket(NAME_Stream, TEXT("NeoStackAuthLoopback"), false);
		if (!Listener)
		{
			return nullptr;
		}
		bool bValidIp = false;
		const TSharedRef<FInternetAddr> BindAddr = Sockets->CreateInternetAddr();
		BindAddr->SetIp(TEXT("127.0.0.1"), bValidIp);
		BindAddr->SetPort(Port);
		if (bValidIp && Listener->Bind(*BindAddr) && Listener->Listen(1))
		{
			// Read the port back from the socket: with an ephemeral bind
			// (port 0) this is the only place the real port exists.
			const TSharedRef<FInternetAddr> BoundAddr = Sockets->CreateInternetAddr();
			Listener->GetAddress(*BoundAddr);
			OutBoundPort = BoundAddr->GetPort();
			return Listener;
		}
		Sockets->DestroySocket(Listener);
		return nullptr;
	};
	for (const int32 Port : RedirectPorts)
	{
		int32 BoundPort = 0;
		if (FSocket* Listener = TryBind(Port, BoundPort))
		{
			Input->Listener = Listener;
			Login->Port = BoundPort;
			break;
		}
	}
	if (!Input->Listener)
	{
		int32 BoundPort = 0;
		if (FSocket* Listener = TryBind(0, BoundPort))
		{
			Input->Listener = Listener;
			Login->Port = BoundPort;
			UE_LOG(LogNeoStackAI, Log,
				TEXT("[NSAI] Fixed sign-in ports unavailable (reserved or in use); using ephemeral port %d"),
				BoundPort);
		}
	}
	if (!Input->Listener)
	{
		SetState([](FNeoStackAuthState& S)
		{
			S.Status = ENeoStackAuthStatus::SignedOut;
			S.LastError = TEXT("No sign-in port could be opened — check firewall or antivirus settings and retry.");
		});
		return;
	}

	// 32 random bytes hex-encoded → 64 chars, inside the RFC 7636 43–128 range.
	Login->Verifier = NeoStackAuthCrypto::RandomHex(32);
	Login->State = NeoStackAuthCrypto::RandomHex(16);
	Login->Generation = Generation;
	Login->Attempt = LoginAttempt;
	Input->State = Login->State;

	Login->RedirectUri = FString::Printf(TEXT("http://127.0.0.1:%d/callback"), Login->Port);
	const FString AuthorizeUrl = FString::Printf(
		TEXT("%s/oauth/authorize?response_type=code&client_id=%s&redirect_uri=%s&scope=%s&code_challenge=%s&code_challenge_method=S256&state=%s"),
		*Config.ClerkFrontendApi,
		*UrlEncode(Config.ClerkClientId),
		*UrlEncode(Login->RedirectUri),
		*UrlEncode(OAuthScopes),
		*UrlEncode(NeoStackAuthCrypto::ChallengeS256(Login->Verifier)),
		*UrlEncode(Login->State));

	if (!LoginWork) LoginWork = MakeUnique<FLoginWork>();
	auto Future = LoginWork->Worker.TryStart(Input, Login->Eligibility);
	if (!Future.IsValid())
	{
		SetState([](FNeoStackAuthState& S)
		{
			S.Status = ENeoStackAuthStatus::SignedOut;
			S.LastError = TEXT("The previous sign-in listener is still stopping, or its worker is unavailable. Try again.");
		});
		return;
	}
	LoginWork->Future = MoveTemp(Future);
	PendingLogin = Login;
	const uint64 Attempt = Login->Attempt;
	LoginTicker = FTSTicker::GetCoreTicker().AddTicker(TEXT("NeoStackAuthLogin"), 0.1f, [this, Attempt](float)
	{
		if (bShutdown || Attempt != LoginAttempt) return false;
		return PollLogin();
	});
	FString LaunchError;
	NeoStackUrl::Open(AuthorizeUrl, &LaunchError);
	if (!LaunchError.IsEmpty())
	{
		UE_LOG(LogNeoStackAI, Error, TEXT("[NSAI] Failed to open browser for sign-in: %s"), *LaunchError);
	}
	UE_LOG(LogNeoStackAI, Log, TEXT("[NSAI] Sign-in started (loopback port %d)"), Login->Port);

}

void FNeoStackAuthManager::OnLoginCode(uint64 LoginGeneration, bool bOk, const FString& CodeOrError)
{
	if (bShutdown) return;
	if (!bOk)
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("[NSAI] Sign-in failed: %s"), *CodeOrError);
		SetState([&CodeOrError](FNeoStackAuthState& S)
		{
			S.Status = ENeoStackAuthStatus::SignedOut;
			S.LastError = CodeOrError;
		});
	}
}

void FNeoStackAuthManager::RequestAuthenticate(
	const FString& FormBody,
	TFunction<void(int32 Status, TSharedPtr<FJsonObject> Body, const FString& RawBody)> Done)
{
	using namespace NeoStackAuthManagerPrivate;
	if (bShutdown) return;
#if WITH_DEV_AUTOMATION_TESTS
	if (AuthenticateForTest) { AuthenticateForTest(FormBody, MoveTemp(Done)); return; }
#endif
	const TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
	Request->SetURL(Config.ClerkFrontendApi + TEXT("/oauth/token"));
	Request->SetVerb(TEXT("POST"));
	Request->SetHeader(TEXT("Content-Type"), TEXT("application/x-www-form-urlencoded"));
	Request->SetContentAsString(FormBody);
	SendOwnedRequest(Request,
		[Done = MoveTemp(Done)](FHttpRequestPtr, FHttpResponsePtr Response, bool bConnected)
		{
			if (!bConnected || !Response.IsValid())
			{
				Done(0, nullptr, TEXT("network unreachable"));
				return;
			}
			const FString Raw = Response->GetContentAsString();
			Done(Response->GetResponseCode(), ParseJsonObject(Raw), Raw);
		});
}

void FNeoStackAuthManager::ExchangeCode(const FString& Code, const FString& Verifier, const FString& RedirectUri)
{
	using namespace NeoStackAuthManagerPrivate;
	if (bShutdown) return;
	const uint64 ExchangeGeneration = Generation;
	const uint64 ExchangeAttempt = LoginAttempt;
	const FString Form = FString::Printf(
		TEXT("grant_type=authorization_code&code=%s&code_verifier=%s&client_id=%s&redirect_uri=%s"),
		*UrlEncode(Code), *UrlEncode(Verifier), *UrlEncode(Config.ClerkClientId), *UrlEncode(RedirectUri));
	RequestAuthenticate(Form, [this, ExchangeGeneration, ExchangeAttempt](int32 Status, TSharedPtr<FJsonObject> Body, const FString& Raw)
	{
		if (bShutdown || ExchangeGeneration != Generation || ExchangeAttempt != LoginAttempt)
		{
			return;
		}
		if (Status < 200 || Status >= 300 || !Body.IsValid())
		{
			// invalid_grant here = the one-time code expired/was reused → "try again".
			const FString Error = Body.IsValid() && Body->HasField(TEXT("error"))
				? Body->GetStringField(TEXT("error"))
				: FString::Printf(TEXT("token exchange failed (HTTP %d)"), Status);
			UE_LOG(LogNeoStackAI, Warning, TEXT("[NSAI] Code exchange failed: %s"), *Error);
			SetState([&Error](FNeoStackAuthState& S)
			{
				S.Status = ENeoStackAuthStatus::SignedOut;
				S.LastError = Error;
			});
			return;
		}
		InstallTokens(Body);
	});
}

void FNeoStackAuthManager::InstallTokens(const TSharedPtr<FJsonObject>& Body)
{
	if (bShutdown) return;
	FString NewAccess, NewRefresh;
	if (!Body->TryGetStringField(TEXT("access_token"), NewAccess) ||
		!Body->TryGetStringField(TEXT("refresh_token"), NewRefresh) ||
		NewAccess.IsEmpty() || NewRefresh.IsEmpty())
	{
		// A 200 without a rotating token would silently brick the session on
		// the next refresh — fail loudly at the parse edge instead.
		SetState([](FNeoStackAuthState& S)
		{
			S.Status = ENeoStackAuthStatus::SignedOut;
			S.LastError = TEXT("Authenticate response missing tokens.");
		});
		return;
	}

	const uint64 SupersededRefresh = RefreshOperation++;
	const uint64 InstalledGeneration = ++Generation;
	auto SupersededWaiters = MoveTemp(RefreshWaiters);
	bRefreshInFlight = false;
	bResuming = false;
	if (LockRetryTicker.IsValid()) { FTSTicker::RemoveTicker(LockRetryTicker); LockRetryTicker.Reset(); }
	RefreshToken = NewRefresh;
	State.OrganizationId = OrgIdFromAccessToken(NewAccess);
	// Interactive sign-in intentionally replaces the saved credential. Keep the
	// existing short lock/write path, but do not publish a bearer before it saves.
	const bool bSaved = PersistCredential(true);
	ReleaseCredentialLock(SupersededRefresh);
	if (!bSaved)
	{
		AccessToken.Empty();
		AccessTokenObtainedAt = 0;
		bResuming = false;
		const FString Error = TEXT("Could not save the sign-in credential. Check local storage and try again.");
		SetState([&Error](FNeoStackAuthState& S)
		{
			S.Status = ENeoStackAuthStatus::SignedOut;
			S.LastError = Error;
		});
		DispatchRefreshWaiters(MoveTemp(SupersededWaiters), InstalledGeneration, false, Error);
		return;
	}
	AccessToken = NewAccess;
	AccessTokenObtainedAt = FPlatformTime::Seconds();
	SetState([](FNeoStackAuthState& S)
	{
		S.Status = ENeoStackAuthStatus::SignedIn;
		S.LastError.Empty();
	});
	// The detached list belongs to the superseded operation. A state observer
	// can start a new refresh; neither its waiter list nor its lock is retired here.
	DispatchRefreshWaiters(MoveTemp(SupersededWaiters), InstalledGeneration, true, NewAccess);
	if (bShutdown || InstalledGeneration != Generation) return;
	UE_LOG(LogNeoStackAI, Log, TEXT("[NSAI] Signed in (org %s)"),
		State.OrganizationId.IsEmpty() ? TEXT("none") : *State.OrganizationId);
	FetchUserProfile(Generation);
	if (bShutdown || InstalledGeneration != Generation || State.Status != ENeoStackAuthStatus::SignedIn) return;
	AfterSignedIn();
}

// `org_id` from an access token THIS process obtained from Clerk over TLS. No
// signature check, deliberately: the value only decides what the plugin shows
// itself — the gateway re-verifies every token it is handed.
FString FNeoStackAuthManager::OrgIdFromAccessToken(const FString& InAccessToken)
{
	using namespace NeoStackAuthManagerPrivate;
	TArray<FString> Segments;
	InAccessToken.ParseIntoArray(Segments, TEXT("."), true);
	if (Segments.Num() < 2)
	{
		return FString();
	}
	// base64url → base64 (+ padding) before UE's strict decoder.
	FString Payload = Segments[1].Replace(TEXT("-"), TEXT("+")).Replace(TEXT("_"), TEXT("/"));
	while (Payload.Len() % 4 != 0)
	{
		Payload += TEXT("=");
	}
	FString Json;
	if (!FBase64::Decode(Payload, Json))
	{
		return FString();
	}
	const TSharedPtr<FJsonObject> Claims = ParseJsonObject(Json);
	FString OrgId;
	if (Claims.IsValid())
	{
		Claims->TryGetStringField(TEXT("org_id"), OrgId);
	}
	return OrgId;
}

// Profile via GET /oauth/userinfo (WorkOS returned it inline with the token
// response; Clerk's token response is tokens only). Field names per Clerk's
// IdP docs: user_id/sub, given_name, family_name, picture, email.
void FNeoStackAuthManager::FetchUserProfile(uint64 SessionGeneration)
{
	using namespace NeoStackAuthManagerPrivate;
	if (bShutdown) return;
	const TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
	Request->SetURL(Config.ClerkFrontendApi + TEXT("/oauth/userinfo"));
	Request->SetVerb(TEXT("GET"));
	Request->SetHeader(TEXT("Authorization"), FString::Printf(TEXT("Bearer %s"), *AccessToken));
	SendOwnedRequest(Request,
		[this, SessionGeneration](FHttpRequestPtr, FHttpResponsePtr Response, bool bConnected)
		{
			if (bShutdown || SessionGeneration != Generation || !bConnected || !Response.IsValid() ||
				Response->GetResponseCode() < 200 || Response->GetResponseCode() >= 300)
			{
				// Best-effort: the session works without a display profile.
				return;
			}
			const TSharedPtr<FJsonObject> Body = ParseJsonObject(Response->GetContentAsString());
			if (!Body.IsValid())
			{
				return;
			}
			FNeoStackUserProfile Profile;
			if (!Body->TryGetStringField(TEXT("user_id"), Profile.Id))
			{
				Body->TryGetStringField(TEXT("sub"), Profile.Id);
			}
			Body->TryGetStringField(TEXT("email"), Profile.Email);
			FString First, Last;
			Body->TryGetStringField(TEXT("given_name"), First);
			Body->TryGetStringField(TEXT("family_name"), Last);
			Profile.Name = FString::Printf(TEXT("%s %s"), *First, *Last).TrimStartAndEnd();
			Body->TryGetStringField(TEXT("picture"), Profile.PictureUrl);
			if (Profile.Id.IsEmpty())
			{
				return;
			}
			SetState([&Profile](FNeoStackAuthState& S)
			{
				S.User = Profile;
			});
			if (bShutdown || SessionGeneration != Generation) return;
			// Re-persist so the next silent resume restores the profile too.
			FSystemWideCriticalSection ScopedLock(TEXT("NeoStackNSAICredential"), FTimespan::Zero());
			PersistCredential();
		});
}

bool FNeoStackAuthManager::IsEntitled() const
{
	using namespace NeoStackAuthManagerPrivate;
	check(IsInGameThread());
	if (State.Status != ENeoStackAuthStatus::SignedIn || State.EntitlementJson.IsEmpty())
	{
		return false;
	}
	const TSharedPtr<FJsonObject> Entitlement = ParseJsonObject(State.EntitlementJson);
	if (!Entitlement.IsValid())
	{
		return false;
	}
	bool bEntitled = false;
	return Entitlement->TryGetBoolField(TEXT("entitled"), bEntitled) && bEntitled;
}

bool FNeoStackAuthManager::IsEntitlementPending() const
{
	check(IsInGameThread());
	return bResuming || bEntitlementFetchPending || State.Status == ENeoStackAuthStatus::SigningIn;
}

void FNeoStackAuthManager::RefreshEntitlement()
{
	if (bShutdown) return;
	check(IsInGameThread());
	if (State.Status != ENeoStackAuthStatus::SignedIn)
	{
		return;
	}
	FetchEntitlement(Generation);
}

void FNeoStackAuthManager::AfterSignedIn()
{
	if (bShutdown) return;
	FetchEntitlement(Generation);
}

void FNeoStackAuthManager::FetchEntitlement(uint64 SessionGeneration)
{
	using namespace NeoStackAuthManagerPrivate;
	if (bShutdown || SessionGeneration != Generation)
	{
		return;
	}

	bEntitlementFetchPending = true;
	const uint64 RequestGeneration = ++EntitlementRequestGeneration;
	const FString OrgId = GetActiveOrgId();
	// bRetryable = "we could not get an answer" (network, 5xx, unparseable) as
	// opposed to "we got an answer and it was no". Only the former is worth
	// re-asking. The reason tells the entitlement client what kind of "no"
	// this is: fetch_failed reads as NetworkError; org_required is the one
	// case that needs the user (or the agent) to pick an organization, and
	// must never be dressed up as a network fault.
	auto Fail = [this, SessionGeneration, RequestGeneration](const FString& Message, bool bRetryable,
		const TCHAR* Reason = TEXT("fetch_failed"))
	{
		if (bShutdown || SessionGeneration != Generation ||
			RequestGeneration != EntitlementRequestGeneration) return;
		bEntitlementFetchPending = false;
		SetState([&Message, Reason](FNeoStackAuthState& S)
		{
			S.EntitlementJson = FString::Printf(TEXT(
				"{\"entitled\":false,\"reason\":\"%s\",\"plan\":\"unknown\","
				"\"planName\":null,\"features\":[],\"featureFlags\":[]}"), Reason);
			S.LastError = Message;
		});
		if (bShutdown || SessionGeneration != Generation || RequestGeneration != EntitlementRequestGeneration
			|| State.Status != ENeoStackAuthStatus::SignedIn) return;
		if (bRetryable)
		{
			ScheduleEntitlementRetry();
		}
	};

	if (OrgId.IsEmpty())
	{
		// Retrying cannot conjure an org — this one needs the user.
		Fail(TEXT("Select a NeoStack organization first."), false, TEXT("org_required"));
		return;
	}

	EnsureBearer(
		[this, SessionGeneration, RequestGeneration, OrgId, Fail](
			bool bOk, const FString& TokenOrError)
		{
			if (bShutdown || SessionGeneration != Generation ||
				RequestGeneration != EntitlementRequestGeneration) return;
			if (!bOk || TokenOrError.IsEmpty())
			{
				// A refresh that could not complete — worth another go.
				// A rejected credential bumps Generation and never lands here.
				Fail(TokenOrError.IsEmpty() ? TEXT("Could not refresh the NeoStack session.") : TokenOrError, true);
				return;
			}

			TSharedRef<IHttpRequest, ESPMode::ThreadSafe> AccessRequest = FHttpModule::Get().CreateRequest();
			AccessRequest->SetURL(FNeoGatewayClient::GatewayUrl() + TEXT("/api/access"));
			AccessRequest->SetVerb(TEXT("GET"));
			AccessRequest->SetHeader(TEXT("Accept"), TEXT("application/json"));
			AccessRequest->SetHeader(TEXT("Authorization"),
				FString::Printf(TEXT("Bearer %s"), *TokenOrError));
			AccessRequest->SetHeader(TEXT("x-neostack-org"), OrgId);
			// Identifies this install so the gateway can issue a licence lease
			// bound to it (Auth/LicenceLease.h).
			AccessRequest->SetHeader(TEXT("x-neostack-client-key"), NeoStackLicenceLease::ClientKey());
			SendOwnedRequest(AccessRequest,
				[this, SessionGeneration, RequestGeneration, OrgId,
					Token = TokenOrError, Fail](
					FHttpRequestPtr, FHttpResponsePtr Response, bool bRequestOk)
				{
					if (bShutdown || SessionGeneration != Generation ||
						RequestGeneration != EntitlementRequestGeneration) return;
					if (!bRequestOk || !Response.IsValid() || Response->GetResponseCode() != 200)
					{
						const int32 Code = Response.IsValid() ? Response->GetResponseCode() : -1;
						// No response at all (-1) or a server-side fault is
						// transient; a 4xx is the gateway's considered answer
						// and re-asking would only spin. A 4xx is also a
						// denial, never an outage: the entitlement client must
						// not fall back to the offline lease for an account
						// the gateway just refused. NO_ACTIVE_ORG /
						// NOT_A_MEMBER are the org picker's problem.
						const bool bRetryable = Code <= 0 || Code >= 500;
						FString GatewayCode;
						if (!bRetryable && Response.IsValid())
						{
							if (const TSharedPtr<FJsonObject> Body = ParseJsonObject(Response->GetContentAsString()))
							{
								Body->TryGetStringField(TEXT("code"), GatewayCode);
							}
						}
						const TCHAR* Reason = bRetryable ? TEXT("fetch_failed")
							: (GatewayCode == TEXT("NO_ACTIVE_ORG") || GatewayCode == TEXT("NOT_A_MEMBER")) ? TEXT("org_required")
							: TEXT("access_denied");
						Fail(FString::Printf(TEXT("NeoStack access check failed (HTTP %d)."), Code), bRetryable, Reason);
						return;
					}

					const TSharedPtr<FJsonObject> Access = ParseJsonObject(Response->GetContentAsString());
					if (!Access.IsValid())
					{
						// 200 with a body we can't parse — a captive portal or
						// proxy sitting in front of us. Retry.
						Fail(TEXT("NeoStack returned an invalid access response."), true);
						return;
					}

					FString Tier = TEXT("free");
					bool bOwnsLifetime = false;
					Access->TryGetStringField(TEXT("tier"), Tier);
					Access->TryGetBoolField(TEXT("ownsLifetimePlugin"), bOwnsLifetime);

					bool bPluginAccess = false;
					bool bCloudAccess = true;
					bool bRemoteAccess = false;
					const TSharedPtr<FJsonObject>* Capabilities = nullptr;
					if (Access->TryGetObjectField(TEXT("capabilities"), Capabilities) &&
						Capabilities && Capabilities->IsValid())
					{
						(*Capabilities)->TryGetBoolField(TEXT("plugin"), bPluginAccess);
						(*Capabilities)->TryGetBoolField(TEXT("neoStackCloud"), bCloudAccess);
						(*Capabilities)->TryGetBoolField(TEXT("remoteFeatures"), bRemoteAccess);
					}

					TSharedRef<FJsonObject> Normalized = MakeShared<FJsonObject>();
					Normalized->SetBoolField(TEXT("entitled"), bPluginAccess);
					Normalized->SetStringField(TEXT("plan"), Tier);
					Normalized->SetStringField(TEXT("planName"), PlanNameFor(Tier, bOwnsLifetime));
					Normalized->SetBoolField(TEXT("ownsLifetimePlugin"), bOwnsLifetime);
					Normalized->SetBoolField(TEXT("neoStackCloud"), bCloudAccess);
					Normalized->SetBoolField(TEXT("remoteFeatures"), bRemoteAccess);
					Normalized->SetObjectField(TEXT("access"), Access);

					TArray<TSharedPtr<FJsonValue>> Features;
					if (bPluginAccess) Features.Add(MakeShared<FJsonValueString>(TEXT("plugin")));
					if (bCloudAccess) Features.Add(MakeShared<FJsonValueString>(TEXT("neostack_cloud")));
					if (bRemoteAccess) Features.Add(MakeShared<FJsonValueString>(TEXT("remote_features")));
					Normalized->SetArrayField(TEXT("features"), Features);
					Normalized->SetArrayField(
						TEXT("featureFlags"), TArray<TSharedPtr<FJsonValue>>());

					const TSharedPtr<FJsonObject>* Subscription = nullptr;
					if (Access->TryGetObjectField(TEXT("subscription"), Subscription) &&
						Subscription && Subscription->IsValid())
					{
						FString Reason;
						if ((*Subscription)->TryGetStringField(TEXT("reason"), Reason))
						{
							Normalized->SetStringField(TEXT("reason"), Reason);
						}
						else
						{
							Normalized->SetField(TEXT("reason"), MakeShared<FJsonValueNull>());
						}
						Normalized->SetObjectField(TEXT("subscription"), *Subscription);
					}

					TSharedRef<FJsonObject> Organization = MakeShared<FJsonObject>();
					Organization->SetStringField(TEXT("id"), OrgId);
					Normalized->SetObjectField(TEXT("organization"), Organization);

					auto FinishAccess = [this, SessionGeneration, RequestGeneration, Normalized](
						const FString& Warning)
					{
						if (bShutdown || SessionGeneration != Generation ||
							RequestGeneration != EntitlementRequestGeneration) return;
						bEntitlementFetchPending = false;
						// A real answer landed: retire any pending backoff so
						// the next outage starts from a clean attempt count.
						EntitlementRetryAttempt = 0;
						if (EntitlementRetryTicker.IsValid())
						{
							FTSTicker::GetCoreTicker().RemoveTicker(EntitlementRetryTicker);
							EntitlementRetryTicker.Reset();
						}
						const FString Payload = SerializeJson(Normalized);
						SetState([&Payload, &Warning](FNeoStackAuthState& S)
						{
							S.EntitlementJson = Payload;
							S.LastError = Warning;
						});
					};

					TSharedRef<IHttpRequest, ESPMode::ThreadSafe> UsageRequest =
						FHttpModule::Get().CreateRequest();
					UsageRequest->SetURL(FNeoGatewayClient::GatewayUrl() + TEXT("/api/usage"));
					UsageRequest->SetVerb(TEXT("GET"));
					UsageRequest->SetHeader(TEXT("Accept"), TEXT("application/json"));
					UsageRequest->SetHeader(TEXT("Authorization"),
						FString::Printf(TEXT("Bearer %s"), *Token));
					UsageRequest->SetHeader(TEXT("x-neostack-org"), OrgId);
					SendOwnedRequest(UsageRequest,
						[this, SessionGeneration, RequestGeneration, Normalized, FinishAccess](
							FHttpRequestPtr, FHttpResponsePtr UsageResponse, bool bUsageOk)
						{
							if (bShutdown || SessionGeneration != Generation ||
								RequestGeneration != EntitlementRequestGeneration) return;
							if (!bUsageOk || !UsageResponse.IsValid() ||
								UsageResponse->GetResponseCode() != 200)
							{
								const int32 Code = UsageResponse.IsValid()
									? UsageResponse->GetResponseCode() : -1;
								FinishAccess(FString::Printf(
									TEXT("NeoStack usage check failed (HTTP %d)."), Code));
								return;
							}
							const TSharedPtr<FJsonObject> Usage =
								ParseJsonObject(UsageResponse->GetContentAsString());
							if (!Usage.IsValid())
							{
								FinishAccess(TEXT("NeoStack returned an invalid usage response."));
								return;
							}
							Normalized->SetObjectField(TEXT("usage"), Usage);
							FinishAccess(FString());
						});
				});
		});
}

void FNeoStackAuthManager::ResumePersistedSession()
{
	using namespace NeoStackAuthManagerPrivate;
	if (bShutdown) return;
	FString Blob;
	if (!NeoStackAuthCrypto::LoadCredentialBlob(Blob))
	{
		UE_LOG(LogNeoStackAI, Log, TEXT("[NSAI] No stored credential — starting signed out"));
		return;
	}
	UE_LOG(LogNeoStackAI, Log, TEXT("[NSAI] Stored credential found — resuming session"));
	const TSharedPtr<FJsonObject> Credential = ParseJsonObject(Blob);
	if (!Credential.IsValid() || !Credential->TryGetStringField(TEXT("refreshToken"), RefreshToken) || RefreshToken.IsEmpty())
	{
		NeoStackAuthCrypto::DeleteCredentialBlob();
		return;
	}

	FNeoStackUserProfile Profile;
	if (const TSharedPtr<FJsonObject>* ProfileObject; Credential->TryGetObjectField(TEXT("profile"), ProfileObject))
	{
		(*ProfileObject)->TryGetStringField(TEXT("id"), Profile.Id);
		(*ProfileObject)->TryGetStringField(TEXT("email"), Profile.Email);
		(*ProfileObject)->TryGetStringField(TEXT("name"), Profile.Name);
		(*ProfileObject)->TryGetStringField(TEXT("pictureUrl"), Profile.PictureUrl);
	}
	FString OrganizationId;
	Credential->TryGetStringField(TEXT("organizationId"), OrganizationId);
	Credential->TryGetStringField(TEXT("activeOrgOverride"), ActiveOrgOverride);

	BeginResumeWithState([&Profile, &OrganizationId](FNeoStackAuthState& S)
	{
		S.Status = ENeoStackAuthStatus::SigningIn;
		S.User = Profile;
		S.OrganizationId = OrganizationId;
	});
}

void FNeoStackAuthManager::BeginResumeWithState(TFunction<void(FNeoStackAuthState&)> Mutate)
{
	if (bShutdown) return;
	const uint64 ResumeGeneration = Generation;
	const uint64 ResumeAttempt = LoginAttempt;
	bResuming = true;
	ResumeRetryAttempt = 0;
	SetState(MoveTemp(Mutate));
	if (bShutdown || ResumeGeneration != Generation || ResumeAttempt != LoginAttempt || !bResuming
		|| State.Status != ENeoStackAuthStatus::SigningIn) return;
	AttemptResume();
}

void FNeoStackAuthManager::AttemptResume()
{
	if (bShutdown || !bResuming) return;
	check(IsInGameThread());
	const uint64 ResumeGeneration = Generation;
	const uint64 ResumeAttempt = LoginAttempt;
	EnsureBearer([this, ResumeGeneration, ResumeAttempt](bool bOk, const FString& TokenOrError)
	{
		if (bShutdown || ResumeGeneration != Generation || ResumeAttempt != LoginAttempt || !bResuming)
		{
			// Terminal invalid_grant already reset the state, or a fresh
			// sign-in superseded the resume. Do not mutate a newer attempt.
			return;
		}
		if (bOk)
		{
			bResuming = false;
			ResumeRetryAttempt = 0;
			CancelResumeRetry();
			SetState([](FNeoStackAuthState& S)
			{
				S.Status = ENeoStackAuthStatus::SignedIn;
				S.bUnreachable = false;
				S.LastError.Empty();
			});
			if (bShutdown || ResumeGeneration != Generation || ResumeAttempt != LoginAttempt
				|| State.Status != ENeoStackAuthStatus::SignedIn) return;
			UE_LOG(LogNeoStackAI, Log, TEXT("[NSAI] Session resumed for %s"), *State.User.Email);
			AfterSignedIn();
		}
		else
		{
			// Same-generation failure = transient (network / HTTP 5xx): the
			// credential is still valid, so retry instead of bouncing the user
			// back to the browser. invalid_grant bumps Generation above.
			ScheduleResumeRetry(TokenOrError);
		}
	});
}

void FNeoStackAuthManager::ScheduleResumeRetry(const FString& LastError)
{
	using namespace NeoStackAuthManagerPrivate;
	if (bShutdown) return;
	check(IsInGameThread());
	if (!bResuming)
	{
		return;
	}
	const uint64 RetryGeneration = Generation;
	const uint64 RetryAttempt = LoginAttempt;
	if (ResumeRetryAttempt >= MaxResumeAttempts)
	{
		// Fast retries spent. KEEP the credential and mark the session
		// unreachable rather than signed out: NeoStack could not be reached.
		// bUnreachable keeps the tool gate from reporting a licence problem
		// for a network fault. Keep retrying on a slow ticker.
		bResuming = false;
		UE_LOG(LogNeoStackAI, Warning,
			TEXT("[NSAI] Session resume gave up after %d attempts (%s) — retrying every %.0fs"),
			MaxResumeAttempts, *LastError, ResumeRecoverySeconds);
		SetState([&LastError](FNeoStackAuthState& S)
		{
			S.Status = ENeoStackAuthStatus::SignedOut;
			S.bUnreachable = true;
			S.LastError = FString::Printf(TEXT("Couldn't reach NeoStack to resume your session (%s)."), *LastError);
		});
		if (bShutdown || RetryGeneration != Generation || RetryAttempt != LoginAttempt || bResuming
			|| State.Status != ENeoStackAuthStatus::SignedOut || !State.bUnreachable) return;
		ScheduleResumeRecovery();
		return;
	}

	const double Delay = FMath::Min(60.0, 5.0 * FMath::Pow(2.0, ResumeRetryAttempt));
	ResumeRetryAttempt++;
	UE_LOG(LogNeoStackAI, Warning, TEXT("[NSAI] Session resume attempt %d failed (%s) — retrying in %.0fs"),
		ResumeRetryAttempt, *LastError, Delay);
	SetState([&LastError](FNeoStackAuthState& S)
	{
		// Status stays SigningIn so the UI shows "resuming…" rather than a
		// login form the user doesn't actually need.
		S.LastError = LastError;
	});

	if (bShutdown || RetryGeneration != Generation || RetryAttempt != LoginAttempt || !bResuming) return;
	ResumeRetryTicker = FTSTicker::GetCoreTicker().AddTicker(TEXT("NeoStackAuthResumeRetry"), Delay,
		[this, RetryGeneration, RetryAttempt](float)
		{
			ResumeRetryTicker.Reset();
			if (bShutdown || RetryGeneration != Generation || RetryAttempt != LoginAttempt || !bResuming)
			{
				return false;
			}
			AttemptResume();
			return false;
		});
}

void FNeoStackAuthManager::ScheduleResumeRecovery()
{
	using namespace NeoStackAuthManagerPrivate;
	if (bShutdown) return;
	check(IsInGameThread());
	if (ResumeRecoveryTicker.IsValid())
	{
		return;
	}
	const uint64 RecoveryGeneration = Generation;
	const uint64 RecoveryAttempt = LoginAttempt;
	ResumeRecoveryTicker = FTSTicker::GetCoreTicker().AddTicker(
		TEXT("NeoStackAuthResumeRecovery"), ResumeRecoverySeconds,
		[this, RecoveryGeneration, RecoveryAttempt](float) -> bool
		{
			// A real sign-in/sign-out bumps Generation and owns the session
			// from then on — stop rather than fight it.
			if (bShutdown || RecoveryGeneration != Generation || RecoveryAttempt != LoginAttempt || !State.bUnreachable)
			{
				ResumeRecoveryTicker.Reset();
				return false;
			}
			if (bResuming || State.Status != ENeoStackAuthStatus::SignedOut)
			{
				return true; // an attempt is already in flight; look again later
			}
			UE_LOG(LogNeoStackAI, Log, TEXT("[NSAI] Retrying session resume after outage"));
			const auto OriginalTicker = ResumeRecoveryTicker;
			BeginResumeWithState([](FNeoStackAuthState& S) { S.Status = ENeoStackAuthStatus::SigningIn; });
			// EnsureBearer can complete inline when the token is still fresh,
			// and success cancels this ticker from inside its own callback.
			// Only ask for another tick if we're still the live handle.
			return !bShutdown && RecoveryGeneration == Generation && RecoveryAttempt == LoginAttempt
				&& ResumeRecoveryTicker.IsValid() && ResumeRecoveryTicker == OriginalTicker;
		});
}

void FNeoStackAuthManager::ScheduleEntitlementRetry()
{
	using namespace NeoStackAuthManagerPrivate;
	if (bShutdown) return;
	check(IsInGameThread());
	if (EntitlementRetryTicker.IsValid())
	{
		return; // one in flight already
	}
	if (EntitlementRetryAttempt >= MaxEntitlementRetries)
	{
		// Spent. The 300s refresh ticker in NeoStackAIModule is the backstop,
		// and the state already reads as NetworkError — not "no licence" — so
		// the user is told we can't reach us, not that they must pay.
		UE_LOG(LogNeoStackAI, Warning,
			TEXT("[NSAI] Access check still failing after %d retries; waiting for the periodic refresh"),
			MaxEntitlementRetries);
		return;
	}

	const double Delay = FMath::Min(32.0, 4.0 * FMath::Pow(2.0, EntitlementRetryAttempt));
	EntitlementRetryAttempt++;
	const uint64 RetryGeneration = Generation;
	EntitlementRetryTicker = FTSTicker::GetCoreTicker().AddTicker(
		TEXT("NeoStackAuthEntitlementRetry"), Delay,
		[this, RetryGeneration](float) -> bool
		{
			EntitlementRetryTicker.Reset();
			if (bShutdown || RetryGeneration != Generation ||
				State.Status != ENeoStackAuthStatus::SignedIn)
			{
				return false;
			}
			FetchEntitlement(Generation);
			return false;
		});
}

void FNeoStackAuthManager::CancelResumeRetry()
{
	if (ResumeRetryTicker.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(ResumeRetryTicker);
		ResumeRetryTicker.Reset();
	}
	// Called from Shutdown, SignIn and SignOut — each of those supersedes both
	// background loops, so they retire here too rather than at three sites.
	if (ResumeRecoveryTicker.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(ResumeRecoveryTicker);
		ResumeRecoveryTicker.Reset();
	}
	if (EntitlementRetryTicker.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(EntitlementRetryTicker);
		EntitlementRetryTicker.Reset();
	}
	EntitlementRetryAttempt = 0;
}

void FNeoStackAuthManager::SignOut()
{
	using namespace NeoStackAuthManagerPrivate;
	if (bShutdown) return;
	check(IsInGameThread());

	if (HttpRequests) HttpRequests->CancelAll();
	// An explicit sign-out gives up the offline licence too; the next sign-in
	// receives a fresh one.
	FEntitlementClient::Get().ForgetLease();
	// Presence must be cleared while the user token is still available.
	FNeoStackDeviceLink::Get().Disconnect();

	// Best-effort RFC 7009 revoke — Clerk refresh tokens never expire, so an
	// unrevoked one is a permanent credential in whatever backup the blob
	// landed in. The local session dies now regardless of the result, and the
	// endpoint returns 200 for an already-invalid token.
	if (!RefreshToken.IsEmpty())
	{
		const TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
		Request->SetURL(Config.ClerkFrontendApi + TEXT("/oauth/revoke"));
		Request->SetVerb(TEXT("POST"));
		Request->SetHeader(TEXT("Content-Type"), TEXT("application/x-www-form-urlencoded"));
		Request->SetContentAsString(FString::Printf(
			TEXT("token=%s&token_type_hint=refresh_token&client_id=%s"),
			*UrlEncode(RefreshToken), *UrlEncode(Config.ClerkClientId)));
		SendOwnedRequest(Request, {});
	}

	CancelPendingLogin();
	CancelResumeRetry();
	bResuming = false;
	ActiveOrgOverride.Empty();
	NeoStackAuthCrypto::DeleteCredentialBlob();
	const uint64 ClearedGeneration = Generation + 1;
	const uint64 ClearedAttempt = LoginAttempt;
	ClearSlot();
	PublishSignedOutAfterClear(ClearedGeneration, ClearedAttempt);
}

void FNeoStackAuthManager::PublishSignedOutAfterClear(uint64 ClearedGeneration, uint64 ExpectedAttempt)
{
	// ClearSlot retires the old credential lock before notifying waiters. A
	// waiter may install a replacement login; do not release or reset its state.
	if (bShutdown || Generation != ClearedGeneration || LoginAttempt != ExpectedAttempt) return;
	SetState([](FNeoStackAuthState& S)
	{
		S = FNeoStackAuthState();
	});
	UE_LOG(LogNeoStackAI, Log, TEXT("[NSAI] Signed out"));
}

void FNeoStackAuthManager::SetActiveOrgOverride(const FString& OrgId)
{
	if (bShutdown) return;
	check(IsInGameThread());
	if (ActiveOrgOverride == OrgId)
	{
		return;
	}
	ActiveOrgOverride = OrgId;
	if (State.Status == ENeoStackAuthStatus::SignedIn)
	{
		FSystemWideCriticalSection ScopedLock(TEXT("NeoStackNSAICredential"), FTimespan::Zero());
		PersistCredential();
	}
	// Consumers (gateway client, device link) react to the broadcast:
	// sockets reconnect under the new org and the device re-announces there.
	SetState([](FNeoStackAuthState&) {});
	if (State.Status == ENeoStackAuthStatus::SignedIn)
	{
		FetchEntitlement(Generation);
	}
}

void FNeoStackAuthManager::ClearSlot()
{
	Generation++;
	++RefreshOperation;
	if (LockRetryTicker.IsValid()) { FTSTicker::RemoveTicker(LockRetryTicker); LockRetryTicker.Reset(); }
	ReleaseCredentialLock();
	AccessToken.Empty();
	AccessTokenObtainedAt = 0.0;
	RefreshToken.Empty();
	bRefreshInFlight = false;
	bResuming = false;
	bEntitlementFetchPending = false;
	++EntitlementRequestGeneration;
	// Fail anything still waiting on the dead session's refresh.
	TArray<TFunction<void(bool, const FString&)>> Waiters = MoveTemp(RefreshWaiters);
	for (const auto& Waiter : Waiters)
	{
		if (bShutdown) break;
		Waiter(false, TEXT("signed out"));
	}
}

bool FNeoStackAuthManager::PersistCredential(bool bInteractiveLock) const
{
	using namespace NeoStackAuthManagerPrivate;
	const TSharedRef<FJsonObject> Credential = MakeShared<FJsonObject>();
	Credential->SetStringField(TEXT("refreshToken"), RefreshToken);
	if (!State.OrganizationId.IsEmpty())
	{
		Credential->SetStringField(TEXT("organizationId"), State.OrganizationId);
	}
	if (!ActiveOrgOverride.IsEmpty())
	{
		Credential->SetStringField(TEXT("activeOrgOverride"), ActiveOrgOverride);
	}
	const TSharedRef<FJsonObject> Profile = MakeShared<FJsonObject>();
	Profile->SetStringField(TEXT("id"), State.User.Id);
	Profile->SetStringField(TEXT("email"), State.User.Email);
	Profile->SetStringField(TEXT("name"), State.User.Name);
	Profile->SetStringField(TEXT("pictureUrl"), State.User.PictureUrl);
	Credential->SetObjectField(TEXT("profile"), Profile);
	const FString Json = SerializeJson(Credential);
#if WITH_DEV_AUTOMATION_TESTS
	if (PersistForTest) return PersistForTest(Json);
#endif
	if (bInteractiveLock)
	{
		FSystemWideCriticalSection ScopedLock(TEXT("NeoStackNSAICredential"), FTimespan::Zero());
		return NeoStackAuthCrypto::SaveCredentialBlob(Json);
	}
	return NeoStackAuthCrypto::SaveCredentialBlob(Json);
}

bool FNeoStackAuthManager::AdoptDiskCredentialIfNewer()
{
	using namespace NeoStackAuthManagerPrivate;
	check(IsInGameThread());
	FString Blob;
	if (!NeoStackAuthCrypto::LoadCredentialBlob(Blob))
	{
		return false;
	}
	const TSharedPtr<FJsonObject> Credential = ParseJsonObject(Blob);
	FString DiskToken;
	if (!Credential.IsValid() || !Credential->TryGetStringField(TEXT("refreshToken"), DiskToken) || DiskToken.IsEmpty())
	{
		return false;
	}
	if (DiskToken == RefreshToken)
	{
		return false;
	}
	// Another editor instance rotated the credential since we last touched it.
	// Its token is the live one — burning ours would invalid_grant and (worse)
	// delete THEIR valid blob.
	UE_LOG(LogNeoStackAI, Log, TEXT("[NSAI] Adopting credential rotated by another editor instance"));
	RefreshToken = DiskToken;
	FString DiskOrg;
	if (Credential->TryGetStringField(TEXT("organizationId"), DiskOrg) && !DiskOrg.IsEmpty())
	{
		State.OrganizationId = DiskOrg;
	}
	return true;
}

void FNeoStackAuthManager::ReleaseCredentialLock(uint64 ExpectedOperation)
{
	if (ExpectedOperation != 0 && ExpectedOperation != CredentialLockOwner) return;
	CredentialLockOwner = 0;
	if (CredentialLock.IsValid())
	{
		CredentialLock->Release();
		CredentialLock.Reset();
	}
}

void FNeoStackAuthManager::EnsureBearer(TFunction<void(bool, const FString&)> Done, bool bForceRefresh)
{
	using namespace NeoStackAuthManagerPrivate;
	if (bShutdown) return;
	check(IsInGameThread());
	if (bForceRefresh)
	{
		AccessToken.Empty();
	}
	if (!AccessToken.IsEmpty() && (FPlatformTime::Seconds() - AccessTokenObtainedAt) < AccessTokenTtlSeconds)
	{
		const FString StableToken = AccessToken;
		Done(true, StableToken);
		return;
	}
	if (RefreshToken.IsEmpty())
	{
		Done(false, TEXT("not signed in"));
		return;
	}

	if (RefreshWaiters.Num() >= 64)
	{
		Done(false, TEXT("Too many requests are waiting for sign-in. Try again shortly."));
		return;
	}
	RefreshWaiters.Add(MoveTemp(Done));
	if (bRefreshInFlight)
	{
		return; // single-flight: the in-flight refresh will drain the queue
	}
	bRefreshInFlight = true;
	AcquireLockAndRefresh(Generation, ++RefreshOperation, /*LockAttempt*/ 0);
}

void FNeoStackAuthManager::AcquireLockAndRefresh(uint64 RefreshGeneration, uint64 Operation, int32 LockAttempt)
{
	using namespace NeoStackAuthManagerPrivate;
	check(IsInGameThread());
	if (bShutdown || RefreshGeneration != Generation || Operation != RefreshOperation)
	{
		return; // ClearSlot already failed the waiters
	}

	TUniquePtr<FSystemWideCriticalSection> Lock =
		MakeUnique<FSystemWideCriticalSection>(FString(TEXT("NeoStackNSAICredential")), FTimespan::Zero());
	if (!Lock->IsValid())
	{
		Lock.Reset();
		if (LockAttempt < MaxLockAttempts)
		{
			// Another editor instance is mid-refresh. Wait it out — when we get
			// the lock, AdoptDiskCredentialIfNewer() picks up its rotation and
			// our own refresh proceeds from the live token.
			LockRetryTicker = FTSTicker::GetCoreTicker().AddTicker(TEXT("NeoStackAuthLockRetry"), LockRetrySeconds,
				[this, RefreshGeneration, Operation, LockAttempt](float)
				{
					LockRetryTicker.Reset();
					AcquireLockAndRefresh(RefreshGeneration, Operation, LockAttempt + 1);
					return false;
				});
			return;
		}
		// A peer has held the lock for ~10s — likely wedged. Named-mutex
		// abandonment covers dead processes, so this is rare; proceed unlocked
		// (the disk re-read below still minimizes the race window).
		UE_LOG(LogNeoStackAI, Warning, TEXT("[NSAI] Credential lock unavailable after %d attempts — refreshing unlocked"), MaxLockAttempts);
	}
	else
	{
		CredentialLock = MoveTemp(Lock);
		CredentialLockOwner = Operation;
	}

	AdoptDiskCredentialIfNewer();
	SendRefreshRequest(RefreshGeneration, Operation, /*bRetriedAfterAdopt*/ false);
}

void FNeoStackAuthManager::SendRefreshRequest(uint64 RefreshGeneration, uint64 Operation, bool bRetriedAfterAdopt)
{
	using namespace NeoStackAuthManagerPrivate;
	check(IsInGameThread());
	if (bShutdown || RefreshGeneration != Generation || Operation != RefreshOperation)
	{
		ReleaseCredentialLock(Operation);
		return;
	}

	// The org selection happened at authorize time and rides every minted
	// access token's org_id claim — no per-refresh org parameter.
	const FString Form = FString::Printf(
		TEXT("grant_type=refresh_token&refresh_token=%s&client_id=%s"),
		*UrlEncode(RefreshToken), *UrlEncode(Config.ClerkClientId));
	RequestAuthenticate(Form, [this, RefreshGeneration, Operation, bRetriedAfterAdopt](int32 Status, TSharedPtr<FJsonObject> Body, const FString& Raw)
	{
		if (bShutdown || RefreshGeneration != Generation || Operation != RefreshOperation)
		{
			ReleaseCredentialLock(Operation);
			return; // ClearSlot already failed the waiters
		}

		FString NewAccess, NewRefresh;
		const bool bParsed = Status >= 200 && Status < 300 && Body.IsValid() &&
			Body->TryGetStringField(TEXT("access_token"), NewAccess) &&
			Body->TryGetStringField(TEXT("refresh_token"), NewRefresh) &&
			!NewAccess.IsEmpty() && !NewRefresh.IsEmpty();

		if (bParsed)
		{
			// Persist the ROTATED refresh token before exposing the new access
			// token — losing this write bricks the credential.
			RefreshToken = NewRefresh;
			const FString OrganizationId = OrgIdFromAccessToken(NewAccess);
			if (!OrganizationId.IsEmpty())
			{
				State.OrganizationId = OrganizationId;
			}
			const bool bSaved = PersistCredential();
			ReleaseCredentialLock(Operation);
			if (!bSaved)
			{
				// Keep the replacement in memory: retrying the old single-use
				// token would be wrong. Do not delete the previous saved blob.
				AccessToken.Empty();
				AccessTokenObtainedAt = 0;
				FinishRefresh(Operation, false, TEXT("Could not save the refreshed credential. Check local storage and try again."));
				return;
			}
			AccessToken = NewAccess;
			AccessTokenObtainedAt = FPlatformTime::Seconds();
			FinishRefresh(Operation, true, AccessToken);
			return;
		}

		FString Error;
		if (Body.IsValid())
		{
			Body->TryGetStringField(TEXT("error"), Error);
		}
		const bool bInvalidGrant = Error == TEXT("invalid_grant");

		if (bInvalidGrant && !bRetriedAfterAdopt && AdoptDiskCredentialIfNewer())
		{
			// Our token was consumed, but the blob holds a NEWER one — a peer
			// rotated between our disk read and the server processing. Retry
			// once with the live token instead of destroying the session.
			SendRefreshRequest(RefreshGeneration, Operation, /*bRetriedAfterAdopt*/ true);
			return;
		}

		const FString Message = bInvalidGrant
			? TEXT("Session expired — sign in again.")
			: (Error.IsEmpty() ? FString::Printf(TEXT("token refresh failed (HTTP %d)"), Status) : Error);
		UE_LOG(LogNeoStackAI, Warning, TEXT("[NSAI] Token refresh failed: %s"), *Message);

		if (bInvalidGrant)
		{
			// Terminal: revoked / max session length / rotation consumed with
			// no newer blob to adopt. The on-disk token IS the one that failed
			// (AdoptDiskCredentialIfNewer just said so), so deleting the blob
			// cannot destroy another instance's live credential.
			NeoStackAuthCrypto::DeleteCredentialBlob();
			ReleaseCredentialLock(Operation);
			TArray<TFunction<void(bool, const FString&)>> Waiters = MoveTemp(RefreshWaiters);
			bRefreshInFlight = false;
			ClearSlot();
			SetState([&Message](FNeoStackAuthState& S)
			{
				S = FNeoStackAuthState();
				S.LastError = Message;
			});
			for (const auto& Waiter : Waiters)
			{
				if (bShutdown) break;
				Waiter(false, Message);
			}
			return;
		}

		// Transient failure: keep the tokens (and the blob), just fail this
		// round's waiters — the next call retries.
		ReleaseCredentialLock(Operation);
		FinishRefresh(Operation, false, Message);
	});
}

void FNeoStackAuthManager::FinishRefresh(uint64 Operation, bool bOk, const FString& TokenOrError)
{
	check(IsInGameThread());
	if (bShutdown || Operation != RefreshOperation) return;
	bRefreshInFlight = false;
	DispatchRefreshWaiters(MoveTemp(RefreshWaiters), Generation, bOk, TokenOrError);
}

void FNeoStackAuthManager::DispatchRefreshWaiters(TArray<TFunction<void(bool, const FString&)>>&& InWaiters,
	uint64 CompletedGeneration, bool bOk, const FString& TokenOrError)
{
	// Move the actual array before the first callback; an rvalue reference alone
	// would still alias the manager's list when a callback enqueues another waiter.
	auto Waiters = MoveTemp(InWaiters);
	const FString StableValue = TokenOrError;
	for (const auto& Waiter : Waiters)
	{
		if (bShutdown) break;
		if (CompletedGeneration != Generation) Waiter(false, TEXT("signed out"));
		else Waiter(bOk, StableValue);
	}
}
