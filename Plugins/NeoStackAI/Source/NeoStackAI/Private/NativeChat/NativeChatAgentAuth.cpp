// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatAgentAuth.h"

#include "AgentRuntime/RuntimeHostSessionBridge.h"
#include "HAL/PlatformTime.h"
#include "Misc/Paths.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeAgentAuth"

namespace NeoStackNativeAgentAuth
{
namespace
{
constexpr double RequestSeconds = 15.0;
constexpr int32 MaxMethods = 32;

bool Same(const FString& A, const FString& B) { return A.Equals(B, ESearchCase::CaseSensitive); }
bool SameMethod(const TOptional<FString>& A, const TOptional<FString>& B)
{ return A.IsSet() == B.IsSet() && (!A.IsSet() || Same(A.GetValue(), B.GetValue())); }

FString CanonicalProject(FString Path)
{
	FPaths::NormalizeDirectoryName(Path);
	if (!FPaths::CollapseRelativeDirectories(Path)) return {};
	return Path;
}

// Count UTF-8 bytes directly, rejecting malformed UTF-16/scalars and controls.
// Never allocate a conversion of an unbounded incoming value.
bool SafeText(const FString& Text, int32 MaxBytes, bool bAllowEmpty = false, bool bId = false)
{
	if (Text.Len() > MaxBytes || (!bAllowEmpty && Text.TrimStartAndEnd().IsEmpty())) return false;
	if (bId && !Same(Text, Text.TrimStartAndEnd())) return false;
	int32 Bytes = 0;
	for (int32 I = 0; I < Text.Len(); ++I)
	{
		uint32 C = static_cast<uint32>(Text[I]);
		if (C >= 0xd800 && C <= 0xdbff)
		{
			if (++I >= Text.Len()) return false;
			const uint32 Low = static_cast<uint32>(Text[I]);
			if (Low < 0xdc00 || Low > 0xdfff) return false;
			C = 0x10000 + ((C - 0xd800) << 10) + Low - 0xdc00;
		}
		else if (C >= 0xdc00 && C <= 0xdfff) return false;
		if (C < 0x20 || (C >= 0x7f && C <= 0x9f) || C > 0x10ffff
			|| (C >= 0x202a && C <= 0x202e) || (C >= 0x2066 && C <= 0x2069)) return false;
		Bytes += C < 0x80 ? 1 : C < 0x800 ? 2 : C < 0x10000 ? 3 : 4;
		if (Bytes > MaxBytes) return false;
	}
	return true;
}

TSharedPtr<FJsonValue> Field(const TSharedPtr<FJsonObject>& Object, const TCHAR* Name)
{ return Object ? Object->TryGetField(Name) : nullptr; }

bool ReadString(const TSharedPtr<FJsonValue>& Value, FString& Out, int32 MaxBytes,
	bool bAllowEmpty = false, bool bId = false)
{
	// UE's public TryGetString copies. Inspect the string allocation first;
	// GetMemoryFootprint for EJson::String is constant work (JsonValue.h).
	// This conservative allocation cap may refuse unusually overallocated values.
	if (!Value || Value->Type != EJson::String
		|| Value->GetMemoryFootprint() > static_cast<SIZE_T>((MaxBytes + 1) * sizeof(TCHAR) * 2 + 256)) return false;
	FString Text;
	if (!Value->TryGetString(Text) || !SafeText(Text, MaxBytes, bAllowEmpty, bId)) return false;
	Out = MoveTemp(Text);
	return true;
}

bool String(const TSharedPtr<FJsonObject>& Object, const TCHAR* Name, FString& Out, int32 MaxBytes,
	bool bAllowEmpty = false, bool bId = false)
{ return ReadString(Field(Object, Name), Out, MaxBytes, bAllowEmpty, bId); }

bool NullableString(const TSharedPtr<FJsonObject>& Object, const TCHAR* Name, TOptional<FString>& Out,
	int32 MaxBytes, bool bAllowEmpty = false, bool bId = false)
{
	const auto Value = Field(Object, Name);
	if (!Value) return false;
	if (Value->Type == EJson::Null) { Out.Reset(); return true; }
	FString Text;
	if (!ReadString(Value, Text, MaxBytes, bAllowEmpty, bId)) return false;
	Out = MoveTemp(Text);
	return true;
}

bool OptionalText(const TSharedPtr<FJsonObject>& Object, const TCHAR* Name, FString& Out, int32 MaxBytes)
{
	TOptional<FString> Text;
	if (!NullableString(Object, Name, Text, MaxBytes, true)) return false;
	Out = Text.Get(FString());
	return true;
}

bool Bool(const TSharedPtr<FJsonObject>& Object, const TCHAR* Name, bool& Out)
{
	const auto Value = Field(Object, Name);
	return Value && Value->Type == EJson::Boolean && Value->TryGetBool(Out);
}

TSharedPtr<FJsonObject> Object(const TSharedPtr<FJsonObject>& Parent, const TCHAR* Name)
{
	const auto Value = Field(Parent, Name);
	return Value && Value->Type == EJson::Object ? Value->AsObject() : nullptr;
}

bool Decimal(const TSharedPtr<FJsonObject>& Parent, const TCHAR* Name, FString& Out, bool bNonZero = false)
{
	if (!String(Parent, Name, Out, 20, false, true) || (Out.Len() > 1 && Out[0] == TEXT('0'))) return false;
	uint64 Value = 0;
	for (TCHAR C : Out)
	{
		if (C < TEXT('0') || C > TEXT('9')) return false;
		const uint64 Digit = C - TEXT('0');
		if (Value > (MAX_uint64 - Digit) / 10) return false;
		Value = Value * 10 + Digit;
	}
	return !bNonZero || Value != 0;
}

bool ReadMethods(const TSharedPtr<FJsonObject>& Evidence, FSnapshot& Out)
{
	const auto Value = Field(Evidence, TEXT("methods"));
	if (!Value || Value->Type != EJson::Array || Value->AsArray().Num() > MaxMethods) return false;
	for (const auto& Entry : Value->AsArray())
	{
		if (!Entry || Entry->Type != EJson::Object) return false;
		const auto Row = Entry->AsObject();
		FMethod Method;
		FString Kind;
		if (!String(Row, TEXT("id"), Method.Id, 256, false, true)
			|| !String(Row, TEXT("name"), Method.Name, 512)
			|| !OptionalText(Row, TEXT("description"), Method.Description, 2048)
			|| !String(Row, TEXT("kind"), Kind, 32)
			|| !Bool(Row, TEXT("executable"), Method.bExecutable)) return false;
		if (Kind == TEXT("agent")) Method.Kind = EMethodKind::Agent;
		else if (Kind == TEXT("terminal")) Method.Kind = EMethodKind::Terminal;
		else if (Kind == TEXT("environment_variable")) Method.Kind = EMethodKind::EnvironmentVariable;
		else if (Kind != TEXT("unsupported")) return false;
		// Agent methods are always runnable; the runtime runs terminal methods
		// hidden when their arguments allow it; other kinds never run.
		if (Method.Kind == EMethodKind::Agent ? !Method.bExecutable
			: Method.Kind != EMethodKind::Terminal && Method.bExecutable) return false;
		for (const auto& Prior : Out.Methods) if (Same(Prior.Id, Method.Id)) return false;
		Out.Methods.Add(MoveTemp(Method));
	}
	return true;
}

bool ReadReported(const TSharedPtr<FJsonObject>& Evidence, FSnapshot& Out)
{
	const auto Report = Object(Evidence, TEXT("reported"));
	if (!Report || !String(Report, TEXT("kind"), Out.AccountKind, 32)
		|| !String(Report, TEXT("label"), Out.AccountLabel, 512)
		|| !OptionalText(Report, TEXT("detail"), Out.AccountDetail, 1024)) return false;
	if (Out.AccountKind != TEXT("account") && Out.AccountKind != TEXT("api_key")
		&& Out.AccountKind != TEXT("gateway") && Out.AccountKind != TEXT("external") && Out.AccountKind != TEXT("none")) return false;
	const auto AccountValue = Field(Report, TEXT("account"));
	if (!AccountValue) return false;
	if (AccountValue->Type == EJson::Null) return true;
	const auto Account = Object(Report, TEXT("account"));
	return Account && OptionalText(Account, TEXT("email"), Out.AccountEmail, 320)
		&& OptionalText(Account, TEXT("organization"), Out.AccountOrganization, 512)
		&& OptionalText(Account, TEXT("plan"), Out.AccountPlan, 128);
}

bool ReadEvidence(const TSharedPtr<FJsonObject>& Evidence, FSnapshot& Out)
{
	FString Source, AccountState;
	if (!Evidence || !String(Evidence, TEXT("source"), Source, 32)
		|| !String(Evidence, TEXT("accountState"), AccountState, 16)
		|| !Bool(Evidence, TEXT("connectionReady"), Out.bConnectionReady)
		|| !ReadMethods(Evidence, Out)) return false;
	const auto Report = Field(Evidence, TEXT("reported"));
	if (!Report) return false;
	if (Source == TEXT("current_connection"))
	{
		Out.EvidenceSource = EEvidenceSource::CurrentConnection;
		TOptional<FString> MethodsError;
		if (!Decimal(Evidence, TEXT("connectionGeneration"), Out.ConnectionGeneration, true)
			|| !Decimal(Evidence, TEXT("reportRevision"), Out.ReportRevision)
			|| !Bool(Evidence, TEXT("lastReportRejected"), Out.bLastReportRejected)
			|| !NullableString(Evidence, TEXT("methodsError"), MethodsError, 2048, true)) return false;
		Out.bMethodsAvailable = !MethodsError.IsSet();
		if (MethodsError.IsSet() && !Out.Methods.IsEmpty()) return false;
		if (Report->Type == EJson::Null)
			return AccountState == TEXT("unknown") && Out.ReportRevision == TEXT("0");
		if (!ReadReported(Evidence, Out) || Out.ReportRevision == TEXT("0")) return false;
		const bool bStale = !Out.bConnectionReady || Out.bLastReportRejected;
		if (AccountState != (bStale ? TEXT("stale") : TEXT("reported"))) return false;
		Out.AccountState = bStale ? EAccountState::Stale : EAccountState::Reported;
		return true;
	}
	if (Out.bConnectionReady || AccountState != TEXT("unknown") || Report->Type != EJson::Null) return false;
	if (Source == TEXT("saved_chat"))
	{
		FString Session;
		if (Out.Context.SessionId.IsEmpty() || !String(Evidence, TEXT("sessionId"), Session, 200, false, true)
			|| !Same(Session, Out.Context.SessionId)
			|| !Decimal(Evidence, TEXT("recordSequence"), Out.SavedRecordSequence)
			|| !Bool(Evidence, TEXT("historyTruncated"), Out.bHistoryTruncated)) return false;
		// recordTimestampMs is a JSON number and may have rounded in the general
		// DOM. It is deliberately neither copied nor used as an ownership token.
		Out.EvidenceSource = EEvidenceSource::SavedChat;
		Out.bMethodsAvailable = true;
		return true;
	}
	if (Source != TEXT("unknown") || !Out.Methods.IsEmpty()) return false;
	if (Field(Evidence, TEXT("historyTruncated")) && !Bool(Evidence, TEXT("historyTruncated"), Out.bHistoryTruncated)) return false;
	return true;
}

bool ReadStatus(const TSharedPtr<FJsonObject>& Payload, const FContext& Context, FSnapshot& Out)
{
	Out.Context = Context;
	FString Agent;
	const auto Selection = Object(Payload, TEXT("selection"));
	if (!String(Payload, TEXT("agentId"), Agent, 200, false, true) || !Same(Agent, Context.ProviderId)
		|| !String(Payload, TEXT("hostInstanceId"), Out.HostInstanceId, 128, false, true)
		|| !Selection || !Bool(Selection, TEXT("available"), Out.bSelectionAvailable)) return false;
	if (Out.bSelectionAvailable)
	{
		if (!String(Selection, TEXT("revision"), Out.SelectionRevision, 512, false, true)
			|| !NullableString(Selection, TEXT("methodId"), Out.SelectedMethodId, 256, false, true)) return false;
	}
	else
	{
		const auto Revision = Field(Selection, TEXT("revision")), Method = Field(Selection, TEXT("methodId"));
		if (!Revision || Revision->Type != EJson::Null || !Method || Method->Type != EJson::Null) return false;
		// Do not surface arbitrary filesystem/provider error strings.
	}
	return ReadEvidence(Object(Payload, TEXT("evidence")), Out);
}

bool ReadReceipt(const TSharedPtr<FJsonObject>& Payload, const FContext& Context, const FString& ExpectedHost,
	const FString& ExpectedRevision, const TOptional<FString>& MethodId, FString& Revision)
{
	FString Agent, Host;
	bool bSaved = false, bStarted = true;
	TOptional<FString> Method;
	const auto Selection = Object(Payload, TEXT("selection"));
	return String(Payload, TEXT("agentId"), Agent, 200, false, true) && Same(Agent, Context.ProviderId)
		&& String(Payload, TEXT("hostInstanceId"), Host, 128, false, true) && Same(Host, ExpectedHost)
		&& Bool(Payload, TEXT("saved"), bSaved) && bSaved
		&& Bool(Payload, TEXT("authenticationStarted"), bStarted) && !bStarted
		&& Selection && String(Selection, TEXT("revision"), Revision, 512, false, true) && !Same(Revision, ExpectedRevision)
		&& NullableString(Selection, TEXT("methodId"), Method, 256, false, true) && SameMethod(Method, MethodId);
}

FText ErrorMessage(const FString& Code)
{
	if (Code == TEXT("RUNTIME_BUSY")) return LOCTEXT("Auth28619eca86", "The runtime request queue is full. Refresh, then try saving again when it is ready.");
	if (Code == TEXT("AUTH_REVISION_CONFLICT")) return LOCTEXT("Authc76d229eb2", "The saved choice changed. Refresh before saving again.");
	if (Code == TEXT("AUTH_METHOD_NOT_ADVERTISED")) return LOCTEXT("Auth07349f5510", "This sign-in method is no longer advertised. Refresh the choices.");
	if (Code == TEXT("AUTH_METHOD_UNSUPPORTED")) return LOCTEXT("Authd2d46274b5", "This sign-in method needs a flow this client cannot run yet.");
	if (Code == TEXT("AUTH_AGENT_UNKNOWN")) return LOCTEXT("Auth035bb0cc94", "This agent is not configured in the connected runtime.");
	if (Code == TEXT("AUTH_SESSION_MISMATCH") || Code == TEXT("AUTH_SESSION_UNKNOWN")) return LOCTEXT("Authea36a04968", "The runtime could not verify this chat belongs to this agent.");
	if (Code == TEXT("AUTH_HISTORY_INVALID") || Code == TEXT("AUTH_HISTORY_UNAVAILABLE")) return LOCTEXT("Authe7befa720b", "Saved sign-in choices could not be read from this chat.");
	if (Code == TEXT("AUTH_SETTINGS_UNAVAILABLE")) return LOCTEXT("Auth3c5574a8ba", "Sign-in settings are unavailable. Refresh after the runtime is available.");
	return LOCTEXT("Auth40077bfbd5", "Sign-in options could not be read. Refresh to try again.");
}

bool DefinitiveSaveRefusal(const FString& Code)
{
	return Code == TEXT("AUTH_REVISION_CONFLICT") || Code == TEXT("AUTH_METHOD_NOT_ADVERTISED")
		|| Code == TEXT("AUTH_METHOD_UNSUPPORTED") || Code == TEXT("AUTH_AGENT_UNKNOWN")
		|| Code == TEXT("AUTH_SESSION_MISMATCH") || Code == TEXT("AUTH_SESSION_UNKNOWN")
		|| Code == TEXT("AUTH_HISTORY_INVALID") || Code == TEXT("AUTH_HISTORY_UNAVAILABLE")
		|| Code == TEXT("AUTH_SETTINGS_UNAVAILABLE") || Code == TEXT("INVALID_PARAMS")
		|| Code == TEXT("UNSUPPORTED_METHOD") || Code == TEXT("NOT_CONNECTED") || Code == TEXT("FRAME_REJECTED")
		|| Code == TEXT("RUNTIME_BUSY");
}

FTransport RuntimeTransport()
{
	FTransport Out;
	Out.GetConnection = []
	{
		FConnection Result;
		Result.ProjectDirectory = CanonicalProject(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()));
		const auto Client = FRuntimeHostSessionBridge::Get().GetCurrentReadyClient();
		if (Client)
		{
			Result.Identity = Client->GetConnectionIdentity();
			Result.bReady = true;
			Result.bSupportsAuthSelection = Client->SupportsAuthSelection();
		}
		return Result;
	};
	Out.SendRequest = [](const FConnection& Expected, const FString& Method, const TSharedPtr<FJsonObject>& Params, FTransport::FCallback Callback)
	{
		const auto Client = FRuntimeHostSessionBridge::Get().GetCurrentReadyClient();
		if (!Client || !Client->SupportsAuthSelection() || !Same(Client->GetConnectionIdentity(), Expected.Identity)) return false;
		return Client->SendRequest(Method, Params, MoveTemp(Callback), static_cast<float>(RequestSeconds));
	};
	return Out;
}
}

