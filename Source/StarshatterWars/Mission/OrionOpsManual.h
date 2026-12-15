#pragma once
#include "OrionDeckRoles.h"
#include "MissionUIStyle.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

namespace OrionOpsManual
{
    inline TSharedRef<SWidget> Build()
    {
        auto Page = SNew(SScrollBox);
        auto Paragraph = [&Page](const TCHAR* Text, int32 Size)
        {
            Page->AddSlot().Padding(24,10)
                [SNew(STextBlock).Text(FText::FromString(Text)).AutoWrapText(true)
                    .Font(MissionUIStyle::GetRowFont(Size)).ColorAndOpacity(FLinearColor::White)];
        };
        Paragraph(TEXT("TCS CV6 ORION   /   OPS MANUAL"), 21);
        Paragraph(TEXT("Flight deck crews"), 17);
        Paragraph(TEXT("Look for the yellow suit in either bay. The director signals aircraft movement. Flight Ops issues clearance. A signal alone does not authorize launch."), 14);
        for (const auto& Role : OrionDeckRoles::Roles)
        {
            Page->AddSlot().Padding(24,8)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                [SNew(SBox).WidthOverride(25).HeightOverride(25)
                    [SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
                        .BorderBackgroundColor(FLinearColor::FromSRGBColor(Role.Chip))]]
                + SHorizontalBox::Slot().AutoWidth().Padding(12,0).VAlign(VAlign_Center)
                [SNew(SBox).WidthOverride(116)[SNew(STextBlock).Text(FText::FromString(Role.Colour))
                    .Font(MissionUIStyle::GetRowFont(15)).ColorAndOpacity(FLinearColor::White)]]
                + SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
                [SNew(STextBlock).Text(FText::FromString(Role.Duty)).AutoWrapText(true)
                    .Font(MissionUIStyle::GetRowFont(14)).ColorAndOpacity(FLinearColor::White)]
            ];
        }
        Paragraph(TEXT("Off the flight deck"), 17);
        Paragraph(TEXT("General ship's company wears blue dungarees. GROPOS wears olive green. In the bays, the color of a helmeted suit identifies a duty assignment, regardless of rank."), 14);
        Paragraph(TEXT("Adapted for Orion from the U.S. Naval Safety Command, MECH, Vol. 70, No. 1, The Color-Coded Flight Deck."), 12);
        return MissionUIStyle::MakeDataPane(Page);
    }
}
