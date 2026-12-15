#include "FlightTacticalReferenceDlg.h"
#include "CreditsContent.h"
#include "RepairManual.h"
#include "OrionOpsManual.h"
#include "MissionUIStyle.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Text/SRichTextBlock.h"
#include "Widgets/Text/STextBlock.h"
#include "Styling/SlateStyle.h"
#include "ForcesDlg.h"
#include "ShipSystemIcon.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SBoxPanel.h"
#include "FlightReferencePanel.h"
#include "ShipBriefingPreview.h"
#include "SystemMapPanel.h"
#include "Blueprint/WidgetTree.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace
{
const FSlateStyleSet& ManualStyles()
{
    static const auto Styles=[]()
    {
        auto Result=MakeUnique<FSlateStyleSet>(TEXT("TacticalReference.Manual"));
        Result->Set(TEXT("Body"),FTextBlockStyle().SetFont(MissionUIStyle::GetRowFont(14)).SetColorAndOpacity(FLinearColor(.86f,.91f,.95f)));
        Result->Set(TEXT("Title"),FTextBlockStyle().SetFont(MissionUIStyle::GetRowFont(24)).SetColorAndOpacity(FLinearColor::White));
        Result->Set(TEXT("Chapter"),FTextBlockStyle().SetFont(MissionUIStyle::GetRowFont(19)).SetColorAndOpacity(FLinearColor(.4f,.86f,1.f)));
        Result->Set(TEXT("Subheading"),FTextBlockStyle().SetFont(MissionUIStyle::GetRowFont(16)).SetColorAndOpacity(FLinearColor(.7f,.91f,1.f)));
        Result->Set(TEXT("Warning"),FTextBlockStyle().SetFont(MissionUIStyle::GetRowFont(14)).SetColorAndOpacity(FLinearColor(1.f,.73f,.37f)));
        return Result;
    }();
    return *Styles;
}

TSharedRef<SWidget> MakeManual(const TCHAR* Filename)
{
    FString Text;
    const auto Path=FPaths::ProjectContentDir()/TEXT("Data/Manuals")/Filename;
    if(!FFileHelper::LoadFileToString(Text,*Path)||Text.TrimStartAndEnd().IsEmpty())
        Text=TEXT("This publication is unavailable.");

    Text.ReplaceInline(TEXT("\r\n"),TEXT("\n"));
    auto Contents=SNew(SVerticalBox);
    TArray<FString> Sections;
    Text.ParseIntoArray(Sections,TEXT("\n\n"),true);
    for(auto& Section:Sections)
    {
        Section.TrimStartAndEndInline();
        int32 HeadingLevel=0;
        while(HeadingLevel<Section.Len()&&Section[HeadingLevel]==TEXT('#'))++HeadingLevel;
        if(HeadingLevel>0)Section=Section.Mid(HeadingLevel).TrimStart();
        const bool bWarning=Section.StartsWith(TEXT("WARNING"));
        Section.ReplaceInline(TEXT("&"),TEXT("&amp;"));
        Section.ReplaceInline(TEXT("<"),TEXT("&lt;"));
        Section.ReplaceInline(TEXT(">"),TEXT("&gt;"));
        const TCHAR* Style=HeadingLevel==1?TEXT("Title"):HeadingLevel==2?TEXT("Chapter"):
            HeadingLevel>2?TEXT("Subheading"):bWarning?TEXT("Warning"):nullptr;
        if(Style)Section=FString::Printf(TEXT("<%s>%s</>"),Style,*Section);
        Contents->AddSlot().AutoHeight().Padding(14,5)
        [
            SNew(SRichTextBlock).Text(FText::FromString(Section))
            .DecoratorStyleSet(&ManualStyles())
            .TextStyle(&ManualStyles().GetWidgetStyle<FTextBlockStyle>(TEXT("Body")))
            .AutoWrapText(true)
        ];
    }
    return MissionUIStyle::MakeDataPane(SNew(SScrollBox)+SScrollBox::Slot()[Contents]);
}
}

