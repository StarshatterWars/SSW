// Copyright 2026 Betide Studio. All Rights Reserved.

#include "Playtest/Recording/PlaytestRecorder.h"

#include "Editor.h"
#include "Editor/UnrealEdEngine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Lua/NeoPlaytestWorld.h"
#include "CommonRenderResources.h"
#include "CoreGlobals.h"
#include "GlobalShader.h"
#include "Modules/ModuleManager.h"
#include "NeoStackAIModule.h"
#include "PipelineStateCache.h"
#include "RHIStaticStates.h"
#include "RendererInterface.h"
#include "ScreenRendering.h"
#include "ShaderParameterUtils.h"
#include "Playtest/Recording/PlaytestRecordingManifest.h"
#include "Playtest/Recording/PlaytestRecordingRegistry.h"
#include "Playtest/Recording/PlaytestStillEncoder.h"
#include "RHI.h"
#include "RHICommandList.h"
#include "RHIGPUReadback.h"
#include "RenderingThread.h"
#include "Slate/SceneViewport.h"
#include "UnrealEdGlobals.h"
#include "Widgets/SViewport.h"
#include "Widgets/SWindow.h"

namespace
{
	constexpr double PlaytestRecArmTimeoutSeconds = 30.0;
	constexpr double PlaytestRecBindTimeoutSeconds = 15.0;
	constexpr int32 PlaytestRecManifestFlushEvery = 30;
	constexpr int32 PlaytestRecMinCaptureDim = 16;

	bool PlaytestRecFormatSupported(EPixelFormat Format)
	{
		return Format == PF_B8G8R8A8 || Format == PF_R8G8B8A8
			|| Format == PF_A2B10G10R10 || Format == PF_FloatRGBA;
	}

	// Hardware encoders accept only shared BGRA8 input; the stage keeps the backbuffer's own format for stills.
	FTextureRHIRef PlaytestRecCreateVideoTexture(const FIntPoint& Size)
	{
		FRHITextureCreateDesc Desc = FRHITextureCreateDesc::Create2D(TEXT("NeoStackPlaytestVideo"), Size.X, Size.Y, PF_B8G8R8A8)
			.SetClearValue(FClearValueBinding::None)
			.SetFlags(ETextureCreateFlags::RenderTargetable)
			.SetInitialState(ERHIAccess::RTV);
		const ERHIInterfaceType Rhi = RHIGetInterfaceType();
		if (Rhi == ERHIInterfaceType::D3D11 || Rhi == ERHIInterfaceType::D3D12)
		{
			Desc.AddFlags(ETextureCreateFlags::Shared);
		}
		else if (Rhi == ERHIInterfaceType::Vulkan)
		{
			Desc.AddFlags(ETextureCreateFlags::External);
		}
		return FRHICommandListImmediate::Get().CreateTexture(Desc);
	}

