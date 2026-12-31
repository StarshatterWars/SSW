#pragma once
#include "Ship.h"
#include "ShipDesign.h"
#include "WeaponDesign.h"

// Legacy mount axes are right, up, forward. The firing solution always uses metres.
namespace MountedWeaponGeometry
{
    inline FVector Local(const Ship& Hull, FVector Mount)
    {
        const auto* D = Hull.Design();
        if (!D) return Mount;
        // These replacement meshes have baked geometry or a different pedestal height.
        const auto Is=[&](const char* Name){return FCStringAnsi::Stricmp(D->filename,Name)==0;};
        switch (FChar::ToUpper(TCHAR(D->filename[0])))
        {
        case 'Z':
            if ((Is("Zodiac") || Is("ZodiacAmbulance") || Is("ZodiacSWACS")) && Mount.Equals(FVector(0,74,-189),.01))
                return FVector(0,8.10,-21.2625);
            break;
        case 'W': case 'I':
            if (Is("Wolf") || Is("Ironwatch")) return Mount;
            break;
        case 'G': case 'S': case 'A':
            if (Is("Gnd_sam1") || Is("SAM 1")) return FVector(0,8,0);
            if (Is("Gnd_aaa1") || Is("Gnd_aaa2") || Is("AAA 1") || Is("AAA 2")) return FVector(0,314.256,0);
            break;
        case 'M': case 'B':
            if (Is("Mine1") || Is("BlockadeMine") || Is("Blockade Mine")) return FVector(0,-8.923,0);
            break;
        }
        return Mount * (D->scale>SMALL_NUMBER ? D->scale : 1.);
    }

    inline FVector Station(const Ship& Hull, const FVector& Mount)
    {
        const auto& Frame = Hull.GetCam();
        const FVector P = Local(Hull, Mount);
        return Hull.GetLocation()+Frame.vrt()*P.X+Frame.vup()*P.Y+Frame.vpn()*P.Z;
    }

    inline FVector Muzzle(const Ship& Hull, const Camera& Aim, const FVector& Mount, const FVector& Barrel)
    {
        return Station(Hull, Mount) + Aim.vrt()*Barrel.X + Aim.vup()*Barrel.Y + Aim.vpn()*Barrel.Z;
    }

    // Barrel centres in unscaled gun space. Primary weapons use the gun mesh
    // definition, overriding approximate offsets in individual hull records.
    inline FVector ModelTip(const WeaponDesign& Gun, int Index, FVector Fallback)
    {
        if (Index>=0 && Index<Gun.nbarrels) return Gun.muzzle_pts[Index];
        if (Gun.name=="Rostov") return FVector(-3.65,.36,106.981);
        if (Gun.name=="Rostov-Starboard") return FVector(3.79,.22,106.981);
        if (Gun.name=="SAM-1" && Index>=0 && Index<8)
        {
            constexpr double Lanes[]={-50.,-12.,12.,50.};
            const double Height=Index%2 ? -4.5 : 5.;
            return FVector(Lanes[Index/2],Height,.143+FMath::Sqrt(64.-FMath::Square(Height-.074)));
        }
        return Fallback;
    }

