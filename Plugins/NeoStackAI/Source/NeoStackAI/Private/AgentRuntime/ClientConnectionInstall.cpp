// Copyright 2026 Betide Studio. All Rights Reserved.
#include "AgentRuntime/ClientConnectionInstall.h"
#include "AgentRuntime/CodexProjectMcpConfig.h"
#include "AgentRuntime/SettingsPersistence.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/Crc.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#endif
#define UI UI_ST
THIRD_PARTY_INCLUDES_START
#include <openssl/evp.h>
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END
#undef UI

#define LOCTEXT_NAMESPACE "NeoStack.ClientConnectionInstall"
namespace NeoStackClientConnectionInstall
{
namespace
{
constexpr int32 MaxConfigBytes = 256 * 1024;
constexpr int32 MaxReceiptBytes = 16 * 1024;
constexpr int32 MaxJournalBytes = 40 * 1024;
constexpr int64 MaxArtifactBytes = 64 * 1024 * 1024;
constexpr int32 BlockBytes = 64 * 1024;
constexpr int32 MaxNodes = 4096, MaxDepth = 16, MaxMembers = 128, MaxKeyBytes = 32 * 1024;
const TCHAR* MissingHash = TEXT("missing");
bool Same(const FString& A, const FString& B) { return A.Equals(B, ESearchCase::CaseSensitive); }
const TCHAR* RouteName(ERoute Route)
{
	if (Route == ERoute::CodexProject) return TEXT("codex-project");
	if (Route == ERoute::AntigravityProject) return TEXT("antigravity-project");
	if (Route == ERoute::AntigravityPlugin) return TEXT("antigravity-plugin");
	return TEXT("claude-code-project");
}

bool SafeText(const FString& Text, int32 Max, bool Empty = false)
{
	if (Text.Len() > Max || (!Empty && Text.TrimStartAndEnd().IsEmpty())) return false;
	for (int32 I = 0; I < Text.Len(); ++I)
	{
		uint32 C = uint32(Text[I]);
		if (C >= 0xd800 && C <= 0xdbff)
		{
			if (++I == Text.Len() || Text[I] < 0xdc00 || Text[I] > 0xdfff) return false;
			C = 0x10000 + ((C - 0xd800) << 10) + uint32(Text[I]) - 0xdc00;
		}
		else if (C >= 0xdc00 && C <= 0xdfff) return false;
		if (C < 0x20 || (C >= 0x7f && C <= 0x9f) || C > 0x10ffff || (C & 0xffff) >= 0xfffe
			|| (C >= 0x202a && C <= 0x202e) || (C >= 0x2066 && C <= 0x2069)) return false;
	}
	return true;
}
bool Hex(const FString& Text, int32 Count)
{
	if (Text.Len() != Count) return false;
	for (TCHAR C : Text) if (!((C >= '0' && C <= '9') || (C >= 'a' && C <= 'f') || (C >= 'A' && C <= 'F'))) return false;
	return true;
}
FString Digest(const TArray<uint8>& Bytes)
{
	uint8 Hash[SHA256_DIGEST_LENGTH]; const uint8 Empty = 0;
	SHA256(Bytes.IsEmpty() ? &Empty : Bytes.GetData(), size_t(Bytes.Num()), Hash);
	return BytesToHex(Hash, SHA256_DIGEST_LENGTH).ToLower();
}
TArray<uint8> Utf8(const FString& Text)
{
	FTCHARToUTF8 Encoded(*Text, Text.Len()); TArray<uint8> Out;
	Out.Append(reinterpret_cast<const uint8*>(Encoded.Get()), Encoded.Length()); return Out;
}
// The fixed plugin marker is owned together with its MCP entry. Other plugin
// components are never synthesized or silently activated by this installer.
TArray<uint8> PluginMarkerBytes() { return Utf8(TEXT("{\"name\":\"neostack\"}\n")); }
FString PluginMarkerHash(bool Active) { return Active ? Digest(PluginMarkerBytes()) : FString(MissingHash); }
FString Json(const TSharedRef<FJsonObject>& Object)
{
	FString Out;
	FJsonSerializer::Serialize(Object, TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out));
	return Out;
}

// Bounded strict raw scanner, retaining member/value spans instead of a value
// DOM. UE's general reader accepts several non-RFC spellings and loses duplicate
// members. Splicing raw spans preserves all unknown values and numeric spelling.
// Limits deliberately refuse unusually large/deep client configuration.
struct FMember { TArray<uint8> Key; uint32 Hash = 0; int32 Begin = 0, Value = 0, CommaBefore = -1; };
struct FNode { int32 Begin = 0, End = 0; uint8 Type = 0; TArray<FMember> Members; };
class FDocument
{
public:
	const TArray<uint8>& Bytes;
	TArray<FNode> Nodes;
	TFunctionRef<bool()> Cancelled;
	int32 At = 0, KeyBytes = 0;
	bool bValid = true;
	FDocument(const TArray<uint8>& In, TFunctionRef<bool()> Cancel) : Bytes(In), Cancelled(Cancel) {}
	bool Parse()
	{
		if (Bytes.Num() > MaxConfigBytes || Cancelled()) return false;
		// Preserve, but do not mistake, an optional UTF-8 BOM for document data.
		if (Bytes.Num() >= 3 && Bytes[0] == 0xef && Bytes[1] == 0xbb && Bytes[2] == 0xbf) At = 3;
		White(); const int32 Root = Value(0); White();
		return bValid && Root == 0 && Nodes[0].Type == '{' && At == Bytes.Num() && !Cancelled();
	}
	int32 Member(int32 Node, const ANSICHAR* Key) const
	{
		if (!Nodes.IsValidIndex(Node) || Nodes[Node].Type != '{') return -1;
		const int32 Length = FCStringAnsi::Strlen(Key);
		for (int32 I = 0; I < Nodes[Node].Members.Num(); ++I)
		{
			const auto& M = Nodes[Node].Members[I];
			if (M.Key.Num() == Length && (!Length || FMemory::Memcmp(M.Key.GetData(), Key, Length) == 0)) return I;
		}
		return -1;
	}
	int32 Field(int32 Node, const ANSICHAR* Key) const
	{ const int32 M = Member(Node, Key); return M < 0 ? -1 : Nodes[Node].Members[M].Value; }
	TArray<uint8> Raw(int32 Node) const
	{
		TArray<uint8> Out;
		if (Nodes.IsValidIndex(Node)) Out.Append(Bytes.GetData() + Nodes[Node].Begin, Nodes[Node].End - Nodes[Node].Begin);
		return Out;
	}
	bool Text(int32 Node, const ANSICHAR* Key, FString& Out, int32 Max, bool Empty = false)
	{
		const int32 Index = Field(Node, Key);
		if (Index < 0 || Nodes[Index].Type != '"' || Nodes[Index].End - Nodes[Index].Begin > Max * 6 + 2) return false;
		const int32 Saved = At; At = Nodes[Index].Begin; TArray<uint8> Decoded;
		const bool Ok = String(&Decoded, Max * 4); At = Saved;
		if (!Ok) return false;
		FUTF8ToTCHAR Converted(reinterpret_cast<const ANSICHAR*>(Decoded.GetData()), Decoded.Num());
		Out = FString(Converted.Length(), Converted.Get());
		return SafeText(Out, Max, Empty);
	}
	bool Boolean(int32 Node, const ANSICHAR* Key, bool& Out) const
	{
		const int32 Index = Field(Node, Key);
		if (Index < 0 || (Nodes[Index].Type != 't' && Nodes[Index].Type != 'f')) return false;
		Out = Nodes[Index].Type == 't'; return true;
	}
	bool Integer(int32 Node, const ANSICHAR* Key, int64& Out, int64 Max) const
	{
		const int32 Index = Field(Node, Key);
		if (Index < 0 || Nodes[Index].Type != 'n') return false;
		Out = 0;
		for (int32 I = Nodes[Index].Begin; I < Nodes[Index].End; ++I)
		{
			const uint8 C = Bytes[I];
			if (C < '0' || C > '9' || Out > Max / 10 || (Out == Max / 10 && C - '0' > Max % 10)) return false;
			Out = Out * 10 + C - '0';
		}
		return true;
	}
private:
	uint8 Peek() const { return At < Bytes.Num() ? Bytes[At] : 0; }
	bool Step()
	{
		if (At >= Bytes.Num() || ((At & 63) == 0 && Cancelled())) { bValid = false; return false; }
		++At; return true;
	}
	void White() { while (bValid && (Peek() == ' ' || Peek() == '\t' || Peek() == '\r' || Peek() == '\n')) Step(); }
	bool Take(uint8 C) { if (Peek() != C) return false; return Step(); }
	int32 Hex4()
	{
		int32 Out = 0;
		for (int32 I = 0; I < 4; ++I)
		{
			const uint8 C = Peek(); const int32 N = C >= '0' && C <= '9' ? C - '0' : C >= 'a' && C <= 'f' ? C - 'a' + 10 : C >= 'A' && C <= 'F' ? C - 'A' + 10 : -1;
			if (N < 0 || !Step()) return -1; Out = Out * 16 + N;
		}
		return Out;
	}
	bool String(TArray<uint8>* Decoded, int32 Limit)
	{
		if (!Take('"')) return false;
		auto Emit = [&](uint32 C)
		{
			if (!Decoded) return true;
			if (C < 0x80) Decoded->Add(uint8(C));
			else if (C < 0x800) { Decoded->Add(uint8(0xc0 | (C >> 6))); Decoded->Add(uint8(0x80 | (C & 63))); }
			else if (C < 0x10000) { Decoded->Add(uint8(0xe0 | (C >> 12))); Decoded->Add(uint8(0x80 | ((C >> 6) & 63))); Decoded->Add(uint8(0x80 | (C & 63))); }
			else { Decoded->Add(uint8(0xf0 | (C >> 18))); Decoded->Add(uint8(0x80 | ((C >> 12) & 63))); Decoded->Add(uint8(0x80 | ((C >> 6) & 63))); Decoded->Add(uint8(0x80 | (C & 63))); }
			return Decoded->Num() <= Limit;
		};
		while (bValid && At < Bytes.Num())
		{
			uint32 C = Peek(); if (!Step()) return false;
			if (C == '"') return true;
			if (C < 0x20) return false;
			if (C == '\\')
			{
				C = Peek(); if (!Step()) return false;
				if (C == 'b') C = 8; else if (C == 'f') C = 12; else if (C == 'n') C = 10; else if (C == 'r') C = 13; else if (C == 't') C = 9;
				else if (C == 'u')
				{
					const int32 First = Hex4(); if (First < 0) return false; C = uint32(First);
					if (C >= 0xd800 && C <= 0xdbff)
					{
						if (!Take('\\') || !Take('u')) return false;
						const int32 Low = Hex4(); if (Low < 0xdc00 || Low > 0xdfff) return false;
						C = 0x10000 + ((C - 0xd800) << 10) + uint32(Low) - 0xdc00;
					}
					else if (C >= 0xdc00 && C <= 0xdfff) return false;
				}
				else if (C != '"' && C != '\\' && C != '/') return false;
			}
			else if (C >= 0x80)
			{
				const int32 Count = C >= 0xc2 && C <= 0xdf ? 1 : C >= 0xe0 && C <= 0xef ? 2 : C >= 0xf0 && C <= 0xf4 ? 3 : -1;
				if (Count < 0) return false;
				C &= Count == 1 ? 31 : Count == 2 ? 15 : 7;
				for (int32 I = 0; I < Count; ++I) { const uint8 Next = Peek(); if (Next < 0x80 || Next > 0xbf || !Step()) return false; C = (C << 6) | (Next & 63); }
				if (C < (Count == 1 ? 0x80u : Count == 2 ? 0x800u : 0x10000u) || C > 0x10ffff || (C >= 0xd800 && C <= 0xdfff)) return false;
			}
			if (!Emit(C)) return false;
		}
		return false;
	}
	bool Literal(const ANSICHAR* Text)
	{ for (; *Text; ++Text) if (!Take(uint8(*Text))) return false; return true; }
	bool Number()
	{
		if (Peek() == '-') Step();
		if (Peek() == '0') Step();
		else { if (Peek() < '1' || Peek() > '9') return false; do { if (!Step()) return false; } while (Peek() >= '0' && Peek() <= '9'); }
		if (Peek() == '.') { Step(); if (Peek() < '0' || Peek() > '9') return false; do { if (!Step()) return false; } while (Peek() >= '0' && Peek() <= '9'); }
		if (Peek() == 'e' || Peek() == 'E')
		{
			Step(); if (Peek() == '+' || Peek() == '-') Step(); if (Peek() < '0' || Peek() > '9') return false;
			do { if (!Step()) return false; } while (Peek() >= '0' && Peek() <= '9');
		}
		return bValid;
	}
	int32 Value(int32 Depth)
	{
		if (!bValid || Depth > MaxDepth || Nodes.Num() >= MaxNodes || Cancelled()) { bValid = false; return -1; }
		White(); const int32 Index = Nodes.AddDefaulted(); Nodes[Index].Begin = At; const uint8 Type = Peek(); Nodes[Index].Type = Type;
		bool Ok = false;
		if (Type == '"') Ok = String(nullptr, 0);
		else if (Type == 't') Ok = Literal("true"); else if (Type == 'f') Ok = Literal("false"); else if (Type == 'n') { Nodes[Index].Type = '0'; Ok = Literal("null"); }
		else if (Type == '{' || Type == '[')
		{
			Step(); White(); const uint8 End = Type == '{' ? '}' : ']';
			if (Take(End)) Ok = true;
			else
			{
				int32 Comma = -1;
				while (bValid)
				{
					FMember Member; Member.Begin = At; Member.CommaBefore = Comma;
					if (Type == '{')
					{
						if (Nodes[Index].Members.Num() >= MaxMembers || !String(&Member.Key, 1024)) break;
						KeyBytes += Member.Key.Num(); if (KeyBytes > MaxKeyBytes) break;
						Member.Hash = FCrc::MemCrc32(Member.Key.GetData(), Member.Key.Num());
						bool Duplicate = false;
						for (const auto& Prior : Nodes[Index].Members)
							if (Prior.Hash == Member.Hash && Prior.Key.Num() == Member.Key.Num()
								&& (Member.Key.IsEmpty() || FMemory::Memcmp(Prior.Key.GetData(), Member.Key.GetData(), Member.Key.Num()) == 0)) { Duplicate = true; break; }
						if (Duplicate) break;
						White(); if (!Take(':')) break; White();
					}
					Member.Value = Value(Depth + 1); if (Member.Value < 0) break;
					if (Type == '{') Nodes[Index].Members.Add(MoveTemp(Member));
					White(); if (Take(End)) { Ok = true; break; }
					Comma = At; if (!Take(',')) break; White();
					// A comma must be followed by another value/key, never a close.
					if (Peek() == End) break;
				}
			}
		}
		else { Nodes[Index].Type = 'n'; Ok = Number(); }
		if (!Ok) { bValid = false; return -1; }
		Nodes[Index].End = At; return Index;
	}
};

struct FConfig
{
	TArray<uint8> Bytes;
	FString Sha = MissingHash, EntrySha = MissingHash, MarkerSha = MissingHash;
	bool bExists = false, bHasServers = false, bHasEntry = false, bHasRootFields = false;
	int32 ServersNode = -1, EntryNode = -1;
};

bool LocalPath(const FString& Input, FString& Out)
{
	if (!SafeText(Input, 4096) || FPaths::IsRelative(Input)) return false;
	Out = Input; FPaths::NormalizeFilename(Out);
	if (!FPaths::CollapseRelativeDirectories(Out)) return false;
	FPaths::NormalizeDirectoryName(Out);
#if PLATFORM_WINDOWS
	// Local drive paths only; UNC/WSL/remote are not supported.
	if (Out.Len() < 3 || !FChar::IsAlpha(Out[0]) || Out[1] != ':' || Out[2] != '/') return false;
#endif
	return true;
}

bool NoTraversal(const FString& Path)
{
#if PLATFORM_WINDOWS
	// Check every existing ancestor as well as the final file. This is not a
	// hostile-filesystem race proof; the final checks repeat before replacement.
	for (int32 I = 3; I <= Path.Len(); ++I)
	{
		if (I != Path.Len() && Path[I] != '/') continue;
		const FString Part = Path.Left(I); const DWORD Attributes = ::GetFileAttributesW(*Part);
		if (Attributes == INVALID_FILE_ATTRIBUTES)
		{
			const DWORD Error = ::GetLastError();
			if (Error == ERROR_FILE_NOT_FOUND || Error == ERROR_PATH_NOT_FOUND) continue;
			return false;
		}
		if ((Attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) return false;
		if (I < Path.Len() && (Attributes & FILE_ATTRIBUTE_DIRECTORY) == 0) return false;
	}
	return true;
#else
	return false; // Not supported on other platforms yet.
#endif
}

bool Read(const FString& Path, int32 Limit, TArray<uint8>& Out, bool& Exists, TFunctionRef<bool()> Cancel)
{
	Out.Reset(); auto& Files = IFileManager::Get();
	if (!NoTraversal(Path) || Files.DirectoryExists(*Path)) return false;
	Exists = Files.FileExists(*Path);
	if (!Exists) return !Cancel();
	TUniquePtr<FArchive> Reader(Files.CreateFileReader(*Path, FILEREAD_Silent));
	if (!Reader) return false;
	const int64 Size = Reader->TotalSize(); if (Size < 0 || Size > Limit) return false;
	Out.SetNumUninitialized(int32(Size));
	for (int32 At = 0; At < Out.Num();)
	{
		if (Cancel()) return false;
		const int32 Count = FMath::Min(BlockBytes, Out.Num() - At); Reader->Serialize(Out.GetData() + At, Count); At += Count;
		if (Reader->IsError()) return false;
	}
	return Reader->Close() && !Reader->IsError() && !Cancel();
}

bool ReadConfig(const FString& Path, ERoute Route, FConfig& Out, TFunctionRef<bool()> Cancel)
{
	Out = FConfig();
	if (!Read(Path, MaxConfigBytes, Out.Bytes, Out.bExists, Cancel)) return false;
	if (!Out.bExists) return true;
	Out.Sha = Digest(Out.Bytes);
	if (Route == ERoute::CodexProject)
	{
		NeoStackCodexProjectMcpConfig::FEntry Entry;
		if (!NeoStackCodexProjectMcpConfig::Inspect(Out.Bytes, Entry, Cancel)) return false;
		Out.bHasEntry = Entry.bPresent;
		if (Entry.bPresent) { TArray<uint8> Raw; Raw.Append(Out.Bytes.GetData() + Entry.Begin, Entry.End - Entry.Begin); Out.EntrySha = Digest(Raw); }
		return true;
	}
	FDocument Document(Out.Bytes, Cancel);
	if (!Document.Parse()) return false;
	Out.bHasRootFields = !Document.Nodes[0].Members.IsEmpty();
	Out.ServersNode = Document.Field(0, "mcpServers"); Out.bHasServers = Out.ServersNode >= 0;
	if (Out.bHasServers)
	{
		if (Document.Nodes[Out.ServersNode].Type != '{') return false;
		Out.EntryNode = Document.Field(Out.ServersNode, "neostack"); Out.bHasEntry = Out.EntryNode >= 0;
		if (Out.bHasEntry) Out.EntrySha = Digest(Document.Raw(Out.EntryNode));
	}
	if (Route == ERoute::AntigravityPlugin)
	{
		// This is a dedicated plugin, not the shared workspace MCP map. Refuse
		// foreign components rather than activate/remove them with our marker.
		if (Document.Nodes[0].Members.Num() > (Out.bHasServers ? 1 : 0)
			|| (Out.bHasServers && Document.Nodes[Out.ServersNode].Members.Num() > (Out.bHasEntry ? 1 : 0))) return false;
	}
	return true;
}

bool Merge(const FConfig& Config, ERoute Route, const TArray<uint8>* Entry, TArray<uint8>& Out, TFunctionRef<bool()> Cancel)
{
	if (Route == ERoute::CodexProject) return NeoStackCodexProjectMcpConfig::Merge(Config.Bytes, Entry, Out, Cancel);
	const TArray<uint8> Empty = Utf8(TEXT("{}")); const auto& Source = Config.bExists ? Config.Bytes : Empty;
	FDocument D(Source, Cancel); if (!D.Parse()) return false;
	const int32 Servers = D.Field(0, "mcpServers");
	int32 Begin = 0, End = 0; TArray<uint8> Insert;
	if (Servers < 0)
	{
		if (!Entry) { Out = Source; return true; }
		Begin = End = D.Nodes[0].End - 1;
		Insert = Utf8(D.Nodes[0].Members.IsEmpty() ? TEXT("\"mcpServers\":{\"neostack\":") : TEXT(",\"mcpServers\":{\"neostack\":"));
		Insert.Append(*Entry); Insert.Add('}');
	}
	else
	{
		if (D.Nodes[Servers].Type != '{') return false;
		const auto& Members = D.Nodes[Servers].Members; const int32 MemberIndex = D.Member(Servers, "neostack");
		if (MemberIndex < 0)
		{
			if (!Entry) { Out = Source; return true; }
			Begin = End = D.Nodes[Servers].End - 1;
			Insert = Utf8(Members.IsEmpty() ? TEXT("\"neostack\":") : TEXT(",\"neostack\":")); Insert.Append(*Entry);
		}
		else if (Entry)
		{
			const auto& Value = D.Nodes[Members[MemberIndex].Value]; Begin = Value.Begin; End = Value.End; Insert = *Entry;
		}
		else
		{
			Begin = Members[MemberIndex].Begin; End = D.Nodes[Members[MemberIndex].Value].End;
			if (MemberIndex + 1 < Members.Num()) End = Members[MemberIndex + 1].Begin;
			else if (MemberIndex > 0) Begin = Members[MemberIndex].CommaBefore;
		}
	}
	if (Source.Num() - (End - Begin) + Insert.Num() > MaxConfigBytes) return false;
	Out.Append(Source.GetData(), Begin); Out.Append(Insert); Out.Append(Source.GetData() + End, Source.Num() - End);
	FDocument Verified(Out, Cancel); return Verified.Parse();
}

FString Basename(const FString& Platform) { return Same(Platform, TEXT("win32-x64")) ? TEXT("neostack-bridge.exe") : TEXT("neostack-bridge"); }
bool KnownPlatform(const FString& Platform)
{ return Same(Platform, TEXT("win32-x64")) || Same(Platform, TEXT("darwin-x64")) || Same(Platform, TEXT("darwin-arm64")) || Same(Platform, TEXT("linux-x64")); }
TArray<uint8> EntryBytes(const FString& Executable, const FString& Project, ERoute Route)
{
	if (Route == ERoute::CodexProject) return NeoStackCodexProjectMcpConfig::EntryBytes(Executable, Project);
	auto Entry = MakeShared<FJsonObject>();
	if (Route == ERoute::ClaudeCodeProject) Entry->SetStringField(TEXT("type"), TEXT("stdio"));
	Entry->SetStringField(TEXT("command"), Executable);
	Entry->SetArrayField(TEXT("args"), {MakeShared<FJsonValueString>(TEXT("--project-dir")), MakeShared<FJsonValueString>(Project)});
	return Utf8(Json(Entry));
}
struct FReceipt
{
	ERoute Route = ERoute::ClaudeCodeProject;
	bool bExists = false, bActive = false;
	FString Sha = MissingHash, Owner, Project, Root, EntrySha, Executable, ArtifactSha, Platform, Version, SourceCommit;
	int64 Size = 0;
};
FString ReceiptJson(const FReceipt& R)
{
	auto O = MakeShared<FJsonObject>(); O->SetNumberField(TEXT("schema"), 1); O->SetStringField(TEXT("route"), RouteName(R.Route));
	O->SetStringField(TEXT("ownerId"), R.Owner); O->SetStringField(TEXT("project"), R.Project); O->SetStringField(TEXT("artifactRoot"), R.Root);
	O->SetBoolField(TEXT("active"), R.bActive); O->SetStringField(TEXT("entrySha256"), R.EntrySha);
	O->SetStringField(TEXT("executable"), R.Executable); O->SetStringField(TEXT("artifactSha256"), R.ArtifactSha);
	O->SetNumberField(TEXT("sizeBytes"), double(R.Size)); O->SetStringField(TEXT("platform"), R.Platform);
	O->SetStringField(TEXT("version"), R.Version); O->SetStringField(TEXT("sourceCommit"), R.SourceCommit); return Json(O);
}
bool ParseReceipt(const TArray<uint8>& Bytes, const FInput& Input, FReceipt& Out)
{
	if (Bytes.Num() > MaxReceiptBytes) return false;
	const auto NeverCancel = [] { return false; };
	FDocument D(Bytes, NeverCancel); FString Route; int64 Schema = 0;
	if (!D.Parse() || D.Nodes[0].Members.Num() != 13 || !D.Integer(0, "schema", Schema, 1) || Schema != 1
		|| !D.Text(0, "route", Route, 64) || !Same(Route, RouteName(Input.Route))
		|| !D.Text(0, "ownerId", Out.Owner, 32) || !Hex(Out.Owner, 32)
		|| !D.Text(0, "project", Out.Project, 4096) || !Same(Out.Project, Input.ProjectDirectory)
		|| !D.Text(0, "artifactRoot", Out.Root, 4096) || !Same(Out.Root, Input.ArtifactRoot)
		|| !D.Boolean(0, "active", Out.bActive) || !D.Text(0, "entrySha256", Out.EntrySha, 64)
		|| !D.Text(0, "artifactSha256", Out.ArtifactSha, 64) || !Hex(Out.ArtifactSha, 64)
		|| !D.Text(0, "executable", Out.Executable, 4096)
		|| !D.Text(0, "platform", Out.Platform, 32) || !KnownPlatform(Out.Platform)
		|| !D.Text(0, "version", Out.Version, 128) || !D.Text(0, "sourceCommit", Out.SourceCommit, 40) || !Hex(Out.SourceCommit, 40)
		|| !D.Integer(0, "sizeBytes", Out.Size, MaxArtifactBytes) || Out.Size <= 0) return false;
	const FString Expected = Out.Root / Out.ArtifactSha.ToLower() / Basename(Out.Platform);
	if (!Same(Out.Executable, Expected) || !NoTraversal(Expected)) return false;
	Out.Route = Input.Route;
	const FString ExpectedEntry = Out.bActive ? Digest(EntryBytes(Out.Executable, Out.Project, Input.Route)) : FString(MissingHash);
	if (!Same(Out.EntrySha, ExpectedEntry)) return false;
	Out.bExists = true; Out.Sha = Digest(Bytes); return true;
}
bool ReadReceipt(const FString& Path, const FInput& Input, FReceipt& Out)
{
	// MissingHash is a fresh observation, never permission to reuse an earlier
	// receipt hash after an external deletion between transaction checkpoints.
	Out = FReceipt();
	TArray<uint8> Bytes; bool Exists = false;
	if (!Read(Path, MaxReceiptBytes, Bytes, Exists, [] { return false; })) return false;
	return !Exists || ParseReceipt(Bytes, Input, Out);
}

struct FJournal
{
	FString Owner, Transaction, BeforeEntry, BeforeReceipt, BaselineConfig, TargetConfig, AfterText, Sha;
	FString BeforeMarker = MissingHash;
	FReceipt After;
};
FString JournalJson(const FJournal& J, const FInput& Input)
{
	auto O = MakeShared<FJsonObject>(); O->SetNumberField(TEXT("schema"), 1); O->SetStringField(TEXT("route"), RouteName(Input.Route));
	O->SetStringField(TEXT("ownerId"), J.Owner); O->SetStringField(TEXT("transactionId"), J.Transaction);
	O->SetStringField(TEXT("project"), Input.ProjectDirectory); O->SetStringField(TEXT("artifactRoot"), Input.ArtifactRoot);
	O->SetStringField(TEXT("beforeEntrySha256"), J.BeforeEntry); O->SetStringField(TEXT("beforeReceiptSha256"), J.BeforeReceipt);
	O->SetStringField(TEXT("baselineConfigSha256"), J.BaselineConfig); O->SetStringField(TEXT("targetConfigSha256"), J.TargetConfig);
	O->SetStringField(TEXT("afterReceipt"), J.AfterText);
	if (Input.Route == ERoute::AntigravityPlugin) O->SetStringField(TEXT("beforeMarkerSha256"), J.BeforeMarker);
	return Json(O);
}
bool HashOrMissing(const FString& Value) { return Same(Value, MissingHash) || (Hex(Value, 64) && Same(Value, Value.ToLower())); }
bool ReadJournal(const FString& Path, const FInput& Input, FJournal& Out, bool& Exists)
{
	TArray<uint8> Bytes;
	if (!Read(Path, MaxJournalBytes, Bytes, Exists, [] { return false; })) return false;
	if (!Exists) return true;
	const auto NeverCancel = [] { return false; };
	FDocument D(Bytes, NeverCancel); int64 Schema = 0; FString Route, Project, Root;
	if (!D.Parse() || D.Nodes[0].Members.Num() != (Input.Route == ERoute::AntigravityPlugin ? 12 : 11) || !D.Integer(0, "schema", Schema, 1) || Schema != 1
		|| !D.Text(0, "route", Route, 64) || !Same(Route, RouteName(Input.Route))
		|| !D.Text(0, "project", Project, 4096) || !Same(Project, Input.ProjectDirectory)
		|| !D.Text(0, "artifactRoot", Root, 4096) || !Same(Root, Input.ArtifactRoot)
		|| !D.Text(0, "ownerId", Out.Owner, 32) || !Hex(Out.Owner, 32)
		|| !D.Text(0, "transactionId", Out.Transaction, 32) || !Hex(Out.Transaction, 32)
		|| !D.Text(0, "beforeEntrySha256", Out.BeforeEntry, 64) || !HashOrMissing(Out.BeforeEntry)
		|| !D.Text(0, "beforeReceiptSha256", Out.BeforeReceipt, 64) || !HashOrMissing(Out.BeforeReceipt)
		|| !D.Text(0, "baselineConfigSha256", Out.BaselineConfig, 64) || !HashOrMissing(Out.BaselineConfig)
		|| !D.Text(0, "targetConfigSha256", Out.TargetConfig, 64) || !Hex(Out.TargetConfig, 64)
		|| !D.Text(0, "afterReceipt", Out.AfterText, MaxReceiptBytes)
		|| !ParseReceipt(Utf8(Out.AfterText), Input, Out.After) || !Same(Out.After.Owner, Out.Owner)) return false;
	if (Input.Route == ERoute::AntigravityPlugin
		&& (!D.Text(0, "beforeMarkerSha256", Out.BeforeMarker, 64)
			|| !Same(Out.BeforeMarker, PluginMarkerHash(!Same(Out.BeforeEntry, MissingHash))))) return false;
	if (Same(Out.BeforeEntry, Out.After.EntrySha)) return false; // No-op never needs a journal.
	Out.Sha = Digest(Bytes); return true;
}

class FProjectLock
{
public:
#if PLATFORM_WINDOWS
	HANDLE Handle = INVALID_HANDLE_VALUE;
#endif
	bool Acquire(const FString& Path)
	{
#if PLATFORM_WINDOWS
		if (!NoTraversal(Path)) return false;
		Handle = ::CreateFileW(*Path, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
		return Handle != INVALID_HANDLE_VALUE;
#else
		return false;
#endif
	}
	~FProjectLock()
	{
#if PLATFORM_WINDOWS
		if (Handle != INVALID_HANDLE_VALUE) ::CloseHandle(Handle);
#endif
	}
};

// Source streams in fixed blocks. The optional copy is to a unique owned
// sibling; verify again after closing before admitting the immutable artifact.
bool StreamArtifact(const FString& Path, int64 ExpectedSize, FString& Hash, TFunctionRef<bool()> Cancel, const FString& CopyTo = {})
{
	auto& Files = FPlatformFileManager::Get().GetPlatformFile();
	TUniquePtr<IFileHandle> Reader(Files.OpenRead(*Path)); if (!Reader || Reader->Size() != ExpectedSize) return false;
	TUniquePtr<IFileHandle> Writer;
	if (!CopyTo.IsEmpty()) { Writer.Reset(Files.OpenWrite(*CopyTo)); if (!Writer) return false; }
	EVP_MD_CTX* Context = EVP_MD_CTX_new(); if (!Context) return false;
	bool Ok = EVP_DigestInit_ex(Context, EVP_sha256(), nullptr) == 1;
	TArray<uint8> Buffer; Buffer.SetNumUninitialized(BlockBytes);
	for (int64 Offset = 0; Ok && Offset < ExpectedSize;)
	{
		const int32 Count = int32(FMath::Min<int64>(BlockBytes, ExpectedSize - Offset));
		Ok = !Cancel() && Reader->Read(Buffer.GetData(), Count) && EVP_DigestUpdate(Context, Buffer.GetData(), size_t(Count)) == 1;
		if (Ok && Writer) Ok = Writer->Write(Buffer.GetData(), Count);
		Offset += Count;
	}
	uint8 Bytes[EVP_MAX_MD_SIZE]; unsigned int Length = 0;
	Ok = Ok && Reader->Size() == ExpectedSize && !Cancel() && EVP_DigestFinal_ex(Context, Bytes, &Length) == 1 && Length == SHA256_DIGEST_LENGTH;
	EVP_MD_CTX_free(Context);
	if (Ok && Writer) Ok = Writer->Flush(true);
	Writer.Reset(); Reader.Reset();
	if (Ok) Hash = BytesToHex(Bytes, int32(Length)).ToLower();
	return Ok;
}
bool ArtifactMatches(const FReceipt& Receipt, TFunctionRef<bool()> Cancel)
{
	FString Hash;
	return NoTraversal(Receipt.Executable) && StreamArtifact(Receipt.Executable, Receipt.Size, Hash, Cancel) && Same(Hash, Receipt.ArtifactSha);
}
bool PrepareArtifact(const FInput& Input, FReceipt& After, TFunctionRef<bool()> Cancel)
{
	After.ArtifactSha = Input.ArtifactSha256.ToLower(); After.Size = Input.ArtifactSizeBytes;
	After.Platform = Input.Platform; After.Version = Input.Version; After.SourceCommit = Input.SourceCommit.ToLower();
	After.Executable = Input.ArtifactRoot / After.ArtifactSha / Basename(Input.Platform);
	const FString Directory = FPaths::GetPath(After.Executable);
	if (!NoTraversal(After.Executable) || !IFileManager::Get().MakeDirectory(*Directory, true) || !NoTraversal(After.Executable)) return false;
	if (IFileManager::Get().FileExists(*After.Executable))
	{
		FString SourceHash;
		return StreamArtifact(Input.SourceArtifactPath, Input.ArtifactSizeBytes, SourceHash, Cancel)
			&& Same(SourceHash, After.ArtifactSha) && ArtifactMatches(After, Cancel);
	}
	const FString Temporary = Directory / (FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".staged"));
	FString Hash, Readback;
	bool Ok = !Cancel() && StreamArtifact(Input.SourceArtifactPath, Input.ArtifactSizeBytes, Hash, Cancel, Temporary)
		&& Same(Hash, After.ArtifactSha) && StreamArtifact(Temporary, After.Size, Readback, Cancel) && Same(Hash, Readback);
	if (Ok && !Cancel() && NoTraversal(After.Executable))
	{
#if PLATFORM_WINDOWS
		// Never replace a digest-named existing artifact. Another project can
		// publish these same admitted bytes concurrently under its own lock.
		Ok = !!::MoveFileExW(*Temporary, *After.Executable, MOVEFILE_WRITE_THROUGH);
		if (!Ok && IFileManager::Get().FileExists(*After.Executable)) Ok = ArtifactMatches(After, Cancel);
		if (Ok) Ok = FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*After.Executable, true);
#else
		Ok = false;
#endif
	}
	else Ok = false;
	IFileManager::Get().Delete(*Temporary, false, true, true);
	return Ok && !Cancel() && ArtifactMatches(After, Cancel);
}

bool PrepareConfig(const FString& Path, const TArray<uint8>& Bytes, const FString& Prepared, TFunctionRef<bool()> Cancel)
{
	if (!NoTraversal(Path) || !NoTraversal(Prepared) || IFileManager::Get().FileExists(*Prepared)) return false;
	TUniquePtr<IFileHandle> Writer(FPlatformFileManager::Get().GetPlatformFile().OpenWrite(*Prepared)); if (!Writer) return false;
	bool Ok = true;
	for (int32 At = 0; Ok && At < Bytes.Num();)
	{
		const int32 Count = FMath::Min(BlockBytes, Bytes.Num() - At); Ok = !Cancel() && Writer->Write(Bytes.GetData() + At, Count); At += Count;
	}
	Ok = Ok && Writer->Flush(true); Writer.Reset();
	TArray<uint8> Readback; bool Exists = false;
	return Ok && Read(Prepared, MaxConfigBytes, Readback, Exists, Cancel) && Exists && Readback == Bytes;
}
bool DeleteIfHash(const FString& Path, const FString& Hash, int32 Limit)
{
	TArray<uint8> Bytes; bool Exists = false;
	if (!Read(Path, Limit, Bytes, Exists, [] { return false; })) return false;
	return !Exists || (Same(Digest(Bytes), Hash) && IFileManager::Get().Delete(*Path, false, false, true));
}

struct FPathsOwned
{
	FString Config, Receipt, Journal, Directory, Lock, Marker;
	explicit FPathsOwned(const FString& Project, ERoute Route)
	{
		Config = Project / (Route == ERoute::CodexProject ? TEXT(".codex/config.toml")
			: Route == ERoute::AntigravityProject ? TEXT(".agents/mcp_config.json")
			: Route == ERoute::AntigravityPlugin ? TEXT(".agents/plugins/neostack/mcp_config.json") : TEXT(".mcp.json"));
		Directory = Project / (Route == ERoute::CodexProject ? TEXT("Saved/NeoStackAI/ClientConnections/codex")
			: Route == ERoute::AntigravityProject ? TEXT("Saved/NeoStackAI/ClientConnections/antigravity")
			: Route == ERoute::AntigravityPlugin ? TEXT("Saved/NeoStackAI/ClientConnections/antigravity-app") : TEXT("Saved/NeoStackAI/ClientConnections/claude-code"));
		Receipt = Directory / TEXT("receipt.json"); Journal = Directory / TEXT("journal.json"); Lock = Directory / TEXT("writer.lock");
		if (Route == ERoute::AntigravityPlugin)
		{
			Marker = FPaths::GetPath(Config) / TEXT("plugin.json");
			// App/CLI receipts remain separate, but cooperating writes must not
			// create competing neostack registrations in the same workspace.
			Lock = Project / TEXT("Saved/NeoStackAI/ClientConnections/antigravity/writer.lock");
		}
	}
	FString Prepared(const FJournal& J) const { return Config + TEXT(".neostack-") + J.Transaction + TEXT(".tmp"); }
	FString PreparedMarker(const FJournal& J) const { return Marker + TEXT(".neostack-") + J.Transaction + TEXT(".tmp"); }
};

bool ReadMarker(const FPathsOwned& Paths, FString& Hash)
{
	Hash = MissingHash; if (Paths.Marker.IsEmpty()) return true;
	TArray<uint8> Bytes; bool Exists = false;
	if (!Read(Paths.Marker, MaxReceiptBytes, Bytes, Exists, [] { return false; })) return false;
	if (Exists) Hash = Digest(Bytes); return true;
}
bool PluginDirectorySafe(const FPathsOwned& Paths, const FJournal* Journal = nullptr)
{
	if (Paths.Marker.IsEmpty()) return true;
	const FString Directory = FPaths::GetPath(Paths.Marker);
	if (!NoTraversal(Directory)) return false;
	if (!IFileManager::Get().DirectoryExists(*Directory)) return !IFileManager::Get().FileExists(*Directory);
	int32 Count = 0;
	// Nonrecursive, bounded enumeration; any foreign file/directory is a refusal.
	return FPlatformFileManager::Get().GetPlatformFile().IterateDirectory(*Directory, [&](const TCHAR* Path, bool IsDirectory)
	{
		if (++Count > 4 || IsDirectory || !NoTraversal(Path)) return false;
		const FString Name = FPaths::GetCleanFilename(Path);
		return Same(Name, TEXT("plugin.json")) || Same(Name, TEXT("mcp_config.json"))
			|| (Journal && (Same(Name, FPaths::GetCleanFilename(Paths.Prepared(*Journal))) || Same(Name, FPaths::GetCleanFilename(Paths.PreparedMarker(*Journal)))));
	});
}
bool OtherAntigravityRegistrationAbsent(const FInput& Input, TFunctionRef<bool()> Cancel)
{
	if (Input.Route == ERoute::AntigravityProject)
	{
		const FPathsOwned Other(Input.ProjectDirectory, ERoute::AntigravityPlugin); FString Marker;
		FConfig Config; TArray<uint8> Journal; bool HasJournal = false;
		return ReadMarker(Other, Marker) && Same(Marker, MissingHash)
			&& ReadConfig(Other.Config, ERoute::AntigravityPlugin, Config, Cancel) && !Config.bHasEntry
			&& Read(Other.Journal, MaxJournalBytes, Journal, HasJournal, Cancel) && !HasJournal && !Cancel();
	}
	if (Input.Route == ERoute::AntigravityPlugin)
	{
		FConfig Other; const FPathsOwned Paths(Input.ProjectDirectory, ERoute::AntigravityProject);
		return ReadConfig(Paths.Config, ERoute::AntigravityProject, Other, Cancel) && !Other.bHasEntry;
	}
	return true;
}
bool CommitPluginMarker(const FInput& Input, const FPathsOwned& Paths, const FJournal& Journal, FString& MarkerSha)
{
	if (Paths.Marker.IsEmpty()) return true;
	FConfig CurrentConfig;
	if (!ReadConfig(Paths.Config, Input.Route, CurrentConfig, [] { return false; }) || !Same(CurrentConfig.EntrySha, Journal.After.EntrySha)) return false;
	if ((Journal.After.bActive && !OtherAntigravityRegistrationAbsent(Input, [] { return false; }))
		|| !PluginDirectorySafe(Paths, &Journal) || !ReadMarker(Paths, MarkerSha)) return false;
	const FString AfterHash = PluginMarkerHash(Journal.After.bActive);
	if (Same(MarkerSha, AfterHash)) return true;
	if (!Same(MarkerSha, Journal.BeforeMarker)) return false;
	if (Journal.After.bActive)
	{
		const FString Prepared = Paths.PreparedMarker(Journal); TArray<uint8> Bytes; bool Exists = false;
		if (!Read(Prepared, MaxReceiptBytes, Bytes, Exists, [] { return false; })
			|| (Exists && !Same(Digest(Bytes), AfterHash))
			|| (!Exists && !PrepareConfig(Paths.Marker, PluginMarkerBytes(), Prepared, [] { return false; }))) return false;
		FString Current;
		if (!ReadMarker(Paths, Current) || !Same(Current, Journal.BeforeMarker)
			|| !NeoStackSettingsPersistence::ReplacePreparedSibling(Paths.Marker, Prepared)) return false;
	}
	else if (!DeleteIfHash(Paths.Marker, Journal.BeforeMarker, MaxReceiptBytes)) return false;
	return ReadMarker(Paths, MarkerSha) && Same(MarkerSha, AfterHash);
}

bool CleanupJournal(const FPathsOwned& Paths, const FJournal& Journal)
{
	// Delete the staged sibling only when its bytes are the intended successor.
	// Unknown/manual neighboring files are never cleanup candidates.
	return DeleteIfHash(Paths.Prepared(Journal), Journal.TargetConfig, MaxConfigBytes)
		&& (Paths.Marker.IsEmpty() || DeleteIfHash(Paths.PreparedMarker(Journal), PluginMarkerHash(true), MaxReceiptBytes))
		&& DeleteIfHash(Paths.Journal, Journal.Sha, MaxJournalBytes);
}

// Reconcile receipt/owned marker only, never rewrite the user's whole MCP config.
// Exact before/after entry hashes allow unrelated subsequent edits to survive.
bool Recover(const FInput& Input, const FPathsOwned& Paths, FConfig& Config, FReceipt& Receipt, FResult& Result, bool ObserveOnly)
{
	FJournal Journal; bool Exists = false;
	if (!ReadJournal(Paths.Journal, Input, Journal, Exists))
	{ Result.State = EState::RecoveryRequired; Result.Message = LOCTEXT("Message45801aeb56", "The connection journal is unreadable or does not match this project. No configuration was changed."); return false; }
	if (!Exists) return true;
	Result.State = EState::RecoveryRequired;
	if (Same(Config.EntrySha, Journal.After.EntrySha)
		&& (Same(Receipt.Sha, Journal.BeforeReceipt) || Same(Receipt.Sha, Journal.After.Sha)))
	{
		Result.bRegistrationCommitted = true;
		if (ObserveOnly) { Result.Message = LOCTEXT("Messaged525ce7143", "Registration changed, but its ownership journal still needs reconciliation."); return false; }
		if ((Journal.After.bActive && !OtherAntigravityRegistrationAbsent(Input, [] { return false; }))
			|| !CommitPluginMarker(Input, Paths, Journal, Config.MarkerSha))
		{ Result.Message = LOCTEXT("Messagef3786ef439", "Plugin registration changed, but its marker or folder changed. Recovery preserved the existing files."); return false; }
		FString Error;
		if (!Same(Receipt.Sha, Journal.After.Sha) && !NeoStackSettingsPersistence::WriteChecked(Paths.Receipt, Journal.AfterText, Error))
		{ Result.Message = LOCTEXT("Message1a1413cef7", "Registration is committed; ownership recording is still pending. Reconcile before another change."); return false; }
		FReceipt Verified;
		if (!ReadReceipt(Paths.Receipt, Input, Verified) || !Same(Verified.Sha, Journal.After.Sha) || !CleanupJournal(Paths, Journal))
		{ Result.Message = LOCTEXT("Messageddfc632056", "Registration is committed; journal cleanup is still pending. Reconcile before another change."); return false; }
		Receipt = MoveTemp(Verified); Result.bRecovered = true; return true;
	}
	if (Same(Config.EntrySha, Journal.BeforeEntry) && Same(Receipt.Sha, Journal.BeforeReceipt)
		&& (Paths.Marker.IsEmpty() || Same(Config.MarkerSha, Journal.BeforeMarker)))
	{
		if (ObserveOnly) { Result.Message = LOCTEXT("Messageca3f0d38b5", "An interrupted preparation needs reconciliation. The recorded registration is unchanged."); return false; }
		if (!CleanupJournal(Paths, Journal)) { Result.Message = LOCTEXT("Message8f9564de54", "The interrupted preparation could not be cleaned up safely."); return false; }
		Result.bRecovered = true; return true;
	}
	Result.Message = LOCTEXT("Message7bd61499ec", "Connection files changed during an interrupted operation. Reconciliation cannot take ownership of those edits.");
	return false;
}

enum class EStage : uint8 { ArtifactPrepared, JournalPrepared, BeforeConfigReplace, AfterConfigReplace, BeforeReceiptReplace, AfterReceiptReplace, BeforePluginReplace, AfterPluginReplace };
using FContinue = TFunctionRef<bool(EStage)>;

void Observe(const FConfig& Config, const FReceipt& Receipt, FResult& Out, TFunctionRef<bool()> Cancel)
{
	Out.bEntryPresent = Config.bHasEntry;
	Out.bOwnershipRecorded = Receipt.bExists;
	Out.bOwnedEntryUnchanged = Receipt.bExists && Receipt.bActive && Same(Config.EntrySha, Receipt.EntrySha)
		&& (Receipt.Route != ERoute::AntigravityPlugin || Same(Config.MarkerSha, PluginMarkerHash(true)));
	Out.InstalledExecutable = Receipt.Executable; Out.ArtifactSha256 = Receipt.ArtifactSha;
	Out.bArtifactVerified = Out.bOwnedEntryUnchanged && ArtifactMatches(Receipt, Cancel);
}

FResult Run(const FInput& Captured, TFunctionRef<bool()> Cancel, FContinue Continue)
{
	FResult Out;
	if (Captured.ProjectDirectory.Len() > 4096 || Captured.ArtifactRoot.Len() > 4096 || Captured.SourceArtifactPath.Len() > 4096
		|| Captured.ArtifactSha256.Len() > 64 || Captured.Platform.Len() > 32 || Captured.Version.Len() > 128 || Captured.SourceCommit.Len() > 40)
	{ Out.Message = LOCTEXT("Message13543eaf1d", "Connection inputs exceed their supported limits."); return Out; }
	FInput Input = Captured;
	if (Input.Action > EAction::Remove || Input.Route > ERoute::AntigravityPlugin || !LocalPath(Captured.ProjectDirectory, Input.ProjectDirectory)
		|| !LocalPath(Captured.ArtifactRoot, Input.ArtifactRoot)
		|| !NoTraversal(Input.ProjectDirectory) || !NoTraversal(Input.ArtifactRoot)
		|| !IFileManager::Get().DirectoryExists(*Input.ProjectDirectory))
	{ Out.Message = LOCTEXT("Messageb2a7843083", "This connection requires accessible local project and artifact paths without links or reparse traversal."); return Out; }
	const FPathsOwned Paths(Input.ProjectDirectory, Input.Route); Out.RegistrationPath = Paths.Config; Out.ReceiptPath = Paths.Receipt;
	if (!NoTraversal(Paths.Config) || !NoTraversal(Paths.Receipt) || !NoTraversal(Paths.Journal) || (!Paths.Marker.IsEmpty() && !NoTraversal(Paths.Marker)))
	{ Out.Message = LOCTEXT("Message833c2040ca", "Connection target paths are linked, unreadable or otherwise unsupported. No configuration was changed."); return Out; }
	if (Cancel()) { Out.State = EState::Cancelled; Out.Message = LOCTEXT("Message2381388d69", "Connection preparation cancelled. No registration was changed."); return Out; }
	if (Input.Action == EAction::Connect)
	{
		FString Source;
		if (!LocalPath(Input.SourceArtifactPath, Source) || !Hex(Input.ArtifactSha256, 64)
			|| Input.ArtifactSizeBytes <= 0 || Input.ArtifactSizeBytes > MaxArtifactBytes
			|| !KnownPlatform(Input.Platform) || !Same(Input.Platform, TEXT("win32-x64"))
			|| !SafeText(Input.Version, 128) || !Hex(Input.SourceCommit, 40))
		{ Out.Message = LOCTEXT("Message28fc88b21e", "The admitted Windows connector artifact is missing or invalid. No registration was changed."); return Out; }
		Input.SourceArtifactPath = MoveTemp(Source);
	}

	// Inspect is a read-only observation, not a lease. All mutation/recovery
	// operations cooperate through this exact project's nonwaiting file lock.
	FProjectLock Lock;
	if (Input.Action != EAction::Inspect)
	{
		if (!IFileManager::Get().MakeDirectory(*Paths.Directory, true) || !NoTraversal(Paths.Directory)
			|| !IFileManager::Get().MakeDirectory(*FPaths::GetPath(Paths.Lock), true) || !Lock.Acquire(Paths.Lock))
		{ Out.State = EState::Conflict; Out.Message = LOCTEXT("Message58f76c2152", "Another connection operation owns this project, or its ownership directory is unavailable. Try again after it finishes."); return Out; }
	}
	FConfig Config; FReceipt Receipt;
	if (!ReadConfig(Paths.Config, Input.Route, Config, Cancel))
	{
		Out.State = Cancel() ? EState::Cancelled : EState::Conflict;
		Out.Message = Input.Route == ERoute::CodexProject
			? LOCTEXT("Message7a0ae5a951", "Project .codex/config.toml is unreadable or uses malformed, duplicated or unsupported TOML syntax. It was preserved.")
			: Input.Route == ERoute::AntigravityPlugin
				? LOCTEXT("Message3ad502873f", "The local plugin MCP file was preserved. This setup requires strict JSON containing only its owned neostack server. Other plugin content needs separate review.")
			: Input.Route == ERoute::AntigravityProject
				? LOCTEXT("Message077a80597c", "Project .agents/mcp_config.json was preserved. Setup requires readable, bounded strict JSON without duplicate keys. Antigravity supports JSONC, but this writer preserves and refuses comments and trailing commas; use its MCP manager for that configuration.")
				: LOCTEXT("Message575a3528e0", "Project .mcp.json is unreadable, malformed, duplicated or outside the supported JSON limits. It was preserved."); return Out;
	}
	if (Input.bRequireWrappedMcp && Input.Route == ERoute::ClaudeCodeProject && Config.bHasRootFields && !Config.bHasServers)
	{
		Out.State = EState::Conflict;
		Out.Message = LOCTEXT("Message51f6c28c68", "This .mcp.json uses a bare server map. Shared setup requires a mcpServers object; adding one here could hide your existing servers. Keep this configuration or convert the whole map to that format, then Check setup.");
		return Out;
	}
	if (!ReadMarker(Paths, Config.MarkerSha) || !ReadReceipt(Paths.Receipt, Input, Receipt))
	{ Out.State = EState::RecoveryRequired; Out.Message = LOCTEXT("Messaged1d8d56687", "The connection ownership receipt is invalid or belongs to another project/artifact location. It was preserved."); return Out; }
	if (!Recover(Input, Paths, Config, Receipt, Out, Input.Action == EAction::Inspect))
	{
		Observe(Config, Receipt, Out, Cancel); return Out;
	}
	Observe(Config, Receipt, Out, Cancel);
	if (!Paths.Marker.IsEmpty() && (!PluginDirectorySafe(Paths)
		|| !Same(Config.MarkerSha, PluginMarkerHash(Receipt.bExists && Receipt.bActive))))
	{
		Out.State = EState::Conflict; Out.bOwnedEntryUnchanged = Out.bArtifactVerified = false;
		Out.Message = LOCTEXT("Message65360898bd", "The local neostack plugin contains an unowned or changed marker, or additional files. Existing plugin content was preserved."); return Out;
	}
	if ((Config.bHasEntry && (!Receipt.bExists || !Receipt.bActive || !Same(Config.EntrySha, Receipt.EntrySha)))
		|| (!Config.bHasEntry && Receipt.bExists && Receipt.bActive))
	{
		Out.State = EState::Conflict;
		Out.Message = LOCTEXT("Messaged3a5a3349f", "The neostack entry is unowned or was edited outside this connection. It will not be replaced or removed."); return Out;
	}
	if (Input.Action == EAction::Inspect || Input.Action == EAction::Reconcile)
	{
		Out.State = EState::Unchanged;
		Out.Message = Out.bOwnedEntryUnchanged ? (Out.bArtifactVerified
			? LOCTEXT("Message9fba0ee041", "Project setup is prepared. Check the connection in your app.")
			: LOCTEXT("Messagea84642bbaa", "The owned registration remains, but its cached connector is missing or changed."))
			: LOCTEXT("Messagef58582219b", "No owned project registration is present for this client.");
		return Out;
	}
	if (Cancel()) { Out.State = EState::Cancelled; Out.Message = LOCTEXT("Message2381388d69", "Connection preparation cancelled. No registration was changed."); return Out; }
	if (Input.Action == EAction::Remove && !Config.bHasEntry)
	{ Out.State = EState::Unchanged; Out.Message = LOCTEXT("Message4750f83e80", "No owned entry needs removal. Cached connector versions are retained."); return Out; }

	if (Input.Action == EAction::Connect && !OtherAntigravityRegistrationAbsent(Input, Cancel))
	{
		Out.State = Cancel() ? EState::Cancelled : EState::Conflict;
		Out.Message = LOCTEXT("Messaged3c1c742ac", "Another Antigravity workspace route is present or cannot be checked safely. Keep that setup, or remove its owned connection before preparing this route. Existing settings were preserved."); return Out;
	}
	FReceipt After = Receipt;
	After.Route = Input.Route;
	After.Owner = Receipt.bExists ? Receipt.Owner : FGuid::NewGuid().ToString(EGuidFormats::Digits);
	After.Project = Input.ProjectDirectory; After.Root = Input.ArtifactRoot; After.bExists = true;
	After.bActive = Input.Action == EAction::Connect;
	TArray<uint8> NewEntry;
	if (After.bActive)
	{
		if (!PrepareArtifact(Input, After, Cancel))
		{
			Out.State = Cancel() ? EState::Cancelled : EState::Failed;
			Out.Message = LOCTEXT("Message6459463c05", "The immutable connector could not be prepared and verified. Project registration was preserved."); return Out;
		}
		Out.InstalledExecutable = After.Executable; Out.ArtifactSha256 = After.ArtifactSha; Out.bArtifactVerified = true;
		if (!Continue(EStage::ArtifactPrepared)) { Out.State = EState::Prepared; Out.Message = LOCTEXT("Message4ca99e4717", "Connector prepared; registration has not changed."); return Out; }
		NewEntry = EntryBytes(After.Executable, After.Project, Input.Route); After.EntrySha = Digest(NewEntry);
		if (Same(Config.EntrySha, After.EntrySha))
		{
			Out.State = EState::Unchanged; Out.bRegistrationCommitted = true;
			Out.Message = LOCTEXT("Message34d02112cf", "The exact owned registration and connector are already present. No sign-in or host reload was started."); return Out;
		}
	}
	else After.EntrySha = MissingHash;
	if (Cancel()) { Out.State = EState::Cancelled; Out.Message = LOCTEXT("Message24aebe83d8", "Preparation cancelled before registration. Immutable cached connector bytes were retained."); return Out; }
	TArray<uint8> Target;
	if (!Merge(Config, Input.Route, After.bActive ? &NewEntry : nullptr, Target, Cancel))
	{
		Out.State = Cancel() ? EState::Cancelled : EState::Conflict;
		Out.Message = LOCTEXT("Messagefdf20d4438", "The project configuration could not be changed within the supported limits. It was preserved."); return Out;
	}
	FJournal Journal;
	Journal.Owner = After.Owner; Journal.Transaction = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	Journal.BeforeEntry = Config.EntrySha; Journal.BeforeReceipt = Receipt.Sha; Journal.BaselineConfig = Config.Sha; Journal.BeforeMarker = Config.MarkerSha;
	Journal.TargetConfig = Digest(Target); Journal.AfterText = ReceiptJson(After); Journal.After = After;
	Journal.After.Sha = Digest(Utf8(Journal.AfterText));
	const FString Prepared = Paths.Prepared(Journal);
	// The client-specific config directory may not exist on a fresh connection.
	if (!IFileManager::Get().MakeDirectory(*FPaths::GetPath(Paths.Config), true) || !NoTraversal(Paths.Config))
	{ Out.Message = LOCTEXT("Message59b80730b7", "The project configuration directory could not be prepared safely."); return Out; }
	if (!PrepareConfig(Paths.Config, Target, Prepared, Cancel))
	{
		// This exact unique temporary path was created by this invocation only.
		if (NoTraversal(Prepared)) IFileManager::Get().Delete(*Prepared, false, false, true);
		Out.State = Cancel() ? EState::Cancelled : EState::Failed;
		Out.Message = LOCTEXT("Message2ddaba50d8", "The replacement could not be prepared and read back. Project registration was preserved."); return Out;
	}
	FString Error; const FString JournalText = JournalJson(Journal, Input); Journal.Sha = Digest(Utf8(JournalText));
	if (!NeoStackSettingsPersistence::WriteChecked(Paths.Journal, JournalText, Error))
	{
		DeleteIfHash(Prepared, Journal.TargetConfig, MaxConfigBytes);
		Out.Message = LOCTEXT("Message9127b65427", "The recovery journal could not be recorded. Project registration was preserved."); return Out;
	}
	if (!Continue(EStage::JournalPrepared) || !Continue(EStage::BeforeConfigReplace))
	{ Out.State = EState::RecoveryRequired; Out.Message = LOCTEXT("Messagefd5bad707a", "Preparation was interrupted before replacement. Reconcile the journal before another change."); return Out; }
	if (Cancel())
	{
		Out.State = CleanupJournal(Paths, Journal) ? EState::Cancelled : EState::RecoveryRequired;
		Out.Message = LOCTEXT("Message31a9c2e6d1", "Cancelled before registration replacement. Reconcile if staged ownership cleanup remains."); return Out;
	}
	FConfig Current; FReceipt CurrentReceipt;
	if (!ReadConfig(Paths.Config, Input.Route, Current, Cancel) || !Same(Current.Sha, Journal.BaselineConfig)
		|| !ReadReceipt(Paths.Receipt, Input, CurrentReceipt) || !Same(CurrentReceipt.Sha, Journal.BeforeReceipt)
		|| !ReadMarker(Paths, Current.MarkerSha) || !Same(Current.MarkerSha, Journal.BeforeMarker)
		|| !PluginDirectorySafe(Paths, &Journal) || (Input.Action == EAction::Connect && !OtherAntigravityRegistrationAbsent(Input, Cancel))
		|| !NoTraversal(Paths.Config) || !NoTraversal(Paths.Receipt) || IFileManager::Get().IsReadOnly(*Paths.Config))
	{
		CleanupJournal(Paths, Journal);
		Out.State = Cancel() ? EState::Cancelled : EState::Conflict;
		Out.Message = LOCTEXT("Messaged9e7566ba2", "Connection files changed or became read-only after preparation. The current project file was preserved; retry from a fresh observation."); return Out;
	}
	// Last cancellation check before commit. Rename is a checked replacement,
	// not a CAS against editors ignoring our lock; its small race remains explicit.
	if (Cancel())
	{
		Out.State = CleanupJournal(Paths, Journal) ? EState::Cancelled : EState::RecoveryRequired;
		Out.Message = LOCTEXT("Messageeae9b724b3", "Cancelled before registration replacement."); return Out;
	}
	if (!NeoStackSettingsPersistence::ReplacePreparedSibling(Paths.Config, Prepared))
	{
		CleanupJournal(Paths, Journal); Out.Message = LOCTEXT("Message664c60a15f", "The project file could not be replaced. Its previous registration was preserved."); return Out;
	}
	Out.bRegistrationCommitted = true; Out.bEntryPresent = After.bActive; Out.bOwnedEntryUnchanged = false; Out.bOwnershipRecorded = false;
	Out.State = EState::RecoveryRequired;
	if (!Continue(EStage::AfterConfigReplace))
	{ Out.Message = LOCTEXT("Messagea78f0ac2e4", "Registration committed; ownership recording was interrupted. Reconcile before another change."); return Out; }
	// Cancellation no longer changes the outcome. Never restore a whole backup
	// over later unrelated edits; complete only this entry's exact ownership.
	FConfig Committed;
	if (!ReadConfig(Paths.Config, Input.Route, Committed, [] { return false; }) || !Same(Committed.EntrySha, After.EntrySha)
		|| !ReadReceipt(Paths.Receipt, Input, CurrentReceipt) || !Same(CurrentReceipt.Sha, Journal.BeforeReceipt))
	{ Out.Message = LOCTEXT("Messagee1db6f74e3", "Registration was replaced but its readback or ownership changed. The journal was kept for reconciliation."); return Out; }
	if (!Paths.Marker.IsEmpty())
	{
		if (!Continue(EStage::BeforePluginReplace))
		{ Out.Message = LOCTEXT("Message6e30c6394f", "MCP entry committed; plugin activation is pending recovery."); return Out; }
		if (!CommitPluginMarker(Input, Paths, Journal, Committed.MarkerSha) || !Continue(EStage::AfterPluginReplace))
		{ Out.Message = LOCTEXT("Message6ff67c0d2e", "Plugin activation or ownership recording needs recovery. Existing changes were kept."); return Out; }
		FConfig VerifiedPlugin;
		if (!ReadConfig(Paths.Config, Input.Route, VerifiedPlugin, [] { return false; }) || !Same(VerifiedPlugin.EntrySha, After.EntrySha)
			|| !ReadMarker(Paths, VerifiedPlugin.MarkerSha) || !Same(VerifiedPlugin.MarkerSha, PluginMarkerHash(After.bActive))
			|| !PluginDirectorySafe(Paths, &Journal))
		{ Out.Message = LOCTEXT("Message9e35d28e73", "Plugin files changed after activation. Their ownership journal was kept for recovery."); return Out; }
	}
	if (!Continue(EStage::BeforeReceiptReplace))
	{ Out.Message = LOCTEXT("Message019d1acd67", "Registration committed; its ownership receipt is still pending."); return Out; }
	if (!NeoStackSettingsPersistence::WriteChecked(Paths.Receipt, Journal.AfterText, Error))
	{ Out.Message = LOCTEXT("Messagec7056318e1", "Registration committed, but the ownership receipt could not be written. Reconcile before another change."); return Out; }
	FReceipt Verified;
	if (!ReadReceipt(Paths.Receipt, Input, Verified) || !Same(Verified.Sha, Journal.After.Sha))
	{ Out.Message = LOCTEXT("Messagee0b5125a92", "Registration committed, but ownership readback failed. The recovery journal was retained."); return Out; }
	Out.bOwnershipRecorded = true; Out.bOwnedEntryUnchanged = After.bActive;
	if (!Continue(EStage::AfterReceiptReplace) || !CleanupJournal(Paths, Journal))
	{ Out.Message = LOCTEXT("Message405f4fb26c", "Registration and ownership committed; journal cleanup still needs reconciliation."); return Out; }
	Out.State = After.bActive ? EState::Committed : EState::Removed;
	Out.Message = After.bActive ? (Input.Route == ERoute::CodexProject
		? LOCTEXT("Message95e723cd71", "Codex project registration saved. Open and trust this project in Codex, then restart or reload it; actual client loading is not verified.")
		: Input.Route == ERoute::AntigravityPlugin
			? LOCTEXT("Message157bfd8f31", "Antigravity local plugin saved. Open this project as the app workspace, reload and approve its tools; actual client loading is not verified.")
		: Input.Route == ERoute::AntigravityProject
			? LOCTEXT("Message6e7da10716", "Antigravity workspace registration saved. Open this project in Antigravity CLI and reload MCP servers; actual client loading is not verified.")
			: LOCTEXT("Message8c11093697", "Claude Code project registration saved. Approve or reload it in Claude Code; actual client loading is not verified."))
		: LOCTEXT("Message346d9d84e4", "The unchanged owned entry was removed. Other configuration and cached connector versions were retained.");
	return Out;
}
}