	void PlaytestRecBlit_RenderThread(FRHICommandListImmediate& RHICmdList, FRHITexture* Src, FRHITexture* Dst)
	{
		IRendererModule& Renderer = FModuleManager::GetModuleChecked<IRendererModule>(TEXT("Renderer"));
		const FIntPoint Size(Dst->GetSizeX(), Dst->GetSizeY());
		RHICmdList.Transition(FRHITransitionInfo(Src, ERHIAccess::Unknown, ERHIAccess::SRVGraphics));
		RHICmdList.Transition(FRHITransitionInfo(Dst, ERHIAccess::Unknown, ERHIAccess::RTV));
		FRHIRenderPassInfo PassInfo(Dst, ERenderTargetActions::DontLoad_Store);
		RHICmdList.BeginRenderPass(PassInfo, TEXT("NeoStackPlaytestConvert"));
		{
			FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIFeatureLevel);
			TShaderMapRef<FScreenVS> VertexShader(ShaderMap);
			TShaderMapRef<FScreenPS> PixelShader(ShaderMap);
			RHICmdList.SetViewport(0.0f, 0.0f, 0.0f, static_cast<float>(Size.X), static_cast<float>(Size.Y), 1.0f);
			FGraphicsPipelineStateInitializer PSOInit;
			RHICmdList.ApplyCachedRenderTargets(PSOInit);
			PSOInit.BlendState = TStaticBlendState<>::GetRHI();
			PSOInit.RasterizerState = TStaticRasterizerState<>::GetRHI();
			PSOInit.DepthStencilState = TStaticDepthStencilState<false, CF_Always>::GetRHI();
			PSOInit.BoundShaderState.VertexDeclarationRHI = GFilterVertexDeclaration.VertexDeclarationRHI;
			PSOInit.BoundShaderState.VertexShaderRHI = VertexShader.GetVertexShader();
			PSOInit.BoundShaderState.PixelShaderRHI = PixelShader.GetPixelShader();
			PSOInit.PrimitiveType = PT_TriangleList;
			SetGraphicsPipelineState(RHICmdList, PSOInit, 0);
			SetShaderParametersLegacyPS(RHICmdList, PixelShader, TStaticSamplerState<SF_Point>::GetRHI(), Src);
			Renderer.DrawRectangle(RHICmdList, 0.0f, 0.0f, static_cast<float>(Size.X), static_cast<float>(Size.Y),
				0.0f, 0.0f, 1.0f, 1.0f, Size, FIntPoint(1, 1), VertexShader, EDRF_Default);
		}
		RHICmdList.EndRenderPass();
		RHICmdList.Transition(FRHITransitionInfo(Src, ERHIAccess::SRVGraphics, ERHIAccess::CopySrc));
		RHICmdList.Transition(FRHITransitionInfo(Dst, ERHIAccess::RTV, ERHIAccess::CopySrc));
	}

	const TCHAR* PlaytestRecNetModeName(ENetMode NetMode)
	{
		switch (NetMode)
		{
		case NM_Standalone:      return TEXT("standalone");
		case NM_DedicatedServer: return TEXT("dedicated_server");
		case NM_ListenServer:    return TEXT("listen_server");
		case NM_Client:          return TEXT("client");
		default:                 return TEXT("unknown");
		}
	}
}

FPlaytestRecorder::FPlaytestRecorder(const FString& Id, const FPlaytestRecordConfig& Config, const FString& OutputDir)
	: Cfg(Config)
{
	Summary.Id = Id;
	Summary.Label = Config.Label;
	Summary.PIEInstance = Config.PIEInstance.Get(0);
	Summary.CaptureMode = PlaytestRecordCaptureName(Config.Capture);
	Summary.OutputDir = OutputDir;
	Summary.StillsDir = OutputDir / TEXT("stills");
	Summary.ManifestPath = OutputDir / TEXT("manifest.json");
	Summary.StillFormat = Config.bJpeg ? TEXT("jpeg") : TEXT("png");
	Summary.StillInterval = Config.StillInterval;
	Summary.MaxDimension = Config.MaxDimension;
	Published.Interval = Config.StillInterval;
	Published.bScene = Config.Capture == EPlaytestRecordCapture::Scene;
}

FPlaytestRecorder::~FPlaytestRecorder()
{
	{
		FScopeLock Guard(&PublishLock);
		Published.bStop = true;
	}
	Encoder.Reset();
}

void FPlaytestRecorder::BeginArmed()
{
	Summary.State = EPlaytestRecordState::Armed;
	ArmWall = FPlatformTime::Seconds();
}

void FPlaytestRecorder::BeginRecording()
{
	Summary.State = EPlaytestRecordState::Recording;
	BindStartWall = FPlatformTime::Seconds();
}

void FPlaytestRecorder::SetVideo(TUniquePtr<IPlaytestVideoBackend>&& Backend, TUniquePtr<IPlaytestVideoSink>&& Sink)
{
	Video = MoveTemp(Backend);
	VideoSink = MoveTemp(Sink);
	Summary.Video.Backend = Video.IsValid() ? Video->Name() : TEXT("none");
	Summary.Video.Codec = Video.IsValid() ? Video->Codec() : FString();
	if (!Video.IsValid())
	{
		Summary.Video.FallbackReason = Cfg.bVideo ? TEXT("no_backend_registered") : TEXT("disabled");
	}
}

