// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "Misc/Attribute.h"
class SWidget;
namespace NeoStackNativeChat
{
struct FNativeSourceControlSnapshot
{
	bool bEnabled = false, bConnected = false;
	FString Provider, Branch;
	TOptional<int32> ChangesCount;
	TOptional<bool> HasChanges;
};
FNativeSourceControlSnapshot ReadNativeSourceControlSnapshot();
FText DescribeNativeSourceControl(const FNativeSourceControlSnapshot& State);
// Explicit user actions only. Success means the editor workflow was opened, not submitted.
bool OpenNativeSourceControlChangelists(FText& Error);
bool OpenNativeSourceControlReview(FText& Error);
class INativeSourceControlBackend
{
public:
	virtual ~INativeSourceControlBackend() = default;
	DECLARE_MULTICAST_DELEGATE(FChanged);
	FChanged Changed;
	virtual FNativeSourceControlSnapshot Read() = 0;
	virtual bool Changelists(FText& Error) = 0;
	virtual bool Review(FText& Error) = 0;
	virtual void Stop() = 0;
};
TSharedRef<SWidget> BuildNativeSourceControlIndicator(TAttribute<bool> Compact = false,
													  TSharedPtr<INativeSourceControlBackend> Backend = nullptr);
void ShutdownNativeSourceControlIndicator(const TSharedRef<SWidget>& Widget);
#if WITH_DEV_AUTOMATION_TESTS
bool NativeSourceControlWakeForTest(const TSharedRef<SWidget>& Widget);
FString NativeSourceControlDetailForTest(const TSharedRef<SWidget>& Widget);
bool NativeSourceControlActionForTest(const TSharedRef<SWidget>& Widget, bool bReview);
#endif
} // namespace NeoStackNativeChat
