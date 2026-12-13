// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

// PKCE primitives + at-rest credential storage for FNeoStackAuthManager.
// SaveCredentialBlob writes atomically (temp + rename) so a crash mid-write
// can never leave a truncated blob behind.
namespace NeoStackAuthCrypto
{
	// Crypto-quality random bytes, hex-encoded (2*NumBytes chars). 32 bytes →
	// 64 chars, inside the RFC 7636 43–128 verifier range.
	FString RandomHex(int32 NumBytes);

	// S256: base64url(sha256(ascii(verifier))), no padding (RFC 7636 §4.2).
	FString ChallengeS256(const FString& Verifier);

	// Persisted credential blob (refresh token + org + display profile),
	// encrypted with DPAPI (current user) on Windows. Lives under the per-user
	// settings dir so it survives engine/project switches. The blob is owned
	// solely by this plugin; no other application rotates its refresh token.
	bool SaveCredentialBlob(const FString& PlaintextJson);
	bool LoadCredentialBlob(FString& OutPlaintextJson);
	void DeleteCredentialBlob();
}
