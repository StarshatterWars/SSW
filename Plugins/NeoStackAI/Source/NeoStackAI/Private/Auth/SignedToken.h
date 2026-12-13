// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

// Ed25519-signed tokens: base64url(payload) + "." + base64url(signature), the
// signature taken over the payload bytes exactly as sent. Two things use the
// shape, with different keys on purpose: licence leases (signed by the
// gateway) and runtime manifests (signed in CI). This is only the envelope;
// what a payload means, and which keys may sign it, belongs to each caller.
namespace NeoStackSignedToken
{
	constexpr int32 SignatureBytes = 64;
	constexpr int32 PublicKeyBytes = 32;

	/** Strict unpadded base64url decode; false on any stray character. */
	bool Base64UrlDecode(const FString& In, TArray<uint8>& Out);

	/**
	 * Split and decode a token. False unless it is exactly two non-empty
	 * base64url parts, a payload of 1..MaxPayloadBytes and a 64-byte signature.
	 * Nothing is verified here.
	 */
	bool Split(const FString& Token, int32 MaxPayloadBytes, TArray<uint8>& OutPayload, TArray<uint8>& OutSignature);

	/** Ed25519 verify of Signature over Payload with a raw 32-byte public key. */
	bool Verify(const TArray<uint8>& Payload, const TArray<uint8>& Signature, const uint8* PublicKey);

	/** Decode payload bytes as UTF-8 and parse a JSON object; null when either fails. */
	TSharedPtr<class FJsonObject> ParsePayload(const TArray<uint8>& Payload);
}
