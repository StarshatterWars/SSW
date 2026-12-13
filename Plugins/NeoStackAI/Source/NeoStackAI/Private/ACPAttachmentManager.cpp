// Copyright 2025 Betide Studio. All Rights Reserved.

#include "ACPAttachmentManager.h"
#include "Misc/PackageName.h"
#include "ACPClipboardImageReader.h"
#include "Attachments/AttachmentPreparation.h"
#include "Attachments/AttachmentPreparationWorker.h"
#include "NeoStackAIModule.h"
#include "ACPContextSerializer.h"
#include "GameFramework/Actor.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "Engine/Blueprint.h"
#include "Engine/Texture2D.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/Base64.h"
#include "ImageUtils.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "ImageCore.h"
#include "Modules/ModuleManager.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonSerializer.h"
#include "HAL/FileManager.h"
#include "Containers/Ticker.h"

struct FACPAttachmentManager::FQueueState
{
	FAttachmentPreparationWorker Worker;
	TMap<FString, TSharedPtr<TAtomic<bool>, ESPMode::ThreadSafe>> Eligibility;
	FTSTicker::FDelegateHandle Ticker;
};

FACPAttachmentManager::FACPAttachmentManager() : QueueState(MakeShared<FQueueState>()) {}
FACPAttachmentManager::~FACPAttachmentManager() { Shutdown(); }

FACPAttachmentManager& FACPAttachmentManager::Get()
{
	static FACPAttachmentManager Instance;
	return Instance;
}

namespace
{
	constexpr int32 MaxAttachmentsPerSession = 12;
	// Wire-safe ceiling: prompts travel as one runtime-host frame capped at
	// 4 MiB, and base64 expands the raw image by 4/3 — 2.5 MiB raw keeps the
	// encoded block comfortably under the frame budget with the rest of the
	// prompt content.
	constexpr int64 MaxImageBytes = 2560ll * 1024ll;
	constexpr int64 MaxFileBytes = 10ll * 1024ll * 1024ll;
	constexpr int32 MaxImageDimension = 8192;
	constexpr int64 MaxImagePixels = 32ll * 1024ll * 1024ll;
	constexpr int32 ThumbnailMaxDimension = 96;

	static bool DecodeSupportedImage(
		const TArray<uint8>& EncodedData,
		FImage& OutImage,
		FString& OutMimeType)
	{
		IImageWrapperModule* Module = FModuleManager::GetModulePtr<IImageWrapperModule>(TEXT("ImageWrapper"));
		FString Error;
		return Module && NeoStackAttachments::DecodeImage(EncodedData, *Module, OutImage, OutMimeType, Error, [] { return false; });
	}

	static FString BuildThumbnailBase64(const FImage& SourceImage)
	{
		const double Scale = FMath::Min(
			1.0,
			static_cast<double>(ThumbnailMaxDimension) / static_cast<double>(FMath::Max(SourceImage.SizeX, SourceImage.SizeY)));
		const int32 Width = FMath::Max(1, FMath::RoundToInt(SourceImage.SizeX * Scale));
		const int32 Height = FMath::Max(1, FMath::RoundToInt(SourceImage.SizeY * Scale));
		FImage Thumbnail;
		FImageCore::ResizeImageAllocDest(
			SourceImage,
			Thumbnail,
			Width,
			Height,
			ERawImageFormat::BGRA8,
			EGammaSpace::sRGB);
		TArray64<uint8> ThumbnailPng;
		FImageUtils::PNGCompressImageArray(Width, Height, Thumbnail.AsBGRA8(), ThumbnailPng);
		return ThumbnailPng.IsEmpty()
			? FString()
			: FBase64::Encode(ThumbnailPng.GetData(), static_cast<uint32>(ThumbnailPng.Num()));
	}

	static bool IsTextLikeMimeType(const FString& MimeType);
	static FString ExtractTextPreview(const TArray<uint8>& FileData, int32 MaxBytes, int32 MaxChars);

	static TSharedPtr<FACPContextAttachment> PrepareImageAttachment(
		const TArray<uint8>& EncodedData,
		const FString& Path,
		const FString& DisplayName, IImageWrapperModule& Module,
		const FAttachmentPreparationCancellation& Cancellation, FString& Error,
		int32 DimensionLimit = MaxImageDimension, int64 PixelLimit = MaxImagePixels)
	{
		FImage DecodedImage;
		FString MimeType;
		if (!NeoStackAttachments::DecodeImage(EncodedData, Module, DecodedImage, MimeType, Error,
			[&Cancellation] { return Cancellation.IsCancelled(); }, DimensionLimit, PixelLimit))
		{
			return nullptr;
		}
		TSharedPtr<FACPContextAttachment> Attachment = MakeShared<FACPContextAttachment>();
		Attachment->Type = EACPAttachmentType::ImageAsset;
		FACPImageAttachment& ImageData = Attachment->ImageAttachment;
		ImageData.Path = Path;
		ImageData.DisplayName = DisplayName.IsEmpty() ? TEXT("Attached Image") : DisplayName;
		ImageData.ImageBase64 = FBase64::Encode(EncodedData);
		if (Cancellation.IsCancelled()) return nullptr;
		ImageData.ThumbnailBase64 = BuildThumbnailBase64(DecodedImage);
		if (Cancellation.IsCancelled()) return nullptr;
		ImageData.MimeType = MimeType;
		ImageData.Width = DecodedImage.SizeX;
		ImageData.Height = DecodedImage.SizeY;
		return Attachment;
	}

	static TSharedPtr<FACPContextAttachment> PrepareFileAttachment(
		const TArray<uint8>& EncodedData,
		const FString& Path,
		const FString& MimeType,
		const FString& DisplayName)
	{
		if (EncodedData.IsEmpty() || EncodedData.Num() > MaxFileBytes)
		{
			return nullptr;
		}
		TSharedPtr<FACPContextAttachment> Attachment = MakeShared<FACPContextAttachment>();
		Attachment->Type = EACPAttachmentType::FileAsset;
		FACPFileAttachment& FileData = Attachment->FileAttachment;
		FileData.Path = Path;
		FileData.DisplayName = DisplayName.IsEmpty() ? TEXT("Attached File") : DisplayName;
		FileData.MimeType = MimeType.IsEmpty() ? TEXT("application/octet-stream") : MimeType;
		FileData.SizeBytes = EncodedData.Num();
		if (IsTextLikeMimeType(FileData.MimeType))
		{
			FileData.ExtractedText = ExtractTextPreview(EncodedData, 256 * 1024, 16000);
			FileData.bHasExtractedText = !FileData.ExtractedText.IsEmpty();
		}
		return Attachment;
	}

