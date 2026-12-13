// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"

// The signed manifest of a downloadable runtime (docs/runtime-install.md).
//
// A Fab source install ships no executables, so the agent host and the bridge
// are downloaded on first run. The gateway that serves them is not trusted:
// the manifest is signed in CI with a dedicated Ed25519 key whose public half
// is compiled in here, and it binds the plugin version, the platform, and the
// size and SHA-256 of each of exactly four files. Pure: no I/O, any thread.
namespace NeoStackRuntimeBundle
{
constexpr int32 FileCount = 4;
/** The gateway stores nothing larger, and neither does an install directory. */
constexpr int32 MaxTokenChars = 16 * 1024;

enum class EManifestVerify : uint8
{
	Ok,
	Malformed,
	UnknownKey,
	BadSignature,
	Schema,
	WrongVersion,
	WrongPlatform,
	BadFiles,
};
const TCHAR* ManifestVerifyName(EManifestVerify Verify);

struct FManifestFile
{
	FString Name;
	int64 SizeBytes = 0;
	/** Lowercase hex. */
	FString Sha256;
};

struct FManifest
{
	FString Kid;
	FString PluginVersion;
	FString Platform;
	FString GitSha;
	/** Whether CI verified an Authenticode signature. Informational. */
	bool bSigned = false;
	/** Always FileCount entries, in FileNames() order. */
	TArray<FManifestFile> Files;
	/** Lowercase hex SHA-256 of the token text; its first 12 characters name
	 *  the install directory and pin file requests (`?m=`). */
	FString TokenSha256;

	int64 TotalBytes() const;
	FString ShortId() const { return TokenSha256.Left(12); }
};

/** "Win64", "Mac" or "Linux" for this build; empty on anything else. */
const TCHAR* CurrentPlatform();

/**
 * The only file names a runtime may hold, per platform: agent host, bridge,
 * bridge catalog, host identity. A manifest must list exactly these, and no
 * name from a manifest or a server is ever turned into a path.
 */
TArray<FString> FileNames(const FString& Platform);

/** Upper bound for the file at Index in FileNames() order. */
int64 MaxFileBytes(int32 Index);

/**
 * Verify a manifest token for this plugin version and platform. Checks run
 * shape, then key and signature, then meaning, so a token is never
 * interpreted before it is authenticated. Version and platform must match
 * exactly: an old, validly signed manifest is not a downgrade path.
 */
EManifestVerify VerifyManifestToken(const FString& Token, const FString& ExpectedVersion,
	const FString& ExpectedPlatform, FManifest& Out);

#if WITH_DEV_AUTOMATION_TESTS
struct FTestKey
{
	FString Kid;
	TArray<uint8> PublicKey;
};
/** Replace the compiled-in key table, or restore it (unset). */
void SetKeysForTest(TOptional<TArray<FTestKey>> Keys);
#endif
}