bool VerifySourceArtifact(const FInput& Input, TFunctionRef<bool()> IsCancelled)
{
	FString Source, Hash;
	// Like PrepareArtifact, source reads may traverse an installed plugin junction.
	// Destination and receipt traversal checks remain in the transaction.
	return !IsCancelled() && Input.SourceArtifactPath.Len() <= 4096 && LocalPath(Input.SourceArtifactPath, Source)
		&& Hex(Input.ArtifactSha256, 64) && Input.ArtifactSizeBytes > 0 && Input.ArtifactSizeBytes <= MaxArtifactBytes
		&& StreamArtifact(Source, Input.ArtifactSizeBytes, Hash, IsCancelled) && Same(Hash, Input.ArtifactSha256);
}

FResult Execute(const FInput& Input, TFunctionRef<bool()> IsCancelled)
{ return Run(Input, IsCancelled, [](EStage) { return true; }); }
#if WITH_DEV_AUTOMATION_TESTS
FResult ExecuteForTest(const FInput& Input, TFunctionRef<bool()> IsCancelled, TFunctionRef<bool(ECheckpoint)> Continue)
{ return Run(Input, IsCancelled, [&](EStage Stage) { return Continue(static_cast<ECheckpoint>(Stage)); }); }
#endif
}

#undef LOCTEXT_NAMESPACE
