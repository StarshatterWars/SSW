/*
    Project Starshatter Wars
    Fractal Dev Studios LLC
    Copyright (c) 2025-2026. All Rights Reserved.

    ORIGINAL SYSTEM
    ===============
    Starshatter 4.5 (Destroyer Studios)

    SUBSYSTEM:    Stars.exe (Unreal Port)
    FILE:         SectorMapPanel.cpp
    AUTHOR:       Carlos Bott

    OVERVIEW
    ========
    USectorMapPanel

    Shared read-only region view for Mission Navigation and Operations.
*/


#include "SectorMapPanel.h"
#include "ContactImages.h"
#include "FighterHUDDetails.h"
#include "ShipVisualCatalog.h"
#include "MissionNavDlg.h"
#include "StarshatterEnvironmentSubsystem.h"
#include "StarSystem.h"
#include "OrbitalRegion.h"
#include "Asteroid.h"
#include "AsteroidFieldLayout.h"
#include "Sim.h"
#include "SimRegion.h"
#include "Mission.h"
#include "MissionElement.h"
#include "Instruction.h"
#include "GameStructs.h"
#include "FormattingUtils.h"
#include "GameStructs_System.h"

#include "CombatUnit.h"
#include "CombatGroup.h"
#include "CombatGroupRegistry.h"
#include "ShipDesignRegistry.h"

#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanel.h"
#include "Engine/GameInstance.h"
#include "InputCoreTypes.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"

namespace
{
    static StarSystem* ResolveRuntimeSystem(
        UGameInstance* GameInstance,
        const FString& SystemName)
    {
        if (!GameInstance || SystemName.IsEmpty())
        {
            return nullptr;
        }

        UStarshatterEnvironmentSubsystem* EnvironmentSubsystem =
            GameInstance->GetSubsystem<UStarshatterEnvironmentSubsystem>();

        if (!EnvironmentSubsystem)
        {
            return nullptr;
        }

        for (StarSystem* System : EnvironmentSubsystem->GetRuntimeStarSystems())
        {
            if (!System)
            {
                continue;
            }

            if (SystemName.Equals(ANSI_TO_TCHAR(System->GetName()), ESearchCase::IgnoreCase))
            {
                return System;
            }
        }

        return nullptr;
    }

    static FLinearColor ToLinearColor(const FColor& InColor)
    {
        return FLinearColor(
            InColor.R / 255.0f,
            InColor.G / 255.0f,
            InColor.B / 255.0f,
            InColor.A / 255.0f);
    }


}

void USectorMapPanel::NativeConstruct()
{
    Super::NativeConstruct();

    BuildRuntimeLayout();

    SetVisibility(ESlateVisibility::Visible);
    SetIsFocusable(true);

    if (RootCanvas)
    {
        RootCanvas->SetVisibility(ESlateVisibility::Visible);
        RootCanvas->SetClipping(EWidgetClipping::ClipToBounds);
    }

    PanOffset = FVector2D::ZeroVector;
    ZoomScale = bOperationsView ? 1.0f : 12.0f;
    bDraggingMap = false;
    DragStartScreenPosition = FVector2D::ZeroVector;
    DragStartPanOffset = FVector2D::ZeroVector;

    RefreshView();
}

int32 USectorMapPanel::NativePaint(
    const FPaintArgs& Args,
    const FGeometry& AllottedGeometry,
    const FSlateRect& MyCullingRect,
    FSlateWindowElementList& OutDrawElements,
    int32 LayerId,
    const FWidgetStyle& InWidgetStyle,
    bool bParentEnabled) const
{
    LayerId = Super::NativePaint(
        Args,
        AllottedGeometry,
        MyCullingRect,
        OutDrawElements,
        LayerId,
        InWidgetStyle,
        bParentEnabled);

    if (!bValidView || !CachedRuntimeSystem || !CachedRegion)
    {
        return LayerId;
    }

    const FVector2D PanelSize = AllottedGeometry.GetLocalSize();
    const FVector2D Center = (PanelSize * 0.5f) + PanOffset;
    auto DrawRegionInfo = [&](int32 BaseLayer) -> int32
    {
        if (!bOperationsView) return BaseLayer;

        const FString RegionName = ANSI_TO_TCHAR(CachedRegion->GetName());
        const Orbital* Parent = CachedRegion->Primary();
        const FString ParentName = Parent
            ? FString(ANSI_TO_TCHAR(Parent->GetName())) : TEXT("Unknown parent");

        TArray<FString> ObjectNames;
        TArray<FLinearColor> ObjectColors;
        for (const FS_CombatGroup* Group : CombatGroupRegistry::FindByRegion(RegionName))
        {
            if (!Group || !OperationsGroupMatchesView(*Group)) continue;
            const FString DisplayName = Group->DisplayName.TrimStartAndEnd();
            ObjectNames.Add(DisplayName.IsEmpty() ? Group->Name : DisplayName);
            ObjectColors.Add(GetOperationsIFFColor(Group));
        }

        FLinearColor EmpireColor = FLinearColor::Gray;
        if (UGameInstance* GI = GetGameInstance())
        {
            if (UStarshatterEnvironmentSubsystem* Env =
                GI->GetSubsystem<UStarshatterEnvironmentSubsystem>())
            {
                if (const FS_Galaxy* Data = Env->FindGalaxyByName(ViewedSystemName))
                {
                    switch (Data->Empire)
                    {
                    case EEMPIRE_NAME::Terellian: EmpireColor = FLinearColor::Green; break;
                    case EEMPIRE_NAME::Marakan: EmpireColor = FLinearColor::Red; break;
                    default: break;
                    }
                }
            }
        }

        const float Width = FMath::Max(1.0f,
            FMath::Min(280.0f, static_cast<float>(PanelSize.X) - 32.0f));
        const float Height = 104.0f + FMath::Max(1, ObjectNames.Num()) * 20.0f;
        const FVector2D Origin(
            FMath::Max(0.0, PanelSize.X - Width - 16.0),
            FMath::Max(0.0, PanelSize.Y - Height - 16.0));

        FSlateDrawElement::MakeBox(
            OutDrawElements, ++BaseLayer,
            AllottedGeometry.ToPaintGeometry(FVector2f(FVector2D(Width, Height)), FSlateLayoutTransform(FVector2f(Origin))),
            FCoreStyle::Get().GetBrush("WhiteBrush"), ESlateDrawEffect::None,
            FLinearColor(0.025f, 0.04f, 0.065f, 0.94f));

        auto DrawLine = [&](const FString& Text, float Y, int32 FontSize,
            const FLinearColor& Color)
        {
            FSlateDrawElement::MakeText(
                OutDrawElements, ++BaseLayer,
                AllottedGeometry.ToPaintGeometry(FVector2f(FVector2D(Width - 28.0f, 22.0f)), FSlateLayoutTransform(FVector2f(Origin + FVector2D(14.0f, Y)))),
                Text, FCoreStyle::GetDefaultFontStyle("Regular", FontSize),
                ESlateDrawEffect::None, Color);
        };
        DrawLine(RegionName, 12.0f, 16, EmpireColor);
        DrawLine(ParentName, 38.0f, 11, EmpireColor);
        DrawLine(TEXT("MAJOR OBJECTS"), 70.0f, 11,
            FLinearColor(0.65f, 0.78f, 0.92f));
        if (ObjectNames.IsEmpty())
            DrawLine(TEXT("None"), 94.0f, 11, FLinearColor::White);
        for (int32 Index = 0; Index < ObjectNames.Num(); ++Index)
            DrawLine(TEXT("- ") + ObjectNames[Index], 94.0f + Index * 20.0f,
                11, ObjectColors[Index]);
        return BaseLayer;
    };

    const int32 RegionRadius = static_cast<int32>(CachedRegion->Radius());
    const int32 GridStep = static_cast<int32>(CachedRegion->GetGridSpace());

    if (RegionRadius <= 0 || GridStep <= 0)
    {
        return DrawRegionInfo(LayerId);
    }

    const double C = FMath::Min(PanelSize.X * 0.5, PanelSize.Y * 0.5);
    const double R = GetDisplayRadius() / ZoomScale;
    const float Scale = (R > 0.0) ? static_cast<float>(C / R) : 1.0f;

    if (!bOperationsView)
    {
        FSlateDrawElement::MakeBox(OutDrawElements, LayerId + 1,
            AllottedGeometry.ToPaintGeometry(), FCoreStyle::Get().GetBrush("WhiteBrush"),
            ESlateDrawEffect::None, FLinearColor(0.007f, 0.016f, 0.033f));
    }

    DrawRegionGrid(
        OutDrawElements,
        AllottedGeometry,
        LayerId + 2,
        Center,
        Scale,
        RegionRadius,
        GridStep);

    const FLinearColor AsteroidTint(0.79f, 0.68f, 0.47f, 0.85f);
    const auto ProjectAsteroid = [&](const FVector& Position)
    {
        return Center + ProjectMapOffset(FVector2D(Position.X, Position.Y)) * Scale;
    };
    const auto DrawAsteroid = [&](const FVector& Position)
    {
        const FVector2D Point = ProjectAsteroid(Position);
        if (Point.X < 0 || Point.Y < 0 || Point.X >= PanelSize.X || Point.Y >= PanelSize.Y) return;
        FSlateDrawElement::MakeBox(OutDrawElements, LayerId + 89,
            AllottedGeometry.ToPaintGeometry(FVector2f(FVector2D(3,3)), FSlateLayoutTransform(FVector2f(Point - FVector2D(1.5,1.5)))),
            FCoreStyle::Get().GetBrush("WhiteBrush"), ESlateDrawEffect::None, AsteroidTint);
    };
    const auto DrawAsteroidLabel = [&](const FVector& Position, const FString& Name)
    {
        const FVector2D Point = ProjectAsteroid(Position);
        FSlateDrawElement::MakeText(OutDrawElements, LayerId + 92,
            AllottedGeometry.ToPaintGeometry(FVector2f(FVector2D(225,20)), FSlateLayoutTransform(FVector2f(Point + FVector2D(8,-22)))),
            Name, FCoreStyle::GetDefaultFontStyle("Bold", 11), ESlateDrawEffect::None, AsteroidTint);
    };
    Sim* Simulation = Sim::GetSim();
    SimRegion* LiveRegion = bLiveNavigation && Simulation ? Simulation->FindRegion(CachedRegion) : nullptr;
    const int32 BeltCount = CachedRegion->GetAsteroids();
    if (LiveRegion)
    {
        for (ListIter<Asteroid> Rocks = LiveRegion->GetRoids(); ++Rocks;)
            if (const Asteroid* Rock = Rocks.value()) DrawAsteroid(Rock->GetLocation());
        if (const auto& Field = LiveRegion->GetTrainingAsteroidField(); Field.IsSet())
            DrawAsteroidLabel(Field.GetValue(), TEXT("JANEK ASTEROID FIELD"));
    }
    else if (BeltCount > 0)
    {
        VisitAsteroidField(UTF8_TO_TCHAR(CachedRegion->GetName()), BeltCount,
            [&](const FVector& Position, int32, double) { DrawAsteroid(Position); });
    }
    if (BeltCount > 0)
        DrawAsteroidLabel(FVector::ZeroVector, TEXT("ASTEROID BELT"));

    if (bOperationsView)
    {
        // The inner boundary is a schematic parent-body exclusion area.
        const float InnerRadius = static_cast<float>(
            FMath::Max(1.0, CachedRegion->Radius() * 0.15)) * Scale;
        TArray<FVector2D> Boundary;
        for (int32 Index = 0; Index <= 96; ++Index)
        {
            const float Angle = 2.0f * PI * Index / 96.0f;
            Boundary.Add(Center + FVector2D(FMath::Cos(Angle), FMath::Sin(Angle)) * InnerRadius);
        }
        FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 90,
            AllottedGeometry.ToPaintGeometry(), Boundary, ESlateDrawEffect::None,
            FLinearColor(0.45f, 0.55f, 0.7f, 0.8f), true, 1.0f);
        if (const Orbital* Parent = CachedRegion->Primary())
        {
            FSlateDrawElement::MakeText(OutDrawElements, LayerId + 91,
                AllottedGeometry.ToPaintGeometry(FVector2f(FVector2D(200.0f, 20.0f)), FSlateLayoutTransform(FVector2f(Center + FVector2D(8.0f, 8.0f)))),
                ANSI_TO_TCHAR(Parent->GetName()), FCoreStyle::GetDefaultFontStyle("Regular", 11),
                ESlateDrawEffect::None, FLinearColor::White);
        }
    }
    const int32 Rep = ComputeRepLevel(R);

    if (bOperationsView)
    {
        // Operations/Theater uses the persistent/static combat-group registry.
        DrawOperationsGroups(
            OutDrawElements,
            AllottedGeometry,
            LayerId + 200,
            Center,
            Scale,
            Rep);
    }
    else if (bLiveNavigation)
    {
        DrawLiveNavigation(OutDrawElements, AllottedGeometry, LayerId + 100, Center, Scale);
    }
    else
    {
        // Mission Navigation remains mission-instance driven.
        DrawMissionNavRoutes(
            OutDrawElements,
            AllottedGeometry,
            LayerId + 100,
            Center,
            Scale,
            Rep);

        DrawMissionElements(
            OutDrawElements,
            AllottedGeometry,
            LayerId + 200,
            Center,
            Scale,
            Rep);
    }

    const FString InfoString = FString::Printf(TEXT("%s   /   %.1f KM"),
        *ViewedSectorName, R * 2.0 / 1000.0);

    if (!bOperationsView)
    {
        FSlateDrawElement::MakeText(OutDrawElements, LayerId + 500,
            AllottedGeometry.ToPaintGeometry(FVector2f(FVector2D(460, 20)), FSlateLayoutTransform(FVector2f(FVector2D(16, 35)))),
            FString(TEXT("RMB PAN   /   MMB ORBIT   /   WHEEL ZOOM")),
            FCoreStyle::GetDefaultFontStyle("Regular", 10), ESlateDrawEffect::None,
            FLinearColor(0.35f, 0.63f, 0.76f));
    }

    FSlateDrawElement::MakeText(
        OutDrawElements,
        LayerId + 500,
        AllottedGeometry.ToPaintGeometry(FVector2f(FVector2D(520.0f, 20.0f)), FSlateLayoutTransform(FVector2f(FVector2D(16.0f, 12.0f)))),
        InfoString,
        FCoreStyle::GetDefaultFontStyle("Bold", 15),
        ESlateDrawEffect::None,
        FLinearColor(0.58f, 0.88f, 1.0f, 0.98f));

    return DrawRegionInfo(LayerId + 500);
}