	static FString GuessMimeTypeFromExtension(const FString& FilePath)
	{
		const FString Extension = FPaths::GetExtension(FilePath).ToLower();
		if (Extension == TEXT("pdf")) return TEXT("application/pdf");
		if (Extension == TEXT("txt")) return TEXT("text/plain");
		if (Extension == TEXT("md")) return TEXT("text/markdown");
		if (Extension == TEXT("json")) return TEXT("application/json");
		if (Extension == TEXT("csv")) return TEXT("text/csv");
		if (Extension == TEXT("xml")) return TEXT("application/xml");
		if (Extension == TEXT("yaml") || Extension == TEXT("yml")) return TEXT("text/yaml");
		if (Extension == TEXT("log")) return TEXT("text/plain");
		if (Extension == TEXT("ini")) return TEXT("text/plain");
		return TEXT("application/octet-stream");
	}

	static bool IsTextLikeMimeType(const FString& MimeType)
	{
		return MimeType.StartsWith(TEXT("text/"))
			|| MimeType == TEXT("application/json")
			|| MimeType == TEXT("application/xml");
	}

	static FString ExtractTextPreview(const TArray<uint8>& FileData, int32 MaxBytes, int32 MaxChars)
	{
		if (FileData.Num() == 0 || MaxBytes <= 0 || MaxChars <= 0)
		{
			return FString();
		}

		const int32 BytesToRead = FMath::Min(FileData.Num(), MaxBytes);
		FString Parsed;
		FFileHelper::BufferToString(Parsed, FileData.GetData(), BytesToRead);
		if (Parsed.Len() > MaxChars)
		{
			Parsed.LeftInline(MaxChars, EAllowShrinking::No);
			Parsed += TEXT("\n...[truncated]");
		}
		return Parsed;
	}
}

// Reserve before synchronous serializers can reenter editor code. This uses
// the queued-work generation without a worker job; clear invalidates both.
struct FACPAttachmentManager::FSynchronousAttachmentScope
{
	FACPAttachmentManager& Manager;
	const FString SessionId;
	uint64 Generation = 0;
	bool bReserved = false;
	FSynchronousAttachmentScope(FACPAttachmentManager& InManager, const FString& InSessionId)
		: Manager(InManager), SessionId(InSessionId)
	{
		bReserved = Manager.ReserveQueuedAttachment(SessionId, Generation, false);
		if (!bReserved && !Manager.bShuttingDown && !SessionId.IsEmpty())
			Manager.OnAttachmentRejected.Broadcast(SessionId, TEXT("A chat can contain up to 12 attachments, including those still preparing."));
	}
	~FSynchronousAttachmentScope()
	{
		if (bReserved && Manager.ReleaseAttachmentReservation(SessionId, Generation)) Manager.BroadcastChange(SessionId);
	}
	bool Publish(FACPContextAttachment&& Attachment)
	{
		if (!bReserved) return false;
		bReserved = false;
		return Manager.FinishQueuedAttachment(SessionId, Generation,
			MakeShared<FACPContextAttachment>(MoveTemp(Attachment)));
	}
};

bool FACPAttachmentManager::AddAssetReference(const FString& SessionId, const FACPAssetReference& Reference)
{
	check(IsInGameThread());
	if (bShuttingDown || SessionId.IsEmpty()) return false;
	const auto SafeField = [](const FString& Value, int32 MaxCharacters)
	{
		if (Value.IsEmpty() || Value.Len() > MaxCharacters) return false;
		for (const TCHAR Character : Value)
			if (Character < TEXT(' ') || Character == TCHAR(127) || Character == TEXT('`')) return false;
		return true;
	};
	if (!SafeField(Reference.AssetPath, 4096) || !Reference.AssetPath.StartsWith(TEXT("/"))
		|| !Reference.AssetPath.Contains(TEXT(".")) || !FPackageName::IsValidObjectPath(Reference.AssetPath)
		|| !SafeField(Reference.DisplayName, 1024)
		|| !SafeField(Reference.ClassName, 1024) || !SafeField(Reference.ClassPath, 2048)
		|| !Reference.ClassPath.StartsWith(TEXT("/")) || !Reference.ClassPath.Contains(TEXT("."))
		|| !FPackageName::IsValidObjectPath(Reference.ClassPath))
	{
		const FString Owner = SessionId;
		OnAttachmentRejected.Broadcast(Owner, TEXT("The asset reference contains invalid or oversized metadata."));
		return false;
	}
	FSynchronousAttachmentScope Admission(*this, SessionId);
	if (!Admission.bReserved) return false;
	FACPContextAttachment Attachment;
	Attachment.Type = EACPAttachmentType::GenericObject;
	FACPGenericObjectAttachment& Data = Attachment.GenericObjectAttachment;
	Data.AssetPath = Reference.AssetPath;
	Data.DisplayName = Reference.DisplayName;
	Data.ClassName = Reference.ClassName;
	Data.SerializedContext = FString::Printf(TEXT("Asset reference (contents not loaded).\nPath: %s\nClass: %s"),
		*Reference.AssetPath, *Reference.ClassPath);
	return Admission.Publish(MoveTemp(Attachment));
}

void FACPAttachmentManager::AddObjectContext(const FString& SessionId, const UObject* Object)
{
	check(IsInGameThread());
	if (bShuttingDown) return;
	if (SessionId.IsEmpty() || !Object)
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("ACPAttachment: AddObjectContext requires a session and object"));
		return;
	}
	FSynchronousAttachmentScope Admission(*this, SessionId);
	if (!Admission.bReserved) return;

	FACPContextAttachment Attachment;
	Attachment.Type = EACPAttachmentType::GenericObject;

	FACPGenericObjectAttachment& ObjData = Attachment.GenericObjectAttachment;
	ObjData.DisplayName = Object->GetName();
	ObjData.ClassName = Object->GetClass()->GetName();
	ObjData.AssetPath = Object->GetPathName();
	ObjData.SerializedContext = FACPContextSerializer::SerializeObjectOverview(Object);

	UE_LOG(LogNeoStackAI, Verbose, TEXT("ACPAttachment: Added object '%s' (Class: %s)"),
		*ObjData.DisplayName,
		*ObjData.ClassName);

	Admission.Publish(MoveTemp(Attachment));
}

void FACPAttachmentManager::AddActorContext(const FString& SessionId, const AActor* Actor)
{
	check(IsInGameThread());
	if (bShuttingDown) return;
	if (SessionId.IsEmpty() || !Actor)
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("ACPAttachment: AddActorContext requires a session and actor"));
		return;
	}
	FSynchronousAttachmentScope Admission(*this, SessionId);
	if (!Admission.bReserved) return;

	FACPContextAttachment Attachment;
	Attachment.Type = EACPAttachmentType::Actor;

	FACPActorAttachment& ActorData = Attachment.ActorAttachment;
	ActorData.ActorLabel = FACPContextSerializer::GetActorDisplayName(Actor);
	ActorData.ClassName = Actor->GetClass()->GetName();

	if (UBlueprint* Blueprint = Cast<UBlueprint>(Actor->GetClass()->ClassGeneratedBy))
	{
		ActorData.BlueprintPath = Blueprint->GetPathName();
	}

	ActorData.SerializedContext = FACPContextSerializer::SerializeActorOverview(Actor);

	UE_LOG(LogNeoStackAI, Verbose, TEXT("ACPAttachment: Added actor '%s' (Class: %s)"),
		*ActorData.ActorLabel,
		*ActorData.ClassName);

	Admission.Publish(MoveTemp(Attachment));
}

