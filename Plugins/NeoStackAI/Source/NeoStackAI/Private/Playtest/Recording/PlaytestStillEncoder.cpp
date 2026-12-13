// Copyright 2026 Betide Studio. All Rights Reserved.

#include "Playtest/Recording/PlaytestStillEncoder.h"

#include "HAL/Event.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "Math/Float16Color.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"

namespace
{
	constexpr int32 PlaytestStillJpegQuality = 85;
	constexpr int32 PlaytestStillNearBlackLuma = 16;

	void PlaytestStillToColors(const FPlaytestRawFrame& Frame, TArray<FColor>& OutPixels)
	{
		const int32 Count = Frame.Width * Frame.Height;
		OutPixels.SetNumUninitialized(Count);
		switch (Frame.Format)
		{
		case PF_B8G8R8A8:
			FMemory::Memcpy(OutPixels.GetData(), Frame.Bytes.GetData(), Count * sizeof(FColor));
			break;
		case PF_R8G8B8A8:
		{
			const uint8* Src = Frame.Bytes.GetData();
			for (int32 I = 0; I < Count; ++I, Src += 4)
			{
				OutPixels[I] = FColor(Src[0], Src[1], Src[2]);
			}
			break;
		}
		case PF_A2B10G10R10:
		{
			const uint32* Src = reinterpret_cast<const uint32*>(Frame.Bytes.GetData());
			for (int32 I = 0; I < Count; ++I)
			{
				const uint32 V = Src[I];
				OutPixels[I] = FColor(
					static_cast<uint8>((V & 1023u) >> 2),
					static_cast<uint8>(((V >> 10) & 1023u) >> 2),
					static_cast<uint8>(((V >> 20) & 1023u) >> 2));
			}
			break;
		}
		case PF_FloatRGBA:
		{
			const FFloat16Color* Src = reinterpret_cast<const FFloat16Color*>(Frame.Bytes.GetData());
			for (int32 I = 0; I < Count; ++I)
			{
				OutPixels[I] = FColor(
					static_cast<uint8>(FMath::Clamp(Src[I].R.GetFloat(), 0.0f, 1.0f) * 255.0f),
					static_cast<uint8>(FMath::Clamp(Src[I].G.GetFloat(), 0.0f, 1.0f) * 255.0f),
					static_cast<uint8>(FMath::Clamp(Src[I].B.GetFloat(), 0.0f, 1.0f) * 255.0f));
			}
			break;
		}
		default:
			OutPixels.Reset();
			break;
		}
	}
}

void PlaytestDownscaleNearest(TArray<FColor>& Pixels, int32& Width, int32& Height, int32 MaxDimension)
{
	const int32 MaxDim = FMath::Max(Width, Height);
	if (MaxDim <= MaxDimension || Width <= 0 || Height <= 0)
	{
		return;
	}
	const float Scale = static_cast<float>(MaxDimension) / static_cast<float>(MaxDim);
	const int32 OutWidth = FMath::Max(1, static_cast<int32>(Width * Scale));
	const int32 OutHeight = FMath::Max(1, static_cast<int32>(Height * Scale));
	TArray<FColor> Out;
	Out.SetNumUninitialized(OutWidth * OutHeight);
	for (int32 Y = 0; Y < OutHeight; ++Y)
	{
		const int32 SrcY = FMath::Min(static_cast<int32>(Y / Scale), Height - 1);
		for (int32 X = 0; X < OutWidth; ++X)
		{
			const int32 SrcX = FMath::Min(static_cast<int32>(X / Scale), Width - 1);
			Out[Y * OutWidth + X] = Pixels[SrcY * Width + SrcX];
		}
	}
	Pixels = MoveTemp(Out);
	Width = OutWidth;
	Height = OutHeight;
}

void PlaytestLumaStats(const TArray<FColor>& Pixels, float& OutMeanLuma, float& OutNearBlackPct)
{
	if (Pixels.Num() == 0)
	{
		OutMeanLuma = 0.0f;
		OutNearBlackPct = 100.0f;
		return;
	}
	uint64 Sum = 0;
	int64 NearBlack = 0;
	for (const FColor& P : Pixels)
	{
		const int32 Luma = (299 * P.R + 587 * P.G + 114 * P.B) / 1000;
		Sum += Luma;
		NearBlack += Luma < PlaytestStillNearBlackLuma ? 1 : 0;
	}
	OutMeanLuma = static_cast<float>(Sum) / Pixels.Num();
	OutNearBlackPct = 100.0f * static_cast<float>(NearBlack) / Pixels.Num();
}

