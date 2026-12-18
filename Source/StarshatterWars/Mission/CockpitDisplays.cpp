#include "CockpitDisplays.h"
#include "FalconShipActor.h"
#include "CockpitMiniControls.h"
#include "GearIndicator.h"
#include "GameFramework/PlayerController.h"
#include "FighterHUDDetails.h"
#include "FighterActor.h"
#include "Ship.h"
#include "ZodiacShipActor.h"
#include "SimRegion.h"
#include "Sim.h"
#include "SSWRuntimeSubsystem.h"
#include "Engine/GameInstance.h"
#include "Components/ChildActorComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/WidgetComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Widgets/SLeafWidget.h"
#include "MissionUIStyle.h"
#include "Styling/CoreStyle.h"
#include "Framework/Application/SlateApplication.h"
#include "Fonts/FontMeasure.h"
#include "Rendering/DrawElements.h"

class SCockpitInstrument : public SLeafWidget
{
public:
    SLATE_BEGIN_ARGS(SCockpitInstrument) {} SLATE_END_ARGS()
    void Construct(const FArguments&, TWeakPtr<SFighterHUDDetails> InHUD, int32 InPanel, TWeakObjectPtr<AFighterActor> InFighter = {}, UWidgetComponent* InSurface = nullptr)
    {
        HUD = InHUD;
        Panel = InPanel;
        Fighter = InFighter;
        Surface = InSurface;
    }
    FVector2D ComputeDesiredSize(float) const override { return Panel==2?FVector2D(1024,512):FVector2D(512,512); }
    int32 OnPaint(const FPaintArgs&,const FGeometry& G,const FSlateRect&,FSlateWindowElementList& E,int32 L,const FWidgetStyle&,bool) const override
    {
        auto H=HUD.Pin(); if(!H) return L;
        if(Panel==0 && Fighter.IsValid())SSWGearIndicator::Draw(E,G,L+3,FVector2D(426,24),FVector2D(60,55),Fighter->GetRuntimeShip());
        const FLinearColor Blue(.25f,.75f,1.f,1.f);
        const FLinearColor White(.76f,.94f,1.f), Grid(.055f,.26f,.36f);
        auto Fill=[&](float X,float Y,float W,float Height,FLinearColor Tint){
            FSlateDrawElement::MakeBox(E,L,G.ToPaintGeometry(FVector2f(W,Height),FSlateLayoutTransform(FVector2f(X,Y))),
                FCoreStyle::Get().GetBrush("WhiteBrush"),ESlateDrawEffect::None,Tint);};
        if(Panel!=2 && (Panel>=3 || H->Modes[Panel]!=SFighterHUDDetails::EMode::Off))
        {
            Fill(0,0,512,512,{.002f,.009f,.018f});
            Fill(0,0,512,59,{.012f,.064f,.105f});
            Fill(0,0,6,59,Blue);
            Fill(0,58,512,2,Grid);
        }
        auto Text=[&](float X,float Y,const FString& Value,FLinearColor Color,int32 Size=26,float Width=0.f){
            if(Value.IsEmpty())return;
            const bool Header=Y==16;
            auto Font=Header ? MissionUIStyle::GetHeaderFont(Size) : MissionUIStyle::GetLimerickFont(Size);
            const FVector2D Extent=FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Value,Font);
            const float Limit=Width>0?Width:496-X;
            const float Fit=FMath::Min(1.f,Limit/FMath::Max(1.f,float(Extent.X)));
            FSlateDrawElement::MakeText(E,L+1,G.ToPaintGeometry(FVector2f(Extent),FSlateLayoutTransform(Fit,FVector2f(X,Y))),Value,Font,ESlateDrawEffect::None,Color); };
        auto Line=[&](FVector2D A,FVector2D B,FLinearColor C){
            TArray<FVector2D> P{A,B};
            if(Panel==2) FSlateDrawElement::MakeLines(E,L,G.ToPaintGeometry(),P,ESlateDrawEffect::None,FLinearColor::Black,true,6.f);
            FSlateDrawElement::MakeLines(E,L+1,G.ToPaintGeometry(),P,ESlateDrawEffect::None,C,true,Panel==2?3.f:2.f); };
        auto Image=[&](FVector2D P,FVector2D D,const FSlateBrush& Brush){FSlateDrawElement::MakeBox(E,L+1,G.ToPaintGeometry(FVector2f(D),FSlateLayoutTransform(FVector2f(P))),&Brush);};
        if(Panel==2)
        {
            const auto Measure=FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
            auto Label=[&](float X,float Y,float Width,const FString& Value,int32 Size,FLinearColor Tint,float Align=0.f)
            {
                if(Value.IsEmpty())return;
                auto Font=MissionUIStyle::GetLimerickFont(FMath::Max(14,FMath::RoundToInt(Size*.8f)));
                Font.OutlineSettings.OutlineSize=2;
                const FVector2D Extent=Measure->Measure(Value,Font);
                const float Fit=FMath::Min(1.f,Width/FMath::Max(1.f,float(Extent.X)));
                const FVector2f Pos(FMath::RoundToFloat(X+(Width-Extent.X*Fit)*Align),Y);
                FSlateDrawElement::MakeText(E,L+2,G.ToPaintGeometry(FVector2f(Extent),FSlateLayoutTransform(Fit,Pos)),
                    Value,Font,ESlateDrawEffect::None,Tint);
            };
            const FLinearColor Ice(.68f,.94f,1.f);
            Label(70,46,244,TEXT("SPD"),19,Blue);
            Label(70,73,244,FString::Printf(TEXT("%.0f"),H->FlightSpeed),30,Ice);
            Label(710,46,244,TEXT("HDG"),19,Blue,1);
            Label(710,73,244,FString::Printf(TEXT("%03d"),(FMath::RoundToInt(H->HeadingDegrees)+360)%360),30,Ice,1);
            for(int Side : {-1,1})
            {
                const double X=512+Side*458;
                Line({X,50},{X,118},Blue);
                Line({X,118},{X-Side*44.,118},Blue);
            }
            Line({482,256},{502,256},Ice);Line({522,256},{542,256},Ice);Line({512,226},{512,246},Ice);
            const double C=FMath::Cos(H->BankRadians),S=FMath::Sin(H->BankRadians);
            for(int32 Angle=-90;Angle<=90;Angle+=10)
            {
                const double Y=(H->PitchDegrees-Angle)*5; if(FMath::Abs(Y)>106)continue;
                auto P=[&](double X,double DY=0.){return FVector2D(512+C*X-S*(Y+DY),256+S*X+C*(Y+DY));};
                for(int Side : {-1,1})
                {
                    const double Tip=Side*(Angle==0?148.:112.);
                    if(Angle<0){Line(P(Side*46.),P(Side*74.),Blue);Line(P(Side*84.),P(Tip),Blue);}
                    else Line(P(Side*46.),P(Tip),Blue);
                    if(Angle)Line(P(Tip),P(Tip,Angle>0?7.:-7.),Blue);
                }
                const auto Mark=P(145.);
                if(Angle && Mark.Y>115 && Mark.Y<375)
                    Label(Mark.X-25,Mark.Y-12,50,FString::FromInt(Angle),16,Blue,.5f);
            }
            auto Alert=[&](const FString& Message,FLinearColor Tint){Label(300,52,424,Message,23,Tint,.5f);};
            if(H->JumpSeconds>0)Alert(FString::Printf(TEXT("QUANTUM JUMP  %d"),FMath::CeilToInt(H->JumpSeconds)),Ice);
            else if(H->ThreatLevel==2 && H->bWarningFlash)Alert(TEXT("MISSILE WARNING"),FLinearColor(1,.15f,.08f));
            else if(H->ThreatLevel==1)Alert(TEXT("LOCK WARNING"),FLinearColor(1,.65f,.05f));
            const bool bTacticalWeapons = H->bShowWeapons && H->FlightHUDMode == SFighterHUDDetails::EFlightHUDMode::Tactical;
            if(H->bShoot && bTacticalWeapons)Label(405,386,214,TEXT("SHOOT"),22,Ice,.5f);
            if(H->bAutoAvailable)Label(405,90,214,TEXT("AUTO"),19,Blue,.5f);
            if(bTacticalWeapons){
                Label(70,353,284,H->Primary.ToUpper(),21,Ice);
                Label(670,353,284,H->Secondary.ToUpper(),21,Ice,1);}
            if(H->NavReadouts.Num())Label(70,390,320,H->NavReadouts[0],19,Blue);
            if(H->bGearDown)Label(684,390,270,TEXT("GEAR DOWN"),19,Blue,1);
            return L+2;
        }
        if (Panel == 3 || (Panel == 0 && H->Modes[0] == SFighterHUDDetails::EMode::Mission))
        {
            const AFighterActor* Actor = Fighter.Get();
            Sim* Simulation = Sim::GetSim();
            const Ship* Player = Actor && Simulation ? Simulation->GetPlayerShip() : nullptr;
            if (Player && Player != Actor->GetRuntimeShip()) Player = nullptr;
            Text(20,16,TEXT("MISSION STATUS"),White,23);
            const auto Rows = H->MissionStatusRows(Player);
            auto Field=[&](int32 Y,const TCHAR* Key,const FString& Value){
                Text(24,Y,Key,Blue,18);
                Text(24,Y+30,Value,White,30);
                Fill(24,Y+83,464,2,Grid);
            };
            Field(76,TEXT("PILOT"),H->PlayerName);
            if(Rows.Num()) Field(174,TEXT("ELAPSED"),Rows[0]);
            if(Rows.Num()>2) Field(272,TEXT("REGION"),Rows[1]);
            if(Rows.Num()>1) Field(370,TEXT("FLIGHT"),Rows.Last());
            if (Panel == 0)
            {
                const FString ModeName = H->CameraMode.Get(FString());
                if (!ModeName.IsEmpty()) Text(20, 477, ModeName, Blue, 20);
            }
            return L+1;
        }
        const auto Mode = Panel == 4 ? SFighterHUDDetails::EMode::Ship : H->Modes[Panel];
        if(Mode==SFighterHUDDetails::EMode::Off)return L;
        if(Panel==0 && Mode==SFighterHUDDetails::EMode::Ship)
        {
            Text(20,16,H->PlayerName.ToUpper(),White,22,390);
            int32 Y=65;
            for(const auto& Row:H->StatusRows){
                Text(20,Y,Row.Label,Blue,21,155);
                Text(185,Y,SFighterHUDDetails::FormatStatusReadout(Row.Label,Row.Percent,H->bAugmenterActive),White,21,166);
                Fill(360,Y+12,130,9,Grid);
                Fill(360,Y+12,1.3f*FMath::Clamp(float(Row.Percent),0.f,100.f),9,Blue);
                Y+=38;
            }
            if(H->bShowCaution){
                TOptional<FVector2D> Cursor;
                if (const UWidgetComponent* Screen = Surface.Get())
                {
                    const APlayerController* PC = Screen->GetWorld()->GetFirstPlayerController();
                    FVector RayStart, RayDirection;
                    if (PC && PC->bShowMouseCursor && PC->DeprojectMousePositionToWorld(RayStart, RayDirection))
                    {
                        const auto& Transform = Screen->GetComponentTransform();
                        const FVector Start = Transform.InverseTransformPosition(RayStart);
                        const FVector Direction = Transform.InverseTransformVector(RayDirection);
                        if (FMath::Abs(Direction.X) > UE_SMALL_NUMBER)
                        {
                            const double Distance = -Start.X / Direction.X;
                            const FVector Hit = Start + Direction * Distance;
                            if (Distance > 0) Cursor = FVector2D(-Hit.Y, -Hit.Z);
                        }
                    }
                }
                SSWDamagePanel::PaintSchematic(H->DamagePoints,H->PlayerMFDPreview && H->PlayerMFDPreview->IsReady()?&H->PlayerMFDPreview->GetBrush():nullptr,H->PlayerHull,E,L+1,G, {(512 - FlightPanelStyle::CenterPanelWidth) / 2, 220}, 1.0f, Blue, Cursor);
            }
            else if(H->PlayerMFDPreview && H->PlayerMFDPreview->IsReady())Image({120,270},{270,135},H->PlayerMFDPreview->GetBrush());
            Text(20,440,H->HomeCarrierReadout,Blue,20);
            Text(20,477,H->PlayerClass,Blue,20,160);
            const FString ModeName = H->CameraMode.Get(FString());
            if (!ModeName.IsEmpty()) Text(190,477,ModeName,Blue,20);
        }
        else if(Mode==SFighterHUDDetails::EMode::Ship)
        {
            auto TargetText = [&](float X, float Y, const FString& Label, FLinearColor Color, int32 Size)
            { Text(X, Y, Label.ToUpper(), Color, Size); };
            TargetText(20,16,H->bHasTarget ? H->TargetName : TEXT("TARGET"), H->bHasTarget ? H->TargetDisplayColor : Blue, 20);
            if(!H->bHasTarget){
                for(int X : {-1,1}) for(int Y : {-1,1}){
                    FVector2D Corner(256+X*146,264+Y*74);
                    Line(Corner,Corner-FVector2D(X*38,0),Grid);
                    Line(Corner,Corner-FVector2D(0,Y*38),Grid);
                }
                Text(152,247,TEXT("NO TARGET"),Blue,23,208);
            }
            if(H->bHasTarget){
                if(H->TargetMFDPreview && H->TargetMFDPreview->IsReady())Image({30,100},{450,225},H->TargetMFDPreview->GetBrush());
                const FString Status = H->bTargetTracking ? TEXT("   TRACKING") :
                    H->bTargetLocked ? TEXT("   LOCKED") : TEXT("");
                TargetText(20,350,H->TargetClass + Status,H->TargetDisplayColor,18);
                if (!H->TargetMineral.IsEmpty())
                {
                    TargetText(20,376,H->TargetRarity,Blue,18);
                    TargetText(20,402,H->TargetMineral,Blue,18);
                    TargetText(20,428,H->TargetDepositAmount,Blue,18);
                    TargetText(20,454,H->TargetDepositValue,Blue,18);
                }
                else if (H->TargetHull >= 0)
                {
                    TargetText(20,390,TEXT("HULL ")+SFighterHUDDetails::FormatStatusReadout(TEXT("HULL"),H->TargetHull),Blue,20);
                    if (!H->TargetCargo.IsEmpty())
                        TargetText(20,420,H->TargetCargo,Blue,18);
                }
                TargetText(20,H->TargetMineral.IsEmpty() ? 450 : 480,FString::Printf(TEXT("RANGE %.1f KM"),H->TargetRange),Blue,20);
            }
        }
        else
        {
            Text(20,16,Mode==SFighterHUDDetails::EMode::FOV?TEXT("SNSR FOV"):Mode==SFighterHUDDetails::EMode::HSD?TEXT("SNSR HSD"):TEXT("SNSR 3D"),Blue);
            const FVector2D Origin(256,260);
            for(int32 Ring=1;Ring<=3;++Ring){
                TArray<FVector2D> Points;
                Points.Reserve(65);
                for(int32 I=0;I<=64;++I){
                    const double Angle=2*PI*I/64;
                    Points.Add(Origin+FVector2D(FMath::Cos(Angle),FMath::Sin(Angle))*(60.*Ring));
                }
                FSlateDrawElement::MakeLines(E,L,G.ToPaintGeometry(),Points,ESlateDrawEffect::None,Ring==3?Blue:Grid,true,2.f);
            }
            for(int32 I=0;I<36;++I){
                const double Angle=2*PI*I/36;
                const FVector2D Radial(FMath::Cos(Angle),FMath::Sin(Angle));
                Line(Origin+Radial*181.,Origin+Radial*(I%3==0?194.:186.),Blue);
            }
            Line({76,260},{436,260},Grid);Line({256,80},{256,440},Grid);
            Line({246,269},{256,249},White); Line({256,249},{266,269},White);
            Fill(20,460,472,2,Grid);
            for(const auto& B:H->Contacts){
                FVector2D O;
                if(Mode==SFighterHUDDetails::EMode::FOV)O=FVector2D(B.Az/(PI/2),-B.El/(PI/2))*175;
                else {double R=FMath::Clamp(B.Range/FMath::Max(1.,H->SensorRange),0.,1.)*175;O=FVector2D(FMath::Sin(B.Az),-FMath::Cos(B.Az))*R;if(Mode==SFighterHUDDetails::EMode::ThreeD)O.Y=O.Y*.55-FMath::Sin(B.El)*R*.45;}
                if(O.Size()>175)O=O.GetSafeNormal()*175;
                FVector2D P=FVector2D(256,260)+O;Line(P-FVector2D(7,0),P+FVector2D(7,0),B.Color);Line(P-FVector2D(0,7),P+FVector2D(0,7),B.Color);
            }
            Text(20,470,FString::Printf(TEXT("%.0f KM   %d %s"),H->SensorRange/1000,H->Contacts.Num(),H->Contacts.Num()==1?TEXT("TRACK"):TEXT("TRACKS")),Blue,22);
        }
        return Panel==0?L+5:L+1;
    }
