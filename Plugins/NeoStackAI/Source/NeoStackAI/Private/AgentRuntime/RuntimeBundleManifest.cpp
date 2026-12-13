// Copyright 2026 Betide Studio. All Rights Reserved.
#include "AgentRuntime/RuntimeBundleManifest.h"

#include "Auth/SignedToken.h"
#include "Dom/JsonObject.h"

#define UI UI_ST
THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END
#undef UI

namespace NeoStackRuntimeBundle
{
namespace
{
	const TCHAR* const ManifestSchema = TEXT("neostack.plugin-runtime.v1");
	constexpr int32 MaxPayloadBytes = 8 * 1024;

	// Ed25519 public keys that may sign a runtime manifest, keyed by kid.
	// NOT the licence lease key: a signature made for one purpose must never
	// verify for the other. The same table is committed for CI in
	// scripts/plugin/runtime-signing-keys.json, and a release-script test
	// fails when the two differ. Rotation adds a key here first, ships, then
	// swaps the CI secret; a key that signed a shipped version's runtime is
	// never removed, because that version downloads the same manifest forever.
	struct FRuntimePublicKey
	{
		const TCHAR* Kid;
		uint8 Bytes[32];
	};
	constexpr FRuntimePublicKey CompiledKeys[] = {
		{ TEXT("a39704e8e917"), {
			0x8f, 0x84, 0xa9, 0x9b, 0x04, 0x6a, 0x8b, 0x9f,
			0x92, 0x3c, 0xe5, 0x0d, 0x2f, 0xf9, 0xf3, 0x21,
			0xaf, 0xcf, 0xd6, 0x0e, 0x2b, 0xf0, 0x09, 0x7d,
			0x97, 0xc8, 0x6a, 0xd5, 0xad, 0xab, 0xca, 0xd4,
		} },
	};

#if WITH_DEV_AUTOMATION_TESTS
	TOptional<TArray<FTestKey>>& KeyOverride() { static TOptional<TArray<FTestKey>> Keys; return Keys; }
#endif

	/** Unlike a lease, a manifest names its key inside the signed payload and
	 *  only that key is tried: there is nothing to gain from guessing. */
	EManifestVerify VerifyWithNamedKey(const FString& Kid, const TArray<uint8>& Payload, const TArray<uint8>& Signature)
	{
#if WITH_DEV_AUTOMATION_TESTS
		if (KeyOverride().IsSet())
		{
			for (const FTestKey& Key : KeyOverride().GetValue())
			{
				if (Key.Kid == Kid)
				{
					return Key.PublicKey.Num() == NeoStackSignedToken::PublicKeyBytes
						&& NeoStackSignedToken::Verify(Payload, Signature, Key.PublicKey.GetData())
						? EManifestVerify::Ok : EManifestVerify::BadSignature;
				}
			}
			return EManifestVerify::UnknownKey;
		}
#endif
		for (const FRuntimePublicKey& Key : CompiledKeys)
		{
			if (Kid == Key.Kid)
			{
				return NeoStackSignedToken::Verify(Payload, Signature, Key.Bytes)
					? EManifestVerify::Ok : EManifestVerify::BadSignature;
			}
		}
		return EManifestVerify::UnknownKey;
	}

	bool IsLowerHex(const FString& Text, int32 Length)
	{
		if (Text.Len() != Length) return false;
		for (const TCHAR C : Text)
		{
			if (!((C >= '0' && C <= '9') || (C >= 'a' && C <= 'f'))) return false;
		}
		return true;
	}