void FACPAttachmentManager::AddNodeFromGraph(const FString& SessionId, const UEdGraphNode* Node)
{
	check(IsInGameThread());
	if (bShuttingDown) return;
	if (SessionId.IsEmpty() || !Node)
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("ACPAttachment: AddNodeFromGraph requires a session and node"));
		return;
	}
	FSynchronousAttachmentScope Admission(*this, SessionId);
	if (!Admission.bReserved) return;

	FACPContextAttachment Attachment;
	Attachment.Type = EACPAttachmentType::BlueprintNode;

	// Fill node attachment data
	FACPNodeAttachment& NodeData = Attachment.NodeAttachment;
	NodeData.NodeGuid = Node->NodeGuid;
	NodeData.NodeTitle = FACPContextSerializer::GetNodeDisplayName(Node);

	// Get graph and blueprint info
	if (UEdGraph* Graph = Node->GetGraph())
	{
		NodeData.GraphName = Graph->GetName();

		if (UBlueprint* Blueprint = Cast<UBlueprint>(Graph->GetOuter()))
		{
			NodeData.BlueprintPath = Blueprint->GetPathName();
		}
	}

	// Serialize full node context
	NodeData.SerializedContext = FACPContextSerializer::SerializeNode(Node, true);

	UE_LOG(LogNeoStackAI, Verbose, TEXT("ACPAttachment: Added node '%s' from graph '%s' (Blueprint: %s)"),
		*NodeData.NodeTitle,
		*NodeData.GraphName,
		*NodeData.BlueprintPath);

	Admission.Publish(MoveTemp(Attachment));
}

void FACPAttachmentManager::AddBlueprintAsset(const FString& SessionId, const UBlueprint* Blueprint)
{
	check(IsInGameThread());
	if (bShuttingDown) return;
	if (SessionId.IsEmpty() || !Blueprint)
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("ACPAttachment: AddBlueprintAsset requires a session and blueprint"));
		return;
	}
	FSynchronousAttachmentScope Admission(*this, SessionId);
	if (!Admission.bReserved) return;

	FACPContextAttachment Attachment;
	Attachment.Type = EACPAttachmentType::Blueprint;

	// Fill blueprint attachment data
	FACPBlueprintAttachment& BPData = Attachment.BlueprintAttachment;
	BPData.AssetPath = Blueprint->GetPathName();
	BPData.DisplayName = FACPContextSerializer::GetBlueprintDisplayName(Blueprint);
	BPData.SerializedContext = FACPContextSerializer::SerializeBlueprintOverview(Blueprint);

	UE_LOG(LogNeoStackAI, Verbose, TEXT("ACPAttachment: Added blueprint '%s' (Path: %s)"),
		*BPData.DisplayName,
		*BPData.AssetPath);

	Admission.Publish(MoveTemp(Attachment));
}

void FACPAttachmentManager::AddImageFromFile(const FString& SessionId, const FString& FilePath)
{
	check(IsInGameThread());
	if (bShuttingDown) return;
	if (SessionId.IsEmpty() || FilePath.IsEmpty() || !FPaths::FileExists(FilePath))
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("ACPAttachment: AddImageFromFile requires a session and valid path: '%s'"), *FilePath);
		return;
	}
	FSynchronousAttachmentScope Admission(*this, SessionId);
	if (!Admission.bReserved) return;
	const int64 FileSize = IFileManager::Get().FileSize(*FilePath);
	if (FileSize <= 0 || FileSize > MaxImageBytes)
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("ACPAttachment: Image '%s' exceeds the %lld byte limit"), *FilePath, MaxImageBytes);
		return;
	}

	TArray<uint8> FileData;
	FString ReadError;
	if (!NeoStackAttachments::ReadFile(FilePath, MaxImageBytes, [] { return false; }, FileData, ReadError))
	{
		return;
	}

	FImage DecodedImage;
	FString MimeType;
	if (!DecodeSupportedImage(FileData, DecodedImage, MimeType))
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("ACPAttachment: Unsupported, corrupt, or oversized image '%s'"), *FilePath);
		return;
	}

	FACPContextAttachment Attachment;
	Attachment.Type = EACPAttachmentType::ImageAsset;

	FACPImageAttachment& ImageData = Attachment.ImageAttachment;
	ImageData.Path = FilePath;
	ImageData.DisplayName = FPaths::GetBaseFilename(FilePath);
	ImageData.ImageBase64 = FBase64::Encode(FileData);
	ImageData.ThumbnailBase64 = BuildThumbnailBase64(DecodedImage);
	ImageData.MimeType = MimeType;
	ImageData.Width = DecodedImage.SizeX;
	ImageData.Height = DecodedImage.SizeY;

	UE_LOG(LogNeoStackAI, Verbose, TEXT("ACPAttachment: Added image from file '%s' (%dx%d, %s, %d bytes base64)"),
		*ImageData.DisplayName,
		ImageData.Width, ImageData.Height,
		*MimeType,
		ImageData.ImageBase64.Len());

	Admission.Publish(MoveTemp(Attachment));
}

void FACPAttachmentManager::AddFileFromPath(const FString& SessionId, const FString& FilePath)
{
	check(IsInGameThread());
	if (bShuttingDown) return;
	if (SessionId.IsEmpty() || FilePath.IsEmpty() || !FPaths::FileExists(FilePath))
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("ACPAttachment: AddFileFromPath requires a session and valid path: '%s'"), *FilePath);
		return;
	}
	FSynchronousAttachmentScope Admission(*this, SessionId);
	if (!Admission.bReserved) return;
	const int64 FileSize = IFileManager::Get().FileSize(*FilePath);
	if (FileSize <= 0 || FileSize > MaxFileBytes)
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("ACPAttachment: File '%s' exceeds the %lld byte limit"), *FilePath, MaxFileBytes);
		return;
	}

	TArray<uint8> FileData;
	FString ReadError;
	if (!NeoStackAttachments::ReadFile(FilePath, MaxFileBytes, [] { return false; }, FileData, ReadError))
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("ACPAttachment: Failed loading file '%s'"), *FilePath);
		return;
	}

	const auto Prepared = PrepareFileAttachment(FileData, FilePath, GuessMimeTypeFromExtension(FilePath), FPaths::GetCleanFilename(FilePath));
	if (!Prepared) return;
	Admission.Publish(MoveTemp(*Prepared));
}