FPlaytestStillEncoder::FPlaytestStillEncoder(const FString& InStillsDir, int32 InMaxDimension, bool bInJpeg, double InWallStart)
	: StillsDir(InStillsDir)
	, MaxDimension(InMaxDimension)
	, bJpeg(bInJpeg)
	, WallStart(InWallStart)
{
	ImageWrapper = &FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
	IFileManager::Get().MakeDirectory(*StillsDir, true);
	WakeEvent = FPlatformProcess::GetSynchEventFromPool(false);
	Thread = FRunnableThread::Create(this, TEXT("NeoStackPlaytestStills"), 0, TPri_BelowNormal);
}

FPlaytestStillEncoder::~FPlaytestStillEncoder()
{
	Shutdown();
}

void FPlaytestStillEncoder::Enqueue(FPlaytestRawFrame&& Frame)
{
	{
		FScopeLock Guard(&Lock);
		if (Pending.Num() >= MaxPending)
		{
			Pending.RemoveAt(0);
			Dropped.fetch_add(1);
		}
		Pending.Add(MoveTemp(Frame));
	}
	WakeEvent->Trigger();
}

void FPlaytestStillEncoder::DrainCompleted(TArray<FPlaytestStillRow>& OutRows)
{
	FScopeLock Guard(&Lock);
	OutRows.Append(MoveTemp(Completed));
	Completed.Reset();
}

void FPlaytestStillEncoder::Shutdown()
{
	if (!Thread)
	{
		return;
	}
	Stop();
	Thread->WaitForCompletion();
	delete Thread;
	Thread = nullptr;
	FPlatformProcess::ReturnSynchEventToPool(WakeEvent);
	WakeEvent = nullptr;
}

void FPlaytestStillEncoder::Stop()
{
	bStopRequested.store(true);
	if (WakeEvent)
	{
		WakeEvent->Trigger();
	}
}

uint32 FPlaytestStillEncoder::Run()
{
	while (true)
	{
		FPlaytestRawFrame Frame;
		bool bHave = false;
		{
			FScopeLock Guard(&Lock);
			if (Pending.Num() > 0)
			{
				Frame = MoveTemp(Pending[0]);
				Pending.RemoveAt(0);
				bHave = true;
			}
		}
		if (bHave)
		{
			EncodeOne(Frame);
			continue;
		}
		if (bStopRequested.load())
		{
			return 0;
		}
		WakeEvent->Wait(50);
	}
}

void FPlaytestStillEncoder::EncodeOne(FPlaytestRawFrame& Frame)
{
	TArray<FColor> Pixels;
	PlaytestStillToColors(Frame, Pixels);
	if (Pixels.Num() == 0)
	{
		Dropped.fetch_add(1);
		return;
	}
	int32 Width = Frame.Width;
	int32 Height = Frame.Height;
	PlaytestDownscaleNearest(Pixels, Width, Height, MaxDimension);
	for (FColor& P : Pixels)
	{
		P.A = 255;
	}

	FPlaytestStillRow Row;
	Row.Index = Frame.Index;
	Row.GameTime = Frame.Stamp.GameTime;
	Row.Frame = Frame.Stamp.Frame;
	Row.WallDelta = Frame.Stamp.Wall - WallStart;
	Row.Width = Width;
	Row.Height = Height;
	Row.bBurst = Frame.bBurst;
	PlaytestLumaStats(Pixels, Row.MeanLuma, Row.NearBlackPct);

	const TSharedPtr<IImageWrapper> Wrapper =
		ImageWrapper->CreateImageWrapper(bJpeg ? EImageFormat::JPEG : EImageFormat::PNG);
	if (!Wrapper.IsValid()
		|| !Wrapper->SetRaw(Pixels.GetData(), Pixels.Num() * sizeof(FColor), Width, Height, ERGBFormat::BGRA, 8))
	{
		Dropped.fetch_add(1);
		return;
	}
	const TArray64<uint8> Encoded = Wrapper->GetCompressed(bJpeg ? PlaytestStillJpegQuality : 0);
	if (Encoded.Num() == 0)
	{
		Dropped.fetch_add(1);
		return;
	}

	Row.File = FString::Printf(TEXT("%05d_t%.3fs_f%llu.%s"),
		Row.Index, Row.GameTime, static_cast<unsigned long long>(Row.Frame), bJpeg ? TEXT("jpg") : TEXT("png"));
	if (!FFileHelper::SaveArrayToFile(Encoded, *(StillsDir / Row.File)))
	{
		Dropped.fetch_add(1);
		return;
	}

	FScopeLock Guard(&Lock);
	Completed.Add(MoveTemp(Row));
}
