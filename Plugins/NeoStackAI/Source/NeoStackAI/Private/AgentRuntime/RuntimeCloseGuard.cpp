// Copyright 2026 Betide Studio. All Rights Reserved.
#include "AgentRuntime/RuntimeCloseGuard.h"
#include "NeoStackUrl.h"
#include "AgentRuntime/RuntimeHostSessionBridge.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Interfaces/IMainFrameModule.h"
#include "Misc/MessageDialog.h"
#include "Modules/ModuleManager.h"
#include "NeoStackAIModule.h"

#define LOCTEXT_NAMESPACE "NeoStackRuntimeClose"

namespace NeoStackRuntimeCloseGuard
{
#if WITH_DEV_AUTOMATION_TESTS
TFunction<EChoice()> PromptOverride;
double StopWaitSecondsForTest = 5.0;
#endif

namespace
{
FDelegateHandle GHandle;

EChoice Prompt(int32 ActiveTurns)
{
#if WITH_DEV_AUTOMATION_TESTS
	if (PromptOverride) return PromptOverride();
#endif
	const FText Message = FText::Format(
		LOCTEXT("CloseBody", "Agents still working: {0}.\n\nYes: keep them working in the background. The chat reconnects when the editor opens again.\nNo: stop the agents, then close.\nCancel: keep the editor open."),
		ActiveTurns);
	const EAppReturnType::Type Answer = FMessageDialog::Open(EAppMsgCategory::Info, EAppMsgType::YesNoCancel,
		Message, LOCTEXT("CloseTitle", "Agents are still working"));
	switch (Answer)
	{
	case EAppReturnType::Yes: return EChoice::KeepWorking;
	case EAppReturnType::No: return EChoice::StopAgents;
	default: return EChoice::Cancel;
	}
}

double StopWaitSeconds()
{
#if WITH_DEV_AUTOMATION_TESTS
	return StopWaitSecondsForTest;
#else
	return 5.0;
#endif
}
}

bool CanCloseEditor()
{
	return CanCloseEditorFor(FRuntimeHostSessionBridge::Get());
}

bool CanCloseEditorFor(FRuntimeHostSessionBridge& Bridge)
{
	if (!FRuntimeHostSessionBridge::IsDetachedRuntimeEnabled() || !Bridge.IsDaemonAttached())
	{
		return true;
	}
	const int32 ActiveTurns = Bridge.CountActiveTurns();
	if (ActiveTurns == 0)
	{
		return true;
	}
	switch (Prompt(ActiveTurns))
	{
	case EChoice::KeepWorking:
	{
		UE_LOG(LogNeoStackAI, Log, TEXT("RuntimeCloseGuard: %d turn(s) keep working in the daemon"), ActiveTurns);
		const TArray<FString> Prompting = Bridge.GetPromptingSessions();
		const FString PageUrl = Bridge.GetDaemonPageLaunchUrl(Prompting.Num() > 0 ? Prompting[0] : FString());
		if (!PageUrl.IsEmpty() && !GIsAutomationTesting)
		{
			NeoStackUrl::Open(PageUrl);
		}
		return true;
	}
	case EChoice::StopAgents:
	{
		for (const FString& SessionId : Bridge.GetPromptingSessions())
		{
			Bridge.CancelPrompt(SessionId);
		}
		// Bounded: the daemon acknowledges cancellation through session-state
		// frames, which only this thread dispatches, so pump them here.
		const double Deadline = FPlatformTime::Seconds() + StopWaitSeconds();
		while (Bridge.CountActiveTurns() > 0 && FPlatformTime::Seconds() < Deadline)
		{
			Bridge.PumpClientFrames();
			FPlatformProcess::Sleep(0.05f);
		}
		UE_LOG(LogNeoStackAI, Log, TEXT("RuntimeCloseGuard: stopped agents before close (%d still open)"), Bridge.CountActiveTurns());
		return true;
	}
	default:
		return false;
	}
}

void Register()
{
	if (GHandle.IsValid() || !FModuleManager::Get().IsModuleLoaded(TEXT("MainFrame")))
	{
		return;
	}
	IMainFrameModule& MainFrame = FModuleManager::GetModuleChecked<IMainFrameModule>(TEXT("MainFrame"));
	GHandle = MainFrame.RegisterCanCloseEditor(IMainFrameModule::FMainFrameCanCloseEditor::CreateStatic(&CanCloseEditor));
}

void Unregister()
{
	if (!GHandle.IsValid())
	{
		return;
	}
	if (FModuleManager::Get().IsModuleLoaded(TEXT("MainFrame")))
	{
		FModuleManager::GetModuleChecked<IMainFrameModule>(TEXT("MainFrame")).UnregisterCanCloseEditor(GHandle);
	}
	GHandle.Reset();
}
}

#undef LOCTEXT_NAMESPACE
