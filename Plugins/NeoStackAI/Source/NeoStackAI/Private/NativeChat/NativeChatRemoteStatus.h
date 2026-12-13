// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "NeoStackSessionMirror.h"
class SWidget;
namespace NeoStackNativeChat
{
struct FNativeRemoteStatusView
{
	FText Label, Detail;
	bool bVisible = false, bAttention = false, bCanStop = false;
	bool operator==(const FNativeRemoteStatusView& Other) const
	{ return Label.EqualTo(Other.Label) && Detail.EqualTo(Other.Detail) && bVisible == Other.bVisible && bAttention == Other.bAttention && bCanStop == Other.bCanStop; }
};
FNativeRemoteStatusView FormatNativeRemoteStatus(const FNeoStackRemoteSessionStatus& Status);
DECLARE_DELEGATE_OneParam(FNativeRemoteStopRequested, const FString&);
// The production source is the mirror's cached exact-id lookup and existing
// event. An owned source lets fixtures use private maps/events without touching
// live sessions, global mirror state, network, or provider services.
class INativeRemoteStatusSource
{
public:
	virtual ~INativeRemoteStatusSource() = default;
	virtual bool Read(const FString& Id, FNeoStackRemoteSessionStatus& Out) const = 0;
	virtual FNeoStackSessionMirror::FOnRemoteStatusChanged& Changed() = 0;
};
TSharedRef<SWidget> BuildNativeRemoteStatus(FNativeRemoteStopRequested OnStop = {});
void SetNativeRemoteStatusSession(const TSharedRef<SWidget>& Widget, const FString& Id);
void ShutdownNativeRemoteStatus(const TSharedRef<SWidget>& Widget);
#if WITH_DEV_AUTOMATION_TESTS
TSharedRef<SWidget> BuildNativeRemoteStatusForTest(const TSharedRef<INativeRemoteStatusSource>& Source, FNativeRemoteStopRequested OnStop = {});
FNativeRemoteStatusView NativeRemoteStatusViewForTest(const TSharedRef<SWidget>& Widget);
TSharedRef<SWidget> NativeRemoteStatusDetailsForTest(const TSharedRef<SWidget>& Widget);
#endif
}
