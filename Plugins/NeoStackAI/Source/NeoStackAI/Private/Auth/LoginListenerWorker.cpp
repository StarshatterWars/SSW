// Copyright 2026 Betide Studio. All Rights Reserved.
#include "Auth/LoginListenerWorker.h"
#include "GenericPlatform/GenericPlatformHttp.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "NeoStackAIModule.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

namespace NeoStackAuthAsync
{
	static FString PercentDecode(const FString& Value)
	{
		return FGenericPlatformHttp::UrlDecode(Value.Replace(TEXT("+"), TEXT(" ")));
	}
	ECallbackVerdict ParseCallbackQuery(const FString& Query, const FString& ExpectedState, FString& OutCodeOrError)
	{
		FString Code, State, Error, ErrorDescription;
		TArray<FString> Pairs;
		Query.ParseIntoArray(Pairs, TEXT("&"));
		for (const FString& Pair : Pairs)
		{
			FString Key, Value;
			if (!Pair.Split(TEXT("="), &Key, &Value))
			{
				Key = Pair;
			}
			Value = PercentDecode(Value);
			if (Key == TEXT("code")) { Code = Value; }
			else if (Key == TEXT("state")) { State = Value; }
			else if (Key == TEXT("error")) { Error = Value; }
			else if (Key == TEXT("error_description")) { ErrorDescription = Value; }
		}

		// The state echo decides WHOSE answer this is before anything else.
		// Browser session-restore re-navigates callback tabs from earlier
		// attempts onto the same fixed ports, so a mismatched state is
		// answered and ignored.
		if (State != ExpectedState)
		{
			return ECallbackVerdict::Foreign;
		}
		if (!Error.IsEmpty())
		{
			OutCodeOrError = Error == TEXT("access_denied")
				? TEXT("Sign-in was cancelled.")
				: (ErrorDescription.IsEmpty() ? Error : ErrorDescription);
			return ECallbackVerdict::Rejected;
		}
		if (Code.IsEmpty())
		{
			OutCodeOrError = TEXT("Login callback did not include a code.");
			return ECallbackVerdict::Rejected;
		}
		OutCodeOrError = Code;
		return ECallbackVerdict::Accepted;
	}

	void RespondAndClose(FSocket* Client, int32 Status, const FString& Message)
	{
		const TCHAR* Reason = Status == 200 ? TEXT("OK") : (Status == 404 ? TEXT("Not Found") : TEXT("Bad Request"));
		const FString Body = FString::Printf(
			TEXT("<!doctype html><html><head><meta charset=\"utf-8\"><title>NeoStack</title></head>")
			TEXT("<body style=\"font-family:system-ui;display:grid;place-items:center;height:100vh;margin:0\">")
			TEXT("<p>%s</p></body></html>"),
			*Message);
		const FTCHARToUTF8 BodyUtf8(*Body);
		const FString Header = FString::Printf(
			TEXT("HTTP/1.1 %d %s\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: %d\r\nConnection: close\r\n\r\n"),
			Status, Reason, BodyUtf8.Length());
		const FTCHARToUTF8 HeaderUtf8(*Header);
		int32 Sent = 0;
		// Best-effort: the outcome is already decided; a broken pipe here only
		// costs the user the confirmation page.
		Client->Send(reinterpret_cast<const uint8*>(HeaderUtf8.Get()), HeaderUtf8.Length(), Sent);
		Client->Send(reinterpret_cast<const uint8*>(BodyUtf8.Get()), BodyUtf8.Length(), Sent);
		Client->Close();
	}

	// Read one request off an accepted connection. Returns false for requests
	// that are not the login callback (answered 404 — keep listening).
	bool HandleConnection(FSocket* Client, const FLoginListenerInput& Input, const FReplayProjectionCancellation& Cancellation, bool& bOutOk, FString& OutCodeOrError)
	{
		uint8 Buffer[8192];
		constexpr int32 MaxRequestBytes = UE_ARRAY_COUNT(Buffer) - 1;
		int32 BytesRead = 0, LineEnd = INDEX_NONE;
		if (!Client->SetNonBlocking(true)) { Client->Close(); return false; }
		const double ReadDeadline = FPlatformTime::Seconds() + 5.0;
		while (!Cancellation.IsCancelled() && FPlatformTime::Seconds() < ReadDeadline)
		{
			if (!Client->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromMilliseconds(100))) continue;
			int32 Received = 0;
			const int32 Previous = BytesRead;
			if (!Client->Recv(Buffer + BytesRead, MaxRequestBytes - BytesRead, Received) || Received <= 0)
			{
				Client->Close();
				return false;
			}
			BytesRead += Received;
			for (int32 Index = FMath::Max(0, Previous - 1); Index + 1 < BytesRead; ++Index)
			{
				if (Buffer[Index] == '\r' && Buffer[Index + 1] == '\n') { LineEnd = Index; break; }
			}
			if (LineEnd != INDEX_NONE) break;
			if (BytesRead == MaxRequestBytes)
			{
				RespondAndClose(Client, 400, TEXT("Sign-in callback request is too large."));
				return false;
			}
#if WITH_DEV_AUTOMATION_TESTS
			if (Input.PartialRequestProbe) Input.PartialRequestProbe();
#endif
		}
		if (Cancellation.IsCancelled() || LineEnd == INDEX_NONE || FPlatformTime::Seconds() >= ReadDeadline)
		{
			Client->Close();
			return false;
		}
		// TCP packet boundaries do not delimit a request. Never accept a partial
		// authorization code before the complete, bounded request line arrives.
		const FString RequestLine(FUTF8ToTCHAR(reinterpret_cast<const ANSICHAR*>(Buffer), LineEnd));