TSharedRef<SWidget> UFlightTacticalReferenceDlg::RebuildWidget()
{
    SetIsFocusable(true);
    Preview = CreateWidget<UShipBriefingPreview>(GetOwningPlayer());
    if (!Preview) return SNew(SFlightReferencePanel);

    Preview->SetReferencePreview();
    GazetteerMap = WidgetTree->ConstructWidget<USystemMapPanel>();
    GazetteerMap->EnableMissionBodyMeshes();
    auto Reference=SNew(SFlightReferencePanel)
        .GameInstance(GetGameInstance())
        .GazetteerMap(GazetteerMap->TakeWidget())
        .UpdateGazetteerMap([Map = TWeakObjectPtr<USystemMapPanel>(GazetteerMap)](const FString& SystemName)
        {
            if (!SystemName.IsEmpty())
                if (auto* View = Map.Get()) View->SetViewedSystemName(SystemName);
        })
        .PreviewWidget(Preview->TakeWidget())
        .UpdatePreview([Widget = TWeakObjectPtr<UShipBriefingPreview>(Preview)](const FShipDesign* Design)
        {
            if (auto* View = Widget.Get())
            {
                if (Design) View->SetShipDesign(Design);
                View->SetPreviewActive(Design != nullptr);
            }
        });
    Forces=CreateWidget<UForcesDlg>(GetOwningPlayer());
    auto Credits=MissionUIStyle::MakeDataPane(SNew(SScrollBox)+SScrollBox::Slot()
        [SNew(STextBlock).Text(FText::FromString(CreditsContent::Load())).Font(MissionUIStyle::GetRowFont(13)).AutoWrapText(true)]);
    auto Pages=SNew(SWidgetSwitcher)+SWidgetSwitcher::Slot()[Reference]+SWidgetSwitcher::Slot()[Forces ? Forces->TakeWidget() : SNullWidget::NullWidget]+SWidgetSwitcher::Slot()[Credits]
        +SWidgetSwitcher::Slot()[MakeManual(TEXT("TerrelianSpaceCommand.txt"))]
        +SWidgetSwitcher::Slot()[MakeManual(TEXT("EconomicsAndTrading.txt"))]
        +SWidgetSwitcher::Slot()[RepairManual::Build(GetGameInstance(), RepairContext, RepairFilter)]
        +SWidgetSwitcher::Slot()[OrionOpsManual::Build()];
    const auto OpenPublication=[Weak=TWeakPtr<SWidgetSwitcher>(Pages),Preview=TWeakObjectPtr<UShipBriefingPreview>(Preview)](int32 Page)
    {
        if(auto View=Weak.Pin())View->SetActiveWidgetIndex(Page);
        if(Preview.IsValid())Preview->SetPreviewActive(false);
        return FReply::Handled();
    };
    if (!RepairContext.IsEmpty()) OpenPublication(5);
    return SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(8)
        [SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().Padding(0,0,6,0)
            [SNew(SButton).ToolTip(MissionUIStyle::MakeToolTip(INVTEXT("Tactical Reference")))
                .OnClicked_Lambda([Weak=TWeakPtr<SWidgetSwitcher>(Pages),Ref=TWeakPtr<SFlightReferencePanel>(Reference)](){if(auto View=Weak.Pin())View->SetActiveWidgetIndex(0);if(auto Panel=Ref.Pin())Panel->SetReferenceActive(true);return FReply::Handled();})
                [SNew(SShipSystemIcon).Icon(EShipSystemIcon::Reference)]]
            + SHorizontalBox::Slot().AutoWidth()
            [SNew(SButton).ToolTip(MissionUIStyle::MakeToolTip(INVTEXT("Forces — sector, system and neighboring-system reports")))
                .OnClicked_Lambda([Weak=TWeakPtr<SWidgetSwitcher>(Pages),Preview=TWeakObjectPtr<UShipBriefingPreview>(Preview)]()
                    {if(auto View=Weak.Pin())View->SetActiveWidgetIndex(1);if(Preview.IsValid())Preview->SetPreviewActive(false);return FReply::Handled();})
                [SNew(SShipSystemIcon).Icon(EShipSystemIcon::Ship)]]
            + SHorizontalBox::Slot().AutoWidth().Padding(6,0,0,0)
            [SNew(SButton).ToolTip(MissionUIStyle::MakeToolTip(INVTEXT("Credits")))
                .OnClicked_Lambda([Weak=TWeakPtr<SWidgetSwitcher>(Pages),Preview=TWeakObjectPtr<UShipBriefingPreview>(Preview)]()
                    {if(auto View=Weak.Pin())View->SetActiveWidgetIndex(2);if(Preview.IsValid())Preview->SetPreviewActive(false);return FReply::Handled();})
                [SNew(SShipSystemIcon).Icon(EShipSystemIcon::Agent)]]
            + SHorizontalBox::Slot().AutoWidth().Padding(6,0,0,0)
            [SNew(SButton).ToolTip(MissionUIStyle::MakeToolTip(INVTEXT("Terrelian Space Command Manual")))
                .OnClicked_Lambda([OpenPublication](){return OpenPublication(3);})
                [SNew(SShipSystemIcon).Icon(EShipSystemIcon::MissionPackage)]]
            + SHorizontalBox::Slot().AutoWidth().Padding(6,0,0,0)
            [SNew(SButton).ToolTip(MissionUIStyle::MakeToolTip(INVTEXT("Economics and Trading Manual")))
                .OnClicked_Lambda([OpenPublication](){return OpenPublication(4);})
                [SNew(SShipSystemIcon).Icon(EShipSystemIcon::Wallet)]]
            + SHorizontalBox::Slot().AutoWidth().Padding(6,0,0,0)
            [SNew(SButton).Text(INVTEXT("Repair Manual / Crafting"))
                .OnClicked_Lambda([OpenPublication](){return OpenPublication(5);})]
            + SHorizontalBox::Slot().AutoWidth().Padding(6,0,0,0)
            [SNew(SButton).Text(INVTEXT("Orion Ops Manual"))
                .OnClicked_Lambda([OpenPublication](){return OpenPublication(6);})]]
        + SVerticalBox::Slot().FillHeight(1)[Pages];
}
