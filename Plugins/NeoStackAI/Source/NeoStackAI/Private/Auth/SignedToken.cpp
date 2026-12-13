// Copyright 2026 Betide Studio. All Rights Reserved.

#include "Auth/SignedToken.h"

#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

// OpenSSL's `typedef struct ui_st UI` collides with UE's `namespace UI`
// (ObjectMacros.h); same rename shim as NeoStackAuthCrypto.cpp.
#define UI UI_ST
THIRD_PARTY_INCLUDES_START
#include <openssl/evp.h>
THIRD_PARTY_INCLUDES_END
#undef UI

namespace NeoStackSignedToken
{
bool Base64UrlDecode(const FString& In, TArray<uint8>& Out)
{
	Out.Reset();
	if (In.IsEmpty() || In.Len() % 4 == 1) return false;
	auto Value = [](TCHAR C) -> int32
	{
		if (C >= 'A' && C <= 'Z') return C - 'A';
		if (C >= 'a' && C <= 'z') return C - 'a' + 26;
		if (C >= '0' && C <= '9') return C - '0' + 52;
		if (C == '-') return 62;
		if (C == '_') return 63;
		return -1;
	};
	uint32 Buffer = 0;
	int32 Bits = 0;
	Out.Reserve((In.Len() * 3) / 4 + 1);
	for (const TCHAR C : In)
	{
		const int32 V = Value(C);
		if (V < 0) { Out.Reset(); return false; }
		Buffer = (Buffer << 6) | uint32(V);
		Bits += 6;
		if (Bits >= 8)
		{
			Bits -= 8;
			Out.Add(uint8((Buffer >> Bits) & 0xFF));
		}
	}
	return true;
}

bool Split(const FString& Token, int32 MaxPayloadBytes, TArray<uint8>& OutPayload, TArray<uint8>& OutSignature)
{
	OutPayload.Reset();
	OutSignature.Reset();
	FString PayloadText, SignatureText;
	// Base64 grows a payload by a third; anything past that bound is not a
	// token, and must not be decoded just to find that out.
	if (MaxPayloadBytes <= 0 || !Token.Split(TEXT("."), &PayloadText, &SignatureText)
		|| PayloadText.IsEmpty() || SignatureText.IsEmpty() || SignatureText.Contains(TEXT("."))
		|| PayloadText.Len() > MaxPayloadBytes * 2 || SignatureText.Len() > SignatureBytes * 2)
	{
		return false;
	}
	if (!Base64UrlDecode(PayloadText, OutPayload) || !Base64UrlDecode(SignatureText, OutSignature)
		|| OutPayload.Num() == 0 || OutPayload.Num() > MaxPayloadBytes || OutSignature.Num() != SignatureBytes)
	{
		OutPayload.Reset();
		OutSignature.Reset();
		return false;
	}
	return true;
}

bool Verify(const TArray<uint8>& Payload, const TArray<uint8>& Signature, const uint8* PublicKey)
{
	if (!PublicKey || Signature.Num() != SignatureBytes) return false;
	EVP_PKEY* Key = EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519, nullptr, PublicKey, PublicKeyBytes);
	if (!Key) return false;
	EVP_MD_CTX* Ctx = EVP_MD_CTX_new();
	bool bOk = false;
	if (Ctx && EVP_DigestVerifyInit(Ctx, nullptr, nullptr, nullptr, Key) == 1)
	{
		bOk = EVP_DigestVerify(Ctx, Signature.GetData(), Signature.Num(), Payload.GetData(), Payload.Num()) == 1;
	}
	if (Ctx) EVP_MD_CTX_free(Ctx);
	EVP_PKEY_free(Key);
	return bOk;
}

TSharedPtr<FJsonObject> ParsePayload(const TArray<uint8>& Payload)
{
	const FUTF8ToTCHAR Converted(reinterpret_cast<const ANSICHAR*>(Payload.GetData()), Payload.Num());
	const FString Json(Converted.Length(), Converted.Get());
	TSharedPtr<FJsonObject> Parsed;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
	if (!FJsonSerializer::Deserialize(Reader, Parsed)) return nullptr;
	return Parsed;
}
}