FReply USectorMapPanel::NativeOnMouseButtonDown(
    const FGeometry& InGeometry,
    const FPointerEvent& InMouseEvent)
{
    if (!bOperationsView && InMouseEvent.GetEffectingButton() == EKeys::MiddleMouseButton)
    {
        bOrbitingMap = true;
        return FReply::Handled().CaptureMouse(TakeWidget());
    }

    if (InMouseEvent.GetEffectingButton() == EKeys::RightMouseButton)
    {
        bDraggingMap = true;
        DragStartScreenPosition = InMouseEvent.GetScreenSpacePosition();
        DragStartPanOffset = PanOffset;

        return FReply::Handled().CaptureMouse(TakeWidget());
    }

    if (InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
    {
        if (!bValidView || !CachedRegion)
        {
            return FReply::Handled();
        }

        const FVector2D PanelSize = InGeometry.GetLocalSize();
        const FVector2D Center = (PanelSize * 0.5f) + PanOffset;

        const double C = FMath::Min(PanelSize.X * 0.5, PanelSize.Y * 0.5);
        const double R = GetDisplayRadius() / ZoomScale;
        const float Scale = (R > 0.0) ? static_cast<float>(C / R) : 1.0f;

        const FVector2D LocalPoint =
            InGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition());

        if (bLiveNavigation)
        {
            if (bRouteEditable && bPlaceNav && Scale > UE_SMALL_NUMBER)
            {
                bPlaceNav = false;
                OnRouteDrop.ExecuteIfBound(INDEX_NONE, UnprojectMapOffset(LocalPoint - Center) / Scale, 0, false);
                return FReply::Handled();
            }
            if (Scale > UE_SMALL_NUMBER && (InMouseEvent.IsShiftDown() || InMouseEvent.IsAltDown()))
            {
                OnLiveRouteClick.ExecuteIfBound(INDEX_NONE, UnprojectMapOffset(LocalPoint - Center) / Scale,
                    InMouseEvent.IsShiftDown(), InMouseEvent.IsAltDown());
                return FReply::Handled();
            }
            int32 WaypointIndex = INDEX_NONE;
            double WaypointDistance = FMath::Square(14.0);
            for (const FLiveNavigationWaypoint& Waypoint : LiveWaypoints)
            {
                if (Waypoint.Sector != ViewedSectorName) continue;
                const FVector2D Position = Center + ProjectMapOffset(FVector2D(Waypoint.Location.X, Waypoint.Location.Y)) * Scale;
                const double Distance = (Position - LocalPoint).SizeSquared();
                if (Distance < WaypointDistance)
                {
                    WaypointDistance = Distance;
                    WaypointIndex = Waypoint.PlanIndex;
                }
            }
            if (WaypointIndex != INDEX_NONE)
            {
                OnLiveRouteClick.ExecuteIfBound(WaypointIndex, FVector2D::ZeroVector, false, false);
                if (bRouteEditable)
                {
                    if (InMouseEvent.IsControlDown())
                        OnRouteDrop.ExecuteIfBound(WaypointIndex, FVector2D::ZeroVector, 0, true);
                    else
                    {
                        DragNav = WaypointIndex;
                        NavStart = NavCursor = LocalPoint;
                        DragSector = ViewedSectorName;
                        return FReply::Handled().CaptureMouse(TakeWidget());
                    }
                }
                return FReply::Handled();
            }

            const FLiveNavigationContact* Hit = nullptr;
            double Best = 14.0 * 14.0;
            for (const auto& Contact : LiveContacts)
            {
                if (Contact.bLastKnown || Contact.System != ViewedSystemName || Contact.Sector != ViewedSectorName) continue;
                const FVector2D Position = Center + ProjectMapOffset(FVector2D(Contact.Location.X, Contact.Location.Y)) * Scale;
                const double Distance = (Position - LocalPoint).SizeSquared();
                if (Distance < Best) { Best = Distance; Hit = &Contact; }
            }
            if (Hit)
            {
                const uint32 Id = Hit->Id;
                if (bRouteEditable && InMouseEvent.IsControlDown() && !Hit->bPlayer && Hit->bLocal)
                {
                    OnRouteDrop.ExecuteIfBound(INDEX_NONE, FVector2D(Hit->Location.X, Hit->Location.Y), Id, false);
                    return FReply::Handled();
                }
                SelectLiveContact(Id, false);
                OnLiveContactSelected.ExecuteIfBound(Id);
            }
        }
        else if (bOperationsView)
        {
            const FS_CombatGroup* HitGroup =
                HitTestOperationsGroupAtLocalPoint(LocalPoint, Center, Scale);

            if (HitGroup)
            {
                SelectedOperationsGroup = HitGroup;
                SelectedElement = nullptr;
                Invalidate(EInvalidateWidget::Paint);

                if (OnOperationsGroupSelected.IsBound())
                {
                    OnOperationsGroupSelected.Execute(HitGroup);
                }
            }
        }
        else
        {
            MissionElement* HitElement =
                HitTestMissionElementAtLocalPoint(LocalPoint, Center, Scale);

            if (HitElement)
            {
                SelectedElement = HitElement;
                SelectedOperationsGroup = nullptr;
                Invalidate(EInvalidateWidget::Paint);

                if (OnElementSelected.IsBound())
                {
                    OnElementSelected.Execute(HitElement);
                }
                else if (OwnerNavDlg)
                {
                    OwnerNavDlg->HandleSectorMissionElementSelected(HitElement);
                }
            }
        }

        return FReply::Handled();
    }

    return Super::NativeOnMouseButtonDown(InGeometry, InMouseEvent);
}

FReply USectorMapPanel::NativeOnMouseButtonUp(
    const FGeometry& InGeometry,
    const FPointerEvent& InMouseEvent)
{
    if (bOrbitingMap && InMouseEvent.GetEffectingButton() == EKeys::MiddleMouseButton)
    {
        bOrbitingMap = false;
        return FReply::Handled().ReleaseMouseCapture();
    }

    if (InMouseEvent.GetEffectingButton() == EKeys::RightMouseButton)
    {
        bDraggingMap = false;
        return FReply::Handled().ReleaseMouseCapture();
    }

    if (DragNav != INDEX_NONE && InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
    {
        const int32 Index = DragNav;
        DragNav = INDEX_NONE;
        const auto Size = InGeometry.GetLocalSize();
        const FVector2D Local = InGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition());
        const double Radius = GetDisplayRadius();
        const double Scale = Radius > 0 ? FMath::Min(Size.X, Size.Y) * .5 * ZoomScale / Radius : 0.;
        if (bLiveNavigation && bRouteEditable && DragSector == ViewedSectorName && Scale > UE_SMALL_NUMBER &&
            InGeometry.IsUnderLocation(InMouseEvent.GetScreenSpacePosition()) && (Local - NavStart).SizeSquared() > 25.)
            OnRouteDrop.ExecuteIfBound(Index, UnprojectMapOffset(Local - Size * .5 - PanOffset) / Scale, 0, false);
        Invalidate(EInvalidateWidget::Paint);
        return FReply::Handled().ReleaseMouseCapture();
    }
    return Super::NativeOnMouseButtonUp(InGeometry, InMouseEvent);
}

FReply USectorMapPanel::NativeOnMouseMove(
    const FGeometry& InGeometry,
    const FPointerEvent& InMouseEvent)
{
    if (DragNav != INDEX_NONE)
    {
        NavCursor = InGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition());
        Invalidate(EInvalidateWidget::Paint);
        return FReply::Handled();
    }
    if (bOrbitingMap)
    {
        const FVector2D Delta = InGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition())
            - InGeometry.AbsoluteToLocal(InMouseEvent.GetLastScreenSpacePosition());
        MapYaw = FMath::UnwindDegrees(MapYaw + Delta.X * 0.35);
        MapTilt = FMath::Clamp(MapTilt + Delta.Y * 0.3, 0.0, 72.0);
        Invalidate(EInvalidateWidget::Paint);
        return FReply::Handled();
    }

    if (bDraggingMap)
    {
        const FVector2D MouseDelta = InGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition())
            - InGeometry.AbsoluteToLocal(DragStartScreenPosition);

        PanOffset = ClampPanOffset(
            DragStartPanOffset + MouseDelta,
            InGeometry.GetLocalSize());

        Invalidate(EInvalidateWidget::Paint);
        return FReply::Handled();
    }

    return Super::NativeOnMouseMove(InGeometry, InMouseEvent);
}

