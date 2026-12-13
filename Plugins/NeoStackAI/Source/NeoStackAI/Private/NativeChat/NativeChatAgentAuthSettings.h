// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "NativeChat/NativeChatAgentAuth.h"
class SWidget;

namespace NeoStackNativeChat
{
struct FNativeAgentAuthView
{
	FText Status, Account, Source, SavedChoice, Recovery;
};
FNativeAgentAuthView FormatNativeAgentAuth(const NeoStackNativeAgentAuth::FSnapshot& Snapshot);
// Optional explicit sign-in action saves and reads back the exact selection before
// continuing this owned context. A false callback result displays Error and permits
// explicit retry. Without it, this remains a settings-only surface.
TSharedRef<SWidget> BuildNativeAgentAuthSettings(const NeoStackNativeAgentAuth::FContext& Context,
	TSharedPtr<NeoStackNativeAgentAuth::FOperation> Operation = nullptr, TFunction<bool()> IsCurrent = {},
	TFunction<bool(const NeoStackNativeAgentAuth::FContext&, const FString&, FString&)> OnSignIn = {},
	FString InitialMethodId = {});
void SetNativeAgentAuthContext(const TSharedRef<SWidget>& Widget, const NeoStackNativeAgentAuth::FContext& Context);
void ShutdownNativeAgentAuthSettings(const TSharedRef<SWidget>& Widget);
#if WITH_DEV_AUTOMATION_TESTS
bool SelectNativeAgentAuthMethodForTest(const TSharedRef<SWidget>& Widget, const FString& MethodId);
bool SaveNativeAgentAuthMethodForTest(const TSharedRef<SWidget>& Widget);
void ClearNativeAgentAuthMethodForTest(const TSharedRef<SWidget>& Widget);
#endif
}