void FACPAttachmentManager::AddFileFromEncodedData(const FString& SessionId, const TArray<uint8>& EncodedData, const FString& MimeType, const FString& DisplayName)
{
	check(IsInGameThread());
	if (bShuttingDown) return;
	if (SessionId.IsEmpty() || EncodedData.Num() == 0)
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("ACPAttachment: AddFileFromEncodedData requires a session and data"));
		return;
	}
	FSynchronousAttachmentScope Admission(*this, SessionId);
	if (!Admission.bReserved) return;
	if (EncodedData.Num() > MaxFileBytes)
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("ACPAttachment: Encoded file exceeds the %lld byte limit"), MaxFileBytes);
		return;
	}

	FACPContextAttachment Attachment;
	Attachment.Type = EACPAttachmentType::FileAsset;

	FACPFileAttachment& FileData = Attachment.FileAttachment;
	FileData.DisplayName = DisplayName.IsEmpty() ? TEXT("Attached File") : DisplayName;
	FileData.MimeType = MimeType.IsEmpty() ? TEXT("application/octet-stream") : MimeType;
	FileData.SizeBytes = EncodedData.Num();
	FileData.bHasExtractedText = false;

	// Text-like files get an inline text preview for model context.
	if (IsTextLikeMimeType(FileData.MimeType))
	{
		FileData.ExtractedText = ExtractTextPreview(EncodedData, 256 * 1024, 16000);
		FileData.bHasExtractedText = !FileData.ExtractedText.IsEmpty();
	}

	UE_LOG(LogNeoStackAI, Verbose, TEXT("ACPAttachment: Added file '%s' (%s, %lld bytes, extractedText=%s)"),
		*FileData.DisplayName,
		*FileData.MimeType,
		FileData.SizeBytes,
		FileData.bHasExtractedText ? TEXT("true") : TEXT("false"));

	Admission.Publish(MoveTemp(Attachment));
}

void FACPAttachmentManager::AddImageFromTexture(const FString& SessionId, const UTexture2D* Texture)
{
	check(IsInGameThread());
	if (bShuttingDown) return;
	if (SessionId.IsEmpty() || !Texture)
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("ACPAttachment: AddImageFromTexture requires a session and texture"));
		return;
	}
	FSynchronousAttachmentScope Admission(*this, SessionId);
	if (!Admission.bReserved) return;

	// Texture attachments are recorded by reference; pixel data is not exported.
	FACPContextAttachment Attachment;
	Attachment.Type = EACPAttachmentType::ImageAsset;

	FACPImageAttachment& ImageData = Attachment.ImageAttachment;
	ImageData.Path = Texture->GetPathName();
	ImageData.DisplayName = Texture->GetName();
	ImageData.MimeType = TEXT("image/png");
	ImageData.Width = Texture->GetSizeX();
	ImageData.Height = Texture->GetSizeY();

	// Serialization carries the texture path rather than encoded pixels.

	Admission.Publish(MoveTemp(Attachment));
}

void FACPAttachmentManager::AddImageFromRawData(const FString& SessionId, const TArray<FColor>& PixelData, int32 Width, int32 Height, const FString& DisplayName)
{
	check(IsInGameThread());
	if (bShuttingDown) return;
	if (SessionId.IsEmpty() || PixelData.Num() == 0 || Width <= 0 || Height <= 0)
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("ACPAttachment: AddImageFromRawData requires a session and valid data (Pixels:%d, %dx%d)"), PixelData.Num(), Width, Height);
		return;
	}
	FSynchronousAttachmentScope Admission(*this, SessionId);
	if (!Admission.bReserved) return;

	const int64 PixelCount = static_cast<int64>(Width) * static_cast<int64>(Height);
	if (PixelCount != PixelData.Num())
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("ACPAttachment: Pixel count (%d) does not match dimensions (%dx%d=%lld)"), PixelData.Num(), Width, Height, PixelCount);
		return;
	}

	if (Width > MaxImageDimension || Height > MaxImageDimension || PixelCount > MaxImagePixels)
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("ACPAttachment: Image too large (%dx%d)"), Width, Height);
		return;
	}

	// Encode to PNG
	TArray64<uint8> PNGData;
	FImageUtils::PNGCompressImageArray(Width, Height, TArrayView64<const FColor>(PixelData.GetData(), PixelData.Num()), PNGData);

	if (PNGData.Num() == 0)
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("ACPAttachment: PNG compression failed for raw data"));
		return;
	}
	if (PNGData.Num() > MaxImageBytes)
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("ACPAttachment: Compressed clipboard image exceeds the %lld byte limit"), MaxImageBytes);
		return;
	}

	FACPContextAttachment Attachment;
	Attachment.Type = EACPAttachmentType::ImageAsset;

	FACPImageAttachment& ImageData = Attachment.ImageAttachment;
	ImageData.DisplayName = DisplayName;
	ImageData.ImageBase64 = FBase64::Encode(PNGData.GetData(), static_cast<uint32>(PNGData.Num()));
	FImage SourceImage(Width, Height, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
	FMemory::Memcpy(SourceImage.RawData.GetData(), PixelData.GetData(), PixelData.Num() * sizeof(FColor));
	ImageData.ThumbnailBase64 = BuildThumbnailBase64(SourceImage);
	ImageData.MimeType = TEXT("image/png");
	ImageData.Width = Width;
	ImageData.Height = Height;

	UE_LOG(LogNeoStackAI, Verbose, TEXT("ACPAttachment: Added image from raw data '%s' (%dx%d, %d bytes base64)"),
		*DisplayName, Width, Height, ImageData.ImageBase64.Len());

	Admission.Publish(MoveTemp(Attachment));
}