bool FContext::operator==(const FContext& Other) const
{
	// Owners pass the editor's project path ("C:/Project/"); the operation keeps it
	// canonical ("C:/Project"). The same folder must compare equal either way.
	return Same(CanonicalProject(ProjectDirectory), CanonicalProject(Other.ProjectDirectory)) && Same(ProviderId, Other.ProviderId)
		&& Same(SessionId, Other.SessionId) && Same(ConfigurationRevision, Other.ConfigurationRevision);
}

TSharedRef<FOperation> FOperation::Create(const FContext& Context)
{ return CreateForTransport(Context, RuntimeTransport()); }

TSharedRef<FOperation> FOperation::CreateForTransport(const FContext& Context, FTransport InTransport)
{
	auto Result = MakeShared<FOperation>();
	Result->Transport = MoveTemp(InTransport);
	Result->Snapshot.Context = Context;
	Result->Snapshot.Context.ProjectDirectory = CanonicalProject(Context.ProjectDirectory);
	Result->Snapshot.Message = LOCTEXT("Auth98e08d9b5d", "Refresh to read sign-in options from the connected runtime.");
	return Result;
}

void FOperation::SetContext(const FContext& Context)
{
	check(IsInGameThread());
	FContext Next = Context;
	Next.ProjectDirectory = CanonicalProject(Context.ProjectDirectory);
	if (Snapshot.Context == Next) return;
	++Generation;
	ConnectionIdentity.Reset();
	DeadlineSeconds = 0;
	Snapshot = FSnapshot();
	Snapshot.Context = MoveTemp(Next);
	Snapshot.Message = LOCTEXT("Authc56d8ee1d2", "Refresh to read sign-in options for this agent.");
	OnChanged.Broadcast();
}

