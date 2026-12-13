// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "Widgets/SWidget.h"

namespace NeoStackNativeChat
{
// An asynchronous settings result may arrive while Slate sleeps. One coalesced
// timer gives layout and paint two passes, then stops. The owning widget must
// outlive this member (normal SWidget derived-member destruction order).
class FNativeSettingsWake
{
public:
	explicit FNativeSettingsWake(SWidget& InOwner) : Owner(InOwner) {}
	~FNativeSettingsWake() { Stop(); }
	FNativeSettingsWake(const FNativeSettingsWake&) = delete;
	FNativeSettingsWake& operator=(const FNativeSettingsWake&) = delete;
	void Request()
	{
		Passes = 2;
		if (!Handle.IsValid()) Handle = Owner.RegisterActiveTimer(0.05f, FWidgetActiveTimerDelegate::CreateRaw(this, &FNativeSettingsWake::Tick));
	}
	void Stop()
	{
		if (auto Timer = Handle.Pin()) Owner.UnRegisterActiveTimer(Timer.ToSharedRef());
		Handle.Reset(); Passes = 0;
	}
	bool IsPending() const { return Handle.IsValid(); }
private:
	EActiveTimerReturnType Tick(double, float)
	{
		Owner.Invalidate(EInvalidateWidgetReason::Layout);
		if (--Passes > 0) return EActiveTimerReturnType::Continue;
		Handle.Reset(); return EActiveTimerReturnType::Stop;
	}
	SWidget& Owner;
	TWeakPtr<FActiveTimerHandle> Handle;
	int32 Passes = 0;
};
}