void FACPAttachmentManager::AddImageFromEncodedData(const FString& SessionId, const TArray<uint8>& EncodedData, const FString& MimeType, int32 Width, int32 Height, const FString& DisplayName)
{
	check(IsInGameThread());
	if (bShuttingDown) return;
	if (SessionId.IsEmpty() || EncodedData.Num() == 0)
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("ACPAttachment: AddImageFromEncodedData requires a session and data"));
		return;
	}
	if (EncodedData.Num() > MaxImageBytes)
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("ACPAttachment: Compressed clipboard image exceeds the %lld byte limit"), MaxImageBytes);
		return;
	}
	FSynchronousAttachmentScope Admission(*this, SessionId);
	if (!Admission.bReserved) return;
	FImage DecodedImage;
	FString DetectedMimeType;
	if (!DecodeSupportedImage(EncodedData, DecodedImage, DetectedMimeType))
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("ACPAttachment: Rejected unsupported, corrupt, or oversized encoded image"));
		return;
	}
	if ((!MimeType.IsEmpty() && MimeType != DetectedMimeType)
		|| (Width > 0 && Height > 0 && (Width != DecodedImage.SizeX || Height != DecodedImage.SizeY)))
	{
		UE_LOG(LogNeoStackAI, Verbose, TEXT("ACPAttachment: Corrected untrusted image metadata (%s %dx%d -> %s %dx%d)"),
			*MimeType, Width, Height, *DetectedMimeType, DecodedImage.SizeX, DecodedImage.SizeY);
	}

	FACPContextAttachment Attachment;
	Attachment.Type = EACPAttachmentType::ImageAsset;

	FACPImageAttachment& ImageData = Attachment.ImageAttachment;
	ImageData.DisplayName = DisplayName;
	ImageData.ImageBase64 = FBase64::Encode(EncodedData);
	ImageData.ThumbnailBase64 = BuildThumbnailBase64(DecodedImage);
	ImageData.MimeType = DetectedMimeType;
	ImageData.Width = DecodedImage.SizeX;
	ImageData.Height = DecodedImage.SizeY;

	UE_LOG(LogNeoStackAI, Verbose, TEXT("ACPAttachment: Added image from encoded data '%s' (%dx%d, %s, %d bytes base64)"),
		*DisplayName, ImageData.Width, ImageData.Height, *ImageData.MimeType, ImageData.ImageBase64.Len());

	Admission.Publish(MoveTemp(Attachment));
}

bool FACPAttachmentManager::ReserveQueuedAttachment(const FString& SessionId, uint64& OutGeneration, bool bNotify)
{
	check(IsInGameThread());
	OutGeneration = 0;
	if (bShuttingDown || SessionId.IsEmpty()) return false;
	const int32 Pending = PendingAttachmentAddsBySession.FindRef(SessionId);
	if (GetAttachmentCount(SessionId) + Pending >= MaxAttachmentsPerSession) return false;
	PendingAttachmentAddsBySession.FindOrAdd(SessionId) = Pending + 1;
	uint64& Generation = AttachmentQueueGenerationBySession.FindOrAdd(SessionId);
	if (Generation == 0)
	{
		Generation = ++NextAttachmentQueueGeneration;
		QueueState->Eligibility.Add(SessionId, MakeShared<TAtomic<bool>, ESPMode::ThreadSafe>(true));
	}
	OutGeneration = Generation;
	if (bNotify) BroadcastChange(SessionId);
	return true;
}

bool FACPAttachmentManager::ReleaseAttachmentReservation(const FString& SessionId, uint64 Generation)
{
	check(IsInGameThread());
	if (bShuttingDown) return false;
	const uint64* Current = AttachmentQueueGenerationBySession.Find(SessionId);
	if (!Current || *Current != Generation) return false;
	int32* Pending = PendingAttachmentAddsBySession.Find(SessionId);
	if (!Pending) return false;
	check(*Pending > 0);
	if (--(*Pending) == 0)
	{
		PendingAttachmentAddsBySession.Remove(SessionId);
		AttachmentQueueGenerationBySession.Remove(SessionId);
		QueueState->Eligibility.Remove(SessionId);
	}
	return true;
}

bool FACPAttachmentManager::FinishQueuedAttachment(const FString& SessionId, uint64 Generation,
	TSharedPtr<FACPContextAttachment> Attachment, const FString& Error)
{
	check(IsInGameThread());
	if (!ReleaseAttachmentReservation(SessionId, Generation)) return false;
	if (!Attachment)
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("ACPAttachment: Background ingestion failed for session %s"), *SessionId);
		OnAttachmentRejected.Broadcast(SessionId, Error.IsEmpty()
			? TEXT("The attachment could not be read. It may be corrupt or use an unsupported format.") : Error);
		BroadcastChange(SessionId);
		return false;
	}
	// Restoration is not ordinary admission. Report a successful preparation
	// that cannot fit after restore, rather than silently dropping or evicting.
	if (GetAttachmentCount(SessionId) >= MaxAttachmentsPerSession)
	{
		OnAttachmentRejected.Broadcast(SessionId, TEXT("This prepared attachment could not be added because restored attachments filled the chat's 12 attachment slots. Remove an attachment and add it again."));
		BroadcastChange(SessionId);
		return false;
	}
	AttachmentsBySession.FindOrAdd(SessionId).Add(MoveTemp(*Attachment));
	// No map/array references are accessed after notifying arbitrary UI callbacks.
	BroadcastChange(SessionId);
	return true;
}

bool FACPAttachmentManager::QueuePreparation(const FString& SessionId, int64 InputBytes,
	TFunctionRef<TUniqueFunction<FAttachmentPreparationResult(const FAttachmentPreparationCancellation&)>()> Factory)
{
	check(IsInGameThread());
	uint64 Generation = 0;
	if (!ReserveQueuedAttachment(SessionId, Generation, false))
	{
		if (!bShuttingDown && !SessionId.IsEmpty())
			OnAttachmentRejected.Broadcast(SessionId, TEXT("A chat can contain up to 12 attachments, including those still preparing."));
		return false;
	}
	const auto Eligible = QueueState->Eligibility.FindChecked(SessionId);
	if (!QueueState->Worker.TrySubmit(SessionId, Generation, InputBytes, Eligible, [&] { return Factory(); }))
	{
		int32& Pending = PendingAttachmentAddsBySession.FindChecked(SessionId);
		check(Pending > 0);
		if (--Pending == 0)
		{
			PendingAttachmentAddsBySession.Remove(SessionId);
			AttachmentQueueGenerationBySession.Remove(SessionId);
			QueueState->Eligibility.Remove(SessionId);
		}
		OnAttachmentRejected.Broadcast(SessionId, TEXT("Attachment preparation is at capacity. Wait for current attachments to finish, then try again."));
		return false;
	}
	if (!QueueState->Ticker.IsValid())
	{
		QueueState->Ticker = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateRaw(this, &FACPAttachmentManager::PollPreparation), 0.03f);
	}
	BroadcastChange(SessionId);
	return true;
}

bool FACPAttachmentManager::PollPreparation(float)
{
	check(IsInGameThread());
	if (bShuttingDown || !QueueState) return false;
	// A UI callback can reenter Shutdown and release the singleton's state.
	// Keep this drain's borrowed envelope and its worker alive until recycling.
	const TSharedPtr<FQueueState> State = QueueState;
	for (int32 Count = 0; Count < 2 && !bShuttingDown; ++Count)
	{
		TUniquePtr<FAttachmentPreparationCompletion> Completion;
		if (!State->Worker.PopCompleted(Completion)) break;
		if (Completion->Eligible->Load())
		{
			// Retain the result in its admitted envelope for stale generations.
			const uint64* Current = AttachmentQueueGenerationBySession.Find(Completion->SessionId);
			if (Current && *Current == Completion->Generation)
				FinishQueuedAttachment(Completion->SessionId, Completion->Generation,
					MoveTemp(Completion->Result.Attachment), Completion->Result.Error);
		}
		State->Worker.Recycle(MoveTemp(Completion));
	}
	if (bShuttingDown || State->Worker.GetStats().Outstanding == 0)
	{
		State->Ticker.Reset();
		return false;
	}
	return true;
}

