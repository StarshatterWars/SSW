// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#if WITH_DEV_AUTOMATION_TESTS
#include "AgentRuntime/RuntimeBundle.h"
#include "AgentRuntime/RuntimeInstall.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

#define UI UI_ST
THIRD_PARTY_INCLUDES_START
#include <openssl/evp.h>
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END
#undef UI

// A signing key, a fake gateway and an isolated install root for the runtime
// bundle tests. Nothing here touches the network, the real install root or a
// real executable: the "executables" are a native magic number and some text,
// and the bridge probe is a flag.
namespace RuntimeBundleTestSupport
{
namespace Bundle = NeoStackRuntimeBundle;
namespace Install = NeoStackRuntimeInstall;

inline FString EncodeB64Url(const TArray<uint8>& Bytes)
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

inline TArray<uint8> Utf8Bytes(const FString& Text)
{
	const FTCHARToUTF8 Converted(*Text, Text.Len());
	TArray<uint8> Out;
	Out.Append(reinterpret_cast<const uint8*>(Converted.Get()), Converted.Length());
	return Out;
}

inline FString Sha256Hex(const TArray<uint8>& Data)
{
	uint8 Digest[SHA256_DIGEST_LENGTH];
	SHA256(Data.GetData(), Data.Num(), Digest);
	return BytesToHex(Digest, SHA256_DIGEST_LENGTH).ToLower();
}

/** A throwaway Ed25519 key that signs test manifests. */
struct FSigner
{
	EVP_PKEY* Key = nullptr;
	TArray<uint8> Public;
	FString Kid;

	explicit FSigner(const TCHAR* InKid = TEXT("testkey00001")) : Kid(InKid)
	{
		EVP_PKEY_CTX* Ctx = EVP_PKEY_CTX_new_id(EVP_PKEY_ED25519, nullptr);
		if (Ctx && EVP_PKEY_keygen_init(Ctx) == 1) EVP_PKEY_keygen(Ctx, &Key);
		if (Ctx) EVP_PKEY_CTX_free(Ctx);
		if (Key)
		{
			size_t Len = 32;
			Public.SetNumUninitialized(32);
			EVP_PKEY_get_raw_public_key(Key, Public.GetData(), &Len);
		}
	}
	~FSigner() { if (Key) EVP_PKEY_free(Key); }
	FSigner(const FSigner&) = delete;
	FSigner& operator=(const FSigner&) = delete;

	FString Token(const FString& PayloadJson, bool bCorruptSignature = false) const
	{
		const TArray<uint8> Payload = Utf8Bytes(PayloadJson);
		TArray<uint8> Signature;
		Signature.SetNumZeroed(64);
		size_t SigLen = 64;
		EVP_MD_CTX* Md = EVP_MD_CTX_new();
		if (Md && EVP_DigestSignInit(Md, nullptr, nullptr, nullptr, Key) == 1)
		{
			EVP_DigestSign(Md, Signature.GetData(), &SigLen, Payload.GetData(), Payload.Num());
		}
		if (Md) EVP_MD_CTX_free(Md);
		if (bCorruptSignature) Signature[5] ^= 0x40;
		return EncodeB64Url(Payload) + TEXT(".") + EncodeB64Url(Signature);
	}
	Bundle::FTestKey PublicKey() const { return { Kid, Public }; }
};

/** Installs a signer as the only trusted key for the scope's lifetime. */
struct FScopedTrust
{
	explicit FScopedTrust(const FSigner& Signer) { Bundle::SetKeysForTest(TArray<Bundle::FTestKey>{ Signer.PublicKey() }); }
	~FScopedTrust() { Bundle::SetKeysForTest({}); }
};

inline TArray<uint8> NativeMagic(const FString& Platform)
{
	if (Platform == TEXT("Win64")) return { 'M', 'Z' };
	if (Platform == TEXT("Linux")) return { 0x7f, 'E', 'L', 'F' };
	return { 0xcf, 0xfa, 0xed, 0xfe };
}

/** The four files of a consistent runtime, keyed by name. */
inline TMap<FString, TArray<uint8>> MakeRuntimeFiles(const FString& Platform, const FString& Flavour = TEXT("a"))
{
	const TArray<FString> Names = Bundle::FileNames(Platform);
	TMap<FString, TArray<uint8>> Files;
	TArray<uint8> Hostd = NativeMagic(Platform);
	Hostd.Append(Utf8Bytes(TEXT("fixture agent host, never executed: ") + Flavour));
	TArray<uint8> Bridge = NativeMagic(Platform);
	Bridge.Append(Utf8Bytes(TEXT("fixture bridge, never executed: ") + Flavour));
	Files.Add(Names[2], Utf8Bytes(FString::Printf(TEXT("{\"id\":\"neostack-connect\",\"executable\":\"%s\",\"sha256\":\"%s\"}\n"),
		*Names[1], *Sha256Hex(Bridge))));
	Files.Add(Names[3], Utf8Bytes(FString::Printf(TEXT("{\"id\":\"neostack-hostd\",\"executable\":\"%s\",\"identity\":\"sha256:%s\"}\n"),
		*Names[0], *Sha256Hex(Hostd))));
	Files.Add(Names[0], MoveTemp(Hostd));
	Files.Add(Names[1], MoveTemp(Bridge));
	return Files;
}

/** The signed payload for Files, with every field overridable by a test. */
struct FPayloadSpec
{
	FString Schema = TEXT("neostack.plugin-runtime.v1");
	FString Kid;
	FString Version = TEXT("4.1.0");
	FString Platform = TEXT("Win64");
	/** name → {size, sha}; filled from real files, then edited by a test. */
	TArray<TTuple<FString, int64, FString>> Files;

