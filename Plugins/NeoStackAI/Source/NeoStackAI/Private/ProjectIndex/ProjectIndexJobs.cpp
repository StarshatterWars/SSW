// Copyright 2026 Betide Studio. All Rights Reserved.
#include "ProjectIndex/ProjectIndexJobs.h"
#include "AgentRuntime/SettingsPersistence.h"
#include "NativeChat/NativeChatJson.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "Serialization/JsonSerializer.h"

namespace NeoStackProjectIndex
{
namespace ProjectIndexJobsPrivate
{
FString Digest(const FString& Text)
{
	FTCHARToUTF8 Bytes(*Text); FSHAHash Hash;
	FSHA1::HashBuffer(Bytes.Get(), Bytes.Length(), Hash.Hash); return Hash.ToString();
}
FString Encode(const TSharedRef<FJsonObject>& Object)
{
	FString Text; FJsonSerializer::Serialize(Object, TJsonWriterFactory<>::Create(&Text)); return Text;
}
bool SettingsObject(const FString& Root, TSharedPtr<FJsonObject>& Object, FString& Revision, FString& Error)
{
	const FString Path = Root / TEXT("settings.json");
	if (IFileManager::Get().DirectoryExists(*Path)) { Error = TEXT("Indexing settings path is a directory. It was not overwritten."); return false; }
	if (!IFileManager::Get().FileExists(*Path)) { Object = MakeShared<FJsonObject>(); return true; }
	TUniquePtr<IFileHandle> File(FPlatformFileManager::Get().GetPlatformFile().OpenRead(*Path));
	const int64 Size = File ? File->Size() : -1;
	FString Raw; TArray<uint8> Bytes;
	if (Size > 0 && Size <= 128 * 1024) { Bytes.SetNumUninitialized(static_cast<int32>(Size)); if (!File->Read(Bytes.GetData(), Size)) Bytes.Reset(); }
	if (!Bytes.IsEmpty()) FFileHelper::BufferToString(Raw, Bytes.GetData(), Bytes.Num());
	if (Size <= 0 || Size > 128 * 1024 || Raw.IsEmpty()
		|| !NeoStackNativeChat::IsNativeJsonArgumentSafe(Raw, 128 * 1024)
		|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Raw), Object) || !Object)
	{ Error = TEXT("Existing indexing settings are unreadable or malformed. They were not overwritten."); return false; }
	Revision = Digest(Raw); return true;
}
bool ReadField(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key, FString& Value)
{ const auto Field = Object->TryGetField(Key); return !Field || (Field->Type == EJson::String && Object->TryGetStringField(Key, Value)); }
bool ReadFlag(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key, bool& Value)
{ const auto Field = Object->TryGetField(Key); return !Field || (Field->Type == EJson::Boolean && Object->TryGetBoolField(Key, Value)); }
bool ReadNumber(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key, double& Value)
{ const auto Field = Object->TryGetField(Key); return !Field || (Field->Type == EJson::Number && Object->TryGetNumberField(Key, Value)); }
bool DecodeSettings(const TSharedPtr<FJsonObject>& Object, FSettings& Out, FString& Error)
{
	double Version = 1, Dimensions = Out.Dimensions;
	bool Good = ReadNumber(Object, TEXT("version"), Version) && Version == 1
		&& ReadField(Object, TEXT("provider"), Out.Provider) && ReadField(Object, TEXT("endpointUrl"), Out.EndpointUrl)
		&& ReadField(Object, TEXT("apiKey"), Out.ApiKey) && ReadField(Object, TEXT("model"), Out.Model)
		&& ReadFlag(Object, TEXT("autoIndex"), Out.bAutoIndex)
		&& ReadNumber(Object, TEXT("dimensions"), Dimensions);
	Good = Good && FMath::IsFinite(Dimensions) && Dimensions >= 1 && Dimensions <= MaxIndexDimensions && FMath::FloorToDouble(Dimensions) == Dimensions;
	if (Good) Out.Dimensions = static_cast<int32>(Dimensions);
	if (Object->HasField(TEXT("scope")))
	{
		const TSharedPtr<FJsonObject>* Scope = nullptr;
		Good = Good && Object->TryGetObjectField(TEXT("scope"), Scope) && Scope && *Scope;
		if (Good) Good = ReadFlag(*Scope, TEXT("blueprints"), Out.Scope.bBlueprints) && ReadFlag(*Scope, TEXT("cppFiles"), Out.Scope.bCppFiles)
			&& ReadFlag(*Scope, TEXT("assets"), Out.Scope.bAssets) && ReadFlag(*Scope, TEXT("levels"), Out.Scope.bLevels)
			&& ReadFlag(*Scope, TEXT("config"), Out.Scope.bConfig) && ReadFlag(*Scope, TEXT("documents"), Out.Scope.bDocuments);
	}
	if (!Good) { Error = TEXT("Existing indexing settings have invalid field types or an unsupported version."); return false; }
	return ValidateSettings(Out, Error);
}
bool SkipDirectory(const FString& Path)
{
	const FString Name = FPaths::GetCleanFilename(Path).ToLower();
	return Name == TEXT("node_modules") || Name == TEXT("binaries") || Name == TEXT("intermediate") || Name == TEXT("saved")
		|| Name == TEXT(".git") || Name == TEXT("build") || Name == TEXT("dist");
}
bool ReadText(const FSource& Source, FString& Text, const FWorkControlRef& Control)
{
	if (Source.Type == TEXT("unavailable")) return false;
	if (Source.Type == TEXT("blueprint") || Source.Type == TEXT("asset") || Source.Type == TEXT("level"))
	{ Text = TEXT("[") + Source.Type + TEXT(" metadata] ") + Source.Path; return true; }
	// PDF sources are counted as skipped; text extraction is not performed for them.
	if (FPaths::GetExtension(Source.DiskPath).Equals(TEXT("pdf"), ESearchCase::IgnoreCase)) return false;
	TUniquePtr<IFileHandle> File(FPlatformFileManager::Get().GetPlatformFile().OpenRead(*Source.DiskPath));
	const int64 Size = File ? File->Size() : -1;
	if (Size < 0 || Size > MaxIndexSourceBytes) return false;
	TArray<uint8> Bytes; Bytes.SetNumUninitialized(static_cast<int32>(Size));
	for (int32 Offset = 0; Offset < Bytes.Num();)
	{
		if (Control->IsCancelled()) return false;
		const int32 Count = FMath::Min(16384, Bytes.Num() - Offset);
		if (!File->Read(Bytes.GetData() + Offset, Count)) return false;
		Offset += Count;
	}
	if (Bytes.IsEmpty()) { Text.Reset(); return true; }
	FFileHelper::BufferToString(Text, Bytes.GetData(), Bytes.Num());
	for (int32 I = 0; I < FMath::Min(Text.Len(), 1024); ++I)
		if (Text[I] == 0 || (Text[I] < 32 && Text[I] != TEXT('\n') && Text[I] != TEXT('\r') && Text[I] != TEXT('\t'))) return false;
	return true;
}
}

