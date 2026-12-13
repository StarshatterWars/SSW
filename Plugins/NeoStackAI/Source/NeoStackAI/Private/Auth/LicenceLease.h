// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

// Licence leases and the first-launch grace record.
//
// The gateway signs a short-lived statement with every successful /api/access
// answer ("this install is licensed until X"); the plugin stores it beside the
// credential and honours it while the gateway is unreachable. Verification is
// Ed25519 against the compiled-in public key.
//
// Token = base64url(payload JSON) + "." + base64url(signature over those
// payload bytes). Checks run shape → binding (key, subject) → signature →
// expiry, so a tampered-but-expired token reports the tampering.
namespace NeoStackLicenceLease
{
	constexpr int32 GraceDays = 7;
	/** Clock-skew tolerance on `exp` (seconds). */
	constexpr int64 LeaseSkewSeconds = 300;

	struct FLicenceLease
	{
		int32 Version = 0;
		FString Sub;
		FString Key;
		FString Kind;     // "lifetime" | "subscription"
		FString Product;
		FString Kid;
		int64 IssuedAt = 0;
		int64 ExpiresAt = 0;
	};

	enum class ELeaseVerify : uint8
	{
		Ok,
		Malformed,
		BadSignature,
		Expired,
		WrongKey,
		WrongSubject,
		UnsupportedVersion,
	};
	const TCHAR* LeaseVerifyName(ELeaseVerify Verify);

	/**
	 * Verify a token. ExpectedSub may be empty (not yet known before the
	 * session resumed); ExpectedClientKey never is.
	 */
	ELeaseVerify VerifyToken(const FString& Token, const FString& ExpectedClientKey,
		const FString& ExpectedSub, int64 NowSeconds, FLicenceLease& Out);

	/**
	 * The install identity a lease is bound to: sha256 hex of the deployment
	 * credential key plus the OS login id. Stable per deployment × machine ×
	 * user; a lease file copied elsewhere fails WrongKey.
	 */
	FString ClientKey();

	/** `<UserSettingsDir>/NeoStack/<CredentialStoreKey>.lease`. */
	bool SaveLease(const FString& Token);
	bool LoadLease(FString& OutToken);
	void DeleteLease();

	/**
	 * First-launch grace: written once when a binary build starts with no
	 * lease; EndedAt is set by the first live verdict of either outcome and
	 * an ended grace is never reopened.
	 */
	struct FGraceRecord
	{
		int64 StartedAt = 0;
		int64 EndedAt = 0;
		bool IsActive(int64 NowSeconds) const
		{
			return StartedAt > 0 && EndedAt == 0 && NowSeconds < StartedAt + int64(GraceDays) * 24 * 60 * 60;
		}
		int64 EndsAt() const { return StartedAt + int64(GraceDays) * 24 * 60 * 60; }
	};
	bool LoadGrace(FGraceRecord& Out);
	bool SaveGrace(const FGraceRecord& Record);
	void DeleteGrace();

	/** Strict unpadded base64url decode; false on any stray character. */
	bool Base64UrlDecode(const FString& In, TArray<uint8>& Out);

#if WITH_DEV_AUTOMATION_TESTS
	/** Replace the compiled-in public key (32 raw bytes) or restore it (unset). */
	void SetPublicKeyForTest(TOptional<TArray<uint8>> Key);
	/** Redirect the lease/grace files (unset = production path). */
	void SetStoreDirForTest(TOptional<FString> Dir);
	/** Pin the install identity so tokens minted in a test verify. */
	void SetClientKeyForTest(TOptional<FString> Key);
#endif
}