bool FPlaytestRecorder::TryBind(FWorldContext& Context, UWorld* World)
{
	UGameViewportClient* Client = Context.GameViewport;
	if (!Client)
	{
		return false;
	}
	FSceneViewport* SceneViewport = Client->GetGameViewport();
	const TSharedPtr<SViewport> Widget = Client->GetGameViewportWidget();
	const TSharedPtr<SWindow> Window = Client->GetWindow();
	if (!SceneViewport || !Widget.IsValid() || !Window.IsValid())
	{
		return false;
	}
	const FIntPoint Size = SceneViewport->GetSizeXY();
	if (Size.X < PlaytestRecMinCaptureDim || Size.Y < PlaytestRecMinCaptureDim)
	{
		return false;
	}

	bBound = true;
	BoundWorld = World;
	WeakViewportWidget = Widget;
	WeakWindow = Window;
	T0 = World->GetTimeSeconds();
	Summary.Started.GameTime = T0;
	Summary.Started.Frame = GFrameCounter;
	Summary.Started.Wall = FPlatformTime::Seconds();
	Summary.Map = World->GetMapName();
	Summary.NetMode = PlaytestRecNetModeName(World->GetNetMode());
	IFileManager::Get().MakeDirectory(*Summary.OutputDir, true);
	Encoder = MakeUnique<FPlaytestStillEncoder>(Summary.StillsDir, Cfg.MaxDimension, Cfg.bJpeg, Summary.Started.Wall);

	{
		FScopeLock Guard(&PublishLock);
		Published.Window = Window.Get();
		Published.SceneViewport = SceneViewport;
		Published.WeakSlateViewport = Widget->GetViewportInterface();
		Published.bStop = false;
	}
	FPlaytestRecordingRegistry::Get().AttachRenderTarget(AsShared());
	return true;
}

void FPlaytestRecorder::PublishFrame(UWorld* World)
{
	const TSharedPtr<SViewport> Widget = WeakViewportWidget.Pin();
	const TSharedPtr<SWindow> Window = WeakWindow.Pin();
	if (!Widget.IsValid() || !Window.IsValid())
	{
		Stop(TEXT("viewport_lost"));
		return;
	}

	const FGeometry& Geometry = Widget->GetPaintSpaceGeometry();
	const FVector2D Abs = FVector2D(Geometry.GetAbsolutePosition());
	const FVector2D AbsSize = FVector2D(Geometry.GetAbsoluteSize());
	const FVector2D WinPos = FVector2D(Window->GetPositionInScreen());
	const FVector2D WinSize = FVector2D(Window->GetSizeInScreen());
	const FIntRect Crop(
		FMath::RoundToInt(Abs.X - WinPos.X), FMath::RoundToInt(Abs.Y - WinPos.Y),
		FMath::RoundToInt(Abs.X - WinPos.X + AbsSize.X), FMath::RoundToInt(Abs.Y - WinPos.Y + AbsSize.Y));
	const bool bProven = Crop.Min.X >= 0 && Crop.Min.Y >= 0
		&& Crop.Max.X <= FMath::RoundToInt(WinSize.X) + 1 && Crop.Max.Y <= FMath::RoundToInt(WinSize.Y) + 1
		&& Crop.Width() >= PlaytestRecMinCaptureDim && Crop.Height() >= PlaytestRecMinCaptureDim;

	FScopeLock Guard(&PublishLock);
	Published.Crop = Crop;
	Published.bCropProven = bProven;
	Published.Stamp.GameTime = World->GetTimeSeconds() - T0;
	Published.Stamp.Frame = GFrameCounter;
	Published.Stamp.Wall = FPlatformTime::Seconds();
	Published.BurstUntilGameTime = BurstUntilGameTime;
	Published.BurstInterval = BurstInterval;
	if (bPendingKeyframe)
	{
		Published.bForceKeyframe = true;
		bPendingKeyframe = false;
	}
}