FReply USectorMapPanel::NativeOnMouseWheel(
    const FGeometry& InGeometry,
    const FPointerEvent& InMouseEvent)
{
    const float WheelDelta = InMouseEvent.GetWheelDelta();

    if (WheelDelta < 0.0f && ZoomScale <= MinZoomScale + 0.01f && OwnerNavDlg && OwnerNavDlg->IsLiveChart())
    {
        OwnerNavDlg->ReturnToSystemChart();
        return FReply::Handled();
    }

    if (!FMath::IsNearlyZero(WheelDelta))
    {
        const FVector2D PanelSize = InGeometry.GetLocalSize();
        ZoomAt(FMath::Pow(1.25f, WheelDelta),
            bOperationsView ? PanelSize * 0.5
                : InGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition()),
            PanelSize);
        return FReply::Handled();
    }

    return Super::NativeOnMouseWheel(InGeometry, InMouseEvent);
}

void USectorMapPanel::NativeOnMouseCaptureLost(const FCaptureLostEvent& Event)
{
    bDraggingMap = false;
    bOrbitingMap = false;
    DragNav = INDEX_NONE;
    Super::NativeOnMouseCaptureLost(Event);
}

FVector2D USectorMapPanel::ProjectMapOffset(const FVector2D& Offset) const
{
    if (bOperationsView) return Offset;
    const FVector2D Rotated = Offset.GetRotated(MapYaw);
    return FVector2D(Rotated.X, Rotated.Y * FMath::Cos(FMath::DegreesToRadians(MapTilt)));
}

FVector2D USectorMapPanel::UnprojectMapOffset(const FVector2D& Offset) const
{
    if (bOperationsView) return Offset;
    const double VerticalScale = FMath::Cos(FMath::DegreesToRadians(MapTilt));
    return FVector2D(Offset.X, Offset.Y / VerticalScale).GetRotated(-MapYaw);
}

void USectorMapPanel::SetOwnerNavDlg(UMissionNavDlg* InOwnerNavDlg)
{
    OwnerNavDlg = InOwnerNavDlg;
}

void USectorMapPanel::SetOperationsView(bool bInOperationsView)
{
    if (bOperationsView != bInOperationsView)
    {
        ZoomScale = bInOperationsView ? 1.0f : 12.0f;
        PanOffset = FVector2D::ZeroVector;
    }
    bOperationsView = bInOperationsView;

    if (bOperationsView)
    {
        SelectedElement = nullptr;
    }
    else
    {
        SelectedOperationsGroup = nullptr;
    }

    Invalidate(EInvalidateWidget::Paint);
}

void USectorMapPanel::SetViewedSystemName(const FString& InSystemName)
{
    if ((bOperationsView || bLiveNavigation) && ViewedSystemName != InSystemName.TrimStartAndEnd())
    {
        ZoomScale = 1.0f;
        PanOffset = FVector2D::ZeroVector;
    }
    ViewedSystemName = InSystemName.TrimStartAndEnd();
    RefreshView();
}

void USectorMapPanel::SetViewedSectorName(const FString& InSectorName)
{
    if ((bOperationsView || bLiveNavigation) && ViewedSectorName != InSectorName.TrimStartAndEnd())
    {
        ZoomScale = 1.0f;
        PanOffset = FVector2D::ZeroVector;
    }
    ViewedSectorName = InSectorName.TrimStartAndEnd();
    RefreshView();
}

void USectorMapPanel::SetMission(Mission* InMission)
{
    CachedMission = InMission;
    Invalidate(EInvalidateWidget::Paint);
}

void USectorMapPanel::SetSelectedElement(MissionElement* InElement)
{
    SelectedElement = InElement;
    if (InElement)
    {
        SelectedOperationsGroup = nullptr;
    }

    Invalidate(EInvalidateWidget::Paint);
}

void USectorMapPanel::SetSelectedOperationsGroup(const FS_CombatGroup* InGroup)
{
    SelectedOperationsGroup = InGroup;
    if (InGroup)
    {
        SelectedElement = nullptr;
    }

    Invalidate(EInvalidateWidget::Paint);
}

bool USectorMapPanel::CenterOnElement(MissionElement* InElement)
{
    if (!InElement || !CachedRegion)
    {
        return false;
    }

    if (bOperationsView)
    {
        return false;
    }

    const FVector2D PanelSize = GetCachedGeometry().GetLocalSize();
    if (PanelSize.X <= 1.0f || PanelSize.Y <= 1.0f)
    {
        return false;
    }

    const double C = FMath::Min(PanelSize.X * 0.5, PanelSize.Y * 0.5);
    const double R = GetDisplayRadius() / ZoomScale;
    const float Scale = (R > 0.0) ? static_cast<float>(C / R) : 1.0f;

    const FVector ElementLocation = InElement->GetLocation();
    const FVector2D Offset = ProjectMapOffset(FVector2D(ElementLocation.X, ElementLocation.Y)) * Scale;

    PanOffset = -Offset;
    PanOffset = ClampPanOffset(PanOffset, PanelSize);

    Invalidate(EInvalidateWidget::Paint);
    return true;
}

bool USectorMapPanel::CenterOnOperationsGroup(const FS_CombatGroup* InGroup)
{
    if (!bOperationsView || !InGroup || !CachedRegion)
    {
        return false;
    }

    if (!OperationsGroupMatchesView(*InGroup))
    {
        return false;
    }

    const FVector2D PanelSize = GetCachedGeometry().GetLocalSize();
    if (PanelSize.X <= 1.0f || PanelSize.Y <= 1.0f)
    {
        return false;
    }

    const double C = FMath::Min(PanelSize.X * 0.5, PanelSize.Y * 0.5);
    const double R = GetDisplayRadius() / ZoomScale;
    const float Scale = (R > 0.0) ? static_cast<float>(C / R) : 1.0f;

    const FVector2D Offset(
        GetOperationsDisplayOffset(InGroup).X * Scale,
        GetOperationsDisplayOffset(InGroup).Y * Scale);

    SelectedOperationsGroup = InGroup;
    SelectedElement = nullptr;

    PanOffset = ClampPanOffset(-Offset, PanelSize);

    Invalidate(EInvalidateWidget::Paint);
    return true;
}

void USectorMapPanel::BuildRuntimeLayout()
{
    if (!WidgetTree)
    {
        return;
    }

    if (!RootCanvas)
    {
        RootCanvas =
            WidgetTree->ConstructWidget<UCanvasPanel>(
                UCanvasPanel::StaticClass(),
                TEXT("SectorMapRootCanvas"));

        WidgetTree->RootWidget = RootCanvas;
    }
}

FVector2D USectorMapPanel::GetOperationsDisplayOffset(const FS_CombatGroup* Group) const
{
    if (!Group || !CachedRegion) return FVector2D::ZeroVector;
    const double InnerRadius = FMath::Max(1.0, CachedRegion->Radius() * 0.15);
    const FVector2D Raw(Group->Location.X, Group->Location.Y);
    if (!Raw.IsNearlyZero())
        return Raw.GetSafeNormal() * (InnerRadius + Raw.Size());

    TArray<const FS_CombatGroup*> CentralGroups;
    for (const FS_CombatGroup* Other :
        CombatGroupRegistry::FindByRegion(ANSI_TO_TCHAR(CachedRegion->GetName())))
    {
        if (Other && OperationsGroupMatchesView(*Other) &&
            FVector2D(Other->Location.X, Other->Location.Y).IsNearlyZero())
            CentralGroups.Add(Other);
    }
    CentralGroups.Sort([](const FS_CombatGroup& A, const FS_CombatGroup& B)
    {
        if (A.Type != B.Type) return static_cast<int32>(A.Type) < static_cast<int32>(B.Type);
        if (A.Id != B.Id) return A.Id < B.Id;
        return A.Name < B.Name;
    });
    const int32 Index = FMath::Max(0, CentralGroups.IndexOfByKey(Group));
    const double Angle = 2.0 * PI * Index / FMath::Max(1, CentralGroups.Num());
    // Schematic spacing only; never write this position to the roster.
    const double Radius = InnerRadius * 1.6;
    return FVector2D(FMath::Cos(Angle), FMath::Sin(Angle)) * Radius;
}

double USectorMapPanel::GetDisplayRadius() const
{
    if (!CachedRegion) return 1.0;
    const double RegionRadius = FMath::Max(1.0, CachedRegion->Radius());
    if (!bOperationsView) return RegionRadius;

    double ExtentX = RegionRadius;
    double ExtentY = RegionRadius;
    for (const FS_CombatGroup* Group :
        CombatGroupRegistry::FindByRegion(ANSI_TO_TCHAR(CachedRegion->GetName())))
    {
        if (!Group || !OperationsGroupMatchesView(*Group)) continue;
        ExtentX = FMath::Max(ExtentX, FMath::Abs(GetOperationsDisplayOffset(Group).X));
        ExtentY = FMath::Max(ExtentY, FMath::Abs(GetOperationsDisplayOffset(Group).Y));
    }

    const FVector2D Size = GetCachedGeometry().GetLocalSize();
    if (Size.X <= 0.0 || Size.Y <= 0.0)
        return FMath::Max(ExtentX, ExtentY) * 1.15;

    const double HalfMin = FMath::Min(Size.X, Size.Y) * 0.5;
    // Leave the right-hand info panel clear, plus room for marker labels.
    const double AvailableX = FMath::Max(32.0, Size.X * 0.5 - 320.0);
    const double AvailableY = FMath::Max(32.0, Size.Y * 0.5 - 48.0);
    return FMath::Max(ExtentX * HalfMin / AvailableX,
        ExtentY * HalfMin / AvailableY) * 1.10;
}

void USectorMapPanel::RefreshView()
{
    CachedRuntimeSystem = nullptr;
    CachedRegion = nullptr;
    bValidView = false;

    if (!ResolveViewedSystem(CachedRuntimeSystem) || !CachedRuntimeSystem)
    {
        Invalidate(EInvalidateWidget::Paint);
        return;
    }

    // 1. Try the explicitly requested sector first
    if (!ResolveViewedRegion(CachedRuntimeSystem, CachedRegion) || !CachedRegion)
    {
        // 2. Fallback to active region only if no valid mission/requested region was found
        CachedRegion = CachedRuntimeSystem->ActiveRegion();

        // 3. Final fallback to first available region
        if (!CachedRegion)
        {
            ListIter<OrbitalRegion> RegionIter = CachedRuntimeSystem->GetAllRegions();
            while (++RegionIter)
            {
                OrbitalRegion* Region = RegionIter.value();
                if (Region)
                {
                    CachedRegion = Region;
                    break;
                }
            }
        }

        if (CachedRegion)
        {
            ViewedSectorName = ANSI_TO_TCHAR(CachedRegion->GetName());
        }
    }

    bValidView = (CachedRegion != nullptr);

    Invalidate(EInvalidateWidget::Paint);
}

