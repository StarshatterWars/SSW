// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "AgentRuntime/ClientReadiness.h"
#include "AgentRuntime/ClientConnectionOperation.h"
#include "AgentRuntime/ClaudeDesktopPackage.h"
class SWidget;
namespace NeoStackNativeChat
{
// Capture attributes by value: no panel lifetime or geometry polling. The parent
// owns width publication; each padded container subtracts its own inset once.
inline TAttribute<float> NativeGuidanceWidth(TAttribute<float> Outer, float Inset = 0.f)
{
	if (!Outer.IsBound() && Outer.Get(0.f) <= 0.f) return 0.f;
	return TAttribute<float>::CreateLambda([Outer, Inset]
	{ const float W = Outer.Get(0.f); return W > 0.f ? FMath::Max(1.f, W - Inset) : 0.f; });
}
inline TAttribute<bool> NativeGuidanceAutoWrap(TAttribute<float> Width)
{ return TAttribute<bool>::CreateLambda([Width] { return Width.Get(0.f) <= 0.f; }); }
// Optional presentation/event adapters over the existing setup operations.
// They do not change transaction, auth, process or filesystem admission.
struct FNativeProjectSetupGuidance
{
	bool bGuided = false;
	// Optional allocated content width; zero retains standalone auto-wrap.
	TAttribute<float> ContentWidth = 0.f;
	// The embedding discovery card can temporarily own the single status line.
	TAttribute<bool> ShowStatus = true;
	TAttribute<bool> IsCurrent = true;
	// Optional owner of the screen's sole Details disclosure; called once during construction.
	TFunction<void(TSharedRef<SWidget>)> AddDetails;
	FSimpleDelegate ReviewSkills, OpenUpdates;
	TFunction<void(const NeoStackClientConnection::FResult&, bool)> Changed;
};
struct FNativeDesktopSetupGuidance
{
	bool bGuided = false;
	// Optional allocated content width; zero retains standalone auto-wrap.
	TAttribute<float> ContentWidth = 0.f;
	// The embedding discovery card can temporarily own the single status line.
	TAttribute<bool> ShowStatus = true;
	TAttribute<bool> IsCurrent = true;
	// Optional owner of the screen's sole Details disclosure; called once during construction.
	TFunction<void(TSharedRef<SWidget>)> AddDetails;
	FSimpleDelegate OpenUpdates;
	TFunction<void(const NeoStackClaudeDesktop::FResult&, bool)> Changed;
};
struct FNativeClientGuidance
{
	bool bGuided = false, bClaudeCodeDesktop = false;
	// Optional allocated content width; zero retains standalone auto-wrap.
	TAttribute<float> ContentWidth = 0.f;
	TAttribute<bool> IsCurrent = true;
	// Optional owner of the screen's sole Details disclosure; called once during construction.
	TFunction<void(TSharedRef<SWidget>)> AddDetails;
	FSimpleDelegate ReviewSkills, OpenUpdates;
	TFunction<void(const NeoStackClientReadiness::FSnapshot&)> ReadinessChanged;
	FNativeProjectSetupGuidance Project;
	FNativeDesktopSetupGuidance Desktop;
};
}