	FString Sha256Hex(const FString& Ascii)
	{
		const FTCHARToUTF8 Utf8(*Ascii, Ascii.Len());
		uint8 Digest[SHA256_DIGEST_LENGTH];
		SHA256(reinterpret_cast<const unsigned char*>(Utf8.Get()), Utf8.Length(), Digest);
		return BytesToHex(Digest, SHA256_DIGEST_LENGTH).ToLower();
	}
}

const TCHAR* ManifestVerifyName(EManifestVerify Verify)
{
	switch (Verify)
	{
	case EManifestVerify::Ok: return TEXT("ok");
	case EManifestVerify::Malformed: return TEXT("malformed");
	case EManifestVerify::UnknownKey: return TEXT("unknown_key");
	case EManifestVerify::BadSignature: return TEXT("bad_signature");
	case EManifestVerify::Schema: return TEXT("schema");
	case EManifestVerify::WrongVersion: return TEXT("wrong_version");
	case EManifestVerify::WrongPlatform: return TEXT("wrong_platform");
	case EManifestVerify::BadFiles: return TEXT("bad_files");
	}
	return TEXT("unknown");
}

int64 FManifest::TotalBytes() const
{
	int64 Total = 0;
	for (const FManifestFile& File : Files) Total += File.SizeBytes;
	return Total;
}

const TCHAR* CurrentPlatform()
{
#if PLATFORM_WINDOWS
	return TEXT("Win64");
#elif PLATFORM_MAC
	return TEXT("Mac");
#elif PLATFORM_LINUX
	return TEXT("Linux");
#else
	return TEXT("");
#endif
}

TArray<FString> FileNames(const FString& Platform)
{
	if (Platform != TEXT("Win64") && Platform != TEXT("Mac") && Platform != TEXT("Linux")) return {};
	const TCHAR* Suffix = Platform == TEXT("Win64") ? TEXT(".exe") : TEXT("");
	return {
		FString(TEXT("neostack-agent-hostd")) + Suffix,
		FString(TEXT("neostack-bridge")) + Suffix,
		TEXT("neostack-connect.json"),
		TEXT("neostack-hostd.json"),
	};
}

int64 MaxFileBytes(int32 Index)
{
	switch (Index)
	{
	case 0: return 64ll * 1024 * 1024;
	case 1: return 32ll * 1024 * 1024;
	case 2:
	case 3: return 64ll * 1024;
	default: return 0;
	}
}

EManifestVerify VerifyManifestToken(const FString& Token, const FString& ExpectedVersion,
	const FString& ExpectedPlatform, FManifest& Out)
{
	Out = FManifest();
	if (Token.Len() > MaxTokenChars) return EManifestVerify::Malformed;
	TArray<uint8> Payload, Signature;
	if (!NeoStackSignedToken::Split(Token, MaxPayloadBytes, Payload, Signature)) return EManifestVerify::Malformed;
	const TSharedPtr<FJsonObject> Parsed = NeoStackSignedToken::ParsePayload(Payload);
	FString Kid;
	if (!Parsed.IsValid() || !Parsed->TryGetStringField(TEXT("kid"), Kid) || Kid.IsEmpty()) return EManifestVerify::Malformed;

	// Nothing past this line reads the payload until the signature holds.
	const EManifestVerify Signed = VerifyWithNamedKey(Kid, Payload, Signature);
	if (Signed != EManifestVerify::Ok) return Signed;

	FString Schema;
	if (!Parsed->TryGetStringField(TEXT("schema"), Schema) || Schema != ManifestSchema) return EManifestVerify::Schema;

	FManifest Manifest;
	Manifest.Kid = Kid;
	if (!Parsed->TryGetStringField(TEXT("pluginVersion"), Manifest.PluginVersion)
		|| !Parsed->TryGetStringField(TEXT("platform"), Manifest.Platform)
		|| Manifest.PluginVersion.IsEmpty() || Manifest.Platform.IsEmpty())
	{
		return EManifestVerify::Malformed;
	}
	Parsed->TryGetStringField(TEXT("gitSha"), Manifest.GitSha);
	Parsed->TryGetBoolField(TEXT("signed"), Manifest.bSigned);
	if (Manifest.PluginVersion != ExpectedVersion) return EManifestVerify::WrongVersion;
	if (Manifest.Platform != ExpectedPlatform) return EManifestVerify::WrongPlatform;

	const TSharedPtr<FJsonObject>* Files = nullptr;
	const TArray<FString> Names = FileNames(ExpectedPlatform);
	if (Names.Num() != FileCount || !Parsed->TryGetObjectField(TEXT("files"), Files) || !Files || !Files->IsValid()
		|| (*Files)->Values.Num() != FileCount)
	{
		return EManifestVerify::BadFiles;
	}
	for (int32 Index = 0; Index < FileCount; ++Index)
	{
		const TSharedPtr<FJsonObject>* Entry = nullptr;
		double Size = 0;
		FManifestFile File;
		File.Name = Names[Index];
		// Looked up by the compiled name, so a fifth or renamed entry cannot
		// stand in: with exactly four values, all four lookups must hit.
		if (!(*Files)->TryGetObjectField(File.Name, Entry) || !Entry || !Entry->IsValid()
			|| !(*Entry)->TryGetNumberField(TEXT("sizeBytes"), Size)
			|| !(*Entry)->TryGetStringField(TEXT("sha256"), File.Sha256)
			|| Size < 1 || Size > double(MaxFileBytes(Index)) || Size != FMath::FloorToDouble(Size)
			|| !IsLowerHex(File.Sha256, 64))
		{
			return EManifestVerify::BadFiles;
		}
		File.SizeBytes = int64(Size);
		Manifest.Files.Add(MoveTemp(File));
	}
	Manifest.TokenSha256 = Sha256Hex(Token);
	Out = MoveTemp(Manifest);
	return EManifestVerify::Ok;
}

#if WITH_DEV_AUTOMATION_TESTS
void SetKeysForTest(TOptional<TArray<FTestKey>> Keys) { KeyOverride() = MoveTemp(Keys); }
#endif
}
