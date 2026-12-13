// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatTerminal.h"
#include "NativeChat/NativeChatTerminalModel.h"
#include "Framework/Application/SlateApplication.h"
#include "Slate/WidgetRenderer.h"
#include "Rendering/SlateRenderer.h"
#include "Fonts/FontCache.h"
#include "Engine/TextureRenderTarget2D.h"
#include "RenderingThread.h"
#include "RHI.h"
#include "ImageUtils.h"
#include "HAL/FileManager.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

namespace NeoStackNativeChat
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeTerminalKeyboardTest,"NeoStack.NativeChat.Terminal.KeyboardWidget",
	EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FNativeTerminalKeyboardTest::RunTest(const FString&)
{
	if(!TestTrue(TEXT("Slate initialized"),FSlateApplication::IsInitialized()))return false;
	Terminal::FScreen Model;FString Input;
	const auto Screen=BuildNativeTerminalScreenForTest(Model.Snapshot(),[&](const FString& Text){Input+=Text;});
	const FKeyEvent CtrlC(EKeys::C,FModifierKeysState(false,false,true,false,false,false,false,false,false),0,false,0,0);
	TestTrue(TEXT("Actual viewport handles Ctrl-C"),Screen->OnKeyDown(FGeometry(),CtrlC).IsEventHandled());
	TestEqual(TEXT("Actual viewport sends interrupt to its input sink"),Input,FString::Chr(3));
	Input.Reset();Screen->OnKeyChar(FGeometry(),FCharacterEvent('x',FModifierKeysState(),0,false));
	Screen->OnKeyDown(FGeometry(),FKeyEvent(EKeys::Enter,FModifierKeysState(),0,false,0,0));
	TestEqual(TEXT("Typing and Enter reach the same input sink"),Input,FString(TEXT("x\r")));
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeTerminalRenderingTest,"NeoStack.NativeChat.Terminal.Rendering",
	EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter|EAutomationTestFlags::NonNullRHI)
bool FNativeTerminalRenderingTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	if(!TestTrue(TEXT("Slate and real renderer available"),FSlateApplication::IsInitialized() && GDynamicRHI!=nullptr))return false;
	if(FParse::Param(FCommandLine::Get(),TEXT("NSRequireAMDRendering")) && !TestEqual(TEXT("Required AMD adapter"),GRHIVendorId,uint32(0x1002)))return false;
	AddInfo(FString::Printf(TEXT("Terminal synthetic screen renderer: %s; no PTY launched"),*GRHIAdapterName));
	const auto FontCache=FSlateApplication::Get().GetRenderer()->GetFontCache();
	for(uint32 Codepoint:{uint32(0x754c),uint32(0x0301)})
	{
		float FontScale=1.0f;const auto Font=NativeTerminalFontForTest(Codepoint==0x0301);
		const auto& Face=FontCache->GetFontDataForCodepoint(Font,Codepoint,FontScale);
		if(!TestTrue(TEXT("Production terminal font resolves actual glyph without last-resort boxes"),FontCache->CanLoadCodepoint(Face,Codepoint,EFontFallback::FF_NoFallback)))return false;
	}
	// Include a non-composable cluster; simply replacing e + acute with é
	// would not cover placement of a separate combining glyph.
	const auto Cluster=FontCache->ShapeUnidirectionalText(TEXT("x\u0301"),NativeTerminalFontForTest(true),1.0f,TextBiDi::ETextDirection::LeftToRight,ETextShapingMethod::FullShaping);
	if(!TestTrue(TEXT("Combining cell produces a shaped glyph sequence"),Cluster->GetGlyphsToRender().Num()>0))return false;
	for(const auto& Glyph:Cluster->GetGlyphsToRender())if(Glyph.bIsVisible && !TestTrue(TEXT("Combining sequence contains no missing glyph"),Glyph.GlyphIndex!=0))return false;
	Terminal::FScreen Model(32,12);
	const FString Output=TEXT("\x1b[32mproject>\x1b[0m build\r\n\x1b[44;97m Compiling native terminal \x1b[0m\r\n\x1b[33m[2/3] Linking\x1b[0m\r\n\x1b[4mUnicode: 界|e\u0301|x\u0301|\x1b[0m\r\n\x1b[38;2;240;90;130mcolored output\x1b[0m\r\nproject> ");
	const FTCHARToUTF8 Bytes(*Output);Model.Feed(MakeArrayView(reinterpret_cast<const uint8*>(Bytes.Get()),Bytes.Length()));
	const FString Directory=FPaths::ProjectSavedDir()/TEXT("Automation/NativeTerminalRendering");IFileManager::Get().MakeDirectory(*Directory,true);
	FWidgetRenderer Renderer(true,false);int32 Captures=0;
	for(int32 Width:{320,720})for(float Scale:{1.0f,1.25f})
	{
		const auto Screen=BuildNativeTerminalScreenForTest(Model.Snapshot());const FVector2D Pixels(Width*Scale,320*Scale);
		auto* Target=FWidgetRenderer::CreateTargetFor(Pixels,TF_Bilinear,true);if(!TestNotNull(TEXT("Render target"),Target))return false;Target->AddToRoot();
		for(int32 Pass=0;Pass<4;++Pass)
		{
			Renderer.DrawWidget(Target,Screen,Scale,Pixels,.016f);FlushRenderingCommands();
			const auto SlateRenderer=FSlateApplication::Get().GetRenderer();FSlateRenderer::FScopedAcquireDrawBuffer Empty(*SlateRenderer);
			SlateRenderer->DrawWindows(Empty.GetDrawBuffer());FlushRenderingCommands();
		}
		TArray<FColor> Bitmap;if(TestTrue(TEXT("Pixels read"),Target->GameThread_GetRenderTargetResource()->ReadPixels(Bitmap)))
		{
			int32 Colored=0;for(auto& P:Bitmap){if(FMath::Max3(P.R,P.G,P.B)-FMath::Min3(P.R,P.G,P.B)>35)++Colored;P.A=255;}
			TestTrue(TEXT("ANSI foreground/background actually rendered"),Colored>200);
			TArray64<uint8> Png;FImageUtils::PNGCompressImageArray(FMath::RoundToInt(Pixels.X),FMath::RoundToInt(Pixels.Y),MakeArrayView(Bitmap),Png);
			const FString Name=FString::Printf(TEXT("terminal-%d-dpi%d.png"),Width,FMath::RoundToInt(Scale*100));
			if(TestTrue(TEXT("Synthetic screen capture written"),FFileHelper::SaveArrayToFile(Png,*(Directory/Name))))++Captures;
		}
		Target->RemoveFromRoot();
	}
	TestEqual(TEXT("Both widths and scales rendered"),Captures,4);return true;
}
}
#endif