#if WITH_DEV_AUTOMATION_TESTS
bool FACPAttachmentManager::PrepareSynchronousAttachmentForTest(const FString& SessionId, TFunctionRef<FACPContextAttachment()> Prepare)
{
	FSynchronousAttachmentScope Admission(*this, SessionId);
	if (!Admission.bReserved) return false;
	return Admission.Publish(Prepare());
}

bool FACPAttachmentManager::QueuePreparationForTest(const FString& SessionId, int64 InputBytes,
	TFunctionRef<TUniqueFunction<FAttachmentPreparationResult(const FAttachmentPreparationCancellation&)>()> Factory)
{
	return QueuePreparation(SessionId, InputBytes, Factory);
}
bool FACPAttachmentManager::DrainPreparationForTest()
{
	if (!QueueState) return false;
	if (QueueState->Ticker.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(QueueState->Ticker);
		QueueState->Ticker.Reset();
	}
	return PollPreparation(0);
}
bool FACPAttachmentManager::HasPreparationTickerForTest() const { return QueueState && QueueState->Ticker.IsValid(); }
#endif

void FACPAttachmentManager::Shutdown()
{
	if (bShuttingDown) return;
	check(IsInGameThread());
	bShuttingDown = true;
	const TSharedPtr<FQueueState> State = MoveTemp(QueueState);
	if (State->Ticker.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(State->Ticker);
		State->Ticker.Reset();
	}
	for (auto& Pair : State->Eligibility) Pair.Value->Store(false);
	State->Worker.Shutdown();
	State->Eligibility.Reset();
	PendingAttachmentAddsBySession.Reset();
	AttachmentQueueGenerationBySession.Reset();
	AttachmentsBySession.Reset(); // Explicit final module barrier, never a background continuation.
	OnAttachmentsChanged.Clear();
	OnAttachmentRejected.Clear();
}

namespace
{
FAttachmentPreparationResult PrepareRawImage(TArray<FColor>& Pixels, int32 Width, int32 Height,
	const FString& DisplayName, IImageWrapperModule& Module, const FAttachmentPreparationCancellation& Cancellation,
	int32 DimensionLimit = MaxImageDimension, int64 PixelLimit = MaxImagePixels)
{
	FAttachmentPreparationResult Result;
	if (Cancellation.IsCancelled()) return Result;
	TArray64<uint8> PngData;
	FImageUtils::PNGCompressImageArray(Width, Height, TArrayView64<const FColor>(Pixels.GetData(), Pixels.Num()), PngData);
	Pixels.Reset();
	if (Cancellation.IsCancelled()) return Result;
	if (PngData.IsEmpty() || PngData.Num() > MaxImageBytes)
	{
		Result.Error = TEXT("The image could not be encoded within the 2.5 MiB attachment limit."); return Result;
	}
	TArray<uint8> Encoded;
	Encoded.Append(PngData.GetData(), static_cast<int32>(PngData.Num()));
	PngData.Reset();
	Result.Attachment = PrepareImageAttachment(Encoded, FString(), DisplayName, Module, Cancellation,
		Result.Error, DimensionLimit, PixelLimit);
	return Result;
}
}

bool FACPAttachmentManager::QueueImageFromFile(const FString& SessionId, const FString& FilePath)
{
	check(IsInGameThread());
	auto* Module = FModuleManager::GetModulePtr<IImageWrapperModule>(TEXT("ImageWrapper"));
	if (bShuttingDown || FilePath.IsEmpty() || !Module) return false;
	return QueuePreparation(SessionId, MaxImageBytes, [&]
	{
		return [SessionId, FilePath, Module](const FAttachmentPreparationCancellation& Cancellation)
		{
			FAttachmentPreparationResult Result;
			TArray<uint8> Bytes;
			if (NeoStackAttachments::ReadFile(FilePath, MaxImageBytes, [&] { return Cancellation.IsCancelled(); }, Bytes, Result.Error))
				Result.Attachment = PrepareImageAttachment(Bytes, FilePath, FPaths::GetBaseFilename(FilePath), *Module, Cancellation, Result.Error);
			return Result;
		};
	});
}

bool FACPAttachmentManager::QueueFileFromPath(const FString& SessionId, const FString& FilePath)
{
	check(IsInGameThread());
	if (bShuttingDown || FilePath.IsEmpty()) return false;
	return QueuePreparation(SessionId, MaxFileBytes, [&]
	{
		return [FilePath](const FAttachmentPreparationCancellation& Cancellation)
		{
			FAttachmentPreparationResult Result;
			TArray<uint8> Bytes;
			if (NeoStackAttachments::ReadFile(FilePath, MaxFileBytes, [&] { return Cancellation.IsCancelled(); }, Bytes, Result.Error))
			{
				if (Cancellation.IsCancelled()) return Result;
				Result.Attachment = PrepareFileAttachment(Bytes, FilePath, GuessMimeTypeFromExtension(FilePath), FPaths::GetCleanFilename(FilePath));
			}
			return Result;
		};
	});
}

bool FACPAttachmentManager::QueueImageFromRawData(const FString& SessionId, TArray<FColor> PixelData,
	int32 Width, int32 Height, const FString& DisplayName)
{
	check(IsInGameThread());
	const int64 Pixels = static_cast<int64>(Width) * Height;
	auto* Module = FModuleManager::GetModulePtr<IImageWrapperModule>(TEXT("ImageWrapper"));
	if (bShuttingDown || !Module || Width <= 0 || Height <= 0 || Width > MaxImageDimension || Height > MaxImageDimension
		|| Pixels <= 0 || Pixels > MaxImagePixels || Pixels != PixelData.Num()) return false;
	return QueuePreparation(SessionId, Pixels * sizeof(FColor), [&]
	{
		return [Pixels = MoveTemp(PixelData), Width, Height, DisplayName, Module](const FAttachmentPreparationCancellation& Cancellation) mutable
		{
			return PrepareRawImage(Pixels, Width, Height, DisplayName, *Module, Cancellation);
		};
	});
}

