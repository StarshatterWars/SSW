// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "EntitlementClient.h"
#include "NeoStackAuth.h"
class SWidget;
namespace NeoStackNativeChat
{
// What the chip reads: auth state plus the licence verdict. Kept as a plain
// snapshot so the formatter is pure and the widget is testable without a
// signed-in session.
struct FNativeLicenceSnapshot
{
	ENeoStackAuthStatus Status = ENeoStackAuthStatus::SignedOut;
	bool bUnreachable = false;
	bool bPending = false;
	bool bEntitled = false;
	ELicenceSource Source = ELicenceSource::None;
	EEntitlementRefusal Refusal = EEntitlementRefusal::None;
	int64 LeaseExpiresAt = 0;
	int64 GraceEndsAt = 0;
	int64 NowSeconds = 0;
};
struct FNativeLicenceChipView
{
	FText Label, Detail;
	bool bVisible = false, bAttention = false;
	bool operator==(const FNativeLicenceChipView& Other) const
	{ return Label.EqualTo(Other.Label) && Detail.EqualTo(Other.Detail) && bVisible == Other.bVisible && bAttention == Other.bAttention; }
};
// Hidden while access is verified. Otherwise one short label; the detail is
// the tooltip.
FNativeLicenceChipView FormatNativeLicenceChip(const FNativeLicenceSnapshot& Snapshot);
class INativeLicenceSource
{
public:
	virtual ~INativeLicenceSource() = default;
	virtual FNativeLicenceSnapshot Read() const = 0;
	virtual FSimpleMulticastDelegate& Changed() = 0;
};
TSharedRef<SWidget> BuildNativeLicenceChip(FSimpleDelegate OnOpenAccount);
void ShutdownNativeLicenceChip(const TSharedRef<SWidget>& Widget);
#if WITH_DEV_AUTOMATION_TESTS
TSharedRef<SWidget> BuildNativeLicenceChipForTest(const TSharedRef<INativeLicenceSource>& Source, FSimpleDelegate OnOpenAccount);
FNativeLicenceChipView NativeLicenceChipViewForTest(const TSharedRef<SWidget>& Widget);
bool ClickNativeLicenceChipForTest(const TSharedRef<SWidget>& Widget);
#endif
}