bool ValidateSettings(const FSettings& Settings, FString& Error)
{
	Error.Reset();
	if (Settings.Provider != TEXT("openrouter") && Settings.Provider != TEXT("custom")) Error = TEXT("Choose OpenRouter or a custom embedding endpoint.");
	else if (Settings.Model.TrimStartAndEnd().IsEmpty() || Settings.Model.Len() > 512) Error = TEXT("Enter an embedding model name of at most 512 characters.");
	else if (Settings.Dimensions < 1 || Settings.Dimensions > MaxIndexDimensions) Error = TEXT("Embedding dimensions must be between 1 and 16384.");
	else if (Settings.ApiKey.Len() > 16384) Error = TEXT("The indexing credential exceeds the supported length.");
	else if (Settings.EndpointUrl.Len() > 4096) Error = TEXT("The embedding endpoint exceeds the supported length.");
	else if (Settings.Provider == TEXT("custom") && !Settings.EndpointUrl.IsEmpty())
	{
		const FString Url = Settings.EndpointUrl.TrimStartAndEnd();
		const int32 HostStart = Url.Find(TEXT("://")) + 3;
		if ((!Url.StartsWith(TEXT("https://")) && !Url.StartsWith(TEXT("http://"))) || HostStart >= Url.Len()) Error = TEXT("Use an HTTP or HTTPS embedding endpoint.");
		else if (Url[HostStart] == TEXT('/') || Url[HostStart] == TEXT('?') || Url[HostStart] == TEXT('#') || Url.Contains(TEXT("?")) || Url.Contains(TEXT("#"))) Error = TEXT("Use an embedding endpoint with a host and no query or fragment.");
		for (TCHAR C : Url) if (C <= 32 || C == TEXT('\\') || C == TEXT('@')) Error = TEXT("The endpoint contains invalid characters or embedded credentials.");
		if (Error.IsEmpty())
		{
			FString Authority = Url.Mid(HostStart); int32 Slash;
			if (Authority.FindChar(TEXT('/'), Slash)) Authority.LeftInline(Slash);
			FString Host = Authority, Port; int32 Colon;
			if (Authority.FindChar(TEXT(':'), Colon)) { Host = Authority.Left(Colon); Port = Authority.Mid(Colon + 1); }
			if (Host.IsEmpty() || Host.StartsWith(TEXT(".")) || Host.EndsWith(TEXT(".")) || Host.Contains(TEXT(".."))) Error = TEXT("Enter an endpoint hostname or IPv4 address.");
			for (TCHAR C : Host) if (!FChar::IsAlnum(C) && C != TEXT('-') && C != TEXT('.')) Error = TEXT("Use an endpoint hostname or IPv4 address. IPv6 is not supported by this form yet.");
			if (Authority.Contains(TEXT(":")))
			{
				if (Port.IsEmpty() || Port.Len() > 5) Error = TEXT("Endpoint port must be between 1 and 65535.");
				for (TCHAR C : Port) if (C < TEXT('0') || C > TEXT('9')) Error = TEXT("Endpoint port must be numeric.");
				if (FCString::Atoi(*Port) < 1 || FCString::Atoi(*Port) > 65535) Error = TEXT("Endpoint port must be between 1 and 65535.");
			}
		}
	}
	for (TCHAR C : Settings.ApiKey) if (C < 32 || C == 127) Error = TEXT("The indexing credential contains control characters.");
	return Error.IsEmpty();
}
FString ResolveEmbeddingEndpoint(const FSettings& Settings)
{
	if (Settings.Provider == TEXT("openrouter")) return TEXT("https://openrouter.ai/api/v1/embeddings");
	FString Url = Settings.EndpointUrl.TrimStartAndEnd(); if (Url.IsEmpty()) return {};
	while (Url.EndsWith(TEXT("/"))) Url.LeftChopInline(1);
	if (!Url.EndsWith(TEXT("/embeddings"))) { if (!Url.EndsWith(TEXT("/v1"))) Url += TEXT("/v1"); Url += TEXT("/embeddings"); }
	return Url;
}
FSettingsResult ReadSettings(const FString& Root)
{
	using namespace ProjectIndexJobsPrivate;
	FSettingsResult Result; TSharedPtr<FJsonObject> Object;
	Result.bSuccess = SettingsObject(Root, Object, Result.Revision, Result.Error) && DecodeSettings(Object, Result.Settings, Result.Error);
	return Result;
}
FSettingsResult WriteSettings(const FString& Root, const FSettingsEdit& Edit, const FWorkControlRef& Control)
{
	using namespace ProjectIndexJobsPrivate;
	FSettingsResult Result;
	const FString LockName = TEXT("NeoStackIndexSettings_") + Digest(FPaths::ConvertRelativePathToFull(Root).ToLower());
	FSystemWideCriticalSection Lock(LockName, FTimespan::Zero());
	if (!Lock.IsValid()) { Result.Error = TEXT("Another editor is saving indexing settings. Retry shortly."); Result.bConflict = true; return Result; }
	TSharedPtr<FJsonObject> Object;
	if (!SettingsObject(Root, Object, Result.Revision, Result.Error) || !DecodeSettings(Object, Result.Settings, Result.Error)) return Result;
	if (Result.Revision != Edit.Values.Revision) { Result.bConflict = true; Result.Error = TEXT("Indexing settings changed in another editor. Reload before saving."); return Result; }
	auto& Next = Result.Settings;
	Next.Provider = Edit.Values.Provider; Next.EndpointUrl = Edit.Values.EndpointUrl.TrimStartAndEnd(); Next.Model = Edit.Values.Model.TrimStartAndEnd();
	Next.Dimensions = Edit.Values.Dimensions; Next.Scope = Edit.Values.Scope; Next.bAutoIndex = Edit.Values.bAutoIndex;
	if (Edit.KeyChange == EKeyChange::Clear) Next.ApiKey.Reset();
	else if (Edit.KeyChange == EKeyChange::Replace) Next.ApiKey = Edit.NewKey.TrimStartAndEnd();
	if (!ValidateSettings(Next, Result.Error)) return Result;
	Object->SetNumberField(TEXT("version"), 1); Object->SetStringField(TEXT("provider"), Next.Provider);
	Object->SetStringField(TEXT("endpointUrl"), Next.EndpointUrl); Object->SetStringField(TEXT("apiKey"), Next.ApiKey);
	Object->SetStringField(TEXT("model"), Next.Model); Object->SetNumberField(TEXT("dimensions"), Next.Dimensions); Object->SetBoolField(TEXT("autoIndex"), Next.bAutoIndex);
	const TSharedPtr<FJsonObject>* ExistingScope = nullptr;
	TSharedPtr<FJsonObject> Scope = Object->TryGetObjectField(TEXT("scope"), ExistingScope) && ExistingScope ? *ExistingScope : MakeShared<FJsonObject>();
	Scope->SetBoolField(TEXT("blueprints"), Next.Scope.bBlueprints); Scope->SetBoolField(TEXT("cppFiles"), Next.Scope.bCppFiles);
	Scope->SetBoolField(TEXT("assets"), Next.Scope.bAssets); Scope->SetBoolField(TEXT("levels"), Next.Scope.bLevels);
	Scope->SetBoolField(TEXT("config"), Next.Scope.bConfig); Scope->SetBoolField(TEXT("documents"), Next.Scope.bDocuments); Object->SetObjectField(TEXT("scope"), Scope);
	const FString Json = Encode(Object.ToSharedRef());
	if (!Control->TryBeginCommit()) { Result.Error = TEXT("Indexing settings save cancelled."); return Result; }
	Result.bSuccess = NeoStackSettingsPersistence::WriteChecked(Root / TEXT("settings.json"), Json, Result.Error);
	if (Result.bSuccess) Result.Revision = Digest(Json);
	return Result;
}