bool USectorMapPanel::ResolveViewedSystem(StarSystem*& OutSystem) const
{
    OutSystem = ResolveRuntimeSystem(GetGameInstance(), ViewedSystemName);
    return (OutSystem != nullptr);
}

bool USectorMapPanel::ResolveViewedRegion(StarSystem* InSystem, OrbitalRegion*& OutRegion) const
{
    OutRegion = nullptr;

    if (!InSystem || ViewedSectorName.IsEmpty())
    {
        return false;
    }

    ListIter<OrbitalRegion> RegionIter = InSystem->GetAllRegions();
    while (++RegionIter)
    {
        OrbitalRegion* Region = RegionIter.value();
        if (!Region)
        {
            continue;
        }

        if (ViewedSectorName.Equals(ANSI_TO_TCHAR(Region->GetName()), ESearchCase::IgnoreCase))
        {
            OutRegion = Region;
            return true;
        }
    }

    return false;
}

float USectorMapPanel::GetElementSpriteSize(const MissionElement* Element, int32 Rep) const
{
    float Size = 24.0f;

    if (!Element)
        return Size;

    if (Element->IsStatic())
    {
        CombatUnit* Unit = Element->GetCombatUnit();
        if (Unit)
        {
            const CLASSIFICATION Type = (CLASSIFICATION)Unit->GetType();

            switch (Type)
            {
            case CLASSIFICATION::STATION:
            case CLASSIFICATION::STARBASE:
                Size = 34.0f; // large
                break;

            case CLASSIFICATION::MINE:
                Size = 12.0f; // small
                break;

            default:
                Size = 20.0f;
                break;
            }
        }
        else
        {
            Size = 22.0f;
        }
    }
    else if (Element->IsStarship())
    {
        Size = 28.0f;
    }
    else if (Element->IsDropship())
    {
        Size = 22.0f;
    }
    else
    {
        Size = 20.0f;
    }

    if (Rep <= 1)
    {
        Size *= 0.85f;
    }
    else if (Rep >= 3)
    {
        Size *= 1.05f;
    }

    return Size;
}
void USectorMapPanel::DrawRegionGrid(
    FSlateWindowElementList& OutDrawElements,
    const FGeometry& AllottedGeometry,
    int32 LayerId,
    const FVector2D& Center,
    float Scale,
    int32 RegionRadius,
    int32 GridStep) const
{
    if (!bOperationsView)
    {
        const auto Project = [&](double X, double Y)
        {
            return Center + ProjectMapOffset(FVector2D(X, Y)) * Scale;
        };
        int64 Step = GridStep;
        while (Step * Scale < 24.0 && Step < RegionRadius)
            Step *= 2;
        const auto DrawLine = [&](const TArray<FVector2D>& Points, const FLinearColor& Color)
        {
            FSlateDrawElement::MakeLines(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(),
                Points, ESlateDrawEffect::None, Color, true, 1.0f);
        };
        for (int64 Offset = -(RegionRadius / Step) * Step; Offset <= RegionRadius; Offset += Step)
        {
            const FLinearColor Color = (Offset / Step) % 4 == 0 ? FLinearColor(0.13f, 0.33f, 0.46f, 0.75f)
                : FLinearColor(0.07f, 0.19f, 0.29f, 0.53f);
            DrawLine({Project(Offset, -RegionRadius), Project(Offset, RegionRadius)}, Color);
            DrawLine({Project(-RegionRadius, Offset), Project(RegionRadius, Offset)}, Color);
        }
        for (int32 Ring = 1; Ring <= 4; ++Ring)
        {
            const double Radius = static_cast<double>(RegionRadius) * Ring / 4.0;
            TArray<FVector2D> Points;
            Points.Reserve(97);
            for (int32 Index = 0; Index <= 96; ++Index)
            {
                const double Angle = 2.0 * PI * Index / 96.0;
                Points.Add(Project(Radius * FMath::Cos(Angle), Radius * FMath::Sin(Angle)));
            }
            DrawLine(Points, FLinearColor(0.12f, 0.36f, 0.52f, 0.66f));
        }
        return;
    }

    const FLinearColor MajorColor(0.19f, 0.19f, 0.19f, 0.85f);
    const FLinearColor MinorColor(0.09f, 0.09f, 0.09f, 0.80f);

    const int32 Left = FMath::RoundToInt((-RegionRadius * Scale) + Center.X);
    const int32 Right = FMath::RoundToInt((RegionRadius * Scale) + Center.X);
    const int32 Top = FMath::RoundToInt((-RegionRadius * Scale) + Center.Y);
    const int32 Bottom = FMath::RoundToInt((RegionRadius * Scale) + Center.Y);

    int32 Tick = 0;

    for (int32 X = 0; X <= RegionRadius; X += GridStep)
    {
        const int32 LX1 = FMath::RoundToInt((X * Scale) + Center.X);
        const int32 LX2 = FMath::RoundToInt((-X * Scale) + Center.X);
        const FLinearColor LineColor = (Tick == 0) ? MajorColor : MinorColor;

        FSlateDrawElement::MakeLines(
            OutDrawElements,
            LayerId,
            AllottedGeometry.ToPaintGeometry(),
            { FVector2D(LX1, Top), FVector2D(LX1, Bottom) },
            ESlateDrawEffect::None,
            LineColor,
            true,
            1.0f);

        FSlateDrawElement::MakeLines(
            OutDrawElements,
            LayerId,
            AllottedGeometry.ToPaintGeometry(),
            { FVector2D(LX2, Top), FVector2D(LX2, Bottom) },
            ESlateDrawEffect::None,
            LineColor,
            true,
            1.0f);

        ++Tick;
        if (Tick > 3)
        {
            Tick = 0;
        }
    }

    Tick = 0;

    for (int32 Y = 0; Y <= RegionRadius; Y += GridStep)
    {
        const int32 LY1 = FMath::RoundToInt((Y * Scale) + Center.Y);
        const int32 LY2 = FMath::RoundToInt((-Y * Scale) + Center.Y);
        const FLinearColor LineColor = (Tick == 0) ? MajorColor : MinorColor;

        FSlateDrawElement::MakeLines(
            OutDrawElements,
            LayerId,
            AllottedGeometry.ToPaintGeometry(),
            { FVector2D(Left, LY1), FVector2D(Right, LY1) },
            ESlateDrawEffect::None,
            LineColor,
            true,
            1.0f);

        FSlateDrawElement::MakeLines(
            OutDrawElements,
            LayerId,
            AllottedGeometry.ToPaintGeometry(),
            { FVector2D(Left, LY2), FVector2D(Right, LY2) },
            ESlateDrawEffect::None,
            LineColor,
            true,
            1.0f);

        ++Tick;
        if (Tick > 3)
        {
            Tick = 0;
        }
    }
}

void USectorMapPanel::DrawMissionElements(
    FSlateWindowElementList& OutDrawElements,
    const FGeometry& AllottedGeometry,
    int32 BaseLayerId,
    const FVector2D& Center,
    float Scale,
    int32 Rep) const
{
    if (!CachedMission || !CachedRegion)
    {
        return;
    }

    const FString ActiveRegionName = FString(ANSI_TO_TCHAR(CachedRegion->GetName())).TrimStartAndEnd();

    ListIter<MissionElement> ElementIter = CachedMission->GetElements();
    while (++ElementIter)
    {
        MissionElement* Element = ElementIter.value();
        if (!Element)
        {
            continue;
        }

        if (Element->IsSquadron())
        {
            continue;
        }

        if (!ShouldRenderElement(Element))
        {
            continue;
        }

        const FString ElemRegion = FString(ANSI_TO_TCHAR(Element->GetRegion())).TrimStartAndEnd();

        if (!ElemRegion.Equals(ActiveRegionName, ESearchCase::IgnoreCase))
        {
            continue;
        }

        DrawMissionElement(
            OutDrawElements,
            AllottedGeometry,
            BaseLayerId,
            Center,
            Scale,
            Rep,
            Element);
    }
}

void USectorMapPanel::DrawMissionElement(
    FSlateWindowElementList& OutDrawElements,
    const FGeometry& AllottedGeometry,
    int32 BaseLayerId,
    const FVector2D& Center,
    float Scale,
    int32 Rep,
    MissionElement* Element) const
{
    if (!Element)
    {
        return;
    }

    const FVector ElementLocation = Element->GetLocation();

    const FVector2D ScreenPos = Center + ProjectMapOffset(FVector2D(ElementLocation.X, ElementLocation.Y)) * Scale;

    const bool bVisible =
        ScreenPos.X >= 0.0f && ScreenPos.X < AllottedGeometry.GetLocalSize().X &&
        ScreenPos.Y >= 0.0f && ScreenPos.Y < AllottedGeometry.GetLocalSize().Y;

    if (!bVisible)
    {
        return;
    }

    const bool bIsSelected = (Element == SelectedElement);
    const FLinearColor MarkerColor = ToLinearColor(Element->GetMarkerColor());

    float HalfSize = 3.0f;

    if (Rep <= 1)
    {
        HalfSize = 2.0f;
    }
    else if (Element->IsStatic())
    {
        HalfSize = 6.0f;
    }
    else if (Element->IsStarship())
    {
        HalfSize = 4.0f;
    }
    else
    {
        HalfSize = 3.0f;
    }

    bool bDrewSprite = false;

    const FShipDesign* Design = ResolveShipDesignForElement(Element);
    if (Design)
    {
        UTexture2D* SpriteTex = const_cast<USectorMapPanel*>(this)->GetShipMapSprite(*Design);
        if (SpriteTex)
        {
            FSlateBrush Brush;
            Brush.SetResourceObject(SpriteTex);

            float SpriteSize = GetElementSpriteSize(Element, Rep);

            Brush.ImageSize = FVector2D(SpriteSize, SpriteSize);

            const FVector2D DrawPos =
                ScreenPos - (Brush.ImageSize * 0.5f);

            FSlateDrawElement::MakeBox(
                OutDrawElements,
                BaseLayerId + 1,
                AllottedGeometry.ToPaintGeometry(FVector2f(Brush.ImageSize), FSlateLayoutTransform(FVector2f(DrawPos))),
                &Brush,
                ESlateDrawEffect::None,
                GetMapIFFColor(Element));

            bDrewSprite = true;
            HalfSize = SpriteSize * 0.5f;
        }
    }

    if (!bDrewSprite)
    {
        const FVector2D TopLeft(ScreenPos.X - HalfSize, ScreenPos.Y - HalfSize);
        const FVector2D DrawSize(HalfSize * 2.0f, HalfSize * 2.0f);

        FSlateDrawElement::MakeBox(
            OutDrawElements,
            BaseLayerId + 1,
            AllottedGeometry.ToPaintGeometry(FVector2f(DrawSize), FSlateLayoutTransform(FVector2f(TopLeft))),
            FCoreStyle::Get().GetBrush("WhiteBrush"),
            ESlateDrawEffect::None,
            MarkerColor);
    }

    if (bIsSelected)
    {
        const FVector2D SelTopLeft(
            ScreenPos.X - HalfSize - 2.0f,
            ScreenPos.Y - HalfSize - 2.0f);

        const FVector2D SelSize(
            (HalfSize + 2.0f) * 2.0f,
            (HalfSize + 2.0f) * 2.0f);

        FSlateDrawElement::MakeLines(
            OutDrawElements,
            BaseLayerId + 2,
            AllottedGeometry.ToPaintGeometry(),
            {
                FVector2D(SelTopLeft.X, SelTopLeft.Y),
                FVector2D(SelTopLeft.X + SelSize.X, SelTopLeft.Y),
                FVector2D(SelTopLeft.X + SelSize.X, SelTopLeft.Y + SelSize.Y),
                FVector2D(SelTopLeft.X, SelTopLeft.Y + SelSize.Y),
                FVector2D(SelTopLeft.X, SelTopLeft.Y)
            },
            ESlateDrawEffect::None,
            FLinearColor::White,
            true,
            1.0f);

        DrawSelectionCrosshair(
            OutDrawElements,
            AllottedGeometry,
            BaseLayerId + 3,
            ScreenPos,
            HalfSize + 8.0f);

        DrawSelectedElementTag(
            OutDrawElements,
            AllottedGeometry,
            BaseLayerId + 5,
            ScreenPos,
            Element);
    }

    const bool bCrowded = IsElementCrowded(Element, Scale);
    bool bDrawLabel = false;

    if (bIsSelected)
    {
        bDrawLabel = true;
    }
    else if (Rep >= 3)
    {
        bDrawLabel = !bCrowded;
    }
    else if (Rep == 2)
    {
        bDrawLabel = !bCrowded;
    }
    else
    {
        bDrawLabel = false;
    }

    if (bDrawLabel)
    {
        FString LabelText;

        if (Element->Count() > 1)
        {
            LabelText = FString::Printf(
                TEXT("%s x %d"),
                ANSI_TO_TCHAR(Element->GetName()),
                Element->Count());
        }
        else
        {
            LabelText = ANSI_TO_TCHAR(Element->GetName());
        }

        FSlateDrawElement::MakeText(
            OutDrawElements,
            BaseLayerId + 4,
            AllottedGeometry.ToPaintGeometry(FVector2f(FVector2D(220.0f, 16.0f)), FSlateLayoutTransform(FVector2f(FVector2D(ScreenPos.X + HalfSize + 3.0f, ScreenPos.Y - 6.0f)))),
            LabelText,
            FCoreStyle::GetDefaultFontStyle("Regular", 10),
            ESlateDrawEffect::None,
            FLinearColor::White);
    }
}  

