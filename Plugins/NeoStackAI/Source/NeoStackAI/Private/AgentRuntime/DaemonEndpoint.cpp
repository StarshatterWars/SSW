// Copyright 2026 Betide Studio. All Rights Reserved.
#include "AgentRuntime/DaemonEndpoint.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "NeoStackAIModule.h"
#include "Runtime/Launch/Resources/Version.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace NeoStackDaemon
{
FRuntimeHostClient::FDaemonEndpoint FManifest::Endpoint() const
{
	FRuntimeHostClient::FDaemonEndpoint Endpoint;
	Endpoint.Port = Port;
	Endpoint.Token = Token;
	return Endpoint;
}

FString FManifest::PageUrl() const
{
	return PagePort > 0 && PagePort <= 65535 ? FString::Printf(TEXT("http://127.0.0.1:%d/"), PagePort) : FString();
}

FString ManifestPath(const FString& StateRoot)
{
	return FPaths::Combine(StateRoot, TEXT("daemon.json"));
}

bool ReadManifest(const FString& StateRoot, FManifest& Out)
{
	const FString Path = ManifestPath(StateRoot);
	if (!FPaths::FileExists(Path))
	{
		return false;
	}
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *Path))
	{
		return false;
	}
	TSharedPtr<FJsonObject> Json;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Json) || !Json.IsValid())
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("RuntimeDaemon: %s is not a JSON object; treating it as absent"), *Path);
		return false;
	}
	FManifest Manifest;
	double Number = 0;
	if (Json->TryGetNumberField(TEXT("schemaVersion"), Number)) Manifest.SchemaVersion = static_cast<int32>(Number);
	if (Json->TryGetNumberField(TEXT("pid"), Number) && Number >= 0) Manifest.Pid = static_cast<uint32>(Number);
	if (Json->TryGetNumberField(TEXT("port"), Number)) Manifest.Port = static_cast<int32>(Number);
	if (Json->TryGetNumberField(TEXT("pagePort"), Number)) Manifest.PagePort = static_cast<int32>(Number);
	if (Json->TryGetNumberField(TEXT("protocolVersion"), Number)) Manifest.ProtocolVersion = static_cast<int32>(Number);
	if (Json->TryGetNumberField(TEXT("startedAtMs"), Number) && Number >= 0) Manifest.StartedAtMs = static_cast<uint64>(Number);
	Json->TryGetStringField(TEXT("token"), Manifest.Token);
	Json->TryGetStringField(TEXT("hostdVersion"), Manifest.HostdVersion);
	Json->TryGetStringField(TEXT("logPath"), Manifest.LogPath);
	if (!Manifest.IsUsable())
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("RuntimeDaemon: %s names no usable endpoint; treating it as absent"), *Path);
		return false;
	}
	Out = MoveTemp(Manifest);
	return true;
}

bool IsManifestLive(const FManifest& Manifest)
{
	return Manifest.IsUsable() && FPlatformProcess::IsApplicationRunning(Manifest.Pid);
}

bool SpawnDetached(const FString& Executable, const FString& Arguments, const FString& WorkingDirectory,
	uint32& OutPid, FString* OutError)
{
	OutPid = 0;
	if (!FPaths::FileExists(Executable))
	{
		if (OutError) *OutError = FString::Printf(TEXT("Runtime host executable not found: %s"), *Executable);
		return false;
	}
	if (!IFileManager::Get().MakeDirectory(*WorkingDirectory, /*Tree=*/true))
	{
		if (OutError) *OutError = FString::Printf(TEXT("Cannot create state root: %s"), *WorkingDirectory);
		return false;
	}
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7)
	// FProcessStartInfo arrived in 5.7; bBreakawayFromJob only in 5.8.
	// Breakaway first: an editor started by the Epic Launcher may sit in a
	// job object that would otherwise take the daemon down with it. A job
	// that forbids breakaway refuses the spawn, so retry without it and say
	// so, because that daemon then dies with the editor after all. 5.7 has
	// no breakaway flag, so it only gets the shared-job attempt.
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8)
	const bool BreakawayAttempts[] = { true, false };
#else
	const bool BreakawayAttempts[] = { false };
#endif
	for (const bool bBreakaway : BreakawayAttempts)
	{
		UE::HAL::FProcessStartInfo StartInfo;
		StartInfo.Uri = *Executable;
		StartInfo.Arguments = *Arguments;
		StartInfo.WorkingDirectory = *WorkingDirectory;
		StartInfo.bDetached = true;
		StartInfo.bHidden = true;
		StartInfo.bInheritHandles = false;
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8)
		StartInfo.bBreakawayFromJob = bBreakaway;
#endif
		auto Result = FPlatformProcess::CreateProc(StartInfo);
		FProcHandle Handle = Result.Get<FProcHandle>();
		if (Handle.IsValid())
		{
			OutPid = static_cast<uint32>(Result.Get<UE::HAL::EProcessId>());
			FPlatformProcess::CloseProc(Handle);
			UE_LOG(LogNeoStackAI, Log, TEXT("RuntimeDaemon: spawned %s (pid %u, breakaway %s)"),
				*Executable, OutPid, bBreakaway ? TEXT("yes") : TEXT("no: this daemon shares the editor's job"));
			return true;
		}
	}
#else
	uint32 Pid = 0;
	FProcHandle Handle = FPlatformProcess::CreateProc(*Executable, *Arguments, /*bLaunchDetached=*/true,
		/*bLaunchHidden=*/true, /*bLaunchReallyHidden=*/true, &Pid, 0, *WorkingDirectory, nullptr, nullptr);
	if (Handle.IsValid())
	{
		OutPid = Pid;
		FPlatformProcess::CloseProc(Handle);
		UE_LOG(LogNeoStackAI, Log, TEXT("RuntimeDaemon: spawned %s (pid %u)"), *Executable, OutPid);
		return true;
	}
#endif
	if (OutError)
	{
#if PLATFORM_WINDOWS
		*OutError = TEXT("Windows could not start the NeoStack runtime daemon. Security software may have blocked or quarantined it; check protection history, then reinstall or verify the plugin.");
#else
		*OutError = TEXT("Failed to spawn the NeoStack runtime daemon");
#endif
	}
	return false;
}

FString ReadBundledIdentity(const FString& ExecutablePath)
{
	const FString ManifestFile = FPaths::Combine(FPaths::GetPath(ExecutablePath), TEXT("neostack-hostd.json"));
	FString Text;
	if (!FPaths::FileExists(ManifestFile) || !FFileHelper::LoadFileToString(Text, *ManifestFile))
	{
		return FString();
	}
	TSharedPtr<FJsonObject> Json;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Json) || !Json.IsValid())
	{
		return FString();
	}
	FString Identity;
	Json->TryGetStringField(TEXT("identity"), Identity);
	return Identity;
}
}
