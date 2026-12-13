// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatMCPSettings.h"
#include "NativeChat/NativeChatStyle.h"
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"

namespace NeoStackNativeChat::MCPRendering
{
TSharedPtr<SWidget> Find(const TSharedRef<SWidget>& Root, FName Tag)
{
    if (Root->GetTag() == Tag) return Root;
    auto* Children = Root->GetChildren();
    for (int32 I = 0; I < Children->Num(); ++I) if (auto W = Find(Children->GetChildAt(I), Tag)) return W;
    return nullptr;
}
int32 Disclosures(const TSharedRef<SWidget>& Root)
{
    int32 Count = Root->GetType() == FName("SExpandableArea") ? 1 : 0;
    auto* Children = Root->GetChildren();
    for (int32 I = 0; I < Children->Num(); ++I) Count += Disclosures(Children->GetChildAt(I));
    return Count;
}
class FRender final : public IAutomationLatentCommand
{
public:
    explicit FRender(FAutomationTestBase* InTest) : Test(InTest)
    {
        SavedFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
        Panel = BuildNativeMCPSettingsForTest(ResolveNativeMCPEndpoint(true, 9472, 9315));
        // Match NativeSettings.Body's surrounding page inset, without adding a
        // second product inset inside the embedded MCP page.
        Root = SNew(SBorder).BorderImage(&FNativeChatStyle::Get().Panel)
            .Padding_Lambda([this] { return Stage < 4 ? FMargin(8,24) : FMargin(20,24); })[Panel.ToSharedRef()];
        Window = SNew(SWindow).Title(FText::FromString(TEXT("Connect apps settings fixture"))).ClientSize(FVector2D(320,800))[Root.ToSharedRef()];
        FSlateApplication::Get().AddWindow(Window.ToSharedRef(), true);
    }
    ~FRender() override { Cleanup(); }
    bool Update() override
    {
        if (FPlatformTime::Seconds() - Started > 25) { Test->AddError(TEXT("Connect apps render timed out")); Cleanup(); return true; }
        if (GFrameCounter < After || !FMath::IsNearlyEqual(Root->GetCachedGeometry().GetLocalSize().X, Stage < 4 ? 320.f : 1024.f, 3.f)) return false;
        switch (Stage)
        {
        case 0:
            Test->TestEqual(TEXT("Actual settings welcome owns one disclosure"), Disclosures(Panel.ToSharedRef()), 1);
            Capture(TEXT("welcome-320")); OpenDetails(); break;
        case 1: Capture(TEXT("details-320")); Click("NativeSettings.MCP.Advanced"); break;
        case 2:
            Test->TestEqual(TEXT("Advanced owns one supporting Details disclosure"), Disclosures(Panel.ToSharedRef()), 1);
            Capture(TEXT("advanced-320")); Click("NativeSettings.MCP.Back"); OpenDetails(); Click("NativeSettings.MCP.Management"); break;
        case 3:
            Test->TestEqual(TEXT("Management has its own single disclosure"), Disclosures(Panel.ToSharedRef()), 1);
            Capture(TEXT("management-320")); Click("NativeSettings.MCP.Back"); Window->Resize(FVector2D(1024,800)); break;
        case 4: Capture(TEXT("welcome-1024")); OpenDetails(); break;
        case 5: Capture(TEXT("details-1024")); Click("NativeSettings.MCP.Advanced"); break;
        case 6: Capture(TEXT("advanced-1024")); Click("NativeSettings.MCP.Back"); OpenDetails(); Click("NativeSettings.MCP.Management"); break;
        case 7: Capture(TEXT("management-1024")); Cleanup(); return true;
        }
        ++Stage; After = GFrameCounter + 4; return false;
    }
private:
    void Click(FName Tag)
    {
        const auto W = Find(Panel.ToSharedRef(), Tag);
        if (Test->TestTrue(*FString::Printf(TEXT("Owned action %s exists"), *Tag.ToString()), W.IsValid()))
            StaticCastSharedPtr<SButton>(W)->SimulateClick();
    }
    void OpenDetails()
    {
        const auto W = Find(Panel.ToSharedRef(), "NativeSettings.MCP.Details");
        if (Test->TestTrue(TEXT("Shared Details exists"), W.IsValid())) StaticCastSharedPtr<SExpandableArea>(W)->SetExpanded(true);
    }
    void Capture(const TCHAR* Name)
    {
        for (const FName Tag : {FName("NativeSettings.MCP.Back"), FName("NativeSettings.MCP.CopyConfig")})
        {
            if (const auto Control = Find(Panel.ToSharedRef(),Tag))
            {
                const auto& Outer=Root->GetCachedGeometry(); const auto& Inner=Control->GetCachedGeometry();
                const auto Start=Outer.AbsoluteToLocal(Inner.LocalToAbsolute(FVector2D::ZeroVector));
                const auto End=Outer.AbsoluteToLocal(Inner.LocalToAbsolute(Inner.GetLocalSize()));
                Test->TestTrue(TEXT("Subpage return and primary action are visible without scrolling"), Start.Y>=0 && End.Y<=Outer.GetLocalSize().Y && Start.X>=7 && End.X<=Outer.GetLocalSize().X-7);
            }
        }
        TArray<FColor> Pixels; FIntVector Size;
        if (!Test->TestTrue(TEXT("Actual settings produces real pixels"), FSlateApplication::Get().TakeScreenshot(Root.ToSharedRef(), Pixels, Size) && !Pixels.IsEmpty())) return;
        const FString Path = FPaths::ProjectSavedDir() / TEXT("Automation/NativeMCPSettingsRendering") / (FString(Name) + TEXT(".png"));
        IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
        Test->TestTrue(TEXT("Settings screenshot saved"), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), Size.X, Size.Y)));
    }
    void Cleanup()
    {
        if (!Panel) return;
        ShutdownNativeMCPSettings(Panel.ToSharedRef()); Panel.Reset();
        Window->SetContent(SNullWidget::NullWidget);
        FSlateApplication::Get().RequestDestroyWindow(Window.ToSharedRef());
        if (const auto Focus = SavedFocus.Pin()) FSlateApplication::Get().SetKeyboardFocus(Focus);
    }
    FAutomationTestBase* Test; TSharedPtr<SWidget> Panel, Root; TSharedPtr<SWindow> Window; TWeakPtr<SWidget> SavedFocus;
    double Started = FPlatformTime::Seconds(); uint64 After = GFrameCounter + 4; int32 Stage = 0;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeMCPSettingsRendering, "NeoStack.NativeChat.Settings.MCPRendering",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeMCPSettingsRendering::RunTest(const FString&)
{
    if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
    ADD_LATENT_AUTOMATION_COMMAND(NeoStackNativeChat::MCPRendering::FRender(this)); return true;
}
#endif