void FPlaytestRecorder::Tick()
{
	const double Now = FPlatformTime::Seconds();
	if (Summary.State == EPlaytestRecordState::Armed)
	{
		if (Now - ArmWall > PlaytestRecArmTimeoutSeconds)
		{
			Stop(TEXT("start_timeout"));
		}
		return;
	}
	if (Summary.State != EPlaytestRecordState::Recording)
	{
		return;
	}

	FWorldContext* Context = UE::NeoStack::Playtest::ResolvePIEWorldContext(Cfg.PIEInstance);
	UWorld* World = Context ? Context->World() : nullptr;
	// CR-012: IsPlayingSessionInEditor stays true during teardown; ShouldEndPlayMap and
	// bIsTearingDown are the guards that keep the render callback off a dying viewport.
	if (!GUnrealEd || !GUnrealEd->IsPlayingSessionInEditor() || GUnrealEd->ShouldEndPlayMap())
	{
		Stop(TEXT("pie_ended"));
		return;
	}
	if (bBound && (!World || World->bIsTearingDown || BoundWorld.Get() != World))
	{
		Stop(TEXT("pie_ended"));
		return;
	}
	if (!bBound)
	{
		if (!World || World->bIsTearingDown || !TryBind(*Context, World))
		{
			if (Now - BindStartWall > PlaytestRecBindTimeoutSeconds)
			{
				Stop(TEXT("viewport_unavailable"));
			}
			return;
		}
	}

	PublishFrame(World);
	if (Summary.State != EPlaytestRecordState::Recording)
	{
		return;
	}
	DrainEncoder();
	DrainVideo();

	if (World->GetTimeSeconds() - T0 >= Cfg.MaxDuration)
	{
		Stop(TEXT("max_duration"));
		return;
	}
	if (Summary.Stills.Num() >= Cfg.MaxStills)
	{
		Stop(TEXT("max_stills"));
		return;
	}
	if (Summary.Stills.Num() - LastManifestStillCount >= PlaytestRecManifestFlushEvery)
	{
		FlushManifest();
	}
}

void FPlaytestRecorder::DrainEncoder()
{
	if (!Encoder.IsValid())
	{
		return;
	}
	TArray<FPlaytestStillRow> Rows;
	Encoder->DrainCompleted(Rows);
	for (FPlaytestStillRow& Row : Rows)
	{
		Summary.Stats.MeanLumaSum += Row.MeanLuma;
		Summary.Stats.NearBlackFrames += Row.NearBlackPct > 95.0f ? 1 : 0;
		Summary.Stills.Add(MoveTemp(Row));
	}
	Summary.Stills.Sort([](const FPlaytestStillRow& A, const FPlaytestStillRow& B) { return A.Index < B.Index; });
}

void FPlaytestRecorder::DrainVideo()
{
	if (!Video.IsValid())
	{
		return;
	}
	if (bVideoOpenFailed.load() && Summary.Video.FallbackReason.IsEmpty())
	{
		FScopeLock Guard(&VideoErrorLock);
		Summary.Video.FallbackReason = VideoOpenError.IsEmpty() ? TEXT("open_failed") : VideoOpenError;
		Summary.Video.bActive = false;
	}
	TArray<FPlaytestVideoPacket> Packets;
	Video->DrainPackets(Packets);
	if (Packets.Num() == 0)
	{
		return;
	}
	if (!VideoSink.IsValid())
	{
		DroppedVideoFrames.fetch_add(Packets.Num());
		return;
	}
	if (!bVideoSinkOpen)
	{
		FPlaytestVideoConfig Config;
		Config.Width = Render.StageSize.X;
		Config.Height = Render.StageSize.Y;
		Config.Framerate = Cfg.Framerate;
		Config.Codec = Video->Codec();
		FString Error;
		if (!VideoSink->Begin(Config, Summary.OutputDir, Error))
		{
			Summary.Video.FallbackReason = TEXT("sink_failed: ") + Error;
			VideoSink.Reset();
			return;
		}
		bVideoSinkOpen = true;
		Summary.Video.bActive = true;
	}
	{
		FScopeLock Guard(&VideoStampLock);
		for (FPlaytestVideoPacket& Packet : Packets)
		{
			const uint64 VideoMs = static_cast<uint64>(FMath::RoundToInt64(Packet.VideoTime * 1000.0));
			double GameTime = LastPacketGameTime;
			if (VideoStamps.RemoveAndCopyValue(VideoMs, GameTime) || VideoStamps.RemoveAndCopyValue(VideoMs + 1, GameTime))
			{
				LastPacketGameTime = GameTime;
			}
			Packet.GameTime = GameTime;
		}
	}
	for (const FPlaytestVideoPacket& Packet : Packets)
	{
		VideoSink->Append(Packet);
	}
	Summary.Video.FrameCount += Packets.Num();
}

bool FPlaytestRecorder::Mark(const FString& Name, const FString& Note, FPlaytestMark& OutMark)
{
	if (Summary.State != EPlaytestRecordState::Recording || !bBound)
	{
		return false;
	}
	UWorld* World = BoundWorld.Get();
	OutMark.Name = Name;
	OutMark.Note = Note;
	OutMark.GameTime = World ? World->GetTimeSeconds() - T0 : 0.0;
	OutMark.Frame = GFrameCounter;
	OutMark.WallDelta = FPlatformTime::Seconds() - Summary.Started.Wall;
	if (Summary.Stills.Num() > 0)
	{
		OutMark.NearestStill = Summary.Stills.Last().Index;
	}
	Summary.Marks.Add(OutMark);
	bPendingKeyframe = true;
	return true;
}

