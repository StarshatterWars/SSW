// Copyright 2026 Betide Studio. All Rights Reserved.
#include "AgentRuntime/DetachedRuntimeReattach.h"
#include "ACPAgentManager.h"
#include "ACPSessionManager.h"
#include "AgentRuntime/DaemonEndpoint.h"
#include "AgentRuntime/RuntimeBundle.h"
#include "AgentRuntime/RuntimeHostSessionBridge.h"
#include "AgentRuntime/SidecarPaths.h"
#include "AgentService.h"
#include "Interfaces/IMainFrameModule.h"
#include "NeoStackAIModule.h"

namespace NeoStackDetachedRuntime
{
namespace
{
FDelegateHandle GHandle;
FDelegateHandle GStartupHandle;
FDelegateHandle GResolverHandle;

void ConnectToSurvivingDaemon();

/// The editor just came up: if a daemon from a previous editor is still
/// running, connect now so its chats come back before anyone opens the
/// panel, instead of waiting for the first chat-list refresh.
void ConnectToSurvivingDaemon()
{
	if (!FRuntimeHostSessionBridge::IsDetachedRuntimeEnabled())
	{
		return;
	}
	// A source install resolves its runtime off the game thread at startup.
	// Until that first verdict is in, the daemon executable cannot be named
	// and this would fail for good, since nothing else retries it.
	if (NeoStackRuntimeBundle::State() == NeoStackRuntimeBundle::EState::Checking)
	{
		if (!GResolverHandle.IsValid())
		{
			GResolverHandle = NeoStackRuntimeBundle::OnStateChanged().AddLambda([]
			{
				if (NeoStackRuntimeBundle::State() == NeoStackRuntimeBundle::EState::Checking) return;
				NeoStackRuntimeBundle::OnStateChanged().Remove(GResolverHandle);
				GResolverHandle.Reset();
				ConnectToSurvivingDaemon();
			});
		}
		return;
	}
	FRuntimeHostSessionBridge& Bridge = FRuntimeHostSessionBridge::Get();
	if (Bridge.IsDaemonAttached())
	{
		return;
	}
	NeoStackDaemon::FManifest Manifest;
	if (!NeoStackDaemon::ReadManifest(FRuntimeHostSessionBridge::DaemonStateRoot(), Manifest) || !NeoStackDaemon::IsManifestLive(Manifest))
	{
		return;
	}
	UE_LOG(LogNeoStackAI, Log, TEXT("DetachedRuntime: a runtime daemon (pid %u) is already running; connecting to pick up its chats"), Manifest.Pid);
	Bridge.RefreshChatList();
}

void OnChatListUpdated()
{
	FRuntimeHostSessionBridge& Bridge = FRuntimeHostSessionBridge::Get();
	if (!Bridge.GetChatListErrorCode().IsEmpty())
	{
		// A failed list says nothing about live chats; keep the pending
		// reattach for the next successful refresh.
		return;
	}
	if (!Bridge.ConsumeReattachPending())
	{
		return;
	}
	const TArray<FString> Live = LiveChatsToReattach();
	if (Live.IsEmpty())
	{
		return;
	}
	UE_LOG(LogNeoStackAI, Log, TEXT("DetachedRuntime: reattaching %d chat(s) the daemon kept running"), Live.Num());
	for (const FString& SessionId : Live)
	{
		// The ordinary resume path: replay the journal, then the bridge
		// attaches instead of starting because the row is live.
		FAgentService::Get().ResumeSession(SessionId);
	}
	FACPSessionManager::Get().SwitchToSession(Live[0]);
}
}

TArray<FString> LiveChatsToReattach()
{
	FRuntimeHostSessionBridge& Bridge = FRuntimeHostSessionBridge::Get();
	TArray<FRuntimeHostSessionBridge::FRuntimeChatSummary> Rows;
	for (const FRuntimeHostSessionBridge::FRuntimeChatSummary& Chat : Bridge.GetCachedChats())
	{
		if (Chat.bLive && FACPAgentManager::IsChatInCurrentProject(Chat.Cwd) && !Bridge.HasLiveSession(Chat.SessionId))
		{
			Rows.Add(Chat);
		}
	}
	Rows.Sort([](const FRuntimeHostSessionBridge::FRuntimeChatSummary& A, const FRuntimeHostSessionBridge::FRuntimeChatSummary& B)
	{
		return A.UpdatedAtMs > B.UpdatedAtMs;
	});
	TArray<FString> Ids;
	for (const FRuntimeHostSessionBridge::FRuntimeChatSummary& Row : Rows)
	{
		Ids.Add(Row.SessionId);
	}
	return Ids;
}

void RegisterReattach()
{
	if (!GHandle.IsValid())
	{
		GHandle = FRuntimeHostSessionBridge::Get().OnChatListUpdated.AddStatic(&OnChatListUpdated);
	}
	if (!GStartupHandle.IsValid() && !IsRunningCommandlet() && !GIsAutomationTesting)
	{
		IMainFrameModule& MainFrame = IMainFrameModule::Get();
		if (MainFrame.IsWindowInitialized())
		{
			ConnectToSurvivingDaemon();
		}
		else
		{
			GStartupHandle = MainFrame.OnMainFrameCreationFinished().AddLambda([](TSharedPtr<SWindow>, bool) { ConnectToSurvivingDaemon(); });
		}
	}
}

void UnregisterReattach()
{
	if (GHandle.IsValid())
	{
		FRuntimeHostSessionBridge::Get().OnChatListUpdated.Remove(GHandle);
		GHandle.Reset();
	}
	if (GResolverHandle.IsValid())
	{
		NeoStackRuntimeBundle::OnStateChanged().Remove(GResolverHandle);
		GResolverHandle.Reset();
	}
	if (GStartupHandle.IsValid())
	{
		if (IMainFrameModule* MainFrame = FModuleManager::GetModulePtr<IMainFrameModule>("MainFrame"))
		{
			MainFrame->OnMainFrameCreationFinished().Remove(GStartupHandle);
		}
		GStartupHandle.Reset();
	}
}
}
