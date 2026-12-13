// Copyright 2026 Betide Studio. All Rights Reserved.
#include "AgentRuntime/ClientConnectionOperation.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Skills/SkillInstallStore.h"

#define LOCTEXT_NAMESPACE "NeoStack.ClientConnectionOperation"
namespace NeoStackClientConnection
{
namespace
{
bool Hex(const FString& Text, int32 Length)
{
	if (Text.Len() != Length) return false;
	for (TCHAR C : Text) if (!((C >= '0' && C <= '9') || (C >= 'a' && C <= 'f'))) return false;
	return true;
}
bool VersionValid(const FString& Version)
{
	int32 Dash = INDEX_NONE; Version.FindChar('-', Dash);
	const FString Base = Dash == INDEX_NONE ? Version : Version.Left(Dash);
	TArray<FString> Numbers; Base.ParseIntoArray(Numbers, TEXT("."), false);
	if (Numbers.Num() != 3 || (Dash != INDEX_NONE && Dash == Version.Len() - 1)) return false;
	for (const FString& Number : Numbers)
	{
		if (Number.IsEmpty()) return false;
		for (TCHAR C : Number) if (C < '0' || C > '9') return false;
	}
	for (TCHAR C : Version) if (!((C >= '0' && C <= '9') || (C >= 'a' && C <= 'z') || (C >= 'A' && C <= 'Z') || C == '.' || C == '-')) return false;
	return true;
}
bool LoadCatalog(const FContext& Context, NeoStackClientConnectionInstall::FInput& Input)
{
#if !PLATFORM_WINDOWS || !PLATFORM_CPU_X86_FAMILY
	return false;
#else
	if (Context.BundledDirectory.IsEmpty() || Context.BundledDirectory.Len() > 4096 || FPaths::IsRelative(Context.BundledDirectory)) return false;
	const FString Path = Context.BundledDirectory / TEXT("neostack-connect.json");
	const int64 Bytes = IFileManager::Get().FileSize(*Path);
	if (Bytes <= 0 || Bytes > 8192) return false;
	TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*Path));
	if (!Reader || Reader->TotalSize() != Bytes) return false;
	TArray<uint8> Data; Data.SetNumUninitialized(static_cast<int32>(Bytes)); Reader->Serialize(Data.GetData(), Bytes);
	if (Reader->IsError()) return false;
	FString Text; FFileHelper::BufferToString(Text, Data.GetData(), Data.Num());
	// Do not let JSON's last-duplicate-key behavior choose catalog identity.
	auto Tokens = TJsonReaderFactory<>::Create(Text); EJsonNotation Notation;
	TSet<FString> Keys; int32 Depth = 0;
	while (Tokens->ReadNext(Notation))
	{
		if (Notation == EJsonNotation::ObjectStart) { if (++Depth != 1) return false; }
		else if (Notation == EJsonNotation::ObjectEnd) --Depth;
		else if (Notation == EJsonNotation::ArrayStart || Notation == EJsonNotation::ArrayEnd || Notation == EJsonNotation::Error) return false;
		else { const FString Key = Tokens->GetIdentifier(); if (Depth != 1 || Keys.Contains(Key)) return false; Keys.Add(Key); }
	}
	TSharedPtr<FJsonObject> Json;
	if (Depth != 0 || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Json) || !Json) return false;
	double Schema = 0, Size = 0;
	FString Id, Platform, Executable, Digest, Version, Commit, Tree;
	if (!Json->HasTypedField<EJson::Number>(TEXT("schemaVersion")) || !Json->TryGetNumberField(TEXT("schemaVersion"), Schema) || Schema != 1
		|| !Json->TryGetStringField(TEXT("id"), Id) || !Id.Equals(TEXT("neostack-connect"), ESearchCase::CaseSensitive)
		|| !Json->TryGetStringField(TEXT("platform"), Platform) || !Platform.Equals(TEXT("win32-x64"), ESearchCase::CaseSensitive)
		|| !Json->TryGetStringField(TEXT("executable"), Executable) || !Executable.Equals(TEXT("neostack-bridge.exe"), ESearchCase::CaseSensitive)
		|| !Json->TryGetStringField(TEXT("sha256"), Digest) || !Hex(Digest, 64)
		|| !Json->TryGetStringField(TEXT("sourceCommit"), Commit) || !Hex(Commit, 40)
		|| !Json->TryGetStringField(TEXT("sourceTreeSha256"), Tree) || !Hex(Tree, 64)
		|| !Json->TryGetStringField(TEXT("version"), Version) || Version.IsEmpty() || Version.Len() > 64
		|| !Json->HasTypedField<EJson::Number>(TEXT("sizeBytes")) || !Json->TryGetNumberField(TEXT("sizeBytes"), Size)
		|| !FMath::IsFinite(Size) || Size < 64 || Size > 64 * 1024 * 1024 || FMath::FloorToDouble(Size) != Size) return false;
	if (!VersionValid(Version)) return false;
	Input.SourceArtifactPath = Context.BundledDirectory / Executable;
	Input.ArtifactSha256 = Digest; Input.ArtifactSizeBytes = static_cast<int64>(Size);
	Input.Platform = Platform; Input.Version = Version; Input.SourceCommit = Commit;
	return true;