bool USectorMapPanel::OperationsGroupMatchesView(const FS_CombatGroup& Group) const
{
    if (!bOperationsView || !CachedRegion)
    {
        return false;
    }

    if (Group.Type != ECOMBATGROUP_TYPE::STATION &&
        Group.Type != ECOMBATGROUP_TYPE::STARBASE &&
        Group.Type != ECOMBATGROUP_TYPE::FLEET &&
        Group.Type != ECOMBATGROUP_TYPE::CARRIER_GROUP &&
        Group.Type != ECOMBATGROUP_TYPE::DESTROYER_SQUADRON &&
        Group.Type != ECOMBATGROUP_TYPE::BATTLE_GROUP)
    {
        return false;
    }

    const FString ActiveRegionName =
        FString(ANSI_TO_TCHAR(CachedRegion->GetName())).TrimStartAndEnd();

    if (!Group.Region.TrimStartAndEnd().Equals(
            ActiveRegionName,
            ESearchCase::IgnoreCase))
    {
        return false;
    }

    // Existing roster rows may not populate System. Only enforce it when
    // the static row actually provides one.
    const FString GroupSystem = Group.System.TrimStartAndEnd();
    if (!GroupSystem.IsEmpty() &&
        !ViewedSystemName.IsEmpty() &&
        !GroupSystem.Equals(ViewedSystemName, ESearchCase::IgnoreCase))
    {
        return false;
    }

    return true;
}

void USectorMapPanel::DrawOperationsGroups(
    FSlateWindowElementList& OutDrawElements,
    const FGeometry& AllottedGeometry,
    int32 BaseLayerId,
    const FVector2D& Center,
    float Scale,
    int32 Rep) const
{
    if (!bOperationsView || !CachedRegion)
    {
        return;
    }

    const FString ActiveRegionName =
        FString(ANSI_TO_TCHAR(CachedRegion->GetName())).TrimStartAndEnd();

    const TArray<const FS_CombatGroup*> Groups =
        CombatGroupRegistry::FindByRegion(ActiveRegionName);

    for (const FS_CombatGroup* Group : Groups)
    {
        if (!Group || !OperationsGroupMatchesView(*Group))
        {
            continue;
        }

        DrawOperationsGroup(
            OutDrawElements,
            AllottedGeometry,
            BaseLayerId,
            Center,
            Scale,
            Rep,
            Group);
    }
}

void USectorMapPanel::DrawOperationsGroup(
    FSlateWindowElementList& OutDrawElements,
    const FGeometry& AllottedGeometry,
    int32 BaseLayerId,
    const FVector2D& Center,
    float Scale,
    int32 Rep,
    const FS_CombatGroup* Group) const
{
    if (!Group || !OperationsGroupMatchesView(*Group))
    {
        return;
    }

    const FVector2D ScreenPos(
        Center.X + (GetOperationsDisplayOffset(Group).X * Scale),
        Center.Y + (GetOperationsDisplayOffset(Group).Y * Scale));

    const FVector2D PanelSize = AllottedGeometry.GetLocalSize();
    if (ScreenPos.X < 0.0f || ScreenPos.X >= PanelSize.X ||
        ScreenPos.Y < 0.0f || ScreenPos.Y >= PanelSize.Y)
    {
        return;
    }

    const bool bSelected = (Group == SelectedOperationsGroup);
    const FLinearColor MarkerColor = GetOperationsIFFColor(Group);

    float HalfSize = 5.0f;

    if (Rep <= 1)
    {
        HalfSize = 3.0f;
    }
    else if (Group->Type == ECOMBATGROUP_TYPE::STARBASE)
    {
        HalfSize = 8.0f;
    }
    else
    {
        HalfSize = 6.0f;
    }

    const FVector2D TopLeft(
        ScreenPos.X - HalfSize,
        ScreenPos.Y - HalfSize);

    const FVector2D DrawSize(
        HalfSize * 2.0f,
        HalfSize * 2.0f);

    // Resolve a representative member design, including subordinate groups.
    const FShipDesign* Design = nullptr;
    TArray<const FS_CombatGroup*> Pending;
    TSet<const FS_CombatGroup*> Visited;
    Pending.Add(Group);
    for (int32 Index = 0; Index < Pending.Num() && !Design; ++Index)
    {
        const FS_CombatGroup* Candidate = Pending[Index];
        if (!Candidate || Visited.Contains(Candidate)) continue;
        Visited.Add(Candidate);
        for (const FS_CombatGroupUnit& Unit : Candidate->Unit)
        {
            const FShipDesign* Found = ShipDesignRegistry::Find(Unit.UnitDesign);
            if (Found)
            {
                Design = Found;
                break;
            }
        }
        if (!Design)
            Pending.Append(CombatGroupRegistry::FindByParent(Candidate->Type, Candidate->Id));
    }
    UTexture2D* Texture = Design ? const_cast<USectorMapPanel*>(this)->GetShipMapSprite(*Design,Group->Name) : nullptr;
    if (Texture)
    {
        HalfSize = 16.0f;
        FSlateBrush Brush;
        Brush.SetResourceObject(Texture);
        Brush.ImageSize = FVector2D(32.0f, 32.0f);
        FSlateDrawElement::MakeBox(OutDrawElements, BaseLayerId + 1,
            AllottedGeometry.ToPaintGeometry(FVector2f(Brush.ImageSize), FSlateLayoutTransform(FVector2f(ScreenPos - Brush.ImageSize * 0.5f))),
            &Brush, ESlateDrawEffect::None, MarkerColor);
    }
    else
    {
        FSlateDrawElement::MakeBox(OutDrawElements, BaseLayerId + 1,
            AllottedGeometry.ToPaintGeometry(FVector2f(DrawSize), FSlateLayoutTransform(FVector2f(TopLeft))),
            FCoreStyle::Get().GetBrush("WhiteBrush"), ESlateDrawEffect::None, MarkerColor);
    }
    // Distinguish a planet-side starbase from an orbital station.
    if (Group->Type == ECOMBATGROUP_TYPE::STARBASE)
    {
        FSlateDrawElement::MakeLines(
            OutDrawElements,
            BaseLayerId + 2,
            AllottedGeometry.ToPaintGeometry(),
            {
                FVector2D(ScreenPos.X - HalfSize - 3.0f, ScreenPos.Y),
                FVector2D(ScreenPos.X + HalfSize + 3.0f, ScreenPos.Y)
            },
            ESlateDrawEffect::None,
            FLinearColor::White,
            true,
            1.0f);

        FSlateDrawElement::MakeLines(
            OutDrawElements,
            BaseLayerId + 2,
            AllottedGeometry.ToPaintGeometry(),
            {
                FVector2D(ScreenPos.X, ScreenPos.Y - HalfSize - 3.0f),
                FVector2D(ScreenPos.X, ScreenPos.Y + HalfSize + 3.0f)
            },
            ESlateDrawEffect::None,
            FLinearColor::White,
            true,
            1.0f);
    }

    if (bSelected)
    {
        const FVector2D SelTopLeft(
            ScreenPos.X - HalfSize - 3.0f,
            ScreenPos.Y - HalfSize - 3.0f);

        const FVector2D SelSize(
            (HalfSize + 3.0f) * 2.0f,
            (HalfSize + 3.0f) * 2.0f);

        FSlateDrawElement::MakeLines(
            OutDrawElements,
            BaseLayerId + 3,
            AllottedGeometry.ToPaintGeometry(),
            {
                FVector2D(SelTopLeft.X, SelTopLeft.Y),
                FVector2D(SelTopLeft.X + SelSize.X, SelTopLeft.Y),
                FVector2D(SelTopLeft.X + SelSize.X, SelTopLeft.Y + SelSize.Y),
                FVector2D(SelTopLeft.X, SelTopLeft.Y + SelSize.Y),
                FVector2D(SelTopLeft.X, SelTopLeft.Y)
            },
            ESlateDrawEffect::None,
            FLinearColor::White,
            true,
            1.0f);

        DrawSelectionCrosshair(
            OutDrawElements,
            AllottedGeometry,
            BaseLayerId + 4,
            ScreenPos,
            HalfSize + 8.0f);

        DrawSelectedOperationsGroupTag(
            OutDrawElements,
            AllottedGeometry,
            BaseLayerId + 6,
            ScreenPos,
            Group);
    }

    const bool bCrowded = IsOperationsGroupCrowded(Group, Scale);
    const bool bDrawLabel = bSelected || ((Rep >= 2) && !bCrowded);

    if (bDrawLabel)
    {
        FString Label = Group->DisplayName.TrimStartAndEnd();

        if (Label.IsEmpty())
        {
            Label = Group->Name.TrimStartAndEnd();
        }

        if (Label.IsEmpty())
        {
            Label = UFormattingUtils::GetGroupTypeDisplayName(Group->Type);
        }

        FSlateDrawElement::MakeText(
            OutDrawElements,
            BaseLayerId + 5,
            AllottedGeometry.ToPaintGeometry(FVector2f(FVector2D(240.0f, 16.0f)), FSlateLayoutTransform(FVector2f(FVector2D(ScreenPos.X + HalfSize + 4.0f, ScreenPos.Y - 6.0f)))),
            Label,
            FCoreStyle::GetDefaultFontStyle("Regular", 10),
            ESlateDrawEffect::None,
            FLinearColor::White);
    }
}

