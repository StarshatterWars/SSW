// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"

class FRuntimeHostSessionBridge;

/**
 * Editor close guard for the detached runtime: when an agent still has a
 * turn open, closing the editor asks whether to keep it working in the
 * background (the daemon carries on) or stop the agents first. Registered
 * with the main frame's can-close delegates, which the editor's own
 * Restart path also goes through; a crash bypasses it, which is the case
 * the daemon exists for.
 */
namespace NeoStackRuntimeCloseGuard
{
enum class EChoice : uint8
{
	KeepWorking,
	StopAgents,
	Cancel
};

void Register();
void Unregister();

/** The decision for one close attempt. Prompts only when detached with an
 *  open turn; true lets the close proceed. */
bool CanCloseEditor();
/** Same decision against an explicit bridge (tests use a local one). */
bool CanCloseEditorFor(FRuntimeHostSessionBridge& Bridge);

#if WITH_DEV_AUTOMATION_TESTS
/** Replaces the modal dialog in headless tests. */
extern TFunction<EChoice()> PromptOverride;
/** Bounded settle time after "Stop agents", overridable so tests stay fast. */
extern double StopWaitSecondsForTest;
#endif
}
