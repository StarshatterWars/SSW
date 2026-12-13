// Copyright 2026 Betide Studio. All Rights Reserved.
#include "AgentRuntime/CodexProjectMcpConfig.h"
#include "StrictDoubleParse.h"

namespace NeoStackCodexProjectMcpConfig
{
namespace
{
constexpr int32 MaxBytes = 256 * 1024, MaxStatements = 4096, MaxDepth = 16;
bool Same(const FString& A, const TCHAR* B) { return A.Equals(B, ESearchCase::CaseSensitive); }
TArray<uint8> Utf8(const FString& Text)
{
	FTCHARToUTF8 Encoded(*Text, Text.Len()); TArray<uint8> Out;
	Out.Append(reinterpret_cast<const uint8*>(Encoded.Get()), Encoded.Length()); return Out;
}
FString KeyId(const TArray<FString>& Path)
{
	// FString's default equality ignores case; TOML keys do not.
	FString Out;
	for (const FString& Part : Path) { const auto Bytes = Utf8(Part); Out += BytesToHex(Bytes.GetData(), Bytes.Num()) + TEXT("/"); }
	return Out;
}
class FScanner
{
public:
	FScanner(const TArray<uint8>& In, TFunctionRef<bool()> Cancel) : Bytes(In), Cancelled(Cancel) {}
	bool Parse(FEntry& Out)
	{
		Out = FEntry();
		if (Bytes.Num() > MaxBytes || Cancelled()) return false;
		for (int32 I = 0; I < Bytes.Num(); ++I)
		{
			const uint8 C = Bytes[I];
			if (C == 0x7f || (C < 0x20 && C != '\t' && C != '\r' && C != '\n')
				|| (C == '\r' && (I + 1 == Bytes.Num() || Bytes[I + 1] != '\n'))) return false;
			if ((I & 255) == 0 && Cancelled()) return false;
		}
		// Round-trip validation rejects invalid UTF-8 before any span is admitted.
		if (!Bytes.IsEmpty())
		{
			FUTF8ToTCHAR Decoded(reinterpret_cast<const ANSICHAR*>(Bytes.GetData()), Bytes.Num());
			if (Utf8(FString(Decoded.Length(), Decoded.Get())) != Bytes) return false;
		}
		if (Bytes.Num() >= 3 && Bytes[0] == 0xef && Bytes[1] == 0xbb && Bytes[2] == 0xbf) At = 3;
		TArray<FString> Table;
		bool InTarget = false;
		while (At < Bytes.Num())
		{
			White(true); if (At == Bytes.Num()) break;
			if (++Statements > MaxStatements || Cancelled()) return false;
			const int32 Begin = At;
			if (Take('['))
			{
				if (Peek() == '[' || !Key(Table) || !Take(']') || !LineEnd()) return false;
				const FString Id = KeyId(Table);
				if (!AdmitKey(Id)) return false;
				if (Tables.Contains(Id) || Values.Contains(Id) || DottedTables.Contains(Id)) return false;
				Tables.Add(Id);
				for (int32 I = 1; I < Table.Num(); ++I)
				{
					TArray<FString> Prefix; Prefix.Append(Table.GetData(), I);
					if (Values.Contains(KeyId(Prefix))) return false;
					TableParents.Add(KeyId(Prefix));
				}
				InTarget = Table.Num() >= 2 && Same(Table[0], TEXT("mcp_servers")) && Same(Table[1], TEXT("neostack"));
				if (InTarget)
				{
					if (Table.Num() != 2 || Out.bPresent) return false;
					Out.bPresent = true; Out.Begin = Begin; Out.End = At;
				}
			}
			else
			{
				TArray<FString> Path;
				if (!Key(Path) || !Take('=')) return false;
				TArray<FString> Full = Table; Full.Append(Path);
				// Only a dedicated [mcp_servers.neostack] table can be edited.
				// Inline/dotted aliases of its ancestors would change TOML meaning.
				if (Same(Full[0], TEXT("mcp_servers")) && (Full.Num() == 1
					|| (Full.Num() >= 2 && Same(Full[1], TEXT("neostack")) && !InTarget))) return false;
				const FString Id = KeyId(Full);
				if (!AdmitKey(Id)) return false;
				if (Values.Contains(Id) || Tables.Contains(Id) || TableParents.Contains(Id) || DottedTables.Contains(Id)) return false;
				for (int32 I = 1; I < Full.Num(); ++I)
				{
					TArray<FString> Prefix; Prefix.Append(Full.GetData(), I); const FString Parent = KeyId(Prefix);
					if (Values.Contains(Parent)) return false;
					if (I >= Table.Num() + 1)
					{
						if (Tables.Contains(Parent)) return false;
						DottedTables.Add(Parent);
					}
				}
				Values.Add(Id); White(false);
				if (!Value(0) || !LineEnd()) return false;
				if (InTarget) Out.End = At;
			}
		}
		return !Cancelled();
	}
private:
	const TArray<uint8>& Bytes;
	TFunctionRef<bool()> Cancelled;
	int32 At = 0, Statements = 0, Nodes = 0, IndexedCharacters = 0;
	TSet<FString> Tables, TableParents, Values, DottedTables;
	bool AdmitKey(const FString& Id) { IndexedCharacters += Id.Len(); return IndexedCharacters <= 1024 * 1024; }
	uint8 Peek(int32 Offset = 0) const { return At + Offset < Bytes.Num() ? Bytes[At + Offset] : 0; }
	bool Take(uint8 C) { if (Peek() != C || At == Bytes.Num()) return false; ++At; return true; }
	void White(bool Lines)
	{
		while (At < Bytes.Num())
		{
			if (Peek() == ' ' || Peek() == '\t' || (Lines && (Peek() == '\r' || Peek() == '\n'))) ++At;
			else if (Lines && Peek() == '#') { while (At < Bytes.Num() && Peek() != '\n') ++At; }
			else break;
		}
	}
	bool LineEnd()
	{
		White(false); if (Peek() == '#') while (At < Bytes.Num() && Peek() != '\r' && Peek() != '\n') ++At;
		if (At == Bytes.Num()) return true;
		if (Take('\r')) return Take('\n');
		return Take('\n');
	}
	bool Quoted(FString* KeyText = nullptr)
	{
		const uint8 Quote = Peek(); if (!Take(Quote) || (Quote != '\'' && Quote != '"')) return false;
		const bool Multi = Peek() == Quote && Peek(1) == Quote;
		if (Multi) { if (KeyText) return false; At += 2; }
		TArray<uint8> Decoded;
		while (At < Bytes.Num())
		{
			if ((At & 255) == 0 && Cancelled()) return false;
			uint8 C = Bytes[At++];
			if (C == Quote)
			{
				if (!Multi)
				{
					if (KeyText) { FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Decoded.GetData()), Decoded.Num()); *KeyText = FString(Text.Length(), Text.Get()); }
					return true;
				}
				if (Peek() == Quote && Peek(1) == Quote)
				{
					At += 2; int32 Extra = 0; while (Peek() == Quote && Extra < 2) { ++At; ++Extra; }
					return true;
				}
			}
			if (C == 0 || C == 0x7f || (C < 0x20 && C != '\t' && !(Multi && (C == '\r' || C == '\n')))) return false;
			if (C == '\\' && Quote == '"')
			{
				if (KeyText) return false; // Escaped keys are intentionally not rewritten.
				if (At == Bytes.Num()) return false;
				C = Bytes[At++];
				if (Multi && (C == '\n' || C == '\r' || C == ' ' || C == '\t'))
				{
					while (Peek() == ' ' || Peek() == '\t') ++At;
					if (C != '\n' && C != '\r' && Peek() != '\n' && Peek() != '\r') return false;
					while (Peek() == ' ' || Peek() == '\t' || Peek() == '\r' || Peek() == '\n') ++At;
				}
				else if (C == 'u' || C == 'U')
				{
					uint32 Code = 0; const int32 Count = C == 'u' ? 4 : 8;
					for (int32 I = 0; I < Count; ++I)
					{
						const uint8 H = Peek(); const int32 V = H >= '0' && H <= '9' ? H - '0' : H >= 'a' && H <= 'f' ? H - 'a' + 10 : H >= 'A' && H <= 'F' ? H - 'A' + 10 : -1;
						if (V < 0) return false; ++At; Code = (Code << 4) | uint32(V);
					}
					if (Code > 0x10ffff || (Code >= 0xd800 && Code <= 0xdfff)) return false;
				}
				else if (C != 'b' && C != 't' && C != 'n' && C != 'f' && C != 'r' && C != '"' && C != '\\') return false;
			}
			if (KeyText) Decoded.Add(C);
		}
		return false;
	}
	bool Key(TArray<FString>& Out)
	{
		Out.Reset();
		do
		{
			White(false); FString Part;
			if (Peek() == '"' || Peek() == '\'') { if (!Quoted(&Part)) return false; }
			else
			{
				while ((Peek() >= 'a' && Peek() <= 'z') || (Peek() >= 'A' && Peek() <= 'Z') || (Peek() >= '0' && Peek() <= '9') || Peek() == '_' || Peek() == '-') Part.AppendChar(TCHAR(Bytes[At++]));
				if (Part.IsEmpty()) return false;
			}
			if (Part.Len() > 1024 || Out.Num() == MaxDepth) return false;
			Out.Add(MoveTemp(Part)); White(false);
		} while (Take('.'));
		return true;
	}
	bool Scalar()
	{
		const int32 Begin = At;
		while (At < Bytes.Num() && Peek() != ' ' && Peek() != '\t' && Peek() != '\r' && Peek() != '\n' && Peek() != '#' && Peek() != ',' && Peek() != ']' && Peek() != '}') ++At;
		FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Bytes.GetData() + Begin), At - Begin);
		const FString Token(Text.Length(), Text.Get());
		if (Same(Token, TEXT("true")) || Same(Token, TEXT("false")) || Same(Token, TEXT("inf")) || Same(Token, TEXT("+inf")) || Same(Token, TEXT("-inf")) || Same(Token, TEXT("nan")) || Same(Token, TEXT("+nan")) || Same(Token, TEXT("-nan"))) return true;
		int32 I = 0; if (I < Token.Len() && (Token[I] == '+' || Token[I] == '-')) ++I;
		int32 Base = 10;
		if (I == 0 && Token.Len() > 2 && Token[0] == '0')
		{
			if (Token[1] == 'x') Base = 16; else if (Token[1] == 'o') Base = 8; else if (Token[1] == 'b') Base = 2;
			if (Base != 10) I = 2;
		}
		auto Digits = [&](int32 Radix, bool NoLeadingZero)
		{
			const int32 Start = I; bool PriorDigit = false; int32 Count = 0;
			while (I < Token.Len())
			{
				const TCHAR C = Token[I]; const int32 V = C >= '0' && C <= '9' ? C - '0' : C >= 'a' && C <= 'f' ? C - 'a' + 10 : C >= 'A' && C <= 'F' ? C - 'A' + 10 : -1;
				if (V >= 0 && V < Radix) { ++I; ++Count; PriorDigit = true; }
				else if (C == '_' && PriorDigit) { ++I; PriorDigit = false; }
				else break;
			}
			return Count > 0 && PriorDigit && !(NoLeadingZero && Count > 1 && Token[Start] == '0');
		};
		const int32 DigitsBegin = I;
		if (!Digits(Base, Base == 10)) return false;
		bool Floating = false;
		if (Base == 10 && I < Token.Len() && Token[I] == '.') { Floating = true; ++I; if (!Digits(10, false)) return false; }
		if (Base == 10 && I < Token.Len() && (Token[I] == 'e' || Token[I] == 'E'))
		{ Floating = true; ++I; if (I < Token.Len() && (Token[I] == '+' || Token[I] == '-')) ++I; if (!Digits(10, false)) return false; }
		if (I != Token.Len()) return false;
		if (Floating)
		{
			// Locale-independent bounded conversion; ordinary numeric overflow must
			// not become TOML's separately spelled inf/nan values.
			FString Normalized = Token.Replace(TEXT("_"), TEXT(""), ESearchCase::CaseSensitive);
			if (Normalized.StartsWith(TEXT("+"))) Normalized.RightChopInline(1);
			const auto Number = Utf8(Normalized); double Parsed = 0;
			const char* First = reinterpret_cast<const char*>(Number.GetData());
			return NeoStackStrictDouble::Parse(First, First + Number.Num(), Parsed) && FMath::IsFinite(Parsed);
		}
		const uint64 Limit = uint64(MAX_int64) + (Token[0] == '-' ? 1u : 0u);
		uint64 Parsed = 0;
		for (int32 Digit = DigitsBegin; Digit < Token.Len(); ++Digit)
		{
			const TCHAR C = Token[Digit]; if (C == '_') continue;
			const uint64 V = C >= '0' && C <= '9' ? C - '0' : C >= 'a' && C <= 'f' ? C - 'a' + 10 : C - 'A' + 10;
			if (Parsed > (Limit - V) / uint64(Base)) return false;
			Parsed = Parsed * uint64(Base) + V;
		}
		return true;
	}
	bool Value(int32 Depth)
	{
		if (Depth > MaxDepth || ++Nodes > MaxStatements || Cancelled()) return false;
		if (Peek() == '"' || Peek() == '\'') return Quoted();
		if (Take('['))
		{
			White(true); if (Take(']')) return true;
			do { White(true); if (!Value(Depth + 1)) return false; White(true); if (Take(']')) return true; if (!Take(',')) return false; White(true); } while (Peek() != ']');
			return Take(']');
		}
		if (Take('{'))
		{
			TSet<FString> Keys; White(false); if (Take('}')) return true;
			do
			{
				TArray<FString> Path; if (!Key(Path) || Path.Num() != 1 || !Take('=')) return false;
				const FString Id = KeyId(Path); if (Keys.Contains(Id)) return false; Keys.Add(Id); White(false);
				if (!Value(Depth + 1)) return false; White(false); if (Take('}')) return true;
			} while (Take(','));
			return false;
		}
		return Scalar();
	}
};
}
bool Inspect(const TArray<uint8>& Bytes, FEntry& Out, TFunctionRef<bool()> Cancelled)
{ return FScanner(Bytes, Cancelled).Parse(Out); }
bool Merge(const TArray<uint8>& Bytes, const TArray<uint8>* Entry, TArray<uint8>& Out, TFunctionRef<bool()> Cancelled)
{
	FEntry Found; if (!Inspect(Bytes, Found, Cancelled)) return false;
	Out.Reset();
	if (Found.bPresent)
	{
		Out.Append(Bytes.GetData(), Found.Begin); if (Entry) Out.Append(*Entry);
		Out.Append(Bytes.GetData() + Found.End, Bytes.Num() - Found.End);
	}
	else
	{
		Out = Bytes;
		if (Entry) { if (!Out.IsEmpty() && Out.Last() != '\n') Out.Add('\n'); Out.Append(*Entry); }
	}
	FEntry Verified; return Inspect(Out, Verified, Cancelled);
}
TArray<uint8> EntryBytes(const FString& Executable, const FString& Project)
{
	auto Quote = [](FString Text) { Text.ReplaceInline(TEXT("\\"), TEXT("\\\\"), ESearchCase::CaseSensitive); Text.ReplaceInline(TEXT("\""), TEXT("\\\""), ESearchCase::CaseSensitive); return TEXT("\"") + Text + TEXT("\""); };
	return Utf8(TEXT("[mcp_servers.neostack]\ncommand = ") + Quote(Executable) + TEXT("\nargs = [\"--project-dir\", ") + Quote(Project) + TEXT("]\n"));
}
}