const FS_CombatGroup* USectorMapPanel::HitTestOperationsGroupAtLocalPoint(
    const FVector2D& LocalPoint,
    const FVector2D& Center,
    float Scale) const
{
    if (!bOperationsView || !CachedRegion)
    {
        return nullptr;
    }

    const FString ActiveRegionName =
        FString(ANSI_TO_TCHAR(CachedRegion->GetName())).TrimStartAndEnd();

    const TArray<const FS_CombatGroup*> Groups =
        CombatGroupRegistry::FindByRegion(ActiveRegionName);

    const FS_CombatGroup* BestGroup = nullptr;
    double BestDistSq = TNumericLimits<double>::Max();

    for (const FS_CombatGroup* Group : Groups)
    {
        if (!Group || !OperationsGroupMatchesView(*Group))
        {
            continue;
        }

        const FVector2D ScreenPos(
            Center.X + (GetOperationsDisplayOffset(Group).X * Scale),
            Center.Y + (GetOperationsDisplayOffset(Group).Y * Scale));

        const double DX = LocalPoint.X - ScreenPos.X;
        const double DY = LocalPoint.Y - ScreenPos.Y;
        const double DistSq = (DX * DX) + (DY * DY);
        const double PickRadiusSq = 324.0; // 18 px, covers the 32 px sprite

        if (DistSq <= PickRadiusSq && DistSq < BestDistSq)
        {
            BestDistSq = DistSq;
            BestGroup = Group;
        }
    }

    return BestGroup;
}

bool USectorMapPanel::FindOperationsGroupScreenPosition(
    const FS_CombatGroup* Group,
    const FVector2D& Center,
    float Scale,
    FVector2D& OutScreenPos) const
{
    OutScreenPos = FVector2D::ZeroVector;

    if (!Group || !OperationsGroupMatchesView(*Group))
    {
        return false;
    }

    OutScreenPos = FVector2D(
        Center.X + (GetOperationsDisplayOffset(Group).X * Scale),
        Center.Y + (GetOperationsDisplayOffset(Group).Y * Scale));

    return true;
}

bool USectorMapPanel::IsOperationsGroupCrowded(
    const FS_CombatGroup* TestGroup,
    float Scale) const
{
    if (!TestGroup || !CachedRegion)
    {
        return false;
    }

    const FString ActiveRegionName =
        FString(ANSI_TO_TCHAR(CachedRegion->GetName())).TrimStartAndEnd();

    const TArray<const FS_CombatGroup*> Groups =
        CombatGroupRegistry::FindByRegion(ActiveRegionName);

    for (const FS_CombatGroup* RefGroup : Groups)
    {
        if (!RefGroup ||
            RefGroup == TestGroup ||
            !OperationsGroupMatchesView(*RefGroup))
        {
            continue;
        }

        const double DX =
            (GetOperationsDisplayOffset(TestGroup).X - GetOperationsDisplayOffset(RefGroup).X) * Scale;

        const double DY =
            (GetOperationsDisplayOffset(TestGroup).Y - GetOperationsDisplayOffset(RefGroup).Y) * Scale;

        const double DistSq = (DX * DX) + (DY * DY);

        if (DistSq <= 100.0)
        {
            return true;
        }
    }

    return false;
}

void USectorMapPanel::DrawSelectedOperationsGroupTag(
    FSlateWindowElementList& OutDrawElements,
    const FGeometry& AllottedGeometry,
    int32 LayerId,
    const FVector2D& ScreenPos,
    const FS_CombatGroup* Group) const
{
    if (!Group)
    {
        return;
    }

    const FLinearColor IFFColor = GetOperationsIFFColor(Group);

    FString NameLine = Group->DisplayName.TrimStartAndEnd();
    if (NameLine.IsEmpty())
    {
        NameLine = Group->Name.TrimStartAndEnd();
    }

    if (NameLine.IsEmpty())
    {
        NameLine = UFormattingUtils::GetGroupTypeDisplayName(Group->Type);
    }

    const FString TypeLine =
        UFormattingUtils::GetGroupTypeDisplayName(Group->Type);

    const FString LocLine = FString::Printf(
        TEXT("%s  LOC %.0f, %.0f, %.0f"),
        *TypeLine,
        Group->Location.X,
        Group->Location.Y,
        Group->Location.Z);

    const FVector2D TagPos(ScreenPos.X + 18.0f, ScreenPos.Y - 28.0f);
    const FVector2D TagSize(260.0f, 34.0f);

    FSlateDrawElement::MakeBox(
        OutDrawElements,
        LayerId,
        AllottedGeometry.ToPaintGeometry(FVector2f(TagSize), FSlateLayoutTransform(FVector2f(TagPos))),
        FCoreStyle::Get().GetBrush("WhiteBrush"),
        ESlateDrawEffect::None,
        FLinearColor(
            IFFColor.R * 0.10f,
            IFFColor.G * 0.10f,
            IFFColor.B * 0.10f,
            0.82f));

    FSlateDrawElement::MakeLines(
        OutDrawElements,
        LayerId + 1,
        AllottedGeometry.ToPaintGeometry(),
        {
            FVector2D(TagPos.X, TagPos.Y),
            FVector2D(TagPos.X + TagSize.X, TagPos.Y)
        },
        ESlateDrawEffect::None,
        IFFColor,
        true,
        1.5f);

    FSlateDrawElement::MakeText(
        OutDrawElements,
        LayerId + 2,
        AllottedGeometry.ToPaintGeometry(FVector2f(FVector2D(250.0f, 14.0f)), FSlateLayoutTransform(FVector2f(FVector2D(TagPos.X + 6.0f, TagPos.Y + 3.0f)))),
        NameLine,
        FCoreStyle::GetDefaultFontStyle("Regular", 10),
        ESlateDrawEffect::None,
        IFFColor);

    FSlateDrawElement::MakeText(
        OutDrawElements,
        LayerId + 2,
        AllottedGeometry.ToPaintGeometry(FVector2f(FVector2D(250.0f, 14.0f)), FSlateLayoutTransform(FVector2f(FVector2D(TagPos.X + 6.0f, TagPos.Y + 17.0f)))),
        LocLine,
        FCoreStyle::GetDefaultFontStyle("Regular", 9),
        ESlateDrawEffect::None,
        FLinearColor(0.85f, 0.90f, 1.0f, 1.0f));
}

FLinearColor USectorMapPanel::GetOperationsIFFColor(
    const FS_CombatGroup* Group) const
{
    if (!Group)
    {
        return FLinearColor::White;
    }

    if (Group->Iff == 1)
    {
        return FLinearColor(0.25f, 0.65f, 1.0f, 1.0f);
    }

    if (Group->Iff <= 0)
    {
        return FLinearColor(0.65f, 0.65f, 0.65f, 1.0f);
    }

    return FLinearColor(1.0f, 0.25f, 0.25f, 1.0f);
}

void USectorMapPanel::DrawMissionNavRoutes(
    FSlateWindowElementList& OutDrawElements,
    const FGeometry& AllottedGeometry,
    int32 BaseLayerId,
    const FVector2D& Center,
    float Scale,
    int32 Rep) const
{
    if (!CachedMission || !CachedRegion)
    {
        return;
    }

    ListIter<MissionElement> ElementIter = CachedMission->GetElements();
    while (++ElementIter)
    {
        MissionElement* Element = ElementIter.value();
        if (!Element)
        {
            continue;
        }

        if (Element->IsSquadron())
        {
            continue;
        }

        DrawMissionNavRouteForElement(
            OutDrawElements,
            AllottedGeometry,
            BaseLayerId,
            Center,
            Scale,
            Rep,
            Element);
    }
}

void USectorMapPanel::DrawMissionNavRouteForElement(
    FSlateWindowElementList& OutDrawElements,
    const FGeometry& AllottedGeometry,
    int32 BaseLayerId,
    const FVector2D& Center,
    float Scale,
    int32 Rep,
    MissionElement* Element) const
{
    if (!Element || !CachedRegion)
    {
        return;
    }

    const bool bIsSelected = (Element == SelectedElement);

    FLinearColor RouteColor = ToLinearColor(Element->GetMarkerColor());
    RouteColor.A = bIsSelected ? 0.95f : 0.55f;

    const float RouteThickness = bIsSelected ? 2.0f : 1.0f;

    const FVector ElementLocation = Element->GetLocation();
    const FVector2D ElementScreenPos = Center + ProjectMapOffset(FVector2D(ElementLocation.X, ElementLocation.Y)) * Scale;

    bool bHaveFirstPointInRegion = false;
    FVector2D FirstNavScreen = FVector2D::ZeroVector;

    bool bHavePrevPointInRegion = false;
    FVector2D PrevNavScreen = FVector2D::ZeroVector;

    int32 NavIndex = 0;

    ListIter<Instruction> NavIter = Element->NavList();
    while (++NavIter)
    {
        Instruction* Nav = NavIter.value();
        if (!Nav)
        {
            ++NavIndex;
            continue;
        }

        if (_stricmp(Nav->GetRegionName(), CachedRegion->GetName()) != 0)
        {
            ++NavIndex;
            continue;
        }

        const FVector NavWorld = Nav->GetLocation();
        const FVector2D NavScreen = Center + ProjectMapOffset(FVector2D(NavWorld.X, NavWorld.Y)) * Scale;

        if (!bHaveFirstPointInRegion)
        {
            bHaveFirstPointInRegion = true;
            FirstNavScreen = NavScreen;
        }

        if (bHavePrevPointInRegion)
        {
            FSlateDrawElement::MakeLines(
                OutDrawElements,
                BaseLayerId + 1,
                AllottedGeometry.ToPaintGeometry(),
                { PrevNavScreen, NavScreen },
                ESlateDrawEffect::None,
                RouteColor,
                true,
                RouteThickness);
        }

        const float MarkerHalf = (Rep <= 1) ? 2.0f : 3.0f;

        FSlateDrawElement::MakeLines(
            OutDrawElements,
            BaseLayerId + 2,
            AllottedGeometry.ToPaintGeometry(),
            {
                FVector2D(NavScreen.X - MarkerHalf, NavScreen.Y - MarkerHalf),
                FVector2D(NavScreen.X + MarkerHalf, NavScreen.Y + MarkerHalf)
            },
            ESlateDrawEffect::None,
            FLinearColor::White,
            true,
            1.0f);

        FSlateDrawElement::MakeLines(
            OutDrawElements,
            BaseLayerId + 2,
            AllottedGeometry.ToPaintGeometry(),
            {
                FVector2D(NavScreen.X - MarkerHalf, NavScreen.Y + MarkerHalf),
                FVector2D(NavScreen.X + MarkerHalf, NavScreen.Y - MarkerHalf)
            },
            ESlateDrawEffect::None,
            FLinearColor::White,
            true,
            1.0f);

        if (Rep >= 2)
        {
            const FString NavLabel = FString::Printf(TEXT("%d"), NavIndex + 1);

            FSlateDrawElement::MakeText(
                OutDrawElements,
                BaseLayerId + 3,
                AllottedGeometry.ToPaintGeometry(FVector2f(FVector2D(24.0f, 14.0f)), FSlateLayoutTransform(FVector2f(FVector2D(NavScreen.X + MarkerHalf + 2.0f, NavScreen.Y - 8.0f)))),
                NavLabel,
                FCoreStyle::GetDefaultFontStyle("Regular", 9),
                ESlateDrawEffect::None,
                FLinearColor::White);
        }

        PrevNavScreen = NavScreen;
        bHavePrevPointInRegion = true;
        ++NavIndex;
    }

    if (bHaveFirstPointInRegion)
    {
        FSlateDrawElement::MakeLines(
            OutDrawElements,
            BaseLayerId + 1,
            AllottedGeometry.ToPaintGeometry(),
            { ElementScreenPos, FirstNavScreen },
            ESlateDrawEffect::None,
            RouteColor,
            true,
            RouteThickness);
    }
}