    // Offline fits from the fleet fixture. Includes the actual actor scale,
    // excluding weapon scale. The fixture checks every tip against live meshes.
    inline double Fit(const ShipDesign& Hull, const WeaponDesign& Gun)
    {
        static const TMap<TPair<FName,FName>,double> Fits = {
            {{TEXT("GOD"),TEXT("GOD Heavy Beam")},0.4160702665},
            {{TEXT("GOD"),TEXT("GOD Pulse Cannon")},0.5838941678},
            {{TEXT("Adventure"),TEXT("Light-PDB")},2.286669246},
            {{TEXT("Baikal"),TEXT("Ursa Cannon")},0.4237133014},
            {{TEXT("BaikalMedical"),TEXT("Ursa Cannon")},0.4237133014},
            {{TEXT("Blockade Mine"),TEXT("Blockade Cannon")},0.0554673964},
            {{TEXT("Broadsword"),TEXT("Helicon")},1.3706969615},
            {{TEXT("Broadsword"),TEXT("Rail-5")},1.2014028243},
            {{TEXT("Courageous"),TEXT("Vanguard")},2.1972815777},
            {{TEXT("CourageousM"),TEXT("Vanguard")},2.1972815777},
            {{TEXT("Dragon"),TEXT("Rail-12")},2.7328074153},
            {{TEXT("Dragon"),TEXT("Rail-12 Inverted")},2.7328071873},
            {{TEXT("Fortress"),TEXT("Viking Cannon")},3.9193230142},
            {{TEXT("Gnd_aaa1"),TEXT("AAA Cannon")},0.0847382384},
            {{TEXT("Gnd_aaa2"),TEXT("Quad AAA")},0.0924703126},
            {{TEXT("Gnd_sam1"),TEXT("SAM-1")},0.0041983146},
            {{TEXT("Goliath"),TEXT("Orca Cannon")},1.6515910861},
            {{TEXT("Hulk-Broadsword"),TEXT("Helicon")},1.4379397305},
            {{TEXT("Hulk-Broadsword"),TEXT("Rail-5")},1.2603404702},
            {{TEXT("Hulk-Dragon"),TEXT("Rail-12")},2.7328074153},
            {{TEXT("Hulk-Dragon"),TEXT("Rail-12 Inverted")},2.7328071873},
            {{TEXT("Hulk-Imperial"),TEXT("Mag-18")},0.7406123712},
            {{TEXT("Hulk-Imperial"),TEXT("Rail-12")},1.2203323956},
            {{TEXT("Hulk-Imperial"),TEXT("Rostov")},0.6261863476},
            {{TEXT("Hulk-Imperial"),TEXT("Rostov-Starboard")},0.6261863476},
            {{TEXT("Hulk-Tiger"),TEXT("Helicon")},0.8506152702},
            {{TEXT("Hulk-Vendetta"),TEXT("Mag-18")},1.0219240479},
            {{TEXT("Hulk-Vendetta"),TEXT("Rail-12")},1.6838592901},
            {{TEXT("Hulk-Vendetta"),TEXT("Rostov")},0.8640348339},
            {{TEXT("Hulk-Vendetta"),TEXT("Rostov-Starboard")},0.8640348339},
            {{TEXT("Hulk-Volnaris"),TEXT("Rail-12")},0.6828993279},
            {{TEXT("Imperial"),TEXT("Mag-18")},0.4308817048},
            {{TEXT("Imperial"),TEXT("Rail-12")},0.7099785576},
            {{TEXT("Imperial"),TEXT("Rostov")},0.3643096596},
            {{TEXT("Imperial"),TEXT("Rostov-Starboard")},0.3643096596},
            {{TEXT("ImperialM"),TEXT("Mag-18")},0.4308817048},
            {{TEXT("ImperialM"),TEXT("Rail-12")},0.7099785576},
            {{TEXT("Ironwatch"),TEXT("Orca Cannon")},0.4013886149},
            {{TEXT("Ironwatch"),TEXT("Orca Inverted")},0.4013885814},
            {{TEXT("Marauder"),TEXT("Light-PDB")},0.8112862693},
            {{TEXT("Mine1"),TEXT("Blockade Cannon")},0.0554673964},
            {{TEXT("Praesidium"),TEXT("Helicon")},1.3706969615},
            {{TEXT("Praesidium"),TEXT("Rail-5")},1.2014028243},
            {{TEXT("QShip"),TEXT("Light-PDB")},0.850813517},
            {{TEXT("S4"),TEXT("Rail-12")},6.3161466696},
            {{TEXT("S4"),TEXT("Rail-12 Inverted")},6.3161461424},
            {{TEXT("S5"),TEXT("Rail-12")},5.915234896},
            {{TEXT("S5"),TEXT("Rail-12 Inverted")},5.9152344024},
            {{TEXT("S6"),TEXT("Viking Cannon")},2.0857428369},
            {{TEXT("S7"),TEXT("Graser Turret")},7.917139248},
            {{TEXT("S7"),TEXT("Rail-12")},6.0775964205},
            {{TEXT("S7"),TEXT("Rail-12 Inverted")},6.0775959135},
            {{TEXT("Tiger"),TEXT("Helicon")},0.7559393396},
            {{TEXT("Vendetta"),TEXT("Mag-18")},1.0219240878},
            {{TEXT("VarkeshFCL"),TEXT("Rail-12")},0.2688135373},
            {{TEXT("VarkeshFCL"),TEXT("Rail-12 Inverted")},0.2688135149},
            {{TEXT("Vendetta"),TEXT("Rail-12")},1.6838593556},
            {{TEXT("Vendetta"),TEXT("Rostov")},0.8640348675},
            {{TEXT("Vendetta"),TEXT("Rostov-Starboard")},0.8640348675},
            {{TEXT("VendettaM"),TEXT("Mag-18")},1.0219240878},
            {{TEXT("VendettaM"),TEXT("Rail-12")},1.6838593556},
            {{TEXT("Volnaris"),TEXT("Rail-12")},0.6828993279},
            {{TEXT("VolnarisEW"),TEXT("Rail-12")},0.6828993279},
            {{TEXT("Wolf"),TEXT("Orca Cannon")},0.4013886149},
            {{TEXT("Wolf"),TEXT("Orca Inverted")},0.4013885814},
        };
        FName Id(ANSI_TO_TCHAR(Hull.filename));
        if (Id=="Station3") Id="Fortress";
        else if (Id=="Station4") Id="S4";
        else if (Id=="Station5") Id="S5";
        else if (Id=="Station6") Id="S6";
        else if (Id=="Station7") Id="S7";
        else if (Id=="AAA 1") Id="Gnd_aaa1";
        else if (Id=="AAA 2") Id="Gnd_aaa2";
        else if (Id=="SAM 1") Id="Gnd_sam1";
        else if (Id=="BlockadeMine") Id="Mine1";
        const auto* Value=Fits.Find({Id,FName(ANSI_TO_TCHAR(Gun.name.data()))});
        return Value ? *Value : (Hull.scale>SMALL_NUMBER ? Hull.scale : 1.);
    }
}
