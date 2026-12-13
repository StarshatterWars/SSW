#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "ScopedTestWorldContext.h"
#include "NativeHUDSymbology.h"
#include "WaypointActor.h"
#include "ProceduralMeshComponent.h"
#include "Components/SphereComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHUDSymbologyMathTest,"Starshatter.HUD.SharedSymbology",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FHUDSymbologyMathTest::RunTest(const FString&){
 TestEqual(TEXT("In-range primary"),FNativeHUDSymbology::CrosshairIndex(1,1000,1000),1);TestEqual(TEXT("Out-of-range primary"),FNativeHUDSymbology::CrosshairIndex(1,1001,1000),4);TestEqual(TEXT("No primary"),FNativeHUDSymbology::CrosshairIndex(1,10,1000,false),4);TestEqual(TEXT("Capital secondary"),FNativeHUDSymbology::CrosshairIndex(2,20000,1000),2);TestEqual(TEXT("Capital third target"),FNativeHUDSymbology::CrosshairIndex(3,20000,1000),3);
 TestEqual(TEXT("North wrap forward"),FNativeHUDSymbology::CompassDelta(350,10),20.0);TestEqual(TEXT("North wrap back"),FNativeHUDSymbology::CompassDelta(10,350),-20.0);TestFalse(TEXT("Legacy five-degree deadband"),FNativeHUDSymbology::HelmCueVisible(0,5,0,0));TestTrue(TEXT("Helm ordered heading cue"),FNativeHUDSymbology::HelmCueVisible(0,6,0,0));TestTrue(TEXT("Helm pitch cue"),FNativeHUDSymbology::HelmCueVisible(0,0,0,6));
 const FVector T(0,0,1000),TV(100,0,0);TestTrue(TEXT("Legacy lead indicator"),FNativeHUDSymbology::LeadPoint(FVector::ZeroVector,FVector::ZeroVector,FVector(0,0,1),T,TV,1000,false).Equals(FVector(100,0,1000)));TestTrue(TEXT("Legacy LCOS sight"),FNativeHUDSymbology::LeadPoint(FVector::ZeroVector,FVector::ZeroVector,FVector(0,0,1),T,TV,1000,true).Equals(FVector(-100,0,1000)));TestEqual(TEXT("Target art retains 64px logical size"),FNativeHUDSymbology::TargetSize,64.0);TestEqual(TEXT("Doubled lead texture retains 32px logical size"),FNativeHUDSymbology::LeadSize,32.0);
 FNativeHUDSymbology Art;return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWaypointPlumbobTest,"Starshatter.HUD.PhysicalWaypoint",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FWaypointPlumbobTest::RunTest(const FString&){
 TArray<FVector> V,N; TArray<int32> T; TArray<FVector2D> UV; TArray<FLinearColor> C;
 AWaypointActor::BuildPlumbob(V,T,N,UV,C,240,100);
 if (!TestEqual(TEXT("Six arms with four sides and four cap facets each"),V.Num(),168) ||
     !TestEqual(TEXT("One normal per vertex"),N.Num(),V.Num())) return false;
 TestEqual(TEXT("72 triangles"),T.Num(),216);
 TestEqual(TEXT("UV count"),UV.Num(),V.Num());
 TestEqual(TEXT("Color count"),C.Num(),V.Num());
 TSet<FVector> Tips;
 for (int32 I=0; I<V.Num(); I+=7)
 {
     Tips.Add(V[I+4]);
     TestTrue(TEXT("Arm sides are parallel"),(V[I+3]-V[I]).Equals(V[I+2]-V[I+1]));
     TestTrue(TEXT("Arm extends along its axis"),FVector::CrossProduct(V[I+3]-V[I],V[I+4]).IsNearlyZero());
     for (int32 J=I; J<I+7; ++J)
         TestTrue(TEXT("Outward unit normal"),N[J].IsNormalized() && FVector::DotProduct(N[J],V[J])>0);
 }
 TestEqual(TEXT("Six distinct tips"),Tips.Num(),6);
 for (int32 Sign : {-1,1})
 {
     TestTrue(TEXT("X tip"),Tips.Contains(FVector(50*Sign,0,0)));
     TestTrue(TEXT("Y tip"),Tips.Contains(FVector(0,50*Sign,0)));
     TestTrue(TEXT("Z tip"),Tips.Contains(FVector(0,0,120*Sign)));
 }
 auto* World=UWorld::CreateWorld(EWorldType::Game,false);
    FScopedSSWTestWorldContext TestWorldContext1(World);auto* Actor=World->SpawnActor<AWaypointActor>();if(TestNotNull(TEXT("Physical waypoint spawns"),Actor)){
 Actor->WaypointIndex=1;Actor->SectorName=TEXT("Janek");Actor->Description=TEXT("Go to the Janek sector");Actor->bNextWaypoint=true;Actor->RefreshAppearance(true);TestEqual(TEXT("Concise label"),Actor->CompactLabel(),FString(TEXT("NAV 01\nJanek")));TestFalse(TEXT("Physical marker visible"),Actor->IsHidden());TestEqual(TEXT("Marker does not collide"),Actor->WaypointMarker->GetCollisionEnabled(),ECollisionEnabled::NoCollision);TestEqual(TEXT("Arrival radius remains simulation-only"),Actor->ArrivalSphere->GetCollisionEnabled(),ECollisionEnabled::NoCollision);Actor->SetArrivalHullRadius(25);TestEqual(TEXT("Legacy arrival rule unchanged"),Actor->ArrivalRadiusMeters,AWaypointActor::LegacyArrivalRadius(25));TestNotNull(TEXT("Green marker material assigned"),Actor->WaypointMarker->GetMaterial(0));Actor->Tick(1.f);TestTrue(TEXT("Marker turns around vertical axis without tilting"),Actor->WaypointMarker->GetUpVector().Equals(FVector::UpVector,.001));TestTrue(TEXT("Marker rotates ten degrees each second"),FMath::IsNearlyEqual(Actor->WaypointMarker->GetRelativeRotation().Yaw,10.f,.001f));if(auto* Material=Cast<UMaterialInstanceDynamic>(Actor->WaypointMarker->GetMaterial(0))){float Brightness=0;TestTrue(TEXT("Pulse drives material brightness"),Material->GetScalarParameterValue(FMaterialParameterInfo(TEXT("Intensity")),Brightness));TestTrue(TEXT("Pulse stays gentle and never blacks out"),Brightness>=1.875f-.001f && Brightness<=2.5f+.001f);}
 Actor->RefreshAppearance(false);TestTrue(TEXT("Out-of-sector markers can be hidden"),Actor->IsHidden());}
 World->DestroyWorld(false);return true;
}
#endif