void USectorMapPanel::DrawSelectionCrosshair(
    FSlateWindowElementList& OutDrawElements,
    const FGeometry& AllottedGeometry,
    int32 LayerId,
    const FVector2D& Center,
    float Radius) const
{
    const float Gap = Radius * 0.45f;
    const float Reach = Radius + 8.0f;
    const FLinearColor CrosshairColor(0.25f, 1.0f, 1.0f, 1.0f);

    FSlateDrawElement::MakeLines(
        OutDrawElements,
        LayerId,
        AllottedGeometry.ToPaintGeometry(),
        {
            FVector2D(Center.X - Reach, Center.Y),
            FVector2D(Center.X - Gap, Center.Y)
        },
        ESlateDrawEffect::None,
        CrosshairColor,
        true,
        1.5f);

    FSlateDrawElement::MakeLines(
        OutDrawElements,
        LayerId,
        AllottedGeometry.ToPaintGeometry(),
        {
            FVector2D(Center.X + Gap, Center.Y),
            FVector2D(Center.X + Reach, Center.Y)
        },
        ESlateDrawEffect::None,
        CrosshairColor,
        true,
        1.5f);

    FSlateDrawElement::MakeLines(
        OutDrawElements,
        LayerId,
        AllottedGeometry.ToPaintGeometry(),
        {
            FVector2D(Center.X, Center.Y - Reach),
            FVector2D(Center.X, Center.Y - Gap)
        },
        ESlateDrawEffect::None,
        CrosshairColor,
        true,
        1.5f);

    FSlateDrawElement::MakeLines(
        OutDrawElements,
        LayerId,
        AllottedGeometry.ToPaintGeometry(),
        {
            FVector2D(Center.X, Center.Y + Gap),
            FVector2D(Center.X, Center.Y + Reach)
        },
        ESlateDrawEffect::None,
        CrosshairColor,
        true,
        1.5f);
}

bool USectorMapPanel::IsElementCrowded(MissionElement* TestElement, float Scale) const
{
    if (!CachedMission || !CachedRegion || !TestElement)
    {
        return false;
    }

    const FVector TestLocation = TestElement->GetLocation();

    ListIter<MissionElement> ElementIter = CachedMission->GetElements();
    while (++ElementIter)
    {
        MissionElement* RefElement = ElementIter.value();
        if (!RefElement || RefElement == TestElement)
        {
            continue;
        }

        if (RefElement->IsSquadron())
        {
            continue;
        }

        if (_stricmp(RefElement->GetRegion(), CachedRegion->GetName()) != 0)
        {
            continue;
        }

        const FVector RefLocation = RefElement->GetLocation();

        const FVector2D Delta = ProjectMapOffset(FVector2D(
            TestLocation.X - RefLocation.X, TestLocation.Y - RefLocation.Y)) * Scale;
        const double DX = Delta.X;
        const double DY = Delta.Y;
        const double DistSq = (DX * DX) + (DY * DY);

        if (DistSq <= 64.0)
        {
            return true;
        }
    }

    return false;
}

MissionElement* USectorMapPanel::HitTestMissionElementAtLocalPoint(
    const FVector2D& LocalPoint,
    const FVector2D& Center,
    float Scale) const
{
    if (!CachedMission || !CachedRegion)
    {
        return nullptr;
    }

    MissionElement* BestElement = nullptr;
    double BestDistSq = TNumericLimits<double>::Max();

    ListIter<MissionElement> ElementIter = CachedMission->GetElements();
    while (++ElementIter)
    {
        MissionElement* Element = ElementIter.value();
        if (!Element)
        {
            continue;
        }

        if (Element->IsSquadron())
        {
            continue;
        }

        if (_stricmp(Element->GetRegion(), CachedRegion->GetName()) != 0)
        {
            continue;
        }

        const FVector ElementLocation = Element->GetLocation();
        const FVector2D ScreenPos = Center + ProjectMapOffset(FVector2D(ElementLocation.X, ElementLocation.Y)) * Scale;

        const double DX = LocalPoint.X - ScreenPos.X;
        const double DY = LocalPoint.Y - ScreenPos.Y;
        const double DistSq = (DX * DX) + (DY * DY);
        const double PickRadiusSq = 100.0;

        if (DistSq <= PickRadiusSq && DistSq < BestDistSq)
        {
            BestDistSq = DistSq;
            BestElement = Element;
        }
    }

    return BestElement;
}

bool USectorMapPanel::FindMissionElementScreenPosition(
    MissionElement* Element,
    const FVector2D& Center,
    float Scale,
    FVector2D& OutScreenPos) const
{
    OutScreenPos = FVector2D::ZeroVector;

    if (!Element || !CachedRegion)
    {
        return false;
    }

    if (_stricmp(Element->GetRegion(), CachedRegion->GetName()) != 0)
    {
        return false;
    }

    const FVector ElementLocation = Element->GetLocation();

    OutScreenPos = Center + ProjectMapOffset(FVector2D(ElementLocation.X, ElementLocation.Y)) * Scale;

    return true;
}

int32 USectorMapPanel::ComputeRepLevel(double ZoomedRadius) const
{
    int32 Rep = 3;

    if (ZoomedRadius > 70000.0)
    {
        Rep = 2;
    }

    if (ZoomedRadius > 250000.0)
    {
        Rep = 1;
    }

    return Rep;
}

FVector2D USectorMapPanel::ClampPanOffset(const FVector2D& InOffset, const FVector2D& PanelSize) const
{
    const float DragAllowanceX = FMath::Max(120.0f, PanelSize.X * (ZoomScale - 1.0f) * 0.75f);
    const float DragAllowanceY = FMath::Max(120.0f, PanelSize.Y * (ZoomScale - 1.0f) * 0.75f);

    return FVector2D(
        FMath::Clamp(InOffset.X, -DragAllowanceX, DragAllowanceX),
        FMath::Clamp(InOffset.Y, -DragAllowanceY, DragAllowanceY));
}

void USectorMapPanel::ZoomAt(float Factor, const FVector2D& Anchor, const FVector2D& PanelSize)
{
    const float PreviousZoom = ZoomScale;
    ZoomScale = FMath::Clamp(ZoomScale * Factor, MinZoomScale, MaxZoomScale);
    const FVector2D AnchorOffset = Anchor - PanelSize * 0.5;
    if (!bOperationsView)
        PanOffset = AnchorOffset + (PanOffset - AnchorOffset) * (ZoomScale / PreviousZoom);
    PanOffset = ClampPanOffset(PanOffset, PanelSize);
    Invalidate(EInvalidateWidget::Paint);
}

void USectorMapPanel::ZoomIn()
{
    const FVector2D PanelSize = GetCachedGeometry().GetLocalSize();
    ZoomAt(1.25f, PanelSize * 0.5, PanelSize);
}

void USectorMapPanel::ZoomOut()
{
    const FVector2D PanelSize = GetCachedGeometry().GetLocalSize();
    ZoomAt(0.8f, PanelSize * 0.5, PanelSize);
}

const FShipDesign* USectorMapPanel::ResolveShipDesignForElement(MissionElement* Element) const
{
    if (!Element)
    {
        return nullptr;
    }

    return Element->GetShipDesign();
}

UTexture2D* USectorMapPanel::GetShipMapSprite(const FShipDesign& Design, const FString& SiteName)
{
    const FString Authored = ContactImages::AuthoredMapPath(Design, 0);
    if (!Authored.IsEmpty())
    {
        if (!MapSpriteCache.Contains(Authored))
            MapSpriteCache.Add(Authored, ContactImages::Load(Authored));
        if (UTexture2D* Original = MapSpriteCache.FindRef(Authored)) return Original;
    }
    FString Key;
    if (Design.ShipName == TEXT("Shipyard") && !SiteName.IsEmpty())
        Key = ContactImages::NamedFacility(SiteName);
    if (Key.IsEmpty()) Key = ContactImages::ShipPath(&Design);
    if (UTexture2D** Found = MapSpriteCache.Find(Key)) return *Found;
    UTexture2D* Tex = ContactImages::Load(Key);

    if (!Tex) Tex = ContactImages::Load(TEXT("/Game/UI/HUD/hud_icon.hud_icon"));
    MapSpriteCache.Add(Key, Tex);
    return Tex;
}

int32 USectorMapPanel::ComputeFacingIndex(float YawRadians) const
{
    float Angle = FMath::Fmod(YawRadians, 2.0f * PI);
    if (Angle < 0.0f)
    {
        Angle += 2.0f * PI;
    }

    const float Slice = (2.0f * PI) / 8.0f;
    return FMath::FloorToInt((Angle + Slice * 0.5f) / Slice) % 8;
}

double USectorMapPanel::ResolveElementHeadingRadians(MissionElement* Element) const
{
    if (!Element)
    {
        return 0.0;
    }

    const double StoredHeading = Element->GetHeading();
    if (!FMath::IsNearlyZero(StoredHeading, 0.0001))
    {
        return StoredHeading;
    }

    const FVector ElemLoc = Element->GetLocation();

    ListIter<Instruction> NavIter = Element->NavList();
    while (++NavIter)
    {
        Instruction* Nav = NavIter.value();
        if (!Nav)
        {
            continue;
        }

        if (_stricmp(Nav->GetRegionName(), Element->GetRegion()) != 0)
        {
            continue;
        }

        const FVector NavLoc = Nav->GetLocation();
        const FVector Delta = NavLoc - ElemLoc;

        if (!Delta.IsNearlyZero())
        {
            return FMath::Atan2(Delta.Y, Delta.X);
        }
    }

    return 0.0;
}

bool USectorMapPanel::IsMajorStructureElement(MissionElement* Element) const
{
    if (!Element)
    {
        return false;
    }

    // Prefer the concrete combat-unit classification when available.
    if (CombatUnit* Unit = Element->GetCombatUnit())
    {
        const CLASSIFICATION Type =
            static_cast<CLASSIFICATION>(Unit->GetType());

        switch (Type)
        {
        case CLASSIFICATION::STATION:
        case CLASSIFICATION::STARBASE:
            return true;

        default:
            break;
        }
    }

    // Some mission elements are represented primarily by their combat group.
    // Keep only persistent major structures; batteries and minefields remain
    // tactical and are intentionally excluded from Operations.
    if (CombatGroup* Group = Element->GetCombatGroup())
    {
        const ECOMBATGROUP_TYPE GroupType = Group->GetType();

        switch (GroupType)
        {
        case ECOMBATGROUP_TYPE::STATION:
        case ECOMBATGROUP_TYPE::STARBASE:
        case ECOMBATGROUP_TYPE::FLEET:
        case ECOMBATGROUP_TYPE::CARRIER_GROUP:
        case ECOMBATGROUP_TYPE::DESTROYER_SQUADRON:
        case ECOMBATGROUP_TYPE::BATTLE_GROUP:
            return true;

        default:
            break;
        }
    }

    return false;
}