		// "GET /callback?code=…&state=… HTTP/1.1"
		TArray<FString> Parts;
		RequestLine.ParseIntoArrayWS(Parts);
		const FString Target = Parts.Num() > 1 ? Parts[1] : FString();
		if (!Target.StartsWith(TEXT("/callback?")))
		{
			RespondAndClose(Client, 404, TEXT("Not found."));
			return false;
		}

		const ECallbackVerdict Verdict = ParseCallbackQuery(Target.Mid(10), Input.State, OutCodeOrError);
		if (Verdict == ECallbackVerdict::Foreign)
		{
			// A stale or foreign redirect (superseded attempt, restored tab).
			// Answer it and KEEP LISTENING — the real callback is still coming.
			// Aborting here is what RFC 8252 §8.9's state check exists to
			// prevent: an unauthenticated loopback request ending the flow.
			UE_LOG(LogNeoStackAI, Log,
				TEXT("[NSAI] Ignored a stale sign-in callback (state mismatch) — still waiting for this attempt's redirect"));
			RespondAndClose(Client, 400,
				TEXT("This sign-in link has expired. Return to Unreal — if sign-in doesn't finish on its own, press Sign in again."));
			return false;
		}

		bOutOk = Verdict == ECallbackVerdict::Accepted;
		RespondAndClose(
			Client,
			bOutOk ? 200 : 400,
			bOutOk ? TEXT("You're signed in. You can close this tab and return to Unreal.")
				   : TEXT("Sign-in failed. Return to Unreal and try again."));
		return true;
	}

FLoginListenerInput::~FLoginListenerInput()
{
	if (Listener && Sockets)
	{
		Listener->Close();
		Sockets->DestroySocket(Listener);
		Listener = nullptr;
	}
#if WITH_DEV_AUTOMATION_TESTS
	if (RetirementProbe) RetirementProbe();
#endif
}

static FLoginListenerResult WaitForLogin(const FLoginListenerInput& Input,
	const FReplayProjectionCancellation& Cancellation)
{
	FLoginListenerResult Result;
	if (!Input.Listener->SetNonBlocking(true))
	{
		Result.bCompleted = true;
		Result.CodeOrError = TEXT("Could not configure the sign-in listener.");
		return Result;
	}
	const double Deadline = FPlatformTime::Seconds() + Input.TimeoutSeconds;
	Result.CodeOrError = TEXT("Sign-in timed out.");
	while (!Cancellation.IsCancelled() && FPlatformTime::Seconds() < Deadline)
	{
		bool bPendingConnection = false;
		if (Input.Listener->HasPendingConnection(bPendingConnection) && bPendingConnection)
		{
			if (FSocket* Client = Input.Listener->Accept(TEXT("NeoStackAuthCallback")))
			{
#if WITH_DEV_AUTOMATION_TESTS
				if (Input.AcceptedProbe) Input.AcceptedProbe();
#endif
				const bool bCallback = HandleConnection(Client, Input, Cancellation, Result.bOk, Result.CodeOrError);
				Input.Sockets->DestroySocket(Client);
				if (bCallback) { Result.bCompleted = true; return Result; }
			}
			continue;
		}
		FPlatformProcess::SleepNoStats(0.1f);
	}
	if (Cancellation.IsCancelled()) return {};
	Result.bCompleted = true;
	return Result;
}

TFuture<FLoginListenerResult> FLoginListenerWorker::TryStart(TUniquePtr<FLoginListenerInput>& Input,
	const TSharedRef<TAtomic<bool>, ESPMode::ThreadSafe>& Eligibility)
{
	check(IsInGameThread());
	if (!Input || !Input->Listener || !Input->Sockets) return {};
	return Lane.TrySubmit<FLoginListenerResult>(Eligibility, [&Input]
	{
		return [Owned = MoveTemp(Input)](const FReplayProjectionCancellation& Cancellation)
		{
			return WaitForLogin(*Owned, Cancellation);
		};
	});
}
}