#endif
}
}

FResult Run(const FContext& Context, NeoStackClientConnectionInstall::EAction Action, TFunctionRef<bool()> IsCancelled)
{
	using namespace NeoStackClientConnectionInstall;
	FInput Input; Input.Action = Action; Input.Route = Context.Route; Input.ProjectDirectory = Context.ProjectDirectory; Input.ArtifactRoot = Context.ArtifactRoot;
	Input.bRequireWrappedMcp = Context.Route == ERoute::ClaudeCodeProject && Context.SharedConsumer != ESharedProjectConsumer::ClaudeCode;
	FResult Result;
	Result.bSkillsRequired = Context.bIncludeSkills;
	if (IsCancelled()) { Result.Installation.State = EState::Cancelled; Result.Installation.Message = LOCTEXT("Messagee01acca90c", "Setup cancelled before any changes."); return Result; }
	Result.bCatalogAvailable = LoadCatalog(Context, Input);
	if (!Result.bCatalogAvailable) Result.CatalogMessage = LOCTEXT("Message7733a5b1c4", "The bundled connector is unavailable or invalid. Update or repair the NeoStack plugin.");
	// Removing a recorded owned entry does not need the desired binary. Do not
	// add a potentially slow hash read or make removal depend on bundle health.
	if (Action == EAction::Remove) Result.BundleMessage = LOCTEXT("Messagecbfc662782", "Check setup to prepare this connection again.");
	else
	{
		Result.bBundledArtifactAvailable = Result.bCatalogAvailable && VerifySourceArtifact(Input, IsCancelled);
		if (!Result.bBundledArtifactAvailable) Result.BundleMessage = Result.bCatalogAvailable
			? LOCTEXT("Message3058b3297a", "NeoStack's connection files are missing or invalid. Update or repair the plugin, then check setup again.") : Result.CatalogMessage;
	}
	if (IsCancelled()) { Result.Installation.State = EState::Cancelled; Result.Installation.Message = LOCTEXT("Message6ba2d2e536", "Setup check cancelled. No registration was changed."); return Result; }
	if (Action == EAction::Connect && !Result.bBundledArtifactAvailable)
	{
		Result.Installation.State = EState::Failed; Result.Installation.Message = Result.BundleMessage; return Result;
	}
	if (Action == EAction::Connect && Context.bIncludeSkills && Context.Skills.IsEmpty())
	{ Result.Installation.State = EState::Failed; Result.Installation.Message = LOCTEXT("Message5f3c2611b7", "The bundled Unreal skills are unavailable. Repair or update NeoStack before connecting."); return Result; }
	Result.Installation = Execute(Input, IsCancelled);
	Result.bDesiredArtifactCurrent = Result.bBundledArtifactAvailable && Result.Installation.bArtifactVerified
		&& Result.Installation.ArtifactSha256.Equals(Input.ArtifactSha256, ESearchCase::CaseSensitive);
	if (Result.bBundledArtifactAvailable && Result.Installation.bOwnedEntryUnchanged && Result.Installation.bArtifactVerified && !Result.bDesiredArtifactCurrent)
		Result.BundleMessage = LOCTEXT("Messaged7344838f3", "Update this project's connection to use the current NeoStack tools.");
	if (Context.bIncludeSkills)
	{
		const ENeoStackSkillTarget Target = Context.Route == ERoute::ClaudeCodeProject ? ENeoStackSkillTarget::ClaudeCode : ENeoStackSkillTarget::SharedAgents;
		const FString TargetKey = NeoStackSkillStore::TargetKey(Target);
		if (Action == EAction::Connect && Result.Installation.bOwnedEntryUnchanged && Result.Installation.bArtifactVerified)
			Result.Skills = NeoStackSkillStore::SyncCurrent(Context.ProjectDirectory, Target, Context.Skills, IsCancelled);
		// Shared .agents skills serve independent Codex/Antigravity registrations.
		// Removing either MCP entry is not consent to remove the other app's skill.
		if (Action == EAction::Remove && Target == ENeoStackSkillTarget::ClaudeCode && (Result.Installation.State == EState::Removed || (Result.Installation.State == EState::Unchanged && !Result.Installation.bEntryPresent)))
		{
			TArray<FString> Names;
			for (const auto& Package : Context.Skills) Names.Add(Package.Skill.Name);
			if (!Names.IsEmpty()) Result.Skills = NeoStackSkillStore::Remove(Context.ProjectDirectory, Target, Names, IsCancelled, &Context.Skills);
		}
		const auto State = NeoStackSkillStore::Inspect(Context.ProjectDirectory);
		TArray<NeoStackSkillStore::FSourceFileDigest> Desired;
		const bool SourcesAvailable = Action != EAction::Remove && !Context.Skills.IsEmpty()
			&& NeoStackSkillStore::ReadSourceDigests(Target, Context.Skills, Desired, IsCancelled);
		Result.bSkillsReady = State.bValid && SourcesAvailable;
		bool UserChanges = false;
		for (const auto& Package : Context.Skills)
		{
			const bool Enrolled = State.Packages.ContainsByPredicate([&](const NeoStackSkillStore::FPackage& P)
				{ return P.Target.Equals(TargetKey, ESearchCase::CaseSensitive) && P.Name.Equals(Package.Skill.Name, ESearchCase::CaseSensitive)
					&& P.SourceId.Equals(Package.Skill.SourceId, ESearchCase::CaseSensitive); });
			Result.bSkillsOwned |= Enrolled; Result.bSkillsReady &= Enrolled;
			// Invalid source allowlists must not become arbitrary target reads.
			if (!SourcesAvailable) continue;
			for (const auto& File : State.Files)
			{
				if (!Enrolled || !File.Target.Equals(TargetKey, ESearchCase::CaseSensitive)
					|| !File.Name.Equals(Package.Skill.Name, ESearchCase::CaseSensitive)
					|| Desired.ContainsByPredicate([&](const NeoStackSkillStore::FSourceFileDigest& D)
						{ return D.Name.Equals(File.Name, ESearchCase::CaseSensitive) && D.Relative.Equals(File.Relative, ESearchCase::CaseSensitive); })) continue;
				bool Readable = false, Exists = false;
				const FString Sha = NeoStackSkillStore::FileDigest(NeoStackSkillStore::TargetPath(Context.ProjectDirectory, TargetKey, File.Name, File.Relative), Readable, Exists);
				const bool Clean = !File.bKept && File.Conflict.IsEmpty() && Readable && (!Exists || Sha.Equals(File.Written, ESearchCase::CaseSensitive));
				Result.bSkillsReady = false; Result.bSkillsUpdateAvailable |= State.bValid && Clean;
				UserChanges |= !Clean;
			}
			// Also recognize enrolled paths left unwritten by interrupted setup.
			for (const auto& P : State.Packages)
				if (Enrolled && P.Target.Equals(TargetKey, ESearchCase::CaseSensitive) && P.Name.Equals(Package.Skill.Name, ESearchCase::CaseSensitive))
					for (const auto& Relative : P.Files)
						if (!Package.RelativeFiles.ContainsByPredicate([&](const FString& R) { return R.Equals(Relative, ESearchCase::CaseSensitive); }))
						{
							Result.bSkillsReady = false;
							if (!State.Files.ContainsByPredicate([&](const NeoStackSkillStore::FFile& F)
								{ return F.Target.Equals(TargetKey, ESearchCase::CaseSensitive) && F.Name.Equals(P.Name, ESearchCase::CaseSensitive) && F.Relative.Equals(Relative, ESearchCase::CaseSensitive); }))
								Result.bSkillsUpdateAvailable |= State.bValid;
						}
			for (const auto& Source : Desired)
			{
				if (!Source.Name.Equals(Package.Skill.Name, ESearchCase::CaseSensitive)) continue;
				const auto* File = State.Files.FindByPredicate([&](const NeoStackSkillStore::FFile& F)
					{ return F.Target.Equals(TargetKey, ESearchCase::CaseSensitive) && F.Name.Equals(Source.Name, ESearchCase::CaseSensitive)
						&& F.Relative.Equals(Source.Relative, ESearchCase::CaseSensitive); });
				bool Readable = false, Exists = false;
				const FString Sha = NeoStackSkillStore::FileDigest(NeoStackSkillStore::TargetPath(Context.ProjectDirectory, TargetKey, Source.Name, Source.Relative), Readable, Exists);
				const bool Intact = Enrolled && File && !File->bKept && File->Conflict.IsEmpty() && Readable && Exists
					&& Sha.Equals(File->Written, ESearchCase::CaseSensitive);
				const bool Current = Intact && Sha.Equals(Source.Sha256, ESearchCase::CaseSensitive);
				Result.bSkillsReady &= Current;
				Result.bSkillsUpdateAvailable |= State.bValid && Intact && !Current;
				UserChanges |= File && (File->bKept || !File->Conflict.IsEmpty()
					|| (Readable && Exists && !Sha.Equals(File->Written, ESearchCase::CaseSensitive)));
			}
		}
		Result.bSkillsReady &= Result.Skills.Errors.IsEmpty() && !Result.Skills.bRecoveryRequired && !Result.Skills.bCancelled;
		Result.SkillsMessage = Result.bSkillsReady ? LOCTEXT("Messaged4a545453e", "Unreal connection skill is up to date.")
			: Result.bSkillsUpdateAvailable ? LOCTEXT("Message12eade1ad8", "Update this connection to use the current Unreal skill.")
			: LOCTEXT("Message13e599f4c8", "The Unreal connection skill needs setup. Select Connect to prepare it.");
		if (!SourcesAvailable && Action != EAction::Remove)
			Result.SkillsMessage = LOCTEXT("Message76dd950283", "The bundled Unreal skill is unavailable or invalid. Repair or update NeoStack, then check setup again.");
		Result.bSkillsNeedReview = UserChanges || !State.bValid || Result.Skills.Conflicts > 0 || Result.Skills.UserEditsKept > 0;
		if (UserChanges) Result.SkillsMessage = LOCTEXT("Messageee0896fd8e", "Your edited skills were preserved. Review the upstream version in Skills settings.");
		if (!State.bValid) Result.SkillsMessage = LOCTEXT("Messagee5319131df", "Skill ownership needs review in Skills settings; existing files were preserved.");
		if (!Result.Skills.Errors.IsEmpty()) Result.SkillsMessage = FText::FromString(Result.Skills.Errors[0]);
		else if (Result.Skills.bRecoveryRequired) Result.SkillsMessage = LOCTEXT("Messageb6d7b78947", "Skill setup was interrupted. Select Connect to recover its saved work.");
		else if (Result.Skills.bCancelled) Result.SkillsMessage = LOCTEXT("Message30eafcba2c", "Remaining skill setup was cancelled. Check setup or Connect again to finish.");
		else if (Result.Skills.Conflicts || Result.Skills.UserEditsKept) Result.SkillsMessage = LOCTEXT("Messageee0896fd8e", "Your edited skills were preserved. Review the upstream version in Skills settings.");
		else if (Action == EAction::Remove && Target == ENeoStackSkillTarget::SharedAgents && Result.bSkillsOwned)
			Result.SkillsMessage = LOCTEXT("Messageaef50b215b", "Shared Unreal skills were kept for other apps.");
		else if (Action == EAction::Remove && !Result.bSkillsOwned) Result.SkillsMessage = LOCTEXT("Messageb62dffcd1a", "Skill setup removed; any edited files were kept.");
	}
	return Result;
}