bool FPlaytestRecorder::Burst(double Seconds, double Interval, double& OutUntilGameTime)
{
	if (Summary.State != EPlaytestRecordState::Recording || !bBound)
	{
		return false;
	}
	UWorld* World = BoundWorld.Get();
	const double Now = World ? World->GetTimeSeconds() - T0 : 0.0;
	BurstUntilGameTime = Now + Seconds;
	BurstInterval = Interval;
	OutUntilGameTime = BurstUntilGameTime;
	return true;
}

void FPlaytestRecorder::Stop(const FString& Reason)
{
	if (Summary.State == EPlaytestRecordState::Stopped)
	{
		return;
	}
	Summary.State = EPlaytestRecordState::Stopped;
	Summary.StoppedReason = Reason;
	Summary.Stopped.Wall = FPlatformTime::Seconds();
	Summary.Stopped.Frame = GFrameCounter;
	if (UWorld* World = BoundWorld.Get())
	{
		Summary.Stopped.GameTime = World->GetTimeSeconds() - T0;
	}
	{
		FScopeLock Guard(&PublishLock);
		Published.bStop = true;
	}
	FPlaytestRecordingRegistry::Get().DetachRenderTarget(this);

	if (bBound)
	{
		TSharedRef<FPlaytestRecorder, ESPMode::ThreadSafe> Self = AsShared();
		ENQUEUE_RENDER_COMMAND(NeoStackPlaytestRecorderRelease)(
			[Self](FRHICommandListImmediate&)
			{
				Self->ReleaseRender_RenderThread(Self->Render);
			});
		FlushRenderingCommands();
	}
	FinalizeStop();
}

void FPlaytestRecorder::FinalizeStop()
{
	if (Encoder.IsValid())
	{
		Encoder->Shutdown();
		DrainEncoder();
		Summary.Stats.DroppedStills = Encoder->DroppedCount();
		Encoder.Reset();
	}
	while (Summary.Stills.Num() > Cfg.MaxStills)
	{
		const FPlaytestStillRow& Row = Summary.Stills.Last();
		Summary.Stats.MeanLumaSum -= Row.MeanLuma;
		Summary.Stats.NearBlackFrames -= Row.NearBlackPct > 95.0f ? 1 : 0;
		IFileManager::Get().Delete(*(Summary.StillsDir / Row.File), false, false, true);
		Summary.Stills.Pop();
	}
	if (bCropFallback.load())
	{
		Summary.CaptureMode = TEXT("scene_fallback");
	}
	DrainVideo();
	if (VideoSink.IsValid() && bVideoSinkOpen)
	{
		FString Error;
		int32 FrameCount = 0;
		if (VideoSink->Finalize(Summary.Video.Path, Summary.Video.IndexPath, FrameCount, Error))
		{
			Summary.Video.FrameCount = FrameCount;
			Summary.Video.Framerate = Cfg.Framerate;
			Summary.Video.Width = Render.StageSize.X;
			Summary.Video.Height = Render.StageSize.Y;
		}
		else
		{
			Summary.Video.FallbackReason = TEXT("finalize_failed: ") + Error;
			Summary.Video.bActive = false;
		}
	}
	if (Video.IsValid() && !bVideoSinkOpen && Summary.Video.FallbackReason.IsEmpty())
	{
		Summary.Video.FallbackReason = Render.VideoFrames > 0 || DroppedVideoFrames.load() > 0
			? TEXT("no_packets_produced") : TEXT("no_frames_submitted");
	}
	Video.Reset();
	VideoSink.Reset();

	Summary.Stats.DroppedReadbacks = DroppedReadbacks.load();
	Summary.Stats.DroppedVideoFrames = DroppedVideoFrames.load();
	Summary.DurationGame = Summary.Stopped.GameTime;
	Summary.DurationWall = bBound ? Summary.Stopped.Wall - Summary.Started.Wall : 0.0;
	for (FPlaytestMark& Mark : Summary.Marks)
	{
		double Best = TNumericLimits<double>::Max();
		for (const FPlaytestStillRow& Row : Summary.Stills)
		{
			const double Dist = FMath::Abs(Row.GameTime - Mark.GameTime);
			if (Dist < Best)
			{
				Best = Dist;
				Mark.NearestStill = Row.Index;
			}
		}
	}
	if (bBound)
	{
		FlushManifest();
	}
}