	FString Json() const
	{
		FString FileJson;
		for (const auto& File : Files)
		{
			if (!FileJson.IsEmpty()) FileJson += TEXT(",");
			FileJson += FString::Printf(TEXT("\"%s\":{\"sizeBytes\":%lld,\"sha256\":\"%s\"}"),
				*File.Get<0>(), (long long)File.Get<1>(), *File.Get<2>());
		}
		return FString::Printf(TEXT("{\"schema\":\"%s\",\"kid\":\"%s\",\"pluginVersion\":\"%s\",\"platform\":\"%s\",\"gitSha\":\"%s\",\"signed\":false,\"files\":{%s}}"),
			*Schema, *Kid, *Version, *Platform, *FString::ChrN(40, TEXT('a')), *FileJson);
	}
};

inline FPayloadSpec SpecFor(const FSigner& Signer, const FString& Platform, const FString& Version,
	const TMap<FString, TArray<uint8>>& Files)
{
	FPayloadSpec Spec;
	Spec.Kid = Signer.Kid;
	Spec.Version = Version;
	Spec.Platform = Platform;
	for (const FString& Name : Bundle::FileNames(Platform))
	{
		const TArray<uint8>& Data = Files.FindChecked(Name);
		Spec.Files.Emplace(Name, int64(Data.Num()), Sha256Hex(Data));
	}
	return Spec;
}

/**
 * An isolated install root plus a gateway that serves one runtime from
 * memory. Tests edit the public members to misbehave in one specific way.
 */
struct FFixture
{
	FString Base, Scratch;
	FSigner Signer;
	FScopedTrust Trust;
	Install::FInput Input;
	TMap<FString, TArray<uint8>> Files;
	FString Token;

	// What the fake gateway does.
	Install::FHttpOutcome ManifestOutcome;
	/** Served bytes by file name; starts equal to Files. */
	TMap<FString, TArray<uint8>> Served;
	/** Per-file outcome override, by file name. */
	TMap<FString, Install::FHttpOutcome> DownloadOutcome;
	/** Answers manifest_changed to this many file requests before serving. */
	int32 ManifestChangedAnswers = 0;
	bool bProbeSucceeds = true;
	int64 FreeBytes = -1;

	// What it saw.
	TArray<FString> Requests;
	TArray<FString> Probed;
	TArray<int64> ProgressDone;
	int64 ProgressTotal = 0;

	explicit FFixture(const FString& Platform = TEXT("Win64"), const FString& Version = TEXT("4.1.0"))
		: Trust(Signer)
	{
		Base = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("RuntimeBundleFixtures"));
		Scratch = Base / FGuid::NewGuid().ToString(EGuidFormats::Digits);
		IFileManager::Get().MakeDirectory(*Scratch, true);
		Input.GatewayUrl = TEXT("https://gateway.invalid");
		Input.Location.Root = Scratch / TEXT("runtimes") / TEXT("neostack-plugin");
		Input.Location.Version = Version;
		Input.Location.Platform = Platform;
		// A platform with no runtime has nothing to publish; the install
		// must refuse it before it ever asks.
		if (Bundle::FileNames(Platform).Num() == Bundle::FileCount) Publish(MakeRuntimeFiles(Platform));
	}

