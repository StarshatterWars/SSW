// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatAgentAuthSettings.h"
#include "NativeChat/NativeChatStyle.h"
#include "Framework/Application/SlateApplication.h"
#include "Slate/WidgetRenderer.h"
#include "Rendering/SlateRenderer.h"
#include "Engine/TextureRenderTarget2D.h"
#include "RenderingThread.h"
#include "RHI.h"
#include "ImageUtils.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Text/STextBlock.h"

namespace NeoStackNativeChat
{
namespace
{
TSharedPtr<SWidget> FindAuthRenderControl(const TSharedRef<SWidget>& Root, FName Tag)
{
	if (Root->GetTag() == Tag) return Root;
	FChildren* Children = Root->GetChildren();
	for (int32 Index = 0; Index < Children->Num(); ++Index)
		if (auto Found = FindAuthRenderControl(Children->GetChildAt(Index), Tag)) return Found;
	return nullptr;
}

TSharedPtr<FJsonObject> AuthRenderStatus(const FString& State, const NeoStackNativeAgentAuth::FContext& Context)
{
	TSharedPtr<FJsonObject> Result;
	FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(TEXT(R"({
		"agentId":"render-agent","hostInstanceId":"render-host",
		"selection":{"available":true,"revision":"render-revision-1","methodId":null},
		"evidence":{"source":"current_connection","connectionGeneration":"1","reportRevision":"1",
		"lastReportRejected":false,"methodsError":null,"connectionReady":true,"accountState":"reported",
		"reported":{"kind":"account","label":"Fixture development account with a deliberately long display name",
		"detail":null,"account":{"email":"fixture.developer@example.invalid","organization":"Fixture organization","plan":"Fixture enterprise development plan"}},
		"methods":[
		{"id":"api-key","name":"API key","description":null,"kind":"agent","executable":true},
		{"id":"enterprise-account","name":"Use an existing enterprise development account with additional organization options",
		"description":"Use the account already available to this agent. This fixture description is intentionally long to check wrapping within narrow settings bodies without clipping the controls below it.","kind":"agent","executable":true},
		{"id":"terminal","name":"Interactive terminal sign-in","description":"Not supported by this interface.","kind":"terminal","executable":false}]}}
	)")), Result);
	if (!Result) return nullptr;
	Result->SetStringField(TEXT("agentId"), Context.ProviderId);
	const auto Evidence = Result->GetObjectField(TEXT("evidence"));
	if (State.StartsWith(TEXT("codex-")))
	{
		const auto Methods = Evidence->GetArrayField(TEXT("methods"));
		Methods[1]->AsObject()->SetStringField(TEXT("id"), TEXT("chat-gpt"));
		Methods[1]->AsObject()->SetStringField(TEXT("name"), TEXT("ChatGPT"));
		Methods[1]->AsObject()->SetStringField(TEXT("description"), TEXT("Use your ChatGPT account."));
		Evidence->SetStringField(TEXT("accountState"), TEXT("unknown"));
		Evidence->SetStringField(TEXT("reportRevision"), TEXT("0"));
		Evidence->SetField(TEXT("reported"), MakeShared<FJsonValueNull>());
	}
	if (State == TEXT("choices"))
	{
		Evidence->SetStringField(TEXT("source"), TEXT("saved_chat"));
		Evidence->SetStringField(TEXT("sessionId"), Context.SessionId);
		Evidence->SetStringField(TEXT("recordSequence"), TEXT("7"));
		Evidence->SetNumberField(TEXT("recordTimestampMs"), 1);
		Evidence->SetBoolField(TEXT("historyTruncated"), false);
		Evidence->SetBoolField(TEXT("connectionReady"), false);
		Evidence->SetStringField(TEXT("accountState"), TEXT("unknown"));
		Evidence->SetField(TEXT("reported"), MakeShared<FJsonValueNull>());
		for (const TCHAR* Field : {TEXT("connectionGeneration"), TEXT("reportRevision"), TEXT("lastReportRejected"), TEXT("methodsError")})
			Evidence->RemoveField(Field);
	}
	else if (State == TEXT("stale"))
	{
		Evidence->SetBoolField(TEXT("connectionReady"), false);
		Evidence->SetStringField(TEXT("accountState"), TEXT("stale"));
	}
	return Result;
}

// Every callback/capture is owned. Only the two fake auth-selection RPCs are
// accepted; no host lookup, credentials, client process, or real settings write.
struct FAuthRenderWire
{
	TArray<FString> Calls;
	TSharedPtr<FJsonObject> Status;
	NeoStackNativeAgentAuth::FTransport::FCallback PendingSave;
};
NeoStackNativeAgentAuth::FTransport AuthRenderTransport(const TSharedRef<FAuthRenderWire>& Wire, const NeoStackNativeAgentAuth::FContext& Context)
{
	using namespace NeoStackNativeAgentAuth;
	FTransport Transport;
	Transport.GetConnection = [Project = Context.ProjectDirectory]
	{ return FConnection{TEXT("render-connection"), true, true, Project}; };
	Transport.SendRequest = [Wire](const FConnection&, const FString& Method, const TSharedPtr<FJsonObject>&, FTransport::FCallback Complete)
	{
		Wire->Calls.Add(Method);
		if (Method == TEXT("runtime.auth_status")) Complete(true, Wire->Status);
		else if (Method == TEXT("runtime.auth_select")) Wire->PendingSave = MoveTemp(Complete);
		else return false;
		return true;
	};
	return Transport;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAgentAuthRenderingTest, "NeoStack.NativeChat.AgentAuth.Rendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeAgentAuthRenderingTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	using namespace NeoStackNativeAgentAuth;
	if (!TestTrue(TEXT("Auth rendering requires initialized Slate and a real RHI"), FSlateApplication::IsInitialized() && !GUsingNullRHI)) return false;
	// Opt-in local hardware constraint, never an AMD requirement for general CI.
	if (FParse::Param(FCommandLine::Get(), TEXT("NSRequireAMDRendering"))
		&& !TestEqual(TEXT("Requested AMD render adapter is active"), GRHIVendorId, uint32(0x1002))) return false;
	AddInfo(FString::Printf(TEXT("Auth rendering adapter: %s; vendor=%x"), *GRHIAdapterName, GRHIVendorId));
	const FString Output = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Automation/NativeAgentAuthRendering"));
	if (!TestTrue(TEXT("Owned screenshot directory created"), IFileManager::Get().MakeDirectory(*Output, true))) return false;
	// Apply display gamma in Slate once, using a forced-linear target so the
	// render-target hardware does not apply another sRGB conversion.
	FWidgetRenderer Renderer(true);
	FString Metrics = TEXT("image,tag,x,y,width,height\n");
	TMap<FString, FVector4d> IdleActionPositions;
	for (const FString State : {FString(TEXT("choices")), FString(TEXT("account")), FString(TEXT("stale")), FString(TEXT("pending")), FString(TEXT("codex-direct")), FString(TEXT("codex-details"))})
	{
		for (const int32 Width : {320, 400, 720, 1024}) for (const float Scale : {1.0f, 1.25f})
		{
			const bool Direct = State.StartsWith(TEXT("codex-"));
			const bool Expanded = State == TEXT("codex-details");
			if (Direct ? Width != 320 && Width != 1024 : Width == 1024) continue;
			const FContext Context{FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()), Direct ? TEXT("codex") : TEXT("render-agent"), TEXT("render-chat"), TEXT("render-config")};
			const auto Wire = MakeShared<FAuthRenderWire>();
			Wire->Status = AuthRenderStatus(State, Context);
			if (!TestTrue(TEXT("Render fixture JSON created"), Wire->Status.IsValid())) return false;
			const auto Operation = FOperation::CreateForTransport(Context, AuthRenderTransport(Wire, Context));
			int32 Continuations = 0;
			TFunction<bool(const FContext&, const FString&, FString&)> OnSignIn;
			if (Direct) OnSignIn = [&](const FContext&, const FString&, FString&) { ++Continuations; return true; };
			const auto Panel = BuildNativeAgentAuthSettings(Context, Operation, {}, MoveTemp(OnSignIn));
			const auto Details = FindAuthRenderControl(Panel, TEXT("NativeAuth.Details"));
			if (!TestTrue(TEXT("One shared Details control exists"), Details.IsValid())) { ShutdownNativeAgentAuthSettings(Panel); return false; }
			if (Expanded) StaticCastSharedPtr<SExpandableArea>(Details)->SetExpanded(true);
			if (!TestEqual(TEXT("Strict payload accepted by real operation"), Operation->GetSnapshot().State, EState::Ready))
			{ ShutdownNativeAgentAuthSettings(Panel); return false; }
			TestEqual(TEXT("Opening performs only one injected status request"), Wire->Calls.Num(), 1);
			TestFalse(TEXT("Unsupported terminal method is not selectable"), SelectNativeAgentAuthMethodForTest(Panel, TEXT("terminal")));
			if (!Direct) TestTrue(TEXT("Explicit long method can be selected"), SelectNativeAgentAuthMethodForTest(Panel, TEXT("enterprise-account")));
			else
			{
				const auto Label = FindAuthRenderControl(Panel, TEXT("NativeAuth.PrimaryLabel"));
				TestTrue(TEXT("Direct auth retains shared action text"), Label.IsValid());
				if (Label) TestEqual(TEXT("Direct sign-in is named without opening the method picker"),
					StaticCastSharedPtr<STextBlock>(Label)->GetText().ToString(), FString(TEXT("Continue with ChatGPT")));
				const auto Primary = FindAuthRenderControl(Panel, TEXT("NativeAuth.Save"));
				TestTrue(TEXT("Direct sign-in is available without selecting a method"), Primary && Primary->IsEnabled());
			}
			if (State == TEXT("pending"))
			{
				TestTrue(TEXT("Save enters held injected transport"), SaveNativeAgentAuthMethodForTest(Panel));
				TestEqual(TEXT("Real operation is saving"), Operation->GetSnapshot().State, EState::Saving);
				TestTrue(TEXT("Pending callback is retained only by fixture"), static_cast<bool>(Wire->PendingSave));
			}
			const auto Root = SNew(SBorder).BorderImage(&FNativeChatStyle::Get().Panel).Padding(12)[Panel];
			const FVector2D Pixels(Width * Scale, 760 * Scale);
			UTextureRenderTarget2D* Target = FWidgetRenderer::CreateTargetFor(Pixels, TF_Bilinear, false);
			if (!TestNotNull(TEXT("Off-screen target allocated"), Target)) { ShutdownNativeAgentAuthSettings(Panel); return false; }
			Target->AddToRoot();
			for (int32 Pass = 0; Pass < 4; ++Pass)
			{
				Renderer.DrawWidget(Target, Root, Scale, Pixels, 0.016f);
				FlushRenderingCommands();
				// FWidgetRenderer updates fonts but not the main vector-icon atlas.
				// Empty buffer updates resources without painting a desktop window.
				const auto SlateRenderer = FSlateApplication::Get().GetRenderer();
				FSlateRenderer::FScopedAcquireDrawBuffer Empty(*SlateRenderer);
				SlateRenderer->DrawWindows(Empty.GetDrawBuffer());
				FlushRenderingCommands();
			}
			const FString Name = FString::Printf(TEXT("%s-%d-dpi%d.png"), *State, Width, FMath::RoundToInt(Scale * 100));
			TArray<FColor> Bitmap;
			// The Slate renderer already applied display gamma; preserve its bytes.
			FReadSurfaceDataFlags ReadFlags; ReadFlags.SetLinearToGamma(false);
			const bool bRead = Target->GameThread_GetRenderTargetResource()->ReadPixels(Bitmap, ReadFlags);
			TestTrue(TEXT("Auth pixels read back"), bRead);
			if (bRead)
			{
				const FColor ExpectedPanel = FNativeChatStyle::Get().Panel.GetTint(FWidgetStyle()).ToFColorSRGB();
				const int32 SampleOffset = FMath::RoundToInt(4 * Scale);
				const int32 SampleIndex = SampleOffset * FMath::RoundToInt(Pixels.X) + SampleOffset;
				if (TestTrue(TEXT("Uncovered panel sample exists"), Bitmap.IsValidIndex(SampleIndex)))
				{
					const FColor ActualPanel = Bitmap[SampleIndex];
					TestTrue(FString::Printf(TEXT("Panel readback matches resolved theme in %s (actual %s, expected %s)"),
						*Name, *ActualPanel.ToHex(), *ExpectedPanel.ToHex()),
						FMath::Abs(int32(ActualPanel.R) - ExpectedPanel.R) <= 4
						&& FMath::Abs(int32(ActualPanel.G) - ExpectedPanel.G) <= 4
						&& FMath::Abs(int32(ActualPanel.B) - ExpectedPanel.B) <= 4);
				}
				for (FColor& Pixel : Bitmap) Pixel.A = 255;
				TArray64<uint8> Png;
				FImageUtils::PNGCompressImageArray(FMath::RoundToInt(Pixels.X), FMath::RoundToInt(Pixels.Y), MakeArrayView(Bitmap), Png);
				TestTrue(TEXT("Auth screenshot written"), FFileHelper::SaveArrayToFile(Png, *(Output / Name)));
			}
			for (const FName Tag : {FName("NativeAuth.Status"), FName("NativeAuth.Account"), FName("NativeAuth.Picker"),
				FName("NativeAuth.Save"), FName("NativeAuth.PrimaryLabel"), FName("NativeAuth.Clear"), FName("NativeAuth.Refresh"), FName("NativeAuth.Cancel"), FName("NativeAuth.Recovery"), FName("NativeAuth.Details")})
			{
				if (!Expanded && (Tag == FName("NativeAuth.Account") || Tag == FName("NativeAuth.Clear") || Tag == FName("NativeAuth.Recovery"))) continue;
				const auto Control = FindAuthRenderControl(Panel, Tag);
				if (!TestTrue(TEXT("Expected auth control exists"), Control.IsValid())) continue;
				if (!Control->GetVisibility().IsVisible()) continue;
				const FGeometry Geometry = Control->GetCachedGeometry();
				const FVector2D Position = Geometry.GetAbsolutePosition(), Size = Geometry.GetAbsoluteSize();
				TestTrue(FString::Printf(TEXT("%s fits width/height in %s"), *Tag.ToString(), *Name),
					Position.X >= 0 && Position.Y >= 0 && Position.X + Size.X <= Pixels.X + 1 && Position.Y + Size.Y <= Pixels.Y + 1);
				Metrics += FString::Printf(TEXT("%s,%s,%.2f,%.2f,%.2f,%.2f\n"), *Name, *Tag.ToString(), Position.X, Position.Y, Size.X, Size.Y);
			}
			const auto Save = FindAuthRenderControl(Panel, TEXT("NativeAuth.Save"));
			if (Direct)
			{
				const auto Content = FindAuthRenderControl(Panel, TEXT("NativeAuth.Content"));
				TestTrue(TEXT("Direct sign-in uses bounded journey width"), Content && Content->GetCachedGeometry().GetLocalSize().X <= 420.1f);
				TestTrue(TEXT("Direct sign-in has viewport whitespace above"), Save && Save->GetCachedGeometry().GetAbsolutePosition().Y >= Pixels.Y * .19f);
			}
			const auto Refresh = FindAuthRenderControl(Panel, TEXT("NativeAuth.Refresh"));
			const auto Recovery = FindAuthRenderControl(Panel, TEXT("NativeAuth.Recovery"));
			if (Save && Refresh && Recovery)
			{
				const auto S = Save->GetCachedGeometry().GetAbsolutePosition(), R = Refresh->GetCachedGeometry().GetAbsolutePosition();
				const auto Text = Recovery->GetCachedGeometry().GetAbsolutePosition();
				const FVector4d Positions(R.X - S.X, R.Y - S.Y, Text.X - S.X, Text.Y - S.Y);
				const FString Layout = FString::Printf(TEXT("%d-%.2f"), Width, Scale);
				if (State == TEXT("account")) IdleActionPositions.Add(Layout, Positions);
				if (State == TEXT("pending"))
				{
					const auto* Before = IdleActionPositions.Find(Layout);
					TestTrue(TEXT("Pending stop action does not reflow secondary actions or recovery"), Before && Before->Equals(Positions, 0.1));
					TestFalse(TEXT("Pending save prevents another save"), Save->IsEnabled());
				}
			}
			TestEqual(TEXT("Only expected injected requests were sent"), Wire->Calls.Num(), State == TEXT("pending") ? 2 : 1);
			TestEqual(TEXT("Rendering never starts sign-in"), Continuations, 0);
			ShutdownNativeAgentAuthSettings(Panel);
			Wire->PendingSave = {};
			Target->RemoveFromRoot();
		}
	}
	FlushRenderingCommands();
	TestTrue(TEXT("Auth geometry metrics saved"), FFileHelper::SaveStringToFile(Metrics, *(Output / TEXT("geometry.csv"))));
	AddInfo(TEXT("Auth captures saved under the project Saved/Automation/NativeAgentAuthRendering directory."));
	return true;
}
}
#endif