bool FACPAttachmentManager::QueueImageFromEncodedData(const FString& SessionId, TArray<uint8> EncodedData, const FString& DisplayName)
{
	check(IsInGameThread());
	auto* Module = FModuleManager::GetModulePtr<IImageWrapperModule>(TEXT("ImageWrapper"));
	if (bShuttingDown || !Module || EncodedData.IsEmpty() || EncodedData.Num() > MaxImageBytes) return false;
	return QueuePreparation(SessionId, EncodedData.Num(), [&]
	{
		return [Bytes = MoveTemp(EncodedData), DisplayName, Module](const FAttachmentPreparationCancellation& Cancellation)
		{
			FAttachmentPreparationResult Result;
			Result.Attachment = PrepareImageAttachment(Bytes, FString(), DisplayName, *Module, Cancellation, Result.Error);
			return Result;
		};
	});
}

bool FACPAttachmentManager::QueueCapturedClipboardImage(const FString& SessionId,
	FACPClipboardImageCapture&& Capture, const FString& DisplayName)
{
	check(IsInGameThread());
	auto* Module = FModuleManager::GetModulePtr<IImageWrapperModule>(TEXT("ImageWrapper"));
	if (bShuttingDown || !Module || !Capture.IsValid() || Capture.Bytes.Num() > FACPClipboardImageReader::MaxDibBytes) return false;
	return QueuePreparation(SessionId, Capture.Bytes.Num(), [&]
	{
		return [Capture = MoveTemp(Capture), DisplayName, Module](const FAttachmentPreparationCancellation& Cancellation) mutable
		{
			FAttachmentPreparationResult Result;
			auto Converted = FACPClipboardImageReader::ConvertCapturedImage(MoveTemp(Capture), [&] { return Cancellation.IsCancelled(); });
			if (Cancellation.IsCancelled()) return Result;
			if (!Converted.bIsValid) { Result.Error = MoveTemp(Converted.Error); return Result; }
			if (!Converted.RawPixels.IsEmpty())
				return PrepareRawImage(Converted.RawPixels, Converted.Width, Converted.Height, DisplayName, *Module, Cancellation,
					FACPClipboardImageReader::MaxDimension, FACPClipboardImageReader::MaxPixels);
			Result.Attachment = PrepareImageAttachment(Converted.EncodedData, FString(), DisplayName, *Module, Cancellation, Result.Error,
				FACPClipboardImageReader::MaxDimension, FACPClipboardImageReader::MaxPixels);
			return Result;
		};
	});
}
void FACPAttachmentManager::RemoveAttachment(const FString& SessionId, const FGuid& AttachmentId)
{
	RemoveAttachments(SessionId, { AttachmentId });
}

void FACPAttachmentManager::RemoveAttachments(const FString& SessionId, const TArray<FGuid>& AttachmentIds)
{
	if (AttachmentIds.IsEmpty())
	{
		return;
	}

	TArray<FACPContextAttachment>* Attachments = AttachmentsBySession.Find(SessionId);
	if (!Attachments)
	{
		return;
	}

	int32 RemovedCount = Attachments->RemoveAll([&AttachmentIds](const FACPContextAttachment& Att)
	{
		return AttachmentIds.Contains(Att.AttachmentId);
	});

	if (RemovedCount > 0)
	{
		if (Attachments->IsEmpty())
		{
			AttachmentsBySession.Remove(SessionId);
		}
		BroadcastChange(SessionId);
	}
}

void FACPAttachmentManager::RestoreAttachments(const FString& SessionId, const TArray<FACPContextAttachment>& AttachmentsToRestore)
{
	check(IsInGameThread());
	if (bShuttingDown) return;
	if (SessionId.IsEmpty() || AttachmentsToRestore.IsEmpty())
	{
		return;
	}

	TArray<FACPContextAttachment>& Attachments = AttachmentsBySession.FindOrAdd(SessionId);
	bool bChanged = false;
	for (const FACPContextAttachment& Attachment : AttachmentsToRestore)
	{
		if (!Attachments.ContainsByPredicate([&Attachment](const FACPContextAttachment& Existing)
		{
			return Existing.AttachmentId == Attachment.AttachmentId;
		}))
		{
			Attachments.Add(Attachment);
			bChanged = true;
		}
	}
	if (bChanged)
	{
		BroadcastChange(SessionId);
	}
}

void FACPAttachmentManager::ClearAllAttachments(const FString& SessionId)
{
	check(IsInGameThread());
	if (QueueState)
	{
		if (const auto* Eligible = QueueState->Eligibility.Find(SessionId)) (*Eligible)->Store(false);
		QueueState->Eligibility.Remove(SessionId);
	}
	bool bChanged = PendingAttachmentAddsBySession.Remove(SessionId) > 0;
	AttachmentQueueGenerationBySession.Remove(SessionId);
	if (const TArray<FACPContextAttachment>* Attachments = AttachmentsBySession.Find(SessionId))
	{
		UE_LOG(LogNeoStackAI, Verbose, TEXT("ACPAttachment: Clearing %d attachments for session %s"), Attachments->Num(), *SessionId);
		AttachmentsBySession.Remove(SessionId);
		bChanged = true;
	}
	if (bChanged)
	{
		BroadcastChange(SessionId);
	}
}

const TArray<FACPContextAttachment>& FACPAttachmentManager::GetAttachments(const FString& SessionId) const
{
	static const TArray<FACPContextAttachment> EmptyAttachments;
	const TArray<FACPContextAttachment>* Attachments = AttachmentsBySession.Find(SessionId);
	return Attachments ? *Attachments : EmptyAttachments;
}

bool FACPAttachmentManager::HasImageAttachments(const FString& SessionId) const
{
	const TArray<FACPContextAttachment>& Attachments = GetAttachments(SessionId);
	for (const FACPContextAttachment& Att : Attachments)
	{
		if (Att.Type == EACPAttachmentType::ImageAsset && !Att.ImageAttachment.ImageBase64.IsEmpty())
		{
			return true;
		}
	}
	return false;
}

TArray<TSharedPtr<FJsonValue>> FACPAttachmentManager::SerializeForPrompt(const FString& SessionId) const
{
	return SerializeForPrompt(GetAttachments(SessionId));
}

