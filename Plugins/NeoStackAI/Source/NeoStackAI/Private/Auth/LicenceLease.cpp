// Copyright 2026 Betide Studio. All Rights Reserved.

#include "Auth/LicenceLease.h"

#include "Auth/SignedToken.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "NeoStackAIModule.h"
#include "NeoStackAuth.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

// OpenSSL's `typedef struct ui_st UI` collides with UE's `namespace UI`
// (ObjectMacros.h); same rename shim as NeoStackAuthCrypto.cpp.
#define UI UI_ST
THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END
#undef UI

namespace NeoStackLicenceLease
{
namespace
{
	// Ed25519 public keys used to verify licence leases, keyed by kid. Unknown kids fall back to every compiled key.
	struct FLeasePublicKey
	{
		const TCHAR* Kid;
		uint8 Bytes[32];
	};
	constexpr FLeasePublicKey CompiledKeys[] = {
		{ TEXT("205b2384e88a"), {
			0x6b, 0xc1, 0x8d, 0xe4, 0x0e, 0xa7, 0x9b, 0x74,
			0x12, 0x7e, 0xe9, 0x68, 0xdb, 0x0d, 0x29, 0xd2,
			0x82, 0x18, 0xa9, 0x49, 0x73, 0x36, 0xaf, 0xb3,
			0xfc, 0x89, 0xea, 0x4e, 0x21, 0x74, 0x48, 0x4e,
		} },
	};
	constexpr int32 MaxPayloadBytes = 4096;

#if WITH_DEV_AUTOMATION_TESTS
	TOptional<TArray<uint8>>& PublicKeyOverride() { static TOptional<TArray<uint8>> Key; return Key; }
	TOptional<FString>& StoreDirOverride() { static TOptional<FString> Dir; return Dir; }
	TOptional<FString>& ClientKeyOverride() { static TOptional<FString> Key; return Key; }
#endif

	FString StoreDir()
	{
#if WITH_DEV_AUTOMATION_TESTS
		if (StoreDirOverride().IsSet()) return StoreDirOverride().GetValue();
#endif
		return FPaths::Combine(FPlatformProcess::UserSettingsDir(), TEXT("NeoStack"));
	}

	FString StorePath(const TCHAR* Extension)
	{
		return FPaths::Combine(StoreDir(), FNeoStackAuthConfig::Resolve().CredentialStoreKey() + Extension);
	}