bool FOperation::Start(NeoStackNativeChat::FNativeChatBackgroundJobs& Jobs, const FContext& Context,
	NeoStackClientConnectionInstall::EAction Action, FWorker Worker)
{
	if (bStopped || bPending) return false;
	if (!Jobs.IsRunning()) { Result.Installation.Message = LOCTEXT("Messageabbd610960", "The setup worker is unavailable. Try again shortly."); return false; }
	Scope.Reset(); Cancelled = MakeShared<std::atomic<bool>, ESPMode::ThreadSafe>(false);
	Deadline = FPlatformTime::Seconds() + 60.0; bPending = true; bCancelRequested = false;
	Future = Jobs.Submit<FResult>(Scope, [Context, Action, Worker = MoveTemp(Worker), Flag = Cancelled, End = Deadline]
		(const NeoStackNativeChat::FBackgroundJobCancellation& Cancellation)
	{
		auto IsCancelled = [&] { return Flag->load() || Cancellation.IsCancelled() || FPlatformTime::Seconds() >= End; };
		return Worker ? Worker(Context, Action, IsCancelled) : Run(Context, Action, IsCancelled);
	});
	return true;
}
bool FOperation::Poll()
{
	if (!bPending || bStopped) return false;
	if (Future.IsValid() && Future.IsReady())
	{
		auto Completed = Future.Get(); Future = {}; bPending = false;
		if (Completed) Result = MoveTemp(*Completed);
		else { Result.Installation.State = NeoStackClientConnectionInstall::EState::Failed; Result.Installation.Message = LOCTEXT("Messagec793750533", "The setup worker stopped or its queue is full. Check setup before retrying."); }
		return true;
	}
	if (!bCancelRequested && FPlatformTime::Seconds() >= Deadline) { Cancel(); return true; }
	return false;
}
void FOperation::Cancel()
{
	if (!bPending || bStopped) return;
	bCancelRequested = true; if (Cancelled) Cancelled->store(true);
	// Do not cancel the job scope: a completed file commit must retain its result.
}
void FOperation::Shutdown()
{
	if (bStopped) return;
	if (Cancelled) Cancelled->store(true);
	Scope.Cancel(); bPending = false; bStopped = true; Future = {};
}
}

#undef LOCTEXT_NAMESPACE
