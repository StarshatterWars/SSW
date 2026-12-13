// Copyright 2026 Betide Studio. All Rights Reserved.
#include "Gateway/WorkspaceLinkDispatch.h"
#include "NativeChat/NativeChatJson.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonSerializer.h"

namespace NeoStackWorkspaceLink
{
bool ReadFailurePayload(const FString& Json, FString& Error, FString& Code)
{
	if (!NeoStackNativeChat::IsNativeJsonArgumentSafe(Json, 64 * 1024)) return false;
	TSharedPtr<FJsonObject> Body;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Body) || !Body) return false;
	FString Message, RecoveryCode;
	const auto ErrorValue = Body->TryGetField(TEXT("error"));
	const auto CodeValue = Body->TryGetField(TEXT("code"));
	if (ErrorValue && ErrorValue->Type == EJson::String && ErrorValue->TryGetString(Message) && !Message.IsEmpty()) Error = Message.Left(2000);
	if (CodeValue && CodeValue->Type == EJson::String && CodeValue->TryGetString(RecoveryCode)) Code = RecoveryCode.Left(128);
	return true;
}
bool FAccountIdentity::Matches(const FAccountIdentity& Other) const
{
	return bSignedIn && Other.bSignedIn && !UserId.IsEmpty() && !OrganizationId.IsEmpty()
		&& UserId.Equals(Other.UserId, ESearchCase::CaseSensitive)
		&& OrganizationId.Equals(Other.OrganizationId, ESearchCase::CaseSensitive);
}
void AwaitBearer(FAcquireBearer Acquire, TFunction<FAccountIdentity()> ReadIdentity,
	TFunction<bool()> IsEligible, TFunction<void(const FString&)> Dispatch, FCompletion Failed)
{
	check(IsInGameThread());
	const bool bGuarded = !!IsEligible;
	FAccountIdentity Expected;
	if (bGuarded)
	{
		if (!IsEligible()) { Failed(false, TEXT("The project-link request is no longer current. Reload projects before retrying.")); return; }
		Expected = ReadIdentity();
		if (!Expected.Matches(Expected)) { Failed(false, TEXT("Sign in and choose an organization before linking a project.")); return; }
	}
	Acquire([Expected, ReadIdentity = MoveTemp(ReadIdentity), IsEligible = MoveTemp(IsEligible), Dispatch = MoveTemp(Dispatch), Failed = MoveTemp(Failed)]
		(bool bOk, const FString& TokenOrError)
	{
		check(IsInGameThread());
		if (IsEligible && (!IsEligible() || !Expected.Matches(ReadIdentity())))
		{ Failed(false, TEXT("The account or project selection changed before linking. Reload projects before retrying.")); return; }
		if (!bOk) { Failed(false, TokenOrError); return; }
		Dispatch(TokenOrError);
	});
}
}
