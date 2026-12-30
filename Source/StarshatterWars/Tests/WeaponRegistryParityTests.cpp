#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "WeaponDesignRegistry.h"
#include "WeaponDesign.h"
#include "StarshatterWeaponDesignSubsystem.h"
#include "ShipDesign.h"
#include "Weapon.h"
#include "ShipWeaponMountComponent.h"
#include "Engine/GameInstance.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWeaponRegistryParityTest,"Starshatter.Weapons.RegistryFullParity",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FWeaponRegistryParityTest::RunTest(const FString&)
{
 const auto Before=WeaponDesignRegistry::GetAll();ON_SCOPE_EXIT{WeaponDesignRegistry::Clear();for(const auto& P:Before)WeaponDesignRegistry::RegisterDesign(P.Key,P.Value);};
 auto Compare=[this](const FWeaponDesign& R,const WeaponDesign& D){
 TestEqual(TEXT("Type"),D.type,R.Type);
 TestEqual(TEXT("Name"),FString(ANSI_TO_TCHAR(D.name.data())),R.Name);
 TestEqual(TEXT("Group"),FString(ANSI_TO_TCHAR(D.group.data())),R.Group);
 TestEqual(TEXT("Description"),FString(ANSI_TO_TCHAR(D.description.data())),R.Description);
 TestEqual(TEXT("bSecret"),D.secret,R.bSecret);
 TestEqual(TEXT("bDrone"),D.drone,R.bDrone);
 TestEqual(TEXT("bPrimary"),D.primary,R.bPrimary);
 TestEqual(TEXT("bBeam"),D.beam,R.bBeam);
 TestEqual(TEXT("bFlak"),D.flak,R.bFlak);
 TestEqual(TEXT("Guided"),D.guided,R.Guided);
 TestEqual(TEXT("bSelfAiming"),D.self_aiming,R.bSelfAiming);
 TestEqual(TEXT("bSyncro"),D.syncro,R.bSyncro);
 TestEqual(TEXT("Value"),D.value,R.Value);
 TestEqual(TEXT("DecoyType"),D.decoy_type,R.DecoyType);
 TestEqual(TEXT("bProbe"),D.probe,R.bProbe);
 TestEqual(TEXT("TargetType"),D.target_type,R.TargetType);
 TestEqual(TEXT("bVisibleStores"),D.visible_stores,R.bVisibleStores);
 TestEqual(TEXT("NStores"),D.nstores,FMath::Clamp(R.NStores,0,int32(WeaponDesign::MAX_STORES)));
 TestEqual(TEXT("NBarrels"),D.nbarrels,FMath::Clamp(R.NBarrels,0,int32(WeaponDesign::MAX_STORES)));
 TestEqual(TEXT("RechargeRate"),D.recharge_rate,R.RechargeRate);
 TestEqual(TEXT("RefireDelay"),D.refire_delay,R.RefireDelay);
 TestEqual(TEXT("SalvoDelay"),D.salvo_delay,R.SalvoDelay);
 TestEqual(TEXT("Charge"),D.charge,R.Charge);
 TestEqual(TEXT("MinCharge"),D.min_charge,R.MinCharge);
 TestEqual(TEXT("Ammo"),D.ammo,R.Ammo);
 TestEqual(TEXT("RippleCount"),D.ripple_count,R.RippleCount);
 TestEqual(TEXT("Capacity"),D.capacity,R.Capacity);
 TestEqual(TEXT("CarryMass"),D.carry_mass,R.CarryMass);
 TestEqual(TEXT("CarryResist"),D.carry_resist,R.CarryResist);
 TestEqual(TEXT("Damage"),D.damage,R.Damage);
 TestEqual(TEXT("DamageType"),D.damage_type,R.DamageType);
 TestEqual(TEXT("Penetration"),D.penetration,R.Penetration);
 TestEqual(TEXT("LethalRadius"),D.lethal_radius,R.LethalRadius);
 TestEqual(TEXT("Integrity"),D.integrity,R.Integrity);
 TestEqual(TEXT("Speed"),D.speed,R.Speed);
 TestEqual(TEXT("Life"),D.life,R.Life);
 TestEqual(TEXT("Mass"),D.mass,R.Mass);
 TestEqual(TEXT("Drag"),D.drag,R.Drag);
 TestEqual(TEXT("Thrust"),D.thrust,R.Thrust);
 TestEqual(TEXT("RollRate"),D.roll_rate,R.RollRate);
 TestEqual(TEXT("PitchRate"),D.pitch_rate,R.PitchRate);
 TestEqual(TEXT("YawRate"),D.yaw_rate,R.YawRate);
 TestEqual(TEXT("RollDrag"),D.roll_drag,R.RollDrag);
 TestEqual(TEXT("PitchDrag"),D.pitch_drag,R.PitchDrag);
 TestEqual(TEXT("YawDrag"),D.yaw_drag,R.YawDrag);
 TestEqual(TEXT("MinRange"),D.min_range,R.MinRange);
 TestEqual(TEXT("MaxRange"),D.max_range,R.MaxRange);
 TestEqual(TEXT("MaxTrack"),D.max_track,R.MaxTrack);
 TestEqual(TEXT("GraphicType"),D.graphic_type,R.GraphicType);
 TestEqual(TEXT("Width"),D.width,R.Width);
 TestEqual(TEXT("Length"),D.length,R.Length);
 TestEqual(TEXT("Scale"),D.scale,R.Scale);
 TestEqual(TEXT("ExplosionScale"),D.explosion_scale,R.ExplosionScale);
 TestEqual(TEXT("Light"),D.light,R.Light);
 TestTrue(TEXT("LightColor"),D.light_color==R.LightColor);
 TestEqual(TEXT("FlashScale"),D.flash_scale,R.FlashScale);
 TestEqual(TEXT("FlareScale"),D.flare_scale,R.FlareScale);
 TestEqual(TEXT("TrailLength"),D.trail_length,static_cast<int>(R.TrailLength));
 TestEqual(TEXT("TrailWidth"),D.trail_width,R.TrailWidth);
 TestEqual(TEXT("TrailDim"),D.trail_dim,static_cast<int>(R.TrailDim));
 TestEqual(TEXT("Beauty"),FString(ANSI_TO_TCHAR(D.beauty.data())),R.Beauty);
 TestEqual(TEXT("Bitmap"),FString(ANSI_TO_TCHAR(D.bitmap.data())),R.Bitmap);
 TestEqual(TEXT("Turret"),FString(ANSI_TO_TCHAR(D.turret.data())),R.Turret);
 TestEqual(TEXT("TurretBase"),FString(ANSI_TO_TCHAR(D.turret_base.data())),R.TurretBase);
 TestEqual(TEXT("Model"),FString(ANSI_TO_TCHAR(D.model.data())),R.Model);
 TestEqual(TEXT("Projectile"),FString(ANSI_TO_TCHAR(D.projectile.data())),R.Projectile);
 TestEqual(TEXT("Trail"),FString(ANSI_TO_TCHAR(D.trail.data())),R.Trail);
 TestEqual(TEXT("Flash"),FString(ANSI_TO_TCHAR(D.flash.data())),R.Flash);
 TestEqual(TEXT("Flare"),FString(ANSI_TO_TCHAR(D.flare.data())),R.Flare);
 TestEqual(TEXT("Sound"),FString(ANSI_TO_TCHAR(D.sound.data())),R.Sound);
 TestEqual(TEXT("SoundMinDistance"),D.sound_min_distance,R.SoundMinDistance);
 TestEqual(TEXT("SoundMaxDistance"),D.sound_max_distance,R.SoundMaxDistance);
 TestEqual(TEXT("AnimLength"),D.anim_length,FMath::Clamp(R.AnimLength,0,FMath::Min(R.AnimFrames.Num(),16)));
 TestEqual(TEXT("FiringCone"),D.firing_cone,R.FiringCone);
 TestEqual(TEXT("AimAzMax"),D.aim_az_max,R.AimAzMax);
 TestEqual(TEXT("AimAzMin"),D.aim_az_min,R.AimAzMin);
 TestEqual(TEXT("AimAzRest"),D.aim_az_rest,R.AimAzRest);
 TestEqual(TEXT("AimElMax"),D.aim_el_max,R.AimElMax);
 TestEqual(TEXT("AimElMin"),D.aim_el_min,R.AimElMin);
 TestEqual(TEXT("AimElRest"),D.aim_el_rest,R.AimElRest);
 TestEqual(TEXT("SlewRate"),D.slew_rate,R.SlewRate);
 TestEqual(TEXT("TurretAxis"),D.turret_axis,R.TurretAxis);
 TestEqual(TEXT("SpreadAz"),D.spread_az,R.SpreadAz);
 TestEqual(TEXT("SpreadEl"),D.spread_el,R.SpreadEl);
 TestEqual(TEXT("DetRange"),D.det_range,R.DetRange);
 TestEqual(TEXT("DetCount"),D.det_count,R.DetCount);
 TestEqual(TEXT("DetSpread"),D.det_spread,R.DetSpread);
 TestEqual(TEXT("DetChild"),FString(ANSI_TO_TCHAR(D.det_child.data())),R.DetChild);
 TestTrue(TEXT("Eject"),D.eject==R.Eject);
 for(int I=0;I<WeaponDesign::MAX_STORES;++I){TestTrue(TEXT("Muzzle slot retained, no conversion"),D.muzzle_pts[I]==R.MuzzlePoints[I]);TestTrue(TEXT("Attachment slot retained, no conversion"),D.attachments[I]==R.Attachments[I]);}
 for(int I=0;I<FMath::Min(R.AnimFrames.Num(),16);++I)TestEqual(TEXT("Animation frame retained"),FString(ANSI_TO_TCHAR(D.anim_frames[I].data())),R.AnimFrames[I]);
 };
 FWeaponDesign R;
 R.Type=11;
 R.Name=TEXT("Parity_Name");
 R.Group=TEXT("Parity_Group");
 R.Description=TEXT("Parity_Description");
 R.bSecret=true;
 R.bDrone=true;
 R.bPrimary=true;
 R.bBeam=true;
 R.bFlak=true;
 R.Guided=21;
 R.bSelfAiming=true;
 R.bSyncro=true;
 R.Value=24;
 R.DecoyType=25;
 R.bProbe=true;
 R.TargetType=27;
 R.bVisibleStores=true;
 R.NStores=29;
 R.NBarrels=30;
 R.RechargeRate=33.25f;
 R.RefireDelay=34.25f;
 R.SalvoDelay=35.25f;
 R.Charge=36.25f;
 R.MinCharge=37.25f;
 R.Ammo=38;
 R.RippleCount=39;
 R.Capacity=40.25f;
 R.CarryMass=41.25f;
 R.CarryResist=42.25f;
 R.Damage=43.25f;
 R.DamageType=44;
 R.Penetration=45.25f;
 R.LethalRadius=46.25f;
 R.Integrity=47.25f;
 R.Speed=48.25f;
 R.Life=49.25f;
 R.Mass=50.25f;
 R.Drag=51.25f;
 R.Thrust=52.25f;
 R.RollRate=53.25f;
 R.PitchRate=54.25f;
 R.YawRate=55.25f;
 R.RollDrag=56.25f;
 R.PitchDrag=57.25f;
 R.YawDrag=58.25f;
 R.MinRange=59.25f;
 R.MaxRange=60.25f;
 R.MaxTrack=61.25f;
 R.GraphicType=62;
 R.Width=63.25f;
 R.Length=64.25f;
 R.Scale=65.25f;
 R.ExplosionScale=66.25f;
 R.Light=67.25f;
 R.LightColor=FColor(13,29,41,255);
 R.FlashScale=69.25f;
 R.FlareScale=70.25f;
 R.TrailLength=71.25f;
 R.TrailWidth=72.25f;
 R.TrailDim=73.25f;
 R.Beauty=TEXT("Parity_Beauty");
 R.Bitmap=TEXT("Parity_Bitmap");
 R.Turret=TEXT("Parity_Turret");
 R.TurretBase=TEXT("Parity_TurretBase");
 R.Model=TEXT("Parity_Model");
 R.Projectile=TEXT("Parity_Projectile");
 R.Trail=TEXT("Parity_Trail");
 R.Flash=TEXT("Parity_Flash");
 R.Flare=TEXT("Parity_Flare");
 R.Sound=TEXT("Parity_Sound");
 R.SoundMinDistance=84.25f;
 R.SoundMaxDistance=85.25f;
 R.AnimLength=87;
 R.FiringCone=88.25f;
 R.AimAzMax=89.25f;
 R.AimAzMin=90.25f;
 R.AimAzRest=91.25f;
 R.AimElMax=92.25f;
 R.AimElMin=93.25f;
 R.AimElRest=94.25f;
 R.SlewRate=95.25f;
 R.TurretAxis=96;
 R.SpreadAz=97.25f;
 R.SpreadEl=98.25f;
 R.DetRange=99.25f;
 R.DetCount=100;
 R.DetSpread=101.25f;
 R.DetChild=TEXT("Parity_DetChild");
 R.Eject=FVector(13,29,-41);
 R.Name=TEXT("Full registry parity fixture");R.NStores=2;R.NBarrels=2;R.AnimLength=2;R.AnimFrames={TEXT("FrameA"),TEXT("FrameB")};R.TargetType=static_cast<int32>(0x80000010u);
 R.MuzzlePoints={FVector(1,2,3),FVector(-4,5,6)};R.Attachments={FVector(11,22,33),FVector(-44,55,66)};R.NormalizeFixedArrays();
 WeaponDesignRegistry::RegisterDesign(FName(TEXT("FullParityFixture")),R);auto* D=WeaponDesignRegistry::FindLegacy(FName(TEXT("FullParityFixture")));if(!TestNotNull(TEXT("Converted fixture"),D))return false;Compare(R,*D);
 FVector Base(100,200,300);Weapon W(D,1,&Base);TestTrue(TEXT("Target mask permits requested class"),W.CanTarget(0x10));TestTrue(TEXT("High target-mask bit is retained"),W.CanTarget(0x80000000u));TestFalse(TEXT("Target mask rejects other class"),W.CanTarget(0x20));
 TestEqual(TEXT("Store attachments create individual rails"),W.GetTurretBarrelCount(),2);TestTrue(TEXT("First rail retains attachment"),W.GetTurretBarrelOffset(0)==Base+R.Attachments[0]);TestTrue(TEXT("Second rail retains attachment"),W.GetTurretBarrelOffset(1)==Base+R.Attachments[1]);
 auto* Loader=NewObject<UStarshatterWeaponDesignSubsystem>(NewObject<UGameInstance>());Loader->LoadWeaponDesigns();
 TSet<FName> Seen;
 for(const auto& P:WeaponDesignRegistry::GetAll()){if(P.Value.Name==R.Name)continue;const FName Name(P.Value.Name);if(Seen.Contains(Name))continue;Seen.Add(Name);const auto* Native=WeaponDesignRegistry::FindLegacy(Name);if(TestNotNull(*P.Value.Name,Native))Compare(P.Value,*Native);}
 const auto* Decoy=WeaponDesignRegistry::FindLegacy("Fighter Decoy");if(TestNotNull(TEXT("Decoy definition"),Decoy))TestEqual(TEXT("Decoy signature resolves fighter class"),Decoy->decoy_type,ShipDesign::ClassForName("Fighter"));
 TArray<FNativeWeaponMountDef> GridMounts;
 ShipWeaponMountCatalog::Get(TEXT("GOD"), GridMounts);
 int32 Torpedoes = 0, PulseCount = 0, BeamCount = 0;
 for (auto& Mount : GridMounts)
 {
    auto* Design = WeaponDesignRegistry::FindLegacy(Mount.Types[0]);
    if (!TestNotNull(TEXT("Grid weapon resolves"), Design)) continue;
    if (Mount.Types[0] == TEXT("Fusion Torpedo"))
    {
        Weapon Bank(Design, Mount.Muzzles.Num(), Mount.Muzzles.GetData());
        TestEqual(TEXT("Sealed fusion bank"), Bank.Ammo(), 20);
        Torpedoes += Bank.Ammo();
    }
    if (Mount.Types[0] == TEXT("GOD Pulse Cannon")) ++PulseCount;
    if (Mount.Types[0] == TEXT("GOD Heavy Beam")) ++BeamCount;
 }
 TestEqual(TEXT("Full platform missile complement"), Torpedoes, 80);
 TestEqual(TEXT("Radial pulse mounts"), PulseCount, 3);
 TestEqual(TEXT("Heavy beam mount"), BeamCount, 1);
 TestTrue(TEXT("Full definition catalog audited"),Seen.Num()>40);return true;
}
#endif