	/** Make the gateway serve this runtime, signed for the fixture's location. */
	void Publish(TMap<FString, TArray<uint8>> InFiles)
	{
		Files = MoveTemp(InFiles);
		Served = Files;
		SetToken(Signer.Token(SpecFor(Signer, Input.Location.Platform, Input.Location.Version, Files).Json()));
	}
	void SetToken(const FString& InToken)
	{
		Token = InToken;
		ManifestOutcome = Install::FHttpOutcome();
		ManifestOutcome.bResponded = true;
		ManifestOutcome.Status = 200;
		ManifestOutcome.Body = FString::Printf(TEXT("{\"token\":\"%s\",\"manifest\":\"ignored\",\"sizeBytes\":1}"), *Token);
	}

	Install::FHost Host()
	{
		Install::FHost Out;
		Out.GetText = [this](const FString& Url, int32, TFunctionRef<bool()>)
		{
			Requests.Add(Url);
			return ManifestOutcome;
		};
		Out.Download = [this](const FString& Url, const FString& Destination, int64 MaxBytes, TFunctionRef<bool()> IsCancelled,
			TFunctionRef<void(int64)> OnBytes)
		{
			Requests.Add(Url);
			FString Path, Query;
			Url.Split(TEXT("?"), &Path, &Query);
			const FString Name = FPaths::GetCleanFilename(Path);
			Install::FHttpOutcome Outcome;
			if (ManifestChangedAnswers > 0)
			{
				--ManifestChangedAnswers;
				Outcome.bResponded = true;
				Outcome.Status = 409;
				Outcome.ErrorCode = TEXT("manifest_changed");
				return Outcome;
			}
			if (const Install::FHttpOutcome* Override = DownloadOutcome.Find(Name)) return *Override;
			const TArray<uint8>* Data = Served.Find(Name);
			if (!Data)
			{
				Outcome.bResponded = true;
				Outcome.Status = 404;
				Outcome.ErrorCode = TEXT("not_published");
				return Outcome;
			}
			if (IsCancelled())
			{
				Outcome.bCancelled = true;
				return Outcome;
			}
			Outcome.bResponded = true;
			Outcome.Status = 200;
			if (Data->Num() > MaxBytes)
			{
				Outcome.bTooLarge = true;
				return Outcome;
			}
			if (FPaths::FileExists(Destination) || !FFileHelper::SaveArrayToFile(*Data, *Destination))
			{
				Outcome.bWriteFailed = true;
				return Outcome;
			}
			OnBytes(Data->Num());
			return Outcome;
		};
		Out.ProbeExecutables = [this](const FString& HostPath, const FString& BridgePath)
		{
			Probed.Add(HostPath);
			Probed.Add(BridgePath);
			return bProbeSucceeds;
		};
		Out.FreeDiskBytes = [this](const FString&) { return FreeBytes; };
		return Out;
	}

	Install::FResult Run(TFunctionRef<bool()> IsCancelled, TFunctionRef<bool(Install::ECheckpoint)> Continue)
	{
		const Install::FHost Transport = Host();
		return Install::ExecuteForTest(Input, Transport, IsCancelled, [this](const Install::FProgress& Progress)
		{
			ProgressDone.Add(Progress.BytesDone);
			ProgressTotal = Progress.BytesTotal;
		}, Continue);
	}
	Install::FResult Run()
	{
		return Run([]() { return false; }, [](Install::ECheckpoint) { return true; });
	}

	TArray<FString> Directories(const FString& Parent) const
	{
		TArray<FString> Names;
		IFileManager::Get().FindFiles(Names, *(Parent / TEXT("*")), false, true);
		Names.Sort();
		return Names;
	}
	TArray<FString> StagingDirectories() const { return Directories(Input.Location.StagingRoot()); }
	TArray<FString> InstalledDirectories() const { return Directories(Input.Location.PlatformDirectory()); }
	Bundle::FScan Scan() const { return Bundle::ScanInstalled(Input.Location, []() { return false; }); }

	~FFixture()
	{
		// Fixture-owned absolute GUID root only.
		if (!FPaths::IsUnderDirectory(Scratch, Base) || FPaths::GetCleanFilename(Scratch).Len() != 32) return;
		TArray<FString> All;
		IFileManager::Get().FindFilesRecursive(All, *Scratch, TEXT("*"), true, false);
		for (const FString& File : All) FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*File, false);
		IFileManager::Get().DeleteDirectory(*Scratch, false, true);
	}
};
}
#endif