private:
    TWeakPtr<SFighterHUDDetails> HUD;
    TWeakObjectPtr<AFighterActor> Fighter;
    TWeakObjectPtr<UWidgetComponent> Surface;
    int32 Panel=0;
};

namespace
{
struct FCockpitPanelSurface
{
    FVector TopLeft;
    FVector TopRight;
    FVector BottomLeft;
};

const FName ZodiacCabinMeshName(TEXT("SM_ZodiacTerellianCabin"));

// Authored HUD and MFD faces converted from OBJ coordinates to the imported FBX basis.
TConstArrayView<FCockpitPanelSurface> CockpitPanelLayout(FName MeshName)
{
    // Screen faces measured from the Zodiac cabin in centimetres, with +Y forward.
    static const FCockpitPanelSurface ZodiacCabin[] = {
        {{18.18, 200.89, 13.362}, {9.90, 198.98, 13.362}, {19.31, 196.02, 13.362}},
        {{-9.90, 198.98, 13.362}, {-18.18, 200.89, 13.362}, {-11.03, 194.11, 13.362}},
        {{13.30, 238.60, 34.00}, {4.50, 238.60, 34.00}, {13.30, 238.60, 31.20}},
        {{7.90, 207.55, 13.101}, {-7.90, 207.55, 13.101}, {7.90, 202.35, 13.483}},
        {{-4.50, 238.60, 34.00}, {-13.30, 238.60, 34.00}, {-4.50, 238.60, 31.20}},
    };
    if (MeshName == ZodiacCabinMeshName) return ZodiacCabin;
    static const FCockpitPanelSurface FalconPit[] = {
        {{71.102417,182.349457,-40.402714}, {47.681965,190.185822,-40.402714}, {70.079567,179.292480,-64.888107}},
        {{-7.01,193.36,-33.73}, {-35.66,193.36,-33.73}, {-7.01,189.86,-62.17}},
        {{48.085361,183.565155,24.140862}, {-48.085361,183.565155,24.140862}, {48.085361,183.565155,-24.397217}},
        {{35.68,193.36,-33.73}, {7.03,193.36,-33.73}, {35.68,189.86,-62.17}},
        {{-47.681965,190.185822,-40.402714}, {-71.102417,182.349457,-40.402714}, {-46.659107,187.128845,-64.888107}},
    };
    if (MeshName == TEXT("FalconPit")) return FalconPit;
    static const FCockpitPanelSurface EaglePit[] = {
        {{61.28292, 190.59924, -35.39997}, {30.64771, 194.63245, -35.39997}, {60.76295, 186.64972, -65.65838}},
        {{21.82903, 187.85002, -82.27844}, {-21.67839, 187.85002, -82.27844}, {21.82903, 179.75490, -102.31459}},
        {{45.08002, 183.56516, 22.62400}, {-45.08002, 183.56516, 22.62401}, {45.08002, 183.56516, -22.88045}},
        {{9.03302, 195.67630, -29.79222}, {-8.87209, 195.67630, -29.79222}, {9.03302, 193.33922, -47.54412}},
        {{-30.39818, 194.60727, -35.59299}, {-61.03339, 190.57407, -35.59299}, {-29.87822, 190.65775, -65.85140}},
    };
    static const FCockpitPanelSurface StormhawkPit[] = {
        {{80.67818, 190.56984, -27.62829}, {46.14000, 195.07799, -28.22180}, {80.67818, 186.07870, -61.74181}},
        {{30.62526, 196.64900, -36.43555}, {-30.18109, 196.64900, -36.43555}, {30.62526, 192.85352, -65.26510}},
        {{48.08536, 183.56516, 24.14082}, {-48.08536, 183.56516, 24.14082}, {48.08536, 183.56516, -24.39726}},
        {{66.02338, 186.10338, -79.00187}, {44.06894, 187.44617, -79.00187}, {65.50951, 177.70174, -99.32305}},
        {{-46.13939, 195.07799, -28.22180}, {-80.67758, 190.56984, -27.62829}, {-46.13939, 190.58685, -62.33533}},
    };
    static const FCockpitPanelSurface ThunderboltPit[] = {
        {{61.48940, 188.05246, -49.83309}, {41.34616, 188.05246, -49.83309}, {61.48940, 185.42325, -69.80397}},
        {{16.65184, 194.80428, -34.40786}, {-17.33989, 194.80428, -34.40786}, {16.65184, 190.36746, -68.10864}},
        {{45.08002, 183.56516, 22.62400}, {-45.08002, 183.56516, 22.62401}, {45.08002, 183.56516, -22.88045}},
        {{21.82903, 185.95863, -82.96233}, {-21.67839, 185.95863, -82.96233}, {21.82903, 177.86351, -102.99847}},
        {{-40.63260, 188.05246, -49.83309}, {-60.77584, 188.05246, -49.83309}, {-40.63260, 185.42325, -69.80397}},
    };
    if (MeshName == TEXT("EaglePit")) return EaglePit;
    if (MeshName == TEXT("StormhawkPit")) return StormhawkPit;
    if (MeshName == TEXT("ThunderboltPit")) return ThunderboltPit;
    return {};
 }
}