void FPlaytestRecorder::FlushManifest()
{
	FString Error;
	if (!PlaytestRecordingManifest::Save(Summary, Error))
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("[playtest_record] manifest write failed for %s: %s"), *Summary.Id, *Error);
	}
	LastManifestStillCount = Summary.Stills.Num();
}

void FPlaytestRecorder::DeliverReadbacks_RenderThread(FRenderState& R)
{
	for (FReadbackSlot& Slot : R.Slots)
	{
		if (!Slot.bInFlight || !Slot.Readback.IsValid() || !Slot.Readback->IsReady())
		{
			continue;
		}
		int32 RowPitchPixels = 0;
		void* Data = Slot.Readback->Lock(RowPitchPixels);
		if (Data && RowPitchPixels >= Slot.Size.X && Slot.Size.X > 0 && Encoder.IsValid())
		{
			const int32 BytesPerPixel = GPixelFormats[Slot.Format].BlockBytes;
			FPlaytestRawFrame Frame;
			Frame.Width = Slot.Size.X;
			Frame.Height = Slot.Size.Y;
			Frame.Format = Slot.Format;
			Frame.Stamp = Slot.Stamp;
			Frame.Index = Slot.Index;
			Frame.bBurst = Slot.bBurst;
			Frame.Bytes.SetNumUninitialized(Frame.Width * Frame.Height * BytesPerPixel);
			const uint8* Source = static_cast<const uint8*>(Data);
			for (int32 Y = 0; Y < Frame.Height; ++Y)
			{
				FMemory::Memcpy(
					Frame.Bytes.GetData() + static_cast<int64>(Y) * Frame.Width * BytesPerPixel,
					Source + static_cast<int64>(Y) * RowPitchPixels * BytesPerPixel,
					Frame.Width * BytesPerPixel);
			}
			Encoder->Enqueue(MoveTemp(Frame));
		}
		if (Data)
		{
			Slot.Readback->Unlock();
		}
		Slot.bInFlight = false;
	}
}

void FPlaytestRecorder::ReleaseRender_RenderThread(FRenderState& R)
{
	FRHICommandListImmediate& RHICmdList = FRHICommandListExecutor::GetImmediateCommandList();
	RHICmdList.SubmitAndBlockUntilGPUIdle();
	DeliverReadbacks_RenderThread(R);
	if (Video.IsValid() && !R.bVideoFailed)
	{
		SubmitVideoSlot_RenderThread(R, R.VideoSlots[R.VideoWrite]);
		SubmitVideoSlot_RenderThread(R, R.VideoSlots[R.VideoWrite ^ 1]);
	}
	if (R.bVideoOpen && Video.IsValid())
	{
		Video->Close();
		R.bVideoOpen = false;
	}
	for (FReadbackSlot& Slot : R.Slots)
	{
		Slot.Readback.Reset();
		Slot.bInFlight = false;
	}
	for (FRenderState::FVideoSlot& Slot : R.VideoSlots)
	{
		Slot.Tex.SafeRelease();
		Slot.bPending = false;
	}
	R.Stage.SafeRelease();
	R.StageFormat = PF_Unknown;
}