FScanResult ScanSources(const FString& ProjectDir, const FSettings& Settings, const FWorkControlRef& Control)
{
	using namespace ProjectIndexJobsPrivate;
	FScanResult Result;
	struct FDirectory { FString Path, Type; bool Recursive = true; };
	TArray<FDirectory> Pending;
	if (Settings.Scope.bBlueprints || Settings.Scope.bAssets || Settings.Scope.bLevels) Pending.Add({ProjectDir / TEXT("Content"), TEXT("unreal")});
	if (Settings.Scope.bCppFiles) Pending.Add({ProjectDir / TEXT("Source"), TEXT("cpp")});
	if (Settings.Scope.bConfig) Pending.Add({ProjectDir / TEXT("Config"), TEXT("config")});
	if (Settings.Scope.bDocuments)
	{
		Pending.Add({ProjectDir, TEXT("document"), false});
		for (const TCHAR* Dir : {TEXT("Docs"), TEXT("Documentation"), TEXT("Design"), TEXT("GDD"), TEXT("Notes"), TEXT("Wiki"), TEXT("Reference"), TEXT("Guides"), TEXT("Plugins")}) Pending.Add({ProjectDir / Dir, TEXT("document")});
	}
	auto& Files = FPlatformFileManager::Get().GetPlatformFile();
	int32 Visited = 0;
	while (!Pending.IsEmpty() && !Control->IsCancelled())
	{
		if (++Visited > MaxIndexSources) { Result.Error = TEXT("Index scan reached the directory limit. Narrow the selected scopes."); break; }
		FDirectory Dir = Pending.Pop(EAllowShrinking::No);
		if (!Files.DirectoryExists(*Dir.Path) || Files.IsSymlink(*Dir.Path) == ESymlinkResult::Symlink) continue;
		const bool Complete = Files.IterateDirectoryStat(*Dir.Path, [&](const TCHAR* Name, const FFileStatData& Stat)
		{
			if (Control->IsCancelled() || !Result.Error.IsEmpty()) return false;
			const FString Path(Name);
			if (Stat.bIsDirectory)
			{
				if (Dir.Recursive && !SkipDirectory(Path) && Files.IsSymlink(Name) != ESymlinkResult::Symlink)
				{
					if (Pending.Num() + Visited >= MaxIndexSources) { Result.Error = TEXT("Index scan reached the directory limit."); return false; }
					Pending.Add({Path, Dir.Type});
				}
				return true;
			}
			const FString Ext = FPaths::GetExtension(Path).ToLower();
			const bool Eligible = Dir.Type == TEXT("unreal") ? Ext == TEXT("uasset") || Ext == TEXT("umap")
				: Dir.Type == TEXT("cpp") ? Ext == TEXT("cpp") || Ext == TEXT("h") || Ext == TEXT("c") || Ext == TEXT("hpp")
				: Dir.Type == TEXT("config") ? Ext == TEXT("ini") || Ext == TEXT("cfg")
				: Ext == TEXT("md") || Ext == TEXT("txt") || Ext == TEXT("rst") || Ext == TEXT("html") || Ext == TEXT("htm")
				|| Ext == TEXT("csv") || Ext == TEXT("json") || Ext == TEXT("yaml") || Ext == TEXT("yml") || Ext == TEXT("xml") || Ext == TEXT("pdf") || Ext == TEXT("rtf");
			if (!Eligible || Files.IsSymlink(Name) == ESymlinkResult::Symlink) return true;
			if (Result.Sources.Num() == MaxIndexSources) { Result.Error = TEXT("Index scan reached the source limit. Narrow the selected scopes."); return false; }
			Result.Sources.Add({Path, Dir.Type, Path, static_cast<double>(Stat.ModificationTime.GetTicks()) / ETimespan::TicksPerSecond});
			Control->Processed.store(Result.Sources.Num()); return true;
		});
		if (!Complete && !Control->IsCancelled() && Result.Error.IsEmpty()) Result.Error = TEXT("A selected source directory could not be fully scanned. The previous index was retained.");
	}
	return Result;
}