	bool AtomicSaveString(const FString& Text, const FString& Path)
	{
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
		const FString TempPath = Path + TEXT(".tmp");
		if (!FFileHelper::SaveStringToFile(Text, *TempPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			return false;
		}
		if (!IFileManager::Get().Move(*Path, *TempPath, /*Replace*/ true, /*EvenIfReadOnly*/ true))
		{
			IFileManager::Get().Delete(*TempPath, false, true, true);
			return false;
		}
		return true;
	}

	TSharedPtr<FJsonObject> ParseObject(const FString& Json)
	{
		TSharedPtr<FJsonObject> Parsed;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
		if (!FJsonSerializer::Deserialize(Reader, Parsed)) return nullptr;
		return Parsed;
	}

	FString Serialize(const TSharedRef<FJsonObject>& Object)
	{
		FString Out;
		const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
			TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
		FJsonSerializer::Serialize(Object, Writer);
		return Out;
	}

	bool VerifySignature(const TArray<uint8>& Payload, const TArray<uint8>& Signature, const uint8* PublicKey)
	{
		return NeoStackSignedToken::Verify(Payload, Signature, PublicKey);
	}

	bool VerifyWithAnyKey(const FString& Kid, const TArray<uint8>& Payload, const TArray<uint8>& Signature)
	{
#if WITH_DEV_AUTOMATION_TESTS
		if (PublicKeyOverride().IsSet())
		{
			const TArray<uint8>& Key = PublicKeyOverride().GetValue();
			return Key.Num() == 32 && VerifySignature(Payload, Signature, Key.GetData());
		}
#endif
		// Prefer the key the token names; fall back to trying every compiled
		// key so a lease signed before a rotation still verifies.
		for (const FLeasePublicKey& Key : CompiledKeys)
		{
			if (Kid == Key.Kid && VerifySignature(Payload, Signature, Key.Bytes)) return true;
		}
		for (const FLeasePublicKey& Key : CompiledKeys)
		{
			if (Kid != Key.Kid && VerifySignature(Payload, Signature, Key.Bytes)) return true;
		}
		return false;
	}
}

const TCHAR* LeaseVerifyName(ELeaseVerify Verify)
{
	switch (Verify)
	{
	case ELeaseVerify::Ok: return TEXT("ok");
	case ELeaseVerify::Malformed: return TEXT("malformed");
	case ELeaseVerify::BadSignature: return TEXT("bad_signature");
	case ELeaseVerify::Expired: return TEXT("expired");
	case ELeaseVerify::WrongKey: return TEXT("wrong_key");
	case ELeaseVerify::WrongSubject: return TEXT("wrong_subject");
	case ELeaseVerify::UnsupportedVersion: return TEXT("version");
	}
	return TEXT("unknown");
}

bool Base64UrlDecode(const FString& In, TArray<uint8>& Out)
{
	return NeoStackSignedToken::Base64UrlDecode(In, Out);
}

ELeaseVerify VerifyToken(const FString& Token, const FString& ExpectedClientKey,
	const FString& ExpectedSub, int64 NowSeconds, FLicenceLease& Out)
{
	Out = FLicenceLease();
	TArray<uint8> Payload, Signature;
	if (!NeoStackSignedToken::Split(Token, MaxPayloadBytes, Payload, Signature))
	{
		return ELeaseVerify::Malformed;
	}
	const TSharedPtr<FJsonObject> Parsed = NeoStackSignedToken::ParsePayload(Payload);
	if (!Parsed.IsValid()) return ELeaseVerify::Malformed;

	FLicenceLease Lease;
	double Version = 0, Iat = 0, Exp = 0;
	if (!Parsed->TryGetNumberField(TEXT("v"), Version) || !Parsed->TryGetStringField(TEXT("sub"), Lease.Sub)
		|| !Parsed->TryGetStringField(TEXT("key"), Lease.Key) || !Parsed->TryGetStringField(TEXT("kind"), Lease.Kind)
		|| !Parsed->TryGetNumberField(TEXT("iat"), Iat) || !Parsed->TryGetNumberField(TEXT("exp"), Exp)
		|| Lease.Sub.IsEmpty() || Lease.Key.IsEmpty()
		|| (Lease.Kind != TEXT("lifetime") && Lease.Kind != TEXT("subscription")))
	{
		return ELeaseVerify::Malformed;
	}
	Parsed->TryGetStringField(TEXT("product"), Lease.Product);
	Parsed->TryGetStringField(TEXT("kid"), Lease.Kid);
	Lease.Version = int32(Version);
	Lease.IssuedAt = int64(Iat);
	Lease.ExpiresAt = int64(Exp);
	if (Lease.Version != 1) return ELeaseVerify::UnsupportedVersion;
	if (Lease.Key != ExpectedClientKey) return ELeaseVerify::WrongKey;
	if (!ExpectedSub.IsEmpty() && Lease.Sub != ExpectedSub) return ELeaseVerify::WrongSubject;
	if (!VerifyWithAnyKey(Lease.Kid, Payload, Signature)) return ELeaseVerify::BadSignature;
	if (Lease.ExpiresAt + LeaseSkewSeconds <= NowSeconds) { Out = Lease; return ELeaseVerify::Expired; }
	Out = Lease;
	return ELeaseVerify::Ok;
}

FString ClientKey()
{
#if WITH_DEV_AUTOMATION_TESTS
	if (ClientKeyOverride().IsSet()) return ClientKeyOverride().GetValue();
#endif
	static FString Cached;
	if (!Cached.IsEmpty()) return Cached;
	const FString Material = FNeoStackAuthConfig::Resolve().CredentialStoreKey() + TEXT("\n") + FPlatformMisc::GetLoginId();
	const FTCHARToUTF8 Utf8(*Material);
	uint8 Digest[SHA256_DIGEST_LENGTH];
	SHA256(reinterpret_cast<const unsigned char*>(Utf8.Get()), Utf8.Length(), Digest);
	FString Hex;
	Hex.Reserve(SHA256_DIGEST_LENGTH * 2);
	for (const uint8 Byte : Digest) Hex += FString::Printf(TEXT("%02x"), Byte);
	Cached = Hex;
	return Cached;
}

bool SaveLease(const FString& Token)
{
	const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetNumberField(TEXT("v"), 1);
	Root->SetStringField(TEXT("token"), Token);
	Root->SetNumberField(TEXT("savedAt"), double(FDateTime::UtcNow().ToUnixTimestamp()));
	const bool bSaved = AtomicSaveString(Serialize(Root), StorePath(TEXT(".lease")));
	if (!bSaved)
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("[NSAI] Could not save the licence lease to %s"), *StorePath(TEXT(".lease")));
	}
	return bSaved;
}

bool LoadLease(FString& OutToken)
{
	OutToken.Reset();
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *StorePath(TEXT(".lease"))) || Text.Len() > MaxPayloadBytes * 3)
	{
		return false;
	}
	const TSharedPtr<FJsonObject> Root = ParseObject(Text);
	return Root.IsValid() && Root->TryGetStringField(TEXT("token"), OutToken) && !OutToken.IsEmpty();
}

void DeleteLease()
{
	IFileManager::Get().Delete(*StorePath(TEXT(".lease")), false, true, true);
}

bool LoadGrace(FGraceRecord& Out)
{
	Out = FGraceRecord();
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *StorePath(TEXT(".grace"))) || Text.Len() > 1024) return false;
	const TSharedPtr<FJsonObject> Root = ParseObject(Text);
	if (!Root.IsValid()) return false;
	double Started = 0, Ended = 0;
	if (!Root->TryGetNumberField(TEXT("startedAt"), Started) || Started <= 0) return false;
	Root->TryGetNumberField(TEXT("endedAt"), Ended);
	Out.StartedAt = int64(Started);
	Out.EndedAt = int64(Ended);
	return true;
}

bool SaveGrace(const FGraceRecord& Record)
{
	const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetNumberField(TEXT("v"), 1);
	Root->SetNumberField(TEXT("startedAt"), double(Record.StartedAt));
	if (Record.EndedAt > 0) Root->SetNumberField(TEXT("endedAt"), double(Record.EndedAt));
	else Root->SetField(TEXT("endedAt"), MakeShared<FJsonValueNull>());
	return AtomicSaveString(Serialize(Root), StorePath(TEXT(".grace")));
}

void DeleteGrace()
{
	IFileManager::Get().Delete(*StorePath(TEXT(".grace")), false, true, true);
}

#if WITH_DEV_AUTOMATION_TESTS
void SetPublicKeyForTest(TOptional<TArray<uint8>> Key) { PublicKeyOverride() = MoveTemp(Key); }
void SetStoreDirForTest(TOptional<FString> Dir) { StoreDirOverride() = MoveTemp(Dir); }
void SetClientKeyForTest(TOptional<FString> Key) { ClientKeyOverride() = MoveTemp(Key); }
#endif
}
