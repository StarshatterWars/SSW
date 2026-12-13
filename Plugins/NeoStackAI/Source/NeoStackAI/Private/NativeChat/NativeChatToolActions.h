// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "AgentRuntime/RuntimeHostSessionBridge.h"
class SWidget;
namespace NeoStackNativeChat
{
class INativeToolTerminalSource
{
public:
	virtual ~INativeToolTerminalSource() = default;
	virtual bool Read(const FString& Session, const FGuid& Message, const FString& Tool, FRuntimeToolTerminalSnapshot& Out) const = 0;
	virtual bool Stop(const FRuntimeToolTerminalSnapshot& Expected) = 0;
	virtual FRuntimeHostSessionBridge::FOnToolTerminalChanged& Changed() = 0;
};
// IsCurrent binds an immutable view generation through a weak owner. A row must
// never silently move its terminal control onto a replacement chat/message.
TSharedRef<SWidget> BuildNativeToolActions(const FString& Session, const FGuid& Message, const FString& Tool, TFunction<bool()> IsCurrent);
void ShutdownNativeToolActions(const TSharedRef<SWidget>& Widget);
#if WITH_DEV_AUTOMATION_TESTS
TSharedRef<SWidget> BuildNativeToolActionsForTest(const TSharedRef<INativeToolTerminalSource>& Source,
	const FString& Session, const FGuid& Message, const FString& Tool, TFunction<bool()> IsCurrent);
#endif
}