void FPlaytestRecorder::OnBackBuffer_RenderThread(FRHICommandListImmediate& RHICmdList, const SWindow* Window, FRHITexture* BackBuffer)
{
	FPublished P;
	{
		FScopeLock Guard(&PublishLock);
		P = Published;
	}
	if (P.bStop || Window != P.Window || !BackBuffer)
	{
		return;
	}
	FRenderState& R = Render;
	DeliverReadbacks_RenderThread(R);

	// Stills follow the PIE clock (no duplicates while paused, dilation-consistent with tracks);
	// video follows wall time at its own framerate so the encoder gets real cadence.
	const double Now = FPlatformTime::Seconds();
	const bool bBurst = P.Stamp.GameTime < P.BurstUntilGameTime;
	const double StillInterval = bBurst ? FMath::Min(P.BurstInterval, P.Interval) : P.Interval;
	const bool bWantStill = P.Stamp.GameTime - R.LastStillGameTime >= StillInterval;
	const bool bWantVideo = Video.IsValid() && !R.bVideoFailed
		&& Now - R.LastVideoWall >= 1.0 / FMath::Max(1, Cfg.Framerate);
	if (!bWantStill && !bWantVideo)
	{
		return;
	}

	FRHITexture* Source = BackBuffer;
	bool bSourceIsBackBuffer = true;
	FIntRect Rect(0, 0, BackBuffer->GetSizeX(), BackBuffer->GetSizeY());
	// Once a recording has used the scene target it stays on it: switching to the backbuffer crop
	// later would change the frame size and end the video.
	if (P.bScene || !P.bCropProven || R.bSceneLatched)
	{
		const TSharedPtr<ISlateViewport> Pinned = P.WeakSlateViewport.Pin();
		if (Pinned.IsValid() && Pinned.Get() == static_cast<ISlateViewport*>(P.SceneViewport))
		{
			const FTextureRHIRef& RT = P.SceneViewport->GetRenderTargetTexture();
			if (RT.IsValid())
			{
				Source = RT.GetReference();
				bSourceIsBackBuffer = false;
				Rect = FIntRect(0, 0, RT->GetSizeX(), RT->GetSizeY());
				if (!P.bScene)
				{
					R.bSceneLatched = true;
					bCropFallback.store(true);
				}
			}
		}
	}
	if (bSourceIsBackBuffer)
	{
		if (!P.bCropProven)
		{
			return;
		}
		Rect = P.Crop;
	}
	Rect.Clip(FIntRect(0, 0, Source->GetSizeX(), Source->GetSizeY()));
	if (Rect.Width() < PlaytestRecMinCaptureDim || Rect.Height() < PlaytestRecMinCaptureDim)
	{
		return;
	}
	const EPixelFormat Format = Source->GetFormat();
	if (!PlaytestRecFormatSupported(Format))
	{
		return;
	}

	const FIntPoint Size = Rect.Size();
	if (!R.Stage.IsValid() || R.StageSize != Size || R.StageFormat != Format)
	{
		const FRHITextureCreateDesc Desc = FRHITextureCreateDesc::Create2D(TEXT("NeoStackPlaytestStage"), Size.X, Size.Y, Format)
			.SetFlags(ETextureCreateFlags::ShaderResource | ETextureCreateFlags::RenderTargetable)
			.SetInitialState(ERHIAccess::CopyDest);
		R.Stage = RHICmdList.CreateTexture(Desc);
		R.StageSize = Size;
		R.StageFormat = Format;
		for (FRenderState::FVideoSlot& Slot : R.VideoSlots)
		{
			Slot.Tex.SafeRelease();
			Slot.bPending = false;
		}
		UE_LOG(LogNeoStackAI, Log, TEXT("[playtest_record] stage %dx%d format=%s source=%s crop_proven=%d"),
			Size.X, Size.Y, GPixelFormats[Format].Name, bSourceIsBackBuffer ? TEXT("backbuffer") : TEXT("viewport_rt"), P.bCropProven ? 1 : 0);
		if (R.bVideoOpen)
		{
			// The MP4 init segment carries the first size; a resize cannot be spliced into the same track.
			FailVideo_RenderThread(R, TEXT("viewport_resized"));
		}
	}

	RHICmdList.Transition(FRHITransitionInfo(Source, ERHIAccess::Unknown, ERHIAccess::CopySrc));
	RHICmdList.Transition(FRHITransitionInfo(R.Stage, ERHIAccess::Unknown, ERHIAccess::CopyDest));
	FRHICopyTextureInfo CopyInfo;
	CopyInfo.Size = FIntVector(Size.X, Size.Y, 1);
	CopyInfo.SourcePosition = FIntVector(Rect.Min.X, Rect.Min.Y, 0);
	RHICmdList.CopyTexture(Source, R.Stage, CopyInfo);
	RHICmdList.Transition(FRHITransitionInfo(Source, ERHIAccess::CopySrc, bSourceIsBackBuffer ? ERHIAccess::Present : ERHIAccess::SRVMask));
	RHICmdList.Transition(FRHITransitionInfo(R.Stage, ERHIAccess::CopyDest, ERHIAccess::CopySrc));

	if (bWantStill)
	{
		FReadbackSlot* Free = nullptr;
		for (FReadbackSlot& Slot : R.Slots)
		{
			if (!Slot.bInFlight)
			{
				Free = &Slot;
				break;
			}
		}
		if (Free)
		{
			if (!Free->Readback.IsValid())
			{
				Free->Readback = MakeUnique<FRHIGPUTextureReadback>(TEXT("NeoStackPlaytestReadback"));
			}
			Free->Readback->EnqueueCopy(RHICmdList, R.Stage);
			Free->bInFlight = true;
			Free->Stamp = P.Stamp;
			Free->bBurst = bBurst;
			Free->Index = R.NextIndex++;
			Free->Size = Size;
			Free->Format = Format;
			R.LastStillGameTime = P.Stamp.GameTime;
		}
		else
		{
			DroppedReadbacks.fetch_add(1);
		}
	}

	if (bWantVideo)
	{
		// The encoder reads the texture outside the RHI command stream, so a frame is only handed
		// over one capture later, after the present in between has flushed its blit through the GPU.
		FRenderState::FVideoSlot& Write = R.VideoSlots[R.VideoWrite];
		if (!Write.Tex.IsValid())
		{
			Write.Tex = PlaytestRecCreateVideoTexture(Size);
		}
		PlaytestRecBlit_RenderThread(RHICmdList, R.Stage, Write.Tex);
		Write.GameTime = P.Stamp.GameTime;
		Write.Wall = Now;
		{
			FScopeLock Guard(&PublishLock);
			Write.bKey = Published.bForceKeyframe;
			Published.bForceKeyframe = false;
		}
		Write.bPending = true;
		R.VideoWrite ^= 1;
		R.LastVideoWall = Now;
		SubmitVideoSlot_RenderThread(R, R.VideoSlots[R.VideoWrite]);
	}
}