FCockpitDisplays::~FCockpitDisplays(){Clear();}
bool FCockpitDisplays::IsActive() const
{
    if(!Mesh.IsValid() || Panels.Num()!=5)return false;
    for(const auto& Panel:Panels)if(!Panel.IsValid() || !Panel->GetRenderTarget())return false;
    return true;
}
bool FCockpitDisplays::HasActiveCombiner() const
{
    return IsActive() && Mesh->GetStaticMesh() && Mesh->GetStaticMesh()->GetFName() != ZodiacCabinMeshName;
}
bool FCockpitDisplays::HandleGearClick()
{
    if(!IsActive() || Panels.IsEmpty() || !Panels[0].IsValid())return false;
    auto* Panel=Panels[0].Get();
    AActor* Owner = Panel->GetOwner();
    auto* Fighter = Cast<AFighterActor>(Owner);
    if (!Fighter && Owner) Fighter = Cast<AFighterActor>(Owner->GetParentActor());
    auto* PC=Fighter && Fighter->GetWorld()?Fighter->GetWorld()->GetFirstPlayerController():nullptr;
    FVector Origin,Direction;if(!PC || !PC->DeprojectMousePositionToWorld(Origin,Direction))return false;
    const FTransform T=Panel->GetComponentTransform();const FVector O=T.InverseTransformPosition(Origin),D=T.InverseTransformVector(Direction);
    if(FMath::Abs(D.X)<SMALL_NUMBER)return false;
    const double Distance=-O.X/D.X;if(Distance<=0)return false;
    const FVector Hit=O+D*Distance;
    if(!SSWGearIndicator::Contains(FVector2D(-Hit.Y,-Hit.Z),FVector2D(426,24),FVector2D(60,55)))return false;
    if(Ship* P=Fighter->GetRuntimeShip())P->ToggleGear();return true;
}
bool FCockpitDisplays::HandleControlClick() { return ControlWidget && ControlWidget->HandleClick(); }
void FCockpitDisplays::Clear()
{
    if (ControlSurface.IsValid()) ControlSurface->DestroyComponent();
    ControlSurface.Reset(); ControlWidget.Reset();
    if(Mesh.IsValid() && OriginalHUD.IsValid() && OriginalHUDSlot != INDEX_NONE)
        Mesh->SetMaterial(OriginalHUDSlot, OriginalHUD.Get());
    if (Mesh.IsValid() && OriginalCanopy.IsValid() && CanopySlot != INDEX_NONE)
        Mesh->SetMaterial(CanopySlot, OriginalCanopy.Get());
    if (Mesh.IsValid() && MountedScale.IsSet())
    {
        Mesh->SetUsingAbsoluteScale(bWasAbsoluteScale);
        Mesh->SetRelativeScale3D(MountedScale.GetValue());
        Mesh->UpdateComponentToWorld();
    }
    MountedScale.Reset();
    OriginalCanopy.Reset();
    CanopySlot = INDEX_NONE;
    OriginalHUDSlot = INDEX_NONE;
    for(auto& Panel:Panels)if(Panel.IsValid())Panel->DestroyComponent();
    Panels.Reset();Mesh.Reset();OriginalHUD.Reset();Blank.Reset();
}
void FCockpitDisplays::Update(AFighterActor* Fighter,TSharedRef<SFighterHUDDetails> HUD,bool Visible)
{
    AActor* Child=Fighter && Fighter->CockpitComponent?Fighter->CockpitComponent->GetChildActor():nullptr;
    UStaticMeshComponent* Screen=Child?Child->FindComponentByClass<UStaticMeshComponent>():nullptr;
    const bool bZodiac = Fighter && Fighter->IsA<AZodiacShipActor>() && Fighter->Cockpit &&
        Fighter->Cockpit->GetStaticMesh() && Fighter->Cockpit->GetStaticMesh()->GetFName() == ZodiacCabinMeshName;
    if (bZodiac) Screen = Fighter->Cockpit;
    const auto Layout = Screen && Screen->GetStaticMesh()
        ? CockpitPanelLayout(Screen->GetStaticMesh()->GetFName()) : TConstArrayView<FCockpitPanelSurface>{};
    if (!Visible || !Fighter || !Fighter->IsCockpitViewActive() || !Screen) { Clear(); return; }
    if (Mesh.Get() != Screen)
    {
        Clear();
        Mesh = Screen;
        if (Fighter->IsA<AFalconShipActor>())
        {
            MountedScale = Screen->GetRelativeScale3D();
            bWasAbsoluteScale = Screen->IsUsingAbsoluteScale();
        }
        CanopySlot = Screen->GetMaterialIndex(TEXT("CANOPY_D"));
        if (CanopySlot != INDEX_NONE) OriginalCanopy.Reset(Screen->GetMaterial(CanopySlot));
        // Reimported cockpits may suffix duplicate slot names (Falcon uses HUD_002).
        OriginalHUDSlot = Screen->GetMaterialIndex(TEXT("HUD"));
        if (OriginalHUDSlot == INDEX_NONE)
        {
            for (const FName Slot : Screen->GetMaterialSlotNames())
            {
                const FString Name = Slot.ToString();
                if (Name.StartsWith(TEXT("HUD_")) && Name.Len()>4 && Name.Mid(4).IsNumeric())
                {
                    OriginalHUDSlot = Screen->GetMaterialIndex(Slot);
                    break;
                }
            }
        }
        if (OriginalHUDSlot != INDEX_NONE) OriginalHUD.Reset(Screen->GetMaterial(OriginalHUDSlot));
        for (int32 I = 0; I < Layout.Num(); ++I)
        {
            const auto& Surface = Layout[I];
            auto* W=NewObject<UWidgetComponent>(bZodiac ? Fighter : Child,NAME_None,RF_Transient);
            const bool bTransparent = I == 2 && !bZodiac;
            W->SetupAttachment(Screen);W->SetWidgetSpace(EWidgetSpace::World);W->SetDrawSize(I==2?FVector2D(1024,512):FVector2D(512,512));
            W->SetPivot(FVector2D::ZeroVector);W->SetTwoSided(true);W->SetBlendMode(bTransparent?EWidgetBlendMode::Transparent:EWidgetBlendMode::Opaque);
            W->SetBackgroundColor(bTransparent?FLinearColor::Transparent:FLinearColor::Black);
            W->SetCollisionEnabled(ECollisionEnabled::NoCollision);W->SetCastShadow(false);W->SetTickWhenOffscreen(true);W->SetRedrawTime(.1f);
            const FVector Right=Surface.TopRight-Surface.TopLeft,Down=Surface.BottomLeft-Surface.TopLeft;const FVector Normal=FVector::CrossProduct(Right,Down).GetSafeNormal();
            // Keep the panel in front of the surface after fighter cockpit scaling.
            const double SurfaceClearance = bZodiac ? (I == 3 ? 0.55 : 0.12) : (bTransparent ? 0.03 : 1.0);
            W->SetRelativeLocation(Surface.TopLeft+Normal*SurfaceClearance);W->SetRelativeRotation(FRotationMatrix::MakeFromYZ(-Right,-Down).Rotator());
            W->SetRelativeScale3D(FVector(1,Right.Size()/(I==2?1024:512),Down.Size()/512));
            W->SetSlateWidget(SNew(SCockpitInstrument,HUD,I,TWeakObjectPtr<AFighterActor>(Fighter),W));W->RegisterComponent();Panels.Add(W);
        }
    }
    // The cockpit is in camera space. Preserve its authored size in centimetres
    // across orbital scale changes, keeping position and rotation on the socket.
    if (MountedScale.IsSet() && Fighter->AuthoredCockpitScale > 0.f)
    {
        const FVector PilotScale(100. * Fighter->AuthoredCockpitScale);
        if (!Screen->IsUsingAbsoluteScale() || !Screen->GetComponentScale().Equals(PilotScale))
        {
            Screen->SetUsingAbsoluteScale(true);
            Screen->SetRelativeScale3D(PilotScale);
            Screen->UpdateComponentToWorld();
        }
    }
    // Falcon and Zodiac use the popup panel for these shortcuts.
    if (!ControlSurface.IsValid() && !bZodiac && !Fighter->IsA<AFalconShipActor>())
    {
        FCockpitPanelSurface Face;
        if (!Layout.IsEmpty())
        {
            const auto& Combiner=Layout[2]; const FVector Across=Combiner.TopRight-Combiner.TopLeft;
            const double Gap=FMath::Abs(Combiner.BottomLeft.Z-FMath::Max(Layout[1].TopLeft.Z,Layout[3].TopLeft.Z));
            const double Height=FMath::Clamp(Gap-2.0,3.5,7.0);
            Face.TopLeft=Combiner.BottomLeft+Across*0.15+FVector(0,8,-1);
            Face.TopRight=Face.TopLeft+Across*0.7; Face.BottomLeft=Face.TopLeft+FVector(0,-0.5,-Height);
        }
        else
        {
            FVector Min,Max; Screen->GetLocalBounds(Min,Max); const FVector Extent=(Max-Min)*0.5;
            const double Width=FMath::Clamp(Extent.X*0.8,30.0,90.0);
            Face.TopLeft=FVector(Width*0.5,FMath::Max(20.0,double(Max.Y)*0.7),-FMath::Max(8.0,double(Extent.Z)*0.25));
            Face.TopRight=Face.TopLeft-FVector(Width,0,0); Face.BottomLeft=Face.TopLeft-FVector(0,0,Width*0.12);
        }
        auto* W=NewObject<UWidgetComponent>(Child,NAME_None,RF_Transient); W->SetupAttachment(Screen);
        W->SetWidgetSpace(EWidgetSpace::World); W->SetDrawSize(FVector2D(800,96)); W->SetPivot(FVector2D::ZeroVector);
        W->SetTwoSided(true); W->SetBlendMode(EWidgetBlendMode::Opaque); W->SetBackgroundColor(FLinearColor::Black);
        W->SetCollisionEnabled(ECollisionEnabled::NoCollision); W->SetGenerateOverlapEvents(false); W->SetCastShadow(false);
        W->SetTickWhenOffscreen(false); W->SetRedrawTime(0.1f);
        const FVector Across=Face.TopRight-Face.TopLeft,Down=Face.BottomLeft-Face.TopLeft;
        const FVector Normal=FVector::CrossProduct(Across,Down).GetSafeNormal();
        W->SetRelativeLocation(Face.TopLeft+Normal); W->SetRelativeRotation(FRotationMatrix::MakeFromYZ(-Across,-Down).Rotator());
        W->SetRelativeScale3D(FVector(1,Across.Size()/800,Down.Size()/96));
        ControlWidget=SNew(SCockpitMiniControls,TWeakPtr<SFighterHUDDetails>(HUD),W); W->SetSlateWidget(ControlWidget); W->RegisterComponent();
        ControlSurface=W;
    }
    if (ControlWidget) ControlWidget->SampleHover();
    // Blank the imported HUD artwork only once the replacement is rendered.
    if((OriginalHUDSlot != INDEX_NONE || CanopySlot != INDEX_NONE) && !Blank.IsValid() && (IsActive() || Layout.IsEmpty()))
    {
        Blank.Reset(UTexture2D::CreateTransient(1,1,PF_B8G8R8A8));
        if(Blank.IsValid()){
            auto& Data=Blank->GetPlatformData()->Mips[0].BulkData;void* Pixels=Data.Lock(LOCK_READ_WRITE);FMemory::Memzero(Pixels,4);Data.Unlock();Blank->UpdateResource();
            // Use a base material. A widget's dynamic MID is not a valid parent.
            auto* Material = LoadObject<UMaterialInterface>(nullptr,
                TEXT("/Engine/EngineMaterials/Widget3DPassThrough_Masked.Widget3DPassThrough_Masked"));
            if (Material)
            {
                auto* Empty = UMaterialInstanceDynamic::Create(Material, Screen);
                Empty->SetTextureParameterValue(TEXT("SlateUI"), Blank.Get());
                Empty->SetVectorParameterValue(TEXT("TintColorAndOpacity"), FLinearColor::Transparent);
                Empty->SetScalarParameterValue(TEXT("OpacityFromTexture"), 1.f);
                Empty->SetVectorParameterValue(TEXT("BackColor"), FLinearColor::Transparent);
                if (OriginalHUDSlot != INDEX_NONE && !Layout.IsEmpty()) Screen->SetMaterial(OriginalHUDSlot, Empty);
                if (CanopySlot != INDEX_NONE) Screen->SetMaterial(CanopySlot, Empty);
            }
        }
    }
}

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "Engine/World.h"
#include "Slate/WidgetRenderer.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Misc/FileHelper.h"
#include "ImageUtils.h"
#include "MissionCameraRig.h"
#include "Components/SceneCaptureComponent2D.h"
#include "AssetCompilingManager.h"
#include "ShaderCompiler.h"
#include "ShowFlags.h"
#include "../Tests/ScopedTestWorldContext.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCockpitDisplaysTest,"Starshatter.HUD.CockpitDisplays",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FCockpitDisplaysTest::RunTest(const FString&)
{
    const auto Options=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false);
    UWorld* World=UWorld::CreateWorld(EWorldType::EditorPreview,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Options);
    FScopedSSWTestWorldContext WorldContext(World);
    if(!TestNotNull(TEXT("Preview world"),World))return false;
    UClass* Class=LoadClass<AFighterActor>(nullptr,TEXT("/Game/Models/Falcon/BP_Falcon.BP_Falcon_C"));
    auto* Fighter=Class?World->SpawnActor<AFighterActor>(Class):nullptr;
    if(!TestNotNull(TEXT("Actual Falcon"),Fighter)){World->DestroyWorld(false);return false;}
    auto HUD=SNew(SFighterHUDDetails).ShowHUD(true);
    HUD->bHasPlayer=true;HUD->PlayerName=TEXT("Delta 1");HUD->PlayerClass=TEXT("Falcon");HUD->HomeCarrierReadout=TEXT("HOME Archon");
    HUD->StatusRows={{TEXT("THRUST"),50},{TEXT("FUEL"),100},{TEXT("HULL"),100},{TEXT("GUNS"),99}};
    HUD->Primary=TEXT("GUNS: DELTA");HUD->Secondary=TEXT("SRM 4");HUD->FlightSpeed=500;HUD->HeadingDegrees=90;HUD->NavReadouts.Add(TEXT("AUTO NAV 1"));
    HUD->Contacts.Add({.1,.1,3000,FLinearColor(.25f,.65f,1)});HUD->SensorRange=75000;
    FCockpitDisplays Displays;Fighter->SetCockpitViewActive(true);Displays.Update(Fighter,HUD,true);
    AActor* Child=Fighter->CockpitComponent->GetChildActor();
    TArray<UWidgetComponent*> Panels;Child->GetComponents(Panels);
    TestEqual(TEXT("Falcon retains the four physical MFDs and combiner"),Panels.Num(),5);
    TestFalse(TEXT("Falcon has no duplicate shortcut click surface"),Displays.HandleControlClick());
    for(int32 I=0;I<Panels.Num();++I){
        TestEqual(TEXT("Attached to actual cockpit mesh"),Panels[I]->GetAttachParent(),static_cast<USceneComponent*>(Child->FindComponentByClass<UStaticMeshComponent>()));
        TestEqual(TEXT("Display collision disabled"),Panels[I]->GetCollisionEnabled(),ECollisionEnabled::NoCollision);
        const auto T=Panels[I]->GetRelativeTransform();const auto D=Panels[I]->GetDrawSize();
        const FVector TL=T.TransformPosition(FVector::ZeroVector),TR=T.TransformPosition(FVector(0,-D.X,0)),BL=T.TransformPosition(FVector(0,0,-D.Y));
        TestTrue(TEXT("Screens face pilot behind panel"),FVector::CrossProduct(TR-TL,BL-TL).GetSafeNormal().Y<-.9);
        TestTrue(TEXT("Screen right maps to decreasing mesh X; no mirrored text"),TR.X<TL.X);
    }
    auto* Mesh=Child->FindComponentByClass<UStaticMeshComponent>();UMaterialInterface* Original=Mesh->GetMaterial(2);
    const FVector MountScale=Fighter->CockpitComponent->GetRelativeScale3D();
    Fighter->CockpitComponent->SetRelativeScale3D(FVector(1.e-7));
    Displays.Update(Fighter,HUD,true);
    TestTrue(TEXT("Orbital scaling preserves pilot instruments"),Mesh->GetComponentScale().Equals(FVector(100.*Fighter->AuthoredCockpitScale),.0001) && Mesh->GetComponentScale().X>.1);
    Fighter->CockpitComponent->SetRelativeScale3D(MountScale);
    const int32 GlassIndex=Mesh->GetMaterialIndex(TEXT("CANOPY_D"));
    auto* Glass=Mesh->GetMaterial(GlassIndex);
    FString Capture;
    if(!GUsingNullRHI && FParse::Value(FCommandLine::Get(),TEXT("CockpitCapture="),Capture)){
        FWidgetRenderer* Renderer=new FWidgetRenderer(true);
        for(int32 I=0;I<FMath::Min(5,Panels.Num());++I){
            const FVector2D Size=I==2?FVector2D(1024,512):FVector2D(512,512);
            TStrongObjectPtr<UTextureRenderTarget2D> RT(FWidgetRenderer::CreateTargetFor(Size,TF_Bilinear,true));
            RT->ClearColor=I==2?FLinearColor::Transparent:FLinearColor::Black;
            Renderer->DrawWidget(RT.Get(),SNew(SCockpitInstrument,HUD,I),Size,0);
            FlushRenderingCommands();TArray<FColor> Pixels;FReadSurfaceDataFlags Flags;Flags.SetLinearToGamma(false);
            RT->GameThread_GetRenderTargetResource()->ReadPixels(Pixels,Flags);
            int32 Lit=0;for(const auto& P:Pixels)if(P.B>50 && P.G>50)++Lit;
            TestTrue(TEXT("Live readouts render nonempty"),Lit>100);
            TArray64<uint8> PNG;FImageUtils::PNGCompressImageArray(Size.X,Size.Y,Pixels,PNG);
            TestTrue(TEXT("Panel preview written"),FFileHelper::SaveArrayToFile(PNG,*(Capture+FString::FromInt(I)+TEXT(".png"))));
        }
        BeginCleanup(Renderer);
        Fighter->CockpitComponent->SetVisibility(true,true);Child->SetActorHiddenInGame(false);
        for(auto* Panel:Panels){Panel->SetRedrawTime(0);Panel->TickComponent(.2f,LEVELTICK_All,nullptr);}
        FlushRenderingCommands();
        Displays.Update(Fighter,HUD,true);
        TestTrue(TEXT("Registered physical displays become ready"),Displays.IsActive());
        TestTrue(TEXT("Imported combiner backing cleared"),Mesh->GetMaterial(2)!=Original);
        TestTrue(TEXT("Cockpit glass cleared"),Glass && Mesh->GetMaterial(GlassIndex)!=Glass);
        for(auto* Panel:Panels){TArray<FColor> P;Panel->GetRenderTarget()->GameThread_GetRenderTargetResource()->ReadPixels(P);int32 Lit=0;for(const auto& C:P)if(C.B>50 && C.G>50)++Lit;TestTrue(TEXT("Mounted widget render target contains live readouts"),Lit>100);}

        auto* Camera=World->SpawnActor<AMissionViewCamera>();
        auto* View=Cast<UMissionViewCameraComponent>(Camera->GetCameraComponent());
        TestNotNull(TEXT("Mission camera owns near-plane adapter"),View);
        if(View){FMinimalViewInfo POV;View->bCockpitView=true;View->GetCameraView(0,POV);TestEqual(TEXT("Cockpit panels survive near clipping"),POV.PerspectiveNearClipPlane,.05f);View->bCockpitView=false;View->GetCameraView(0,POV);TestTrue(TEXT("External near plane remains default"),POV.PerspectiveNearClipPlane<0);}
        auto* Owner=World->SpawnActor<AActor>();auto* CaptureComponent=NewObject<USceneCaptureComponent2D>(Owner);
        CaptureComponent->bCaptureEveryFrame=false; CaptureComponent->bCaptureOnMovement=false;
        CaptureComponent->RegisterComponent();CaptureComponent->SetWorldLocation(Fighter->CockpitComponent->GetComponentLocation());CaptureComponent->SetWorldRotation(Fighter->GetActorRotation());
        CaptureComponent->FOVAngle=70;CaptureComponent->bOverride_CustomNearClippingPlane=true;CaptureComponent->CustomNearClippingPlane=.05f;
        CaptureComponent->PrimitiveRenderMode=ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList;CaptureComponent->ShowOnlyActors.Add(Child);for(auto* Panel:Panels)CaptureComponent->ShowOnlyComponent(Panel);ApplyViewMode(VMI_Unlit,true,CaptureComponent->ShowFlags);CaptureComponent->CaptureSource=SCS_SceneColorHDR;CaptureComponent->ShowFlags.SetPostProcessing(false);
        TStrongObjectPtr<UTextureRenderTarget2D> CockpitRT(NewObject<UTextureRenderTarget2D>());CockpitRT->InitAutoFormat(1280,720);CaptureComponent->TextureTarget=CockpitRT.Get();
        FAssetCompilingManager::Get().FinishAllCompilation();
        if(GShaderCompilingManager)GShaderCompilingManager->FinishAllCompilation();
        World->UpdateWorldComponents(false,false);World->SendAllEndOfFrameUpdates();CaptureComponent->CaptureScene();FlushRenderingCommands();
        TArray<FColor> CockpitPixels;CockpitRT->GameThread_GetRenderTargetResource()->ReadPixels(CockpitPixels);
        TArray64<uint8> PNG;FImageUtils::PNGCompressImageArray(1280,720,CockpitPixels,PNG);
        TestTrue(TEXT("Mounted cockpit preview written"),FFileHelper::SaveArrayToFile(PNG,*(Capture+TEXT("mounted.png"))));
    }
    Fighter->SetCockpitViewActive(false);Displays.Update(Fighter,HUD,true);Panels.Reset();Child->GetComponents(Panels);
    TestEqual(TEXT("Leaving cockpit destroys transient displays"),Panels.Num(),0);TestEqual(TEXT("Imported HUD material restored"),Mesh->GetMaterial(2),Original);
    TestFalse(TEXT("Exterior cockpit inherits mount scale again"),Mesh->IsUsingAbsoluteScale());
    TestEqual(TEXT("Canopy restored on exit"),Mesh->GetMaterial(GlassIndex),Glass);
    Displays.Update(Fighter,HUD,true);TestFalse(TEXT("External mode retains floating HUD fallback"),Displays.IsActive());
    Fighter->SetCockpitViewActive(true);FMissionCameraRig Rig;Rig.PlayerActor=Fighter;Rig.Reset(nullptr);TestFalse(TEXT("Camera reset clears cockpit mode"),Fighter->IsCockpitViewActive());
    for (const TCHAR* Name : {TEXT("Eagle"), TEXT("Stormhawk"), TEXT("Thunderbolt"), TEXT("Zodiac"), TEXT("Jackal")})
    {
        const FString Path = FString::Printf(TEXT("/Game/Models/%s/BP_%s.BP_%s_C"), Name, Name, Name);
        UClass* FighterClass = LoadClass<AFighterActor>(nullptr, *Path);
        AFighterActor* Other = FighterClass ? World->SpawnActor<AFighterActor>(FighterClass) : nullptr;
        if (!TestNotNull(FString(Name) + TEXT(" fighter Blueprint"), Other)) continue;
        Other->SetCockpitViewActive(true);
        Displays.Update(Other, HUD, true);
        AActor* Cockpit = Other->CockpitComponent->GetChildActor();
        const bool bHasIntegratedCabin = FStringView(Name) == TEXTVIEW("Zodiac");
        AActor* InstrumentOwner = bHasIntegratedCabin ? Other : Cockpit;
        UStaticMeshComponent* InstrumentMesh = bHasIntegratedCabin ? Other->Cockpit.Get() :
            (Cockpit ? Cockpit->FindComponentByClass<UStaticMeshComponent>() : nullptr);
        TArray<UWidgetComponent*> Instruments;
        if (InstrumentOwner) InstrumentOwner->GetComponents(Instruments);
        Instruments.RemoveAll([InstrumentMesh](const UWidgetComponent* Instrument)
        {
            return Instrument->GetAttachParent() != InstrumentMesh;
        });
        TestEqual(FString(Name) + TEXT(" physical instruments"), Instruments.Num(), bHasIntegratedCabin ? 5 : 6);
        if (bHasIntegratedCabin)
        {
            TestTrue(TEXT("Zodiac uses its integrated cockpit mesh"), Other->Cockpit && Other->Cockpit->GetStaticMesh());
            TestFalse(TEXT("Zodiac keeps the screen-space flight reticle"), Displays.HasActiveCombiner());
        }
        else
        {
            TestNotNull(FString(Name) + TEXT(" cockpit actor"), Cockpit);
        }
        for (auto* Instrument : Instruments)
        {
            TestEqual(TEXT("Attached to the cockpit surface"), Instrument->GetAttachParent(),
                static_cast<USceneComponent*>(InstrumentMesh));
            TestEqual(TEXT("Instrument has no gameplay collision"), Instrument->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
            const FTransform Transform = Instrument->GetRelativeTransform();
            const FVector Normal = Transform.GetRotation().GetForwardVector();
            TestTrue(TEXT("Instrument faces pilot"), Normal.Y < -0.8 || (bHasIntegratedCabin && Normal.Z > 0.9));
        }
        if (InstrumentMesh && !GUsingNullRHI)
        {
            Other->CockpitComponent->SetVisibility(true, true);
            InstrumentOwner->SetActorHiddenInGame(false);
            InstrumentMesh->SetVisibility(true);
            for (auto* Instrument : Instruments)
            {
                Instrument->SetRedrawTime(0);
                Instrument->TickComponent(0.2f, LEVELTICK_All, nullptr);
            }
            FlushRenderingCommands();
            Displays.Update(Other, HUD, true);
            TestTrue(FString(Name) + TEXT(" instrument render targets are ready"), Displays.IsActive());
            for (auto* Instrument : Instruments)
            {
                auto* Target = Instrument->GetRenderTarget();
                if (!TestNotNull(FString(Name) + TEXT(" panel render target"), Target)) continue;
                TArray<FColor> Pixels;
                Target->GameThread_GetRenderTargetResource()->ReadPixels(Pixels);
                int32 Lit = 0;
                for (const FColor& Pixel : Pixels) if (Pixel.B > 50 && Pixel.G > 50) ++Lit;
                TestTrue(FString(Name) + TEXT(" panel renders live information"), Lit > 100);
            }
        }
        Displays.Clear();
        Other->Destroy();
    }
    World->DestroyWorld(false);return true;
}
#endif