FPrepareResult PrepareIndex(TArray<FSource> Sources, FIndexReadResult Previous, const FSettings& Settings, const FWorkControlRef& Control)
{
	using namespace ProjectIndexJobsPrivate;
	FPrepareResult Result; Result.PreviousRevision = Previous.Revision; Result.SourceCount = Sources.Num();
	Result.Data.Model = Settings.Model; Result.Data.Dimensions = Settings.Dimensions;
	// Length-prefix fields avoid ambiguous concatenations without exposing a key.
	const FString Endpoint = ResolveEmbeddingEndpoint(Settings);
	Result.Data.EmbeddingIdentity = Digest(FString::Printf(TEXT("%d:%s%d:%s%d:%s%d"), Settings.Provider.Len(), *Settings.Provider,
		Endpoint.Len(), *Endpoint, Settings.Model.Len(), *Settings.Model, Settings.Dimensions));
	if (!Previous.bSuccess) { Result.Error = Previous.Error; return Result; }
	if (!ValidateSettings(Settings, Result.Error)) return Result;
	if (Previous.bFound && static_cast<int64>(Previous.Data.Chunks.Num()) * Previous.Data.Dimensions != Previous.Data.Embeddings.Num())
	{ Result.Error = TEXT("Previous index vectors do not match their chunk count."); return Result; }
	TMap<FString, int32> Existing;
	if (Previous.bFound && Previous.Data.EmbeddingIdentity == Result.Data.EmbeddingIdentity && Previous.Data.Model == Settings.Model && Previous.Data.Dimensions == Settings.Dimensions)
		for (int32 I = 0; I < Previous.Data.Chunks.Num(); ++I) Existing.Add(Previous.Data.Chunks[I].Id, I);
	Control->Total.store(Sources.Num()); Control->Processed.store(0);
	int64 Characters = 0;
	for (const FSource& Source : Sources)
	{
		if (Control->IsCancelled()) return Result;
		if (Source.Type.IsEmpty()) { --Result.SourceCount; Control->Processed.fetch_add(1); continue; }
		FString Text;
		if (!ReadText(Source, Text, Control)) { ++Result.Skipped; Control->Skipped.store(Result.Skipped); Control->Processed.fetch_add(1); continue; }
		FFileRecord Record; Record.Hash = Digest(Text); Record.Mtime = Source.Mtime; Record.DiskPath = Source.DiskPath; Record.SourceType = Source.Type;
		for (int32 Offset = 0; Offset < Text.Len();)
		{
			if (Control->IsCancelled()) return Result;
			int32 End = Offset + FMath::Min(2000, Text.Len() - Offset);
			if (End < Text.Len() && Text[End - 1] >= 0xd800 && Text[End - 1] <= 0xdbff) --End;
			Characters += End - Offset;
			const int32 Index = Result.Data.Chunks.Num();
			if (Characters > MaxIndexTextCharacters || Index >= MaxIndexChunks || static_cast<int64>(Index + 1) * Settings.Dimensions > MaxIndexVectorValues)
			{ Result.Error = TEXT("Index exceeds its text/vector budget. Narrow scopes or reduce dimensions."); return Result; }
			FChunk Chunk; Chunk.SourcePath = Source.Path; Chunk.SourceType = Source.Type; Chunk.Offset = Offset; Chunk.Text = Text.Mid(Offset, End - Offset);
			Chunk.Id = Digest(Source.Path + TEXT(":") + FString::FromInt(Offset) + TEXT(":") + Chunk.Text); Record.ChunkIds.Add(Chunk.Id);
			const int32* Prior = Existing.Find(Chunk.Id);
			Result.Data.Chunks.Add(MoveTemp(Chunk));
			if (Source.Type == TEXT("blueprint")) ++Result.Breakdown.Blueprints;
			else if (Source.Type == TEXT("cpp")) ++Result.Breakdown.CppFiles;
			else if (Source.Type == TEXT("level")) ++Result.Breakdown.Levels;
			else if (Source.Type == TEXT("asset")) ++Result.Breakdown.Assets;
			else if (Source.Type == TEXT("config")) ++Result.Breakdown.Config;
			else if (Source.Type == TEXT("document")) ++Result.Breakdown.Documents;
			const int32 First = Result.Data.Embeddings.AddZeroed(Settings.Dimensions);
			if (Prior && Previous.Data.Chunks[*Prior].Text == Result.Data.Chunks.Last().Text)
				FMemory::Memcpy(Result.Data.Embeddings.GetData() + First, Previous.Data.Embeddings.GetData() + static_cast<int64>(*Prior) * Settings.Dimensions, Settings.Dimensions * sizeof(float));
			else Result.NeedsEmbedding.Add(Index);
			if (End == Text.Len()) break;
			Offset = End - FMath::Min(200, End - Offset - 1);
			if (Offset > 0 && Text[Offset] >= 0xdc00 && Text[Offset] <= 0xdfff) ++Offset;
		}
		Result.Data.Files.Add(Source.Path, MoveTemp(Record)); Control->Processed.fetch_add(1);
	}
	return Result;
}
}