void FPlaytestRecorder::FailVideo_RenderThread(FRenderState& R, const FString& Reason)
{
	if (R.bVideoOpen && Video.IsValid())
	{
		Video->Close();
	}
	R.bVideoOpen = false;
	R.bVideoFailed = true;
	for (FRenderState::FVideoSlot& Slot : R.VideoSlots)
	{
		Slot.bPending = false;
	}
	{
		FScopeLock Guard(&VideoErrorLock);
		if (VideoOpenError.IsEmpty())
		{
			VideoOpenError = Reason;
		}
	}
	bVideoOpenFailed.store(true);
}

void FPlaytestRecorder::SubmitVideoSlot_RenderThread(FRenderState& R, FRenderState::FVideoSlot& Slot)
{
	if (!Slot.bPending || !Slot.Tex.IsValid() || !Video.IsValid() || R.bVideoFailed)
	{
		return;
	}
	Slot.bPending = false;
	if (!R.bVideoOpen)
	{
		FPlaytestVideoConfig Config;
		Config.Width = Slot.Tex->GetSizeX();
		Config.Height = Slot.Tex->GetSizeY();
		Config.Framerate = Cfg.Framerate;
		Config.Bitrate = Cfg.Bitrate;
		Config.Codec = Cfg.Codec;
		Config.Format = PF_B8G8R8A8;
		FString Error;
		if (!Video->Open(Config, Error))
		{
			FailVideo_RenderThread(R, Error);
			return;
		}
		R.bVideoOpen = true;
	}
	const bool bKey = Slot.bKey || (R.VideoFrames % FMath::Max(1, Cfg.Framerate * 2)) == 0;
	if (R.VideoT0Wall < 0.0)
	{
		R.VideoT0Wall = Slot.Wall;
	}
	// The encoder keeps one millisecond timestamp per frame; it is the only key that survives into the packet.
	const uint64 VideoMs = static_cast<uint64>(FMath::RoundToInt64((Slot.Wall - R.VideoT0Wall) * 1000.0));
	{
		FScopeLock Guard(&VideoStampLock);
		if (VideoStamps.Num() > 1024)
		{
			VideoStamps.Reset();
		}
		VideoStamps.Add(VideoMs, Slot.GameTime);
	}
	// Half a millisecond keeps the encoder's truncating seconds-to-ms conversion on VideoMs.
	if (Video->SubmitFrame(Slot.Tex, (static_cast<double>(VideoMs) + 0.5) / 1000.0, bKey))
	{
		++R.VideoFrames;
	}
	else
	{
		DroppedVideoFrames.fetch_add(1);
	}
}
