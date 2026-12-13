// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatAgentSetupProbe.h"
#include "ExecutableResolver.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"

#define LOCTEXT_NAMESPACE "NeoStack.AgentSetupProbe"

namespace NeoStackNativeChat
{
FNativeAgentProbeResult CheckNativeAgentFiles(const FNativeAgentProbeInput& Input, const FBackgroundJobCancellation& Cancellation)
{
	FNativeAgentProbeResult Result;
	if (Cancellation.IsCancelled()) return Result;
	if (!Input.RuntimeExecutable.IsEmpty())
	{
		Result.bRuntimeChecked = true;
		Result.bRuntimeFound = IFileManager::Get().FileExists(*Input.RuntimeExecutable);
	}
	if (Cancellation.IsCancelled()) return Result;
	if (!Input.AgentExecutable.IsEmpty())
	{
		Result.bAgentChecked = true;
		if (Input.bExactAgentFile)
		{
			// Registry overrides use the exact path in WriteExtraAgentsFile. A PATH
			// resolver hit must not imply that the exporter will apply an override.
			Result.bAgentFound = IFileManager::Get().FileExists(*Input.AgentExecutable);
			if (Result.bAgentFound) Result.ResolvedAgentPath = Input.AgentExecutable;
		}
		else
		{
			Result.bAgentFound = NeoExecutableResolver::Resolve(Input.AgentExecutable, Result.ResolvedAgentPath);
		}
	}
	// OS file lookup (including a network path) cannot be interrupted mid-call.
	// The owning service rejects completion after cancellation; no CLI is run.
	return Result;
}
bool FNativeAgentSetupProbe::SetInput(const FNativeAgentProbeInput& Next)
{
	check(IsInGameThread());
	if (bStopped || Input == Next) return false;
	Scope.Reset(); ++Generation; Future = {}; bPending = false; Result.Reset(); Message = FText(); Input = Next;
	return true;
}
bool FNativeAgentSetupProbe::Start(FNativeChatBackgroundJobs& Jobs, FCheck Check)
{
	check(IsInGameThread());
	if (bStopped || bPending || Input.AgentId.IsEmpty() || !Check) return false;
	if (Input.RuntimeExecutable.IsEmpty() && Input.AgentExecutable.IsEmpty())
	{ Message = LOCTEXT("Probeb308b0ac5b", "No external executable is required for this agent."); return false; }
	Scope.Reset(); ++Generation; SubmittedGeneration = Generation; Result.Reset();
	bPending = true; Deadline = FPlatformTime::Seconds() + 15.0; Message = LOCTEXT("Probed7f33a19dd", "Checking local files...");
	Future = Jobs.Submit<FNativeAgentProbeResult>(Scope, [Snapshot = Input, Check = MoveTemp(Check)](const FBackgroundJobCancellation& Cancellation)
	{ return Check(Snapshot, Cancellation); });
	return true;
}
bool FNativeAgentSetupProbe::Poll(double Now)
{
	check(IsInGameThread());
	if (bStopped || !bPending) return false;
	if (SubmittedGeneration != Generation) { Cancel(); return false; }
	if (Future.IsValid() && Future.IsReady())
	{
		Result = Future.Consume(); Future = {}; bPending = false;
		Message = Result ? LOCTEXT("Probeba2949b117", "Local file check complete. Launch and provider login are not tested.")
			: LOCTEXT("Probea4b4d75109", "Local check was canceled or the worker queue is unavailable. Try again.");
		return true;
	}
	if (Now >= Deadline)
	{
		Cancel(); Message = LOCTEXT("Probe7b30cde80c", "Local file check timed out. A slow filesystem lookup may still be finishing."); return true;
	}
	return false;
}
void FNativeAgentSetupProbe::Cancel()
{
	check(IsInGameThread());
	Scope.Cancel(); ++Generation; Future = {}; bPending = false;
	Message = LOCTEXT("Probe8fbea92a91", "Local check canceled.");
}
void FNativeAgentSetupProbe::Shutdown()
{
	if (bStopped) return;
	Cancel(); bStopped = true; Result.Reset();
}
}

#undef LOCTEXT_NAMESPACE