void FOperation::Invalidate(EState State, const FText& Message, bool bMayHaveSaved)
{
	++Generation;
	DeadlineSeconds = 0;
	const FContext Context = Snapshot.Context;
	Snapshot = FSnapshot();
	Snapshot.Context = Context;
	Snapshot.State = State;
	Snapshot.Message = Message;
	Snapshot.bSaveMayHaveCompleted = bMayHaveSaved;
	OnChanged.Broadcast();
}

void FOperation::Cancel()
{
	check(IsInGameThread());
	const bool bSaving = Snapshot.State == EState::Saving || Snapshot.bSaveMayHaveCompleted;
	Invalidate(bSaving ? EState::Unconfirmed : EState::Idle,
		bSaving ? LOCTEXT("Auth7dbb00df9a", "The save may still finish. Refresh before saving again.") : LOCTEXT("Auth6096232e34", "Refresh to read sign-in options."), bSaving);
}

bool FOperation::Refresh() { return Begin(false, {}); }
bool FOperation::Save(const TOptional<FString>& MethodId) { return Begin(true, MethodId); }

bool FOperation::Begin(bool bSave, const TOptional<FString>& MethodId)
{
	check(IsInGameThread());
	const TSharedRef<FOperation> KeepAlive = AsShared();
	if (Snapshot.IsPending()) return false;
	const auto& Context = Snapshot.Context;
	if (!SafeText(Context.ProjectDirectory, 4096, false, true) || FPaths::IsRelative(Context.ProjectDirectory)
		|| !SafeText(Context.ProviderId, 200, false, true)
		|| (!Context.SessionId.IsEmpty() && !SafeText(Context.SessionId, 200, false, true))
		|| !SafeText(Context.ConfigurationRevision, 512, true))
	{
		Invalidate(EState::Rejected, LOCTEXT("Auth252654194e", "Sign-in options need a valid project and agent identity."), false); return false;
	}
	const FConnection Connection = Transport.GetConnection ? Transport.GetConnection() : FConnection();
	if (!Connection.bReady || !SafeText(Connection.Identity, 128, false, true)
		|| !Same(CanonicalProject(Connection.ProjectDirectory), Context.ProjectDirectory))
	{
		Invalidate(EState::Unavailable, LOCTEXT("Auth2f65a2106d", "No runtime is connected for this project. These controls do not start an agent."), false); return false;
	}
	if (!Connection.bSupportsAuthSelection)
	{
		Invalidate(EState::Unsupported, LOCTEXT("Autha404cd8bd3", "This runtime does not support sign-in options. Update it, then refresh."), false); return false;
	}
	if (bSave)
	{
		if (!Snapshot.bCanSave || !Same(ConnectionIdentity, Connection.Identity))
		{
			Invalidate(EState::Rejected, LOCTEXT("Auth831435063d", "Refresh the current choice before saving."), Snapshot.bSaveMayHaveCompleted); return false;
		}
		if (MethodId.IsSet())
		{
			const auto* Method = Snapshot.Methods.FindByPredicate([&](const FMethod& Row) { return Same(Row.Id, MethodId.GetValue()); });
			if (!SafeText(MethodId.GetValue(), 256, false, true) || !Snapshot.bMethodsAvailable
				|| !Method || !Method->bExecutable
				|| (Method->Kind != EMethodKind::Agent && Method->Kind != EMethodKind::Terminal))
			{
				Snapshot.Message = LOCTEXT("Auth2e61655a2f", "Choose an advertised sign-in method supported by this client.");
				OnChanged.Broadcast();
				return false;
			}
		}
	}
	if (!Transport.SendRequest)
	{
		Invalidate(EState::Unavailable, LOCTEXT("Autheb8a889971", "Sign-in options transport is unavailable."), false); return false;
	}
	const FString ExpectedRevision = Snapshot.SelectionRevision;
	const FString ExpectedHost = Snapshot.HostInstanceId;
	// MethodId may alias a widget's draft. Own it before publishing pending;
	// an OnChanged listener is allowed to edit or destroy that draft.
	const TOptional<FString> RequestedMethod = MethodId;
	const uint64 Ticket = ++Generation;
	ConnectionIdentity = Connection.Identity;
	DeadlineSeconds = FPlatformTime::Seconds() + RequestSeconds;
	if (!bSave)
	{
		const FContext OwnedContext = Snapshot.Context;
		Snapshot = FSnapshot(); Snapshot.Context = OwnedContext;
	}
	Snapshot.State = bSave ? EState::Saving : EState::Loading;
	Snapshot.bCanSave = false;
	Snapshot.bSaveMayHaveCompleted = bSave;
	Snapshot.Message = bSave ? LOCTEXT("Auth7c1be4b7c7", "Saving the sign-in choice…") : LOCTEXT("Auth133b20eaf6", "Reading sign-in options…");
	const auto Params = MakeShared<FJsonObject>();
	Params->SetStringField(TEXT("agentId"), Snapshot.Context.ProviderId);
	if (!Snapshot.Context.SessionId.IsEmpty()) Params->SetStringField(TEXT("sessionId"), Snapshot.Context.SessionId);
	if (bSave)
	{
		Params->SetStringField(TEXT("expectedRevision"), ExpectedRevision);
		if (RequestedMethod.IsSet()) Params->SetStringField(TEXT("methodId"), RequestedMethod.GetValue());
		else Params->SetField(TEXT("methodId"), MakeShared<FJsonValueNull>());
	}
	OnChanged.Broadcast();
	if (Generation != Ticket || !Snapshot.IsPending()) return false;
	const TWeakPtr<FOperation> Weak = AsShared();
	const bool bAccepted = Transport.SendRequest(Connection, bSave ? TEXT("runtime.auth_select") : TEXT("runtime.auth_status"), Params,
		[Weak, Ticket, Identity = Connection.Identity, bSave, RequestedMethod, ExpectedRevision, ExpectedHost](bool bOk, TSharedPtr<FJsonObject> Payload)
		{
			if (const auto Self = Weak.Pin()) Self->Complete(Ticket, Identity, bSave, RequestedMethod, ExpectedRevision, ExpectedHost, bOk, MoveTemp(Payload));
		});
	if (!bAccepted && Generation == Ticket && Snapshot.IsPending())
		Invalidate(EState::Rejected, LOCTEXT("Auth97141a17e4", "The runtime did not accept the request. Refresh before trying again."), false);
	return bAccepted;
}

