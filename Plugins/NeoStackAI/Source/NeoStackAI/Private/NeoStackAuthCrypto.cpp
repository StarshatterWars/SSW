// Copyright 2026 Betide Studio. All Rights Reserved.

#include "NeoStackAuthCrypto.h"
#include "NeoStackAuth.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "NeoStackAIModule.h"

// OpenSSL's `typedef struct ui_st UI` collides with UE's `namespace UI`
// (ObjectMacros.h) — same rename shim the engine's SSL module uses.
#define UI UI_ST
THIRD_PARTY_INCLUDES_START
#include <openssl/rand.h>
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END
#undef UI

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <Windows.h>
#include <wincrypt.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

namespace
{
	FString CredentialFilePath()
	{
		// Legacy unscoped credentials are preserved, but not replayed against a
		// potentially different deployment. Switching requires one fresh sign-in.
		return FPaths::Combine(FPlatformProcess::UserSettingsDir(), TEXT("NeoStack"), FNeoStackAuthConfig::Resolve().CredentialStoreKey() + TEXT(".bin"));
	}

	// Write bytes to `<path>.tmp` then rename over the target so readers never
	// observe a partial file and a crash mid-write leaves the old blob intact.
	bool AtomicSaveArray(const TArray<uint8>& Bytes, const FString& Path)
	{
		const FString TempPath = Path + TEXT(".tmp");
		if (!FFileHelper::SaveArrayToFile(Bytes, *TempPath))
		{
			return false;
		}
		if (!IFileManager::Get().Move(*Path, *TempPath, /*Replace*/ true, /*EvenIfReadOnly*/ true))
		{
			IFileManager::Get().Delete(*TempPath, /*RequireExists*/ false, /*EvenReadOnly*/ true, /*Quiet*/ true);
			return false;
		}
		return true;
	}

	// Unpadded base64url (RFC 7636 wants no '=' padding).
	FString Base64UrlNoPad(const uint8* Bytes, int32 Num)
	{
		static const TCHAR Alphabet[] = TEXT("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_");
		FString Out;
		Out.Reserve(((Num + 2) / 3) * 4);
		for (int32 i = 0; i < Num; i += 3)
		{
			const uint32 B0 = Bytes[i];
			const uint32 B1 = (i + 1 < Num) ? Bytes[i + 1] : 0;
			const uint32 B2 = (i + 2 < Num) ? Bytes[i + 2] : 0;
			const uint32 Triple = (B0 << 16) | (B1 << 8) | B2;
			Out.AppendChar(Alphabet[(Triple >> 18) & 63]);
			Out.AppendChar(Alphabet[(Triple >> 12) & 63]);
			if (i + 1 < Num)
			{
				Out.AppendChar(Alphabet[(Triple >> 6) & 63]);
			}
			if (i + 2 < Num)
			{
				Out.AppendChar(Alphabet[Triple & 63]);
			}
		}
		return Out;
	}
}

namespace NeoStackAuthCrypto
{

FString RandomHex(int32 NumBytes)
{
	TArray<uint8> Buffer;
	Buffer.SetNumUninitialized(NumBytes);
	if (RAND_bytes(Buffer.GetData(), NumBytes) != 1)
	{
		// RAND_bytes failing means no usable entropy source — refuse to mint
		// weak PKCE secrets rather than continue.
		UE_LOG(LogNeoStackAI, Fatal, TEXT("OpenSSL RAND_bytes failed — cannot generate PKCE secrets"));
	}
	FString Out;
	Out.Reserve(NumBytes * 2);
	for (const uint8 Byte : Buffer)
	{
		Out += FString::Printf(TEXT("%02x"), Byte);
	}
	return Out;
}

FString ChallengeS256(const FString& Verifier)
{
	const FTCHARToUTF8 Utf8(*Verifier);
	uint8 Digest[SHA256_DIGEST_LENGTH];
	SHA256(reinterpret_cast<const unsigned char*>(Utf8.Get()), Utf8.Length(), Digest);
	return Base64UrlNoPad(Digest, SHA256_DIGEST_LENGTH);
}

#if PLATFORM_WINDOWS

bool SaveCredentialBlob(const FString& PlaintextJson)
{
	const FTCHARToUTF8 Utf8(*PlaintextJson);
	DATA_BLOB In;
	In.pbData = (BYTE*)Utf8.Get();
	In.cbData = Utf8.Length();
	DATA_BLOB Out;
	if (!CryptProtectData(&In, L"NeoStack credential", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &Out))
	{
		UE_LOG(LogNeoStackAI, Error, TEXT("[NSAI] DPAPI CryptProtectData failed (%u) — credential NOT persisted"), GetLastError());
		return false;
	}
	TArray<uint8> Encrypted(Out.pbData, Out.cbData);
	LocalFree(Out.pbData);
	const bool bSaved = AtomicSaveArray(Encrypted, CredentialFilePath());
	if (!bSaved)
	{
		UE_LOG(LogNeoStackAI, Error, TEXT("[NSAI] Failed to write credential file %s"), *CredentialFilePath());
	}
	return bSaved;
}

bool LoadCredentialBlob(FString& OutPlaintextJson)
{
	TArray<uint8> Encrypted;
	if (!FFileHelper::LoadFileToArray(Encrypted, *CredentialFilePath(), FILEREAD_Silent) || Encrypted.Num() == 0)
	{
		return false;
	}
	DATA_BLOB In;
	In.pbData = Encrypted.GetData();
	In.cbData = Encrypted.Num();
	DATA_BLOB Out;
	if (!CryptUnprotectData(&In, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &Out))
	{
		// Different user / corrupted blob — treat as signed out, drop the file.
		UE_LOG(LogNeoStackAI, Warning, TEXT("[NSAI] DPAPI CryptUnprotectData failed (%u) — discarding stored credential"), GetLastError());
		DeleteCredentialBlob();
		return false;
	}
	OutPlaintextJson = FString(FUTF8ToTCHAR(reinterpret_cast<const ANSICHAR*>(Out.pbData), Out.cbData));
	LocalFree(Out.pbData);
	return true;
}

#else

// Non-Windows: the credential blob is written to the per-user settings
// directory; OS keystore integration is not used on these platforms.
bool SaveCredentialBlob(const FString& PlaintextJson)
{
	UE_LOG(LogNeoStackAI, Warning, TEXT("[NSAI] Credential stored without OS encryption on this platform"));
	const FTCHARToUTF8 Utf8(*PlaintextJson);
	TArray<uint8> Bytes(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
	return AtomicSaveArray(Bytes, CredentialFilePath());
}

bool LoadCredentialBlob(FString& OutPlaintextJson)
{
	return FFileHelper::LoadFileToString(OutPlaintextJson, *CredentialFilePath());
}

#endif

void DeleteCredentialBlob()
{
	IFileManager::Get().Delete(*CredentialFilePath(), /*RequireExists*/ false, /*EvenReadOnly*/ true, /*Quiet*/ true);
}

} // namespace NeoStackAuthCrypto
