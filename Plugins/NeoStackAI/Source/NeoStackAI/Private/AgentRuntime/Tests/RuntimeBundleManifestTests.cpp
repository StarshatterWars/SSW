// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "AgentRuntime/Tests/RuntimeBundleTestSupport.h"
#include "Misc/AutomationTest.h"

// The manifest is the whole trust boundary of a downloaded runtime: whatever
// passes here decides which bytes the editor later executes.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoStackRuntimeManifestVerifyTest, "NeoStack.Runtime.Bundle.ManifestVerify",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNeoStackRuntimeManifestVerifyTest::RunTest(const FString&)
{
	using namespace RuntimeBundleTestSupport;
	const FSigner Signer;
	const FScopedTrust Trust(Signer);
	const FString Version = TEXT("4.1.0");
	Bundle::FManifest Manifest;

	for (const TCHAR* Platform : { TEXT("Win64"), TEXT("Mac"), TEXT("Linux") })
	{
		const auto Files = MakeRuntimeFiles(Platform);
		const FString Token = Signer.Token(SpecFor(Signer, Platform, Version, Files).Json());
		if (!TestTrue(FString::Printf(TEXT("A %s manifest verifies"), Platform),
			Bundle::VerifyManifestToken(Token, Version, Platform, Manifest) == Bundle::EManifestVerify::Ok))
		{
			return false;
		}
		const TArray<FString> Names = Bundle::FileNames(Platform);
		TestEqual(TEXT("Exactly four files"), Manifest.Files.Num(), Bundle::FileCount);
		for (int32 Index = 0; Index < Manifest.Files.Num(); ++Index)
		{
			TestEqual(TEXT("Files come back in the compiled order"), Manifest.Files[Index].Name, Names[Index]);
			TestEqual(TEXT("Size is the signed size"), Manifest.Files[Index].SizeBytes, int64(Files.FindChecked(Names[Index]).Num()));
			TestEqual(TEXT("Hash is the signed hash"), Manifest.Files[Index].Sha256, Sha256Hex(Files.FindChecked(Names[Index])));
		}
		TestEqual(TEXT("The short id is the token's own digest"), Manifest.ShortId(), Sha256Hex(Utf8Bytes(Token)).Left(12));
		TestEqual(TEXT("Key id is reported"), Manifest.Kid, Signer.Kid);
	}
	TestTrue(TEXT("Only Windows names carry an extension"),
		Bundle::FileNames(TEXT("Win64"))[0] == TEXT("neostack-agent-hostd.exe") && Bundle::FileNames(TEXT("Linux"))[0] == TEXT("neostack-agent-hostd")
		&& Bundle::FileNames(TEXT("Mac")) == Bundle::FileNames(TEXT("Linux")) && Bundle::FileNames(TEXT("PS5")).IsEmpty());

	const auto Files = MakeRuntimeFiles(TEXT("Win64"));
	const FPayloadSpec Good = SpecFor(Signer, TEXT("Win64"), Version, Files);
	auto Verify = [&](const FString& Token, const TCHAR* AsVersion = TEXT("4.1.0"), const TCHAR* AsPlatform = TEXT("Win64"))
	{
		return Bundle::VerifyManifestToken(Token, AsVersion, AsPlatform, Manifest);
	};

	// Authentication.
	TestTrue(TEXT("A corrupted signature is refused"), Verify(Signer.Token(Good.Json(), true)) == Bundle::EManifestVerify::BadSignature);
	{
		const FSigner Stranger(TEXT("testkey00001"));
		TestTrue(TEXT("Another key under a trusted kid is refused"), Verify(Stranger.Token(Good.Json())) == Bundle::EManifestVerify::BadSignature);
		FPayloadSpec Unknown = Good;
		Unknown.Kid = TEXT("ffffffffffff");
		TestTrue(TEXT("An unknown kid is refused, not guessed at"), Verify(Signer.Token(Unknown.Json())) == Bundle::EManifestVerify::UnknownKey);
	}
	{
		// The same payload re-encoded with one field edited, under the original signature.
		FString PayloadPart, SignaturePart;
		Signer.Token(Good.Json()).Split(TEXT("."), &PayloadPart, &SignaturePart);
		FPayloadSpec Edited = Good;
		Edited.Version = TEXT("9.9.9");
		const FString Forged = EncodeB64Url(Utf8Bytes(Edited.Json())) + TEXT(".") + SignaturePart;
		TestTrue(TEXT("An edited payload under the old signature is refused"), Verify(Forged, TEXT("9.9.9")) == Bundle::EManifestVerify::BadSignature);
	}
	{
		Bundle::SetKeysForTest({});
		TestTrue(TEXT("A test key means nothing to the compiled table"), Verify(Signer.Token(Good.Json())) == Bundle::EManifestVerify::UnknownKey);
		Bundle::SetKeysForTest(TArray<Bundle::FTestKey>{ Signer.PublicKey() });
	}

	// Meaning: only after the signature holds.
	TestTrue(TEXT("A manifest for another version is not this one: no downgrade by replay"), Verify(Signer.Token(Good.Json()), TEXT("4.0.9")) == Bundle::EManifestVerify::WrongVersion);
	TestTrue(TEXT("A manifest for another platform is not this one"), Verify(Signer.Token(Good.Json()), TEXT("4.1.0"), TEXT("Mac")) == Bundle::EManifestVerify::WrongPlatform);
	{
		FPayloadSpec Schema = Good;
		Schema.Schema = TEXT("neostack.plugin-runtime.v2");
		TestTrue(TEXT("An unknown schema is refused"), Verify(Signer.Token(Schema.Json())) == Bundle::EManifestVerify::Schema);
	}

	// The file table.
	{
		FPayloadSpec Missing = Good;
		Missing.Files.RemoveAt(3);
		TestTrue(TEXT("A missing file is refused"), Verify(Signer.Token(Missing.Json())) == Bundle::EManifestVerify::BadFiles);
		FPayloadSpec Extra = Good;
		Extra.Files.Emplace(TEXT("payload.exe"), 10, FString::ChrN(64, TEXT('0')));
		TestTrue(TEXT("A fifth file is refused"), Verify(Signer.Token(Extra.Json())) == Bundle::EManifestVerify::BadFiles);
		FPayloadSpec Renamed = Good;
		Renamed.Files[1].Get<0>() = TEXT("../../neostack-bridge.exe");
		TestTrue(TEXT("A name outside the compiled list is refused"), Verify(Signer.Token(Renamed.Json())) == Bundle::EManifestVerify::BadFiles);
		FPayloadSpec OtherPlatformNames = Good;
		OtherPlatformNames.Files[0].Get<0>() = TEXT("neostack-agent-hostd");
		TestTrue(TEXT("Another platform's file name is refused"), Verify(Signer.Token(OtherPlatformNames.Json())) == Bundle::EManifestVerify::BadFiles);
		FPayloadSpec Huge = Good;
		Huge.Files[0].Get<1>() = Bundle::MaxFileBytes(0) + 1;
		TestTrue(TEXT("A file past the size limit is refused"), Verify(Signer.Token(Huge.Json())) == Bundle::EManifestVerify::BadFiles);
		FPayloadSpec HugeJson = Good;
		HugeJson.Files[2].Get<1>() = Bundle::MaxFileBytes(2) + 1;
		TestTrue(TEXT("The catalog has its own, smaller limit"), Verify(Signer.Token(HugeJson.Json())) == Bundle::EManifestVerify::BadFiles);
		FPayloadSpec Empty = Good;
		Empty.Files[1].Get<1>() = 0;
		TestTrue(TEXT("An empty file is refused"), Verify(Signer.Token(Empty.Json())) == Bundle::EManifestVerify::BadFiles);
		FPayloadSpec Upper = Good;
		Upper.Files[1].Get<2>() = Upper.Files[1].Get<2>().ToUpper();
		TestTrue(TEXT("A hash that is not lowercase hex is refused"), Verify(Signer.Token(Upper.Json())) == Bundle::EManifestVerify::BadFiles);
		FPayloadSpec Short = Good;
		Short.Files[1].Get<2>() = TEXT("abc");
		TestTrue(TEXT("A short hash is refused"), Verify(Signer.Token(Short.Json())) == Bundle::EManifestVerify::BadFiles);
	}

	// Shape, before any key is consulted.
	for (const FString& Token : { FString(), FString(TEXT("abc")), FString(TEXT("a.b.c")), FString(TEXT("!!!.AAAA")),
		Signer.Token(TEXT("not json")), Signer.Token(TEXT("[1,2]")), Signer.Token(TEXT("{\"schema\":\"x\"}")),
		FString::ChrN(Bundle::MaxTokenChars + 1, TEXT('A')) + TEXT(".AAAA") })
	{
		TestTrue(TEXT("A malformed token is refused"), Verify(Token) == Bundle::EManifestVerify::Malformed);
	}
	TestTrue(TEXT("A refusal leaves no half-read manifest behind"), Manifest.Files.IsEmpty() && Manifest.TokenSha256.IsEmpty());
	return true;
}
#endif