void FOperation::Poll(double NowSeconds)
{
	check(IsInGameThread());
	if (!Snapshot.IsPending() && ConnectionIdentity.IsEmpty()) return;
	const FConnection Connection = Transport.GetConnection ? Transport.GetConnection() : FConnection();
	if (!Connection.bReady || !Connection.bSupportsAuthSelection || !Same(Connection.Identity, ConnectionIdentity)
		|| !Same(CanonicalProject(Connection.ProjectDirectory), Snapshot.Context.ProjectDirectory))
	{
		const bool bSaving = Snapshot.State == EState::Saving || Snapshot.bSaveMayHaveCompleted;
		ConnectionIdentity.Reset();
		Invalidate(bSaving ? EState::Unconfirmed : EState::Unavailable,
			bSaving ? LOCTEXT("Auth8ea0d6b501", "The connection changed. The save may have finished; refresh before saving again.")
			: LOCTEXT("Authbf0bad093a", "The runtime connection changed. Refresh to read current sign-in options."), bSaving);
		return;
	}
	if (Snapshot.IsPending() && (!FMath::IsFinite(NowSeconds) || NowSeconds >= DeadlineSeconds))
	{
		const bool bSaving = Snapshot.State == EState::Saving;
		Invalidate(bSaving ? EState::Unconfirmed : EState::Unavailable,
			bSaving ? LOCTEXT("Auth94316693ff", "The save was not confirmed in time. It may have finished; refresh before saving again.")
			: LOCTEXT("Auth1f43ae5764", "Reading sign-in options timed out. Refresh to try again."), bSaving);
	}
}