bool USectorMapPanel::ShouldRenderElement(MissionElement* Element) const
{
    if (!Element)
    {
        return false;
    }

    // Mission Navigation uses MissionElement visibility/intel rules.
    // Operations uses the separate FS_CombatGroup path.
    return ShouldShowMissionElementInBriefing(Element);
}

bool USectorMapPanel::ShouldShowMissionElementInBriefing(const MissionElement* Element) const
{
    if (!Element || !CachedMission)
    {
        return false;
    }

    const int32 ElemIFF = Element->GetIFF();
    const MissionElement* Pilot = CachedMission->GetPlayer();
    const int32 ObserverIFF = Pilot ? Pilot->GetIFF() : CachedMission->GetTeam();

    if (ElemIFF == 0)
    {
        return true;
    }

    if (ElemIFF == ObserverIFF)
    {
        return true;
    }

    if (Element->GetIntelLevel() >= EIntel::KNOWN)
    {
        return true;
    }

    return false;
}

void USectorMapPanel::DrawSelectedElementTag(
    FSlateWindowElementList& OutDrawElements,
    const FGeometry& AllottedGeometry,
    int32 LayerId,
    const FVector2D& ScreenPos,
    MissionElement* Element) const
{
    if (!Element)
    {
        return;
    }

    const FVector Loc = Element->GetLocation();
    const FLinearColor IFFColor = GetMapIFFColor(Element);

    const FString NameLine = ANSI_TO_TCHAR(Element->GetName());

    const FString LocLine = FString::Printf(
        TEXT("LOC %.0f, %.0f, %.0f"),
        Loc.X,
        Loc.Y,
        Loc.Z);

    const FVector2D TagPos(ScreenPos.X + 18.0f, ScreenPos.Y - 28.0f);
    const FVector2D TagSize(220.0f, 34.0f);

    FSlateDrawElement::MakeBox(
        OutDrawElements,
        LayerId,
        AllottedGeometry.ToPaintGeometry(FVector2f(TagSize), FSlateLayoutTransform(FVector2f(TagPos))),
        FCoreStyle::Get().GetBrush("WhiteBrush"),
        ESlateDrawEffect::None,
        FLinearColor(IFFColor.R * 0.10f, IFFColor.G * 0.10f, IFFColor.B * 0.10f, 0.82f));

    FSlateDrawElement::MakeLines(
        OutDrawElements,
        LayerId + 1,
        AllottedGeometry.ToPaintGeometry(),
        {
            FVector2D(TagPos.X, TagPos.Y),
            FVector2D(TagPos.X + TagSize.X, TagPos.Y)
        },
        ESlateDrawEffect::None,
        IFFColor,
        true,
        1.5f);

    FSlateDrawElement::MakeText(
        OutDrawElements,
        LayerId + 2,
        AllottedGeometry.ToPaintGeometry(FVector2f(FVector2D(210.0f, 14.0f)), FSlateLayoutTransform(FVector2f(FVector2D(TagPos.X + 6.0f, TagPos.Y + 3.0f)))),
        NameLine,
        FCoreStyle::GetDefaultFontStyle("Regular", 10),
        ESlateDrawEffect::None,
        IFFColor);

    FSlateDrawElement::MakeText(
        OutDrawElements,
        LayerId + 2,
        AllottedGeometry.ToPaintGeometry(FVector2f(FVector2D(210.0f, 14.0f)), FSlateLayoutTransform(FVector2f(FVector2D(TagPos.X + 6.0f, TagPos.Y + 17.0f)))),
        LocLine,
        FCoreStyle::GetDefaultFontStyle("Regular", 9),
        ESlateDrawEffect::None,
        FLinearColor(0.85f, 0.90f, 1.0f, 1.0f));
}

FLinearColor USectorMapPanel::GetMapIFFColor(const MissionElement* Element) const
{
    if (!Element)
    {
        return FLinearColor::White;
    }

    const MissionElement* Pilot = CachedMission ? CachedMission->GetPlayer() : nullptr;
    const int32 ObserverIFF = Pilot ? Pilot->GetIFF() : CachedMission ? CachedMission->GetTeam() : -1;
    return SFighterHUDDetails::IdentificationColor(Element->GetIFF(), ObserverIFF);
}
void USectorMapPanel::SetLiveNavigation(bool Enabled)
{
    bLiveNavigation = Enabled;
    if (Enabled) bOperationsView = false;
    CachedMission = nullptr;
    SelectedElement = nullptr;
    SelectedOperationsGroup = nullptr;
    LiveContacts.Reset();
    LiveWaypoints.Reset();
    SelectedLiveContact = 0;
    ZoomScale = 1.0f;
    PanOffset = FVector2D::ZeroVector;
    Invalidate(EInvalidateWidget::Paint);
}

void USectorMapPanel::SetLiveNavigationData(const TArray<FLiveNavigationContact>& Contacts,
    const TArray<FLiveNavigationWaypoint>& Waypoints)
{
    LiveContacts = Contacts;
    LiveWaypoints = Waypoints;
    Invalidate(EInvalidateWidget::Paint);
}

void USectorMapPanel::SelectLiveContact(uint32 Id, bool CenterOnContact)
{
    SelectedLiveContact = Id;
    if (CenterOnContact && CachedRegion)
    {
        const FVector2D Size = GetCachedGeometry().GetLocalSize();
        const double Radius = GetDisplayRadius() / ZoomScale;
        if (Size.X > 1 && Size.Y > 1 && Radius > 0)
        {
            const double Scale = FMath::Min(Size.X, Size.Y) * 0.5 / Radius;
            for (const auto& Contact : LiveContacts)
                if (Contact.Id == Id)
                    PanOffset = -ProjectMapOffset(FVector2D(Contact.Location.X, Contact.Location.Y)) * Scale;
        }
    }
    Invalidate(EInvalidateWidget::Paint);
}

void USectorMapPanel::DrawLiveNavigation(FSlateWindowElementList& Elements,
    const FGeometry& Geometry, int32 Layer, const FVector2D& Center, float Scale) const
{
    auto Project = [&](const FVector& Position) { return Center + ProjectMapOffset(FVector2D(Position.X, Position.Y)) * Scale; };
    auto Line = [&](const TArray<FVector2D>& Points, const FLinearColor& Color)
    {
        FSlateDrawElement::MakeLines(Elements, Layer, Geometry.ToPaintGeometry(),
            Points, ESlateDrawEffect::None, Color, true, 1.5f);
    };
    auto Label = [&](const FVector2D& Position, const FString& Text, const FLinearColor& Color)
    {
        FSlateDrawElement::MakeText(Elements, Layer + 2,
            Geometry.ToPaintGeometry(FVector2f(FVector2D(240, 20)), FSlateLayoutTransform(FVector2f(Position))), Text,
            FCoreStyle::GetDefaultFontStyle("Regular", 11), ESlateDrawEffect::None, Color);
    };
    FVector2D Previous=FVector2D::ZeroVector;
    bool HasPrevious = false;
    for (const auto& Waypoint : LiveWaypoints)
    {
        if (Waypoint.Sector != ViewedSectorName) { HasPrevious = false; continue; }
        const FVector2D Position = DragNav == Waypoint.PlanIndex ? NavCursor : Project(Waypoint.Location);
        const FLinearColor Color = Waypoint.bNext ? FLinearColor::White : FLinearColor(0.25f, 0.65f, 1);
        if (HasPrevious) Line({Previous, Position}, Color);
        const float WP = 8.f * FMath::Clamp(ZoomScale / 12.f, 0.35f, 3.5f);
        Line({Position + FVector2D(-WP, -WP), Position + FVector2D(WP, -WP),
              Position + FVector2D(WP, WP), Position + FVector2D(-WP, WP), Position + FVector2D(-WP, -WP)}, Color);
        Label(Position + FVector2D(8, 8), Waypoint.Label, Color);
        Previous = Position;
        HasPrevious = true;
    }
    const FVector2D Size = Geometry.GetLocalSize();
    const double ZoomedRadius = GetDisplayRadius() / ZoomScale;
    const bool bUseSprites = ZoomedRadius <= 70000.0; // rep >= 3

    // Scale indicator icons with the map zoom so they grow/shrink with the view.
    const float IconScale = FMath::Clamp(ZoomScale / 12.f, 0.35f, 3.5f);

    for (const auto& Contact : LiveContacts)
    {
        if (Contact.System != ViewedSystemName || Contact.Sector != ViewedSectorName) continue;
        const FVector2D Position = Project(Contact.Location);
        if (Position.X < 0 || Position.Y < 0 || Position.X > Size.X || Position.Y > Size.Y) continue;

        if (Contact.bLastKnown)
        {
            Line({Position + FVector2D(-5,-5),Position + FVector2D(5,5)},Contact.Color);
            Line({Position + FVector2D(-5,5),Position + FVector2D(5,-5)},Contact.Color);
            Label(Position + FVector2D(9,-9),Contact.Name,Contact.Color);
            continue;
        }
        bool bDrewSprite = false;
        const FString& DesignKey = !Contact.DesignName.IsEmpty() ? Contact.DesignName : Contact.ClassName;
        if (bUseSprites && !DesignKey.IsEmpty())
        {
            if (const FShipDesign* Design = ShipDesignRegistry::Find(DesignKey))
            {
                {
                    UTexture2D* Tex = const_cast<USectorMapPanel*>(this)->GetShipMapSprite(*Design,Contact.Name);
                    if (Tex)
                    {
                        const float SpriteSize = 64.f * IconScale;
                        FSlateBrush Brush;
                        Brush.SetResourceObject(Tex);
                        Brush.ImageSize = FVector2D(SpriteSize, SpriteSize);
                        FSlateDrawElement::MakeBox(Elements, Layer + 1,
                            Geometry.ToPaintGeometry(FVector2f(Brush.ImageSize), FSlateLayoutTransform(FVector2f(Position - Brush.ImageSize * 0.5f))),
                            &Brush, ESlateDrawEffect::None, Contact.Color);
                        bDrewSprite = true;
                    }
                }
            }
        }
        if (!bDrewSprite)
        {
            const float Radius = (Contact.bPlayer ? 16.f : 8.f) * IconScale;
            Line({Position + FVector2D(0, -Radius), Position + FVector2D(Radius, 0),
                  Position + FVector2D(0, Radius), Position + FVector2D(-Radius, 0),
                  Position + FVector2D(0, -Radius)}, Contact.Color);
        }
        if (Contact.bPlayer || Contact.Id == SelectedLiveContact)
        {
            Label(Position + FVector2D(10, -18), Contact.bPlayer ? Contact.Name + TEXT(" (YOU)") : Contact.Name, Contact.Color);
            if (Contact.Id == SelectedLiveContact)
                DrawSelectionCrosshair(Elements, Geometry, Layer + 3, Position, 12.f);
        }
    }
}
