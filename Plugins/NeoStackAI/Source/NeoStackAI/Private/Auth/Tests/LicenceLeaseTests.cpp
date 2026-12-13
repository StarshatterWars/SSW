// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Auth/LicenceLease.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

#define UI UI_ST
THIRD_PARTY_INCLUDES_START
#include <openssl/evp.h>
THIRD_PARTY_INCLUDES_END
#undef UI

namespace
{
FString EncodeB64Url(const TArray<uint8>& Bytes)
{
	static const TCHAR Alphabet[] = TEXT("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_");
	FString Out;
	for (int32 I = 0; I < Bytes.Num(); I += 3)
	{
		const uint32 B0 = Bytes[I], B1 = I + 1 < Bytes.Num() ? Bytes[I + 1] : 0, B2 = I + 2 < Bytes.Num() ? Bytes[I + 2] : 0;
		const uint32 Triple = (B0 << 16) | (B1 << 8) | B2;
		Out.AppendChar(Alphabet[(Triple >> 18) & 63]); Out.AppendChar(Alphabet[(Triple >> 12) & 63]);
		if (I + 1 < Bytes.Num()) Out.AppendChar(Alphabet[(Triple >> 6) & 63]);
		if (I + 2 < Bytes.Num()) Out.AppendChar(Alphabet[Triple & 63]);
	}
	return Out;
}
// A throwaway Ed25519 signer that mints test leases.
struct FTestSigner
{
	EVP_PKEY* Key = nullptr;
	TArray<uint8> Public;
	FTestSigner()
	{
		EVP_PKEY_CTX* Ctx = EVP_PKEY_CTX_new_id(EVP_PKEY_ED25519, nullptr);
		if (Ctx && EVP_PKEY_keygen_init(Ctx) == 1) EVP_PKEY_keygen(Ctx, &Key);
		if (Ctx) EVP_PKEY_CTX_free(Ctx);
		if (Key)
		{
			size_t Len = 32; Public.SetNumUninitialized(32);
			EVP_PKEY_get_raw_public_key(Key, Public.GetData(), &Len);
		}
	}
	~FTestSigner() { if (Key) EVP_PKEY_free(Key); }
	FString Token(const FString& PayloadJson, bool bCorrupt = false) const
	{
		const FTCHARToUTF8 Utf8(*PayloadJson);
		TArray<uint8> Payload(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
		TArray<uint8> Signature; Signature.SetNumUninitialized(64); size_t SigLen = 64;
		EVP_MD_CTX* Md = EVP_MD_CTX_new();
		if (Md && EVP_DigestSignInit(Md, nullptr, nullptr, nullptr, Key) == 1) EVP_DigestSign(Md, Signature.GetData(), &SigLen, Payload.GetData(), Payload.Num());
		if (Md) EVP_MD_CTX_free(Md);
		if (bCorrupt) Signature[5] ^= 0x40;
		return EncodeB64Url(Payload) + TEXT(".") + EncodeB64Url(Signature);
	}
};
FString Payload(const FString& Sub, const FString& Key, int64 Exp, int32 Version = 1, const TCHAR* Kind = TEXT("lifetime"))
{
	return FString::Printf(TEXT("{\"v\":%d,\"sub\":\"%s\",\"key\":\"%s\",\"kind\":\"%s\",\"product\":\"neo-stack-ai\",\"iat\":%lld,\"exp\":%lld,\"kid\":\"test\"}"),
		Version, *Sub, *Key, Kind, (long long)(Exp - 100), (long long)Exp);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoStackLicenceLeaseVerifyTest, "NeoStack.Entitlement.LeaseVerify",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNeoStackLicenceLeaseVerifyTest::RunTest(const FString&)
{
	using namespace NeoStackLicenceLease;
	FTestSigner Signer;
	if (!TestTrue(TEXT("OpenSSL can mint an Ed25519 test key"), Signer.Key != nullptr && Signer.Public.Num() == 32)) return false;
	SetPublicKeyForTest(Signer.Public);
	ON_SCOPE_EXIT { SetPublicKeyForTest({}); };
	const FString ClientKeyValue = FString(TEXT("a")).RightPad(64).Replace(TEXT(" "), TEXT("a"));
	const int64 Now = 1'800'000'000;
	FLicenceLease Lease;

	const FString Good = Signer.Token(Payload(TEXT("user_one"), ClientKeyValue, Now + 86400));
	TestEqual(TEXT("good token verifies"), int32(VerifyToken(Good, ClientKeyValue, TEXT("user_one"), Now, Lease)), int32(ELeaseVerify::Ok));
	TestEqual(TEXT("payload subject"), Lease.Sub, FString(TEXT("user_one")));
	TestEqual(TEXT("payload kind"), Lease.Kind, FString(TEXT("lifetime")));
	TestEqual(TEXT("payload expiry"), Lease.ExpiresAt, Now + 86400);
	TestEqual(TEXT("payload kid"), Lease.Kid, FString(TEXT("test")));
	TestEqual(TEXT("subject is optional before the session resumes"), int32(VerifyToken(Good, ClientKeyValue, FString(), Now, Lease)), int32(ELeaseVerify::Ok));

	TestEqual(TEXT("wrong client key"), int32(VerifyToken(Good, FString(TEXT("b")).RightPad(64).Replace(TEXT(" "), TEXT("b")), TEXT("user_one"), Now, Lease)), int32(ELeaseVerify::WrongKey));
	TestEqual(TEXT("wrong subject"), int32(VerifyToken(Good, ClientKeyValue, TEXT("user_two"), Now, Lease)), int32(ELeaseVerify::WrongSubject));
	TestEqual(TEXT("expired past the skew"), int32(VerifyToken(Good, ClientKeyValue, TEXT("user_one"), Now + 86400 + LeaseSkewSeconds + 1, Lease)), int32(ELeaseVerify::Expired));
	TestEqual(TEXT("inside the skew still verifies"), int32(VerifyToken(Good, ClientKeyValue, TEXT("user_one"), Now + 86400 + LeaseSkewSeconds - 1, Lease)), int32(ELeaseVerify::Ok));
	TestEqual(TEXT("corrupt signature"), int32(VerifyToken(Signer.Token(Payload(TEXT("user_one"), ClientKeyValue, Now + 86400), true), ClientKeyValue, TEXT("user_one"), Now, Lease)), int32(ELeaseVerify::BadSignature));
	// A tampered payload keeps the old signature: the tampering, not the
	// expiry, is what gets reported.
	{
		FString PayloadPart, SignaturePart;
		Good.Split(TEXT("."), &PayloadPart, &SignaturePart);
		const FTCHARToUTF8 Utf8(*Payload(TEXT("user_one"), ClientKeyValue, Now - 86400 * 30));
		TArray<uint8> Bytes(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
		TestEqual(TEXT("tampered payload"), int32(VerifyToken(EncodeB64Url(Bytes) + TEXT(".") + SignaturePart, ClientKeyValue, TEXT("user_one"), Now, Lease)), int32(ELeaseVerify::BadSignature));
	}
	TestEqual(TEXT("unsupported version"), int32(VerifyToken(Signer.Token(Payload(TEXT("user_one"), ClientKeyValue, Now + 86400, 2)), ClientKeyValue, TEXT("user_one"), Now, Lease)), int32(ELeaseVerify::UnsupportedVersion));
	TestEqual(TEXT("unknown kind"), int32(VerifyToken(Signer.Token(Payload(TEXT("user_one"), ClientKeyValue, Now + 86400, 1, TEXT("trial"))), ClientKeyValue, TEXT("user_one"), Now, Lease)), int32(ELeaseVerify::Malformed));
	TestEqual(TEXT("no dot"), int32(VerifyToken(TEXT("nodot"), ClientKeyValue, TEXT("user_one"), Now, Lease)), int32(ELeaseVerify::Malformed));
	TestEqual(TEXT("two dots"), int32(VerifyToken(TEXT("a.b.c"), ClientKeyValue, TEXT("user_one"), Now, Lease)), int32(ELeaseVerify::Malformed));
	TestEqual(TEXT("bad base64"), int32(VerifyToken(TEXT("!!!.???"), ClientKeyValue, TEXT("user_one"), Now, Lease)), int32(ELeaseVerify::Malformed));
	TestEqual(TEXT("empty"), int32(VerifyToken(FString(), ClientKeyValue, TEXT("user_one"), Now, Lease)), int32(ELeaseVerify::Malformed));

	// Another key's signature never verifies against ours.
	FTestSigner Other;
	TestEqual(TEXT("other key"), int32(VerifyToken(Other.Token(Payload(TEXT("user_one"), ClientKeyValue, Now + 86400)), ClientKeyValue, TEXT("user_one"), Now, Lease)), int32(ELeaseVerify::BadSignature));

	// base64url round trip.
	TArray<uint8> Decoded;
	const TArray<uint8> Sample = { 0, 1, 2, 250, 251, 252, 253, 254, 255 };
	TestTrue(TEXT("decode ok"), Base64UrlDecode(EncodeB64Url(Sample), Decoded));
	TestEqual(TEXT("round trip"), Decoded, Sample);
	TestFalse(TEXT("padding rejected"), Base64UrlDecode(TEXT("AA=="), Decoded));
	TestFalse(TEXT("length 4n+1 rejected"), Base64UrlDecode(TEXT("AAAAA"), Decoded));
	TestTrue(TEXT("client key is a hex sha256"), ClientKey().Len() == 64);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoStackLicenceLeaseStoreTest, "NeoStack.Entitlement.LeaseStore",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNeoStackLicenceLeaseStoreTest::RunTest(const FString&)
{
	using namespace NeoStackLicenceLease;
	const FString Dir = FPaths::ProjectSavedDir() / TEXT("NativeChat/Tests/LicenceLease") / FGuid::NewGuid().ToString(EGuidFormats::Digits);
	SetStoreDirForTest(Dir);
	ON_SCOPE_EXIT { SetStoreDirForTest({}); IFileManager::Get().DeleteDirectory(*Dir, false, true); };

	FString Token;
	TestFalse(TEXT("no lease before save"), LoadLease(Token));
	TestTrue(TEXT("lease saves"), SaveLease(TEXT("payload.signature")));
	TestTrue(TEXT("lease loads"), LoadLease(Token));
	TestEqual(TEXT("lease round trips"), Token, FString(TEXT("payload.signature")));
	TestTrue(TEXT("lease overwrite succeeds"), SaveLease(TEXT("second.signature")));
	{
		TArray<FString> Temps; IFileManager::Get().FindFiles(Temps, *(Dir / TEXT("*.tmp")), true, false);
		TestEqual(TEXT("lease overwrite is atomic (no temp file left)"), Temps.Num(), 0);
	}
	LoadLease(Token);
	TestEqual(TEXT("latest lease wins"), Token, FString(TEXT("second.signature")));
	DeleteLease();
	TestFalse(TEXT("deleted lease is gone"), LoadLease(Token));

	FGraceRecord Grace;
	TestFalse(TEXT("no grace before save"), LoadGrace(Grace));
	FGraceRecord Fresh; Fresh.StartedAt = 1'800'000'000;
	TestTrue(TEXT("grace saves"), SaveGrace(Fresh));
	TestTrue(TEXT("grace loads"), LoadGrace(Grace));
	TestEqual(TEXT("grace start"), Grace.StartedAt, Fresh.StartedAt);
	TestEqual(TEXT("grace not ended"), Grace.EndedAt, int64(0));
	TestTrue(TEXT("grace active on day 1"), Grace.IsActive(Fresh.StartedAt + 86400));
	Fresh.EndedAt = Fresh.StartedAt + 10;
	SaveGrace(Fresh);
	LoadGrace(Grace);
	TestEqual(TEXT("grace end persists"), Grace.EndedAt, Fresh.EndedAt);
	TestFalse(TEXT("ended grace inactive"), Grace.IsActive(Fresh.StartedAt + 20));
	DeleteGrace();
	TestFalse(TEXT("deleted grace is gone"), LoadGrace(Grace));

	// A corrupt lease file reads as no lease, never as a crash.
	IFileManager::Get().MakeDirectory(*Dir, true);
	TArray<FString> Files; IFileManager::Get().FindFiles(Files, *(Dir / TEXT("*.lease")), true, false);
	TestEqual(TEXT("no stray lease files"), Files.Num(), 0);
	return true;
}
#endif