void FOperation::Complete(uint64 Ticket, const FString& ExpectedConnection, bool bSave,
	const TOptional<FString>& MethodId, const FString& ExpectedRevision, const FString& ExpectedHost,
	bool bOk, TSharedPtr<FJsonObject> Payload)
{
	check(IsInGameThread());
	if (Generation != Ticket || !Snapshot.IsPending() || !Same(ExpectedConnection, ConnectionIdentity)) return;
	Poll(FPlatformTime::Seconds());
	if (Generation != Ticket || !Snapshot.IsPending()) return;
	if (!bOk)
	{
		FString Code;
		String(Payload, TEXT("code"), Code, 64, false, true);
		const bool bUnconfirmed = bSave && !DefinitiveSaveRefusal(Code);
		Invalidate(bUnconfirmed ? EState::Unconfirmed : Code == TEXT("UNSUPPORTED_METHOD") ? EState::Unsupported : EState::Rejected,
			bUnconfirmed ? LOCTEXT("Auth1e96b3e9d6", "The save could not be confirmed. It may have finished; refresh before saving again.") : ErrorMessage(Code), bUnconfirmed);
		return;
	}
	if (bSave)
	{
		FString Revision;
		if (!ReadReceipt(Payload, Snapshot.Context, ExpectedHost, ExpectedRevision, MethodId, Revision))
		{
			Invalidate(EState::Unconfirmed, LOCTEXT("Auth1e6ff51234", "The save receipt did not match this request. Refresh before saving again."), true); return;
		}
		Snapshot.SelectionRevision = MoveTemp(Revision);
		Snapshot.SelectedMethodId = MethodId;
		Snapshot.bSelectionAvailable = true;
		Snapshot.State = EState::Ready;
		Snapshot.bCanSave = true;
		Snapshot.bSaveMayHaveCompleted = false;
		Snapshot.Message = LOCTEXT("Auth9795c151fb", "Choice saved. No sign-in or chat retry was started.");
		// A save receipt does not refresh adapter account evidence.
	}
	else
	{
		FSnapshot Next;
		if (!ReadStatus(Payload, Snapshot.Context, Next))
		{
			Invalidate(EState::Rejected, LOCTEXT("Autha18d66ef2e", "The runtime returned invalid sign-in options. Refresh after updating the runtime."), false); return;
		}
		Next.State = EState::Ready;
		Next.bCanSave = Next.bSelectionAvailable;
		Next.ObservedAtSeconds = FPlatformTime::Seconds();
		Next.Message = !Next.bSelectionAvailable ? LOCTEXT("Autha917d82db0", "Sign-in settings are unavailable; choices cannot be saved.")
			: Next.EvidenceSource == EEvidenceSource::SavedChat ? LOCTEXT("Auth352359d049", "Choices came from this saved chat and will be checked again when you explicitly retry.")
			: Next.EvidenceSource == EEvidenceSource::Unknown ? LOCTEXT("Auth3c5fd5056f", "No sign-in choices have been reported. Opening this panel does not start an agent.")
			: !Next.bMethodsAvailable ? LOCTEXT("Autha801afdc59", "The agent's sign-in choices could not be validated.")
			: LOCTEXT("Autha03a945184", "Agent-reported sign-in options. Account details do not verify model access.");
		Snapshot = MoveTemp(Next);
	}
	DeadlineSeconds = 0;
	OnChanged.Broadcast();
}
}

#undef LOCTEXT_NAMESPACE