TArray<TSharedPtr<FJsonValue>> FACPAttachmentManager::SerializeForPrompt(const TArray<FACPContextAttachment>& Attachments)
{
	TArray<TSharedPtr<FJsonValue>> Blocks;

	if (Attachments.Num() == 0)
	{
		return Blocks;
	}

	UE_LOG(LogNeoStackAI, Verbose, TEXT("ACPAttachment: Serializing %d attachments for prompt"), Attachments.Num());

	// Build a context block with all attachments
	FString ContextText = TEXT("## Context Attachments\n\n");

	for (const FACPContextAttachment& Att : Attachments)
	{
		switch (Att.Type)
		{
		case EACPAttachmentType::BlueprintNode:
			ContextText += FString::Printf(TEXT("### Node: %s\n```\n%s\n```\n\n"),
				*Att.NodeAttachment.NodeTitle,
				*Att.NodeAttachment.SerializedContext);
			break;

		case EACPAttachmentType::Blueprint:
			ContextText += FString::Printf(TEXT("### Blueprint: %s\n```\n%s\n```\n\n"),
				*Att.BlueprintAttachment.DisplayName,
				*Att.BlueprintAttachment.SerializedContext);
			break;

		case EACPAttachmentType::ImageAsset:
			// For images, we'll add a note about the image
			// The actual image data should be sent separately for vision-capable models
			ContextText += FString::Printf(TEXT("### Image: %s\n(Image attached: %dx%d, %s)\n\n"),
				*Att.ImageAttachment.DisplayName,
				Att.ImageAttachment.Width,
				Att.ImageAttachment.Height,
				*Att.ImageAttachment.MimeType);
			break;

		case EACPAttachmentType::FileAsset:
			ContextText += FString::Printf(TEXT("### File: %s\n(Path: %s, Type: %s, Size: %lld bytes)\n"),
				*Att.FileAttachment.DisplayName,
				*Att.FileAttachment.Path,
				*Att.FileAttachment.MimeType,
				Att.FileAttachment.SizeBytes);
			if (Att.FileAttachment.bHasExtractedText && !Att.FileAttachment.ExtractedText.IsEmpty())
			{
				ContextText += FString::Printf(TEXT("```text\n%s\n```\n\n"), *Att.FileAttachment.ExtractedText);
			}
			else
			{
				ContextText += TEXT("(Text extraction unavailable for this file type. Use file-reading tools for full content.)\n\n");
			}
			break;

		case EACPAttachmentType::Actor:
			ContextText += FString::Printf(TEXT("### Actor: %s (%s)\n```\n%s\n```\n\n"),
				*Att.ActorAttachment.ActorLabel,
				*Att.ActorAttachment.ClassName,
				*Att.ActorAttachment.SerializedContext);
			break;

		case EACPAttachmentType::GenericObject:
			ContextText += FString::Printf(TEXT("### %s: %s\n```\n%s\n```\n\n"),
				*Att.GenericObjectAttachment.ClassName,
				*Att.GenericObjectAttachment.DisplayName,
				*Att.GenericObjectAttachment.SerializedContext);
			break;
		}
	}

	ContextText += TEXT("---\n\n");

	// Create text block for context
	TSharedPtr<FJsonObject> TextBlock = MakeShared<FJsonObject>();
	TextBlock->SetStringField(TEXT("type"), TEXT("text"));
	TextBlock->SetStringField(TEXT("text"), ContextText);
	Blocks.Add(MakeShared<FJsonValueObject>(TextBlock));

	// Add image blocks separately for vision models
	// ACP protocol format: { type: "image", data: "<base64>", mimeType: "image/png" }
	for (const FACPContextAttachment& Att : Attachments)
	{
		if (Att.Type == EACPAttachmentType::ImageAsset && !Att.ImageAttachment.ImageBase64.IsEmpty())
		{
			TSharedPtr<FJsonObject> ImageBlock = MakeShared<FJsonObject>();
			ImageBlock->SetStringField(TEXT("type"), TEXT("image"));
			ImageBlock->SetStringField(TEXT("data"), Att.ImageAttachment.ImageBase64);
			ImageBlock->SetStringField(TEXT("mimeType"), Att.ImageAttachment.MimeType);

			UE_LOG(LogNeoStackAI, Verbose, TEXT("ACPAttachment: Adding image block '%s' (%dx%d, %s)"),
				*Att.ImageAttachment.DisplayName,
				Att.ImageAttachment.Width,
				Att.ImageAttachment.Height,
				*Att.ImageAttachment.MimeType);

			Blocks.Add(MakeShared<FJsonValueObject>(ImageBlock));
		}
	}

	return Blocks;
}

FString FACPAttachmentManager::SerializeAsMarkdown(const FString& SessionId) const
{
	return SerializeAsMarkdown(GetAttachments(SessionId));
}

FString FACPAttachmentManager::SerializeAsMarkdown(const TArray<FACPContextAttachment>& Attachments)
{
	if (Attachments.Num() == 0)
	{
		return FString();
	}

	FString Output = TEXT("## Context Attachments\n\n");

	for (const FACPContextAttachment& Att : Attachments)
	{
		switch (Att.Type)
		{
		case EACPAttachmentType::BlueprintNode:
			Output += FString::Printf(TEXT("### Node: %s\n```\n%s\n```\n\n"),
				*Att.NodeAttachment.NodeTitle,
				*Att.NodeAttachment.SerializedContext);
			break;

		case EACPAttachmentType::Blueprint:
			Output += FString::Printf(TEXT("### Blueprint: %s\n```\n%s\n```\n\n"),
				*Att.BlueprintAttachment.DisplayName,
				*Att.BlueprintAttachment.SerializedContext);
			break;

		case EACPAttachmentType::ImageAsset:
			Output += FString::Printf(TEXT("### Image: %s\nPath: %s\nDimensions: %dx%d\nFormat: %s\n\n"),
				*Att.ImageAttachment.DisplayName,
				*Att.ImageAttachment.Path,
				Att.ImageAttachment.Width,
				Att.ImageAttachment.Height,
				*Att.ImageAttachment.MimeType);
			break;

		case EACPAttachmentType::FileAsset:
			Output += FString::Printf(TEXT("### File: %s\nPath: %s\nFormat: %s\nSize: %lld bytes\n"),
				*Att.FileAttachment.DisplayName,
				*Att.FileAttachment.Path,
				*Att.FileAttachment.MimeType,
				Att.FileAttachment.SizeBytes);
			if (Att.FileAttachment.bHasExtractedText && !Att.FileAttachment.ExtractedText.IsEmpty())
			{
				Output += FString::Printf(TEXT("```\n%s\n```\n\n"), *Att.FileAttachment.ExtractedText);
			}
			else
			{
				Output += TEXT("(Text extraction unavailable for this file type)\n\n");
			}
			break;

		case EACPAttachmentType::Actor:
			Output += FString::Printf(TEXT("### Actor: %s (%s)\n```\n%s\n```\n\n"),
				*Att.ActorAttachment.ActorLabel,
				*Att.ActorAttachment.ClassName,
				*Att.ActorAttachment.SerializedContext);
			break;

		case EACPAttachmentType::GenericObject:
			Output += FString::Printf(TEXT("### %s: %s\nPath: %s\n```\n%s\n```\n\n"),
				*Att.GenericObjectAttachment.ClassName,
				*Att.GenericObjectAttachment.DisplayName,
				*Att.GenericObjectAttachment.AssetPath,
				*Att.GenericObjectAttachment.SerializedContext);
			break;
		}
	}

	Output += TEXT("---\n\n");
	return Output;
}

void FACPAttachmentManager::BroadcastChange(const FString& SessionId)
{
	check(IsInGameThread());
	if (!bShuttingDown) OnAttachmentsChanged.Broadcast(SessionId);
}
