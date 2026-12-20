/*  Project Starshatter Wars
	Fractal Dev Studios
	Copyright 2025-2026. All Rights Reserved.

	SUBSYSTEM:    Stars.exe
	FILE:         WeaponGroup.cpp
	AUTHOR:       Carlos Bott

	ORIGINAL AUTHOR AND STUDIO:
	John DiCamillo / Destroyer Studios LLC

	OVERVIEW
	========
	Weapon Control Category (Group) class
*/

#include "WeaponGroup.h"
#include "WeaponDesign.h"
#include "Ship.h"
#include "CoreMinimal.h"
#include "GameStructs.h"

// +----------------------------------------------------------------------+

WeaponGroup::WeaponGroup(const char* n)
	: 
    name(n),
    selected(0),
    trigger(false),
    ammo(0),
    orders(WeaponsOrders::MANUAL),
    control(WeaponsControl::SINGLE_FIRE),
    sweep(WeaponsSweep::SWEEP_TIGHT),
    mass(0.0f),
    resist(0.0f)
{
}

// +--------------------------------------------------------------------+

WeaponGroup::~WeaponGroup()
{
	weapons.destroy();
}

// +--------------------------------------------------------------------+

void WeaponGroup::SetName(const char* n)
{
	name = n;
}

void WeaponGroup::SetAbbreviation(const char* a)
{
	abrv = a;
}

// +--------------------------------------------------------------------+

bool WeaponGroup::IsPrimary() const
{
	if (GetWeapon(0))
		return weapons[0]->IsPrimary();

	return false;
}

bool WeaponGroup::IsDrone() const
{
	if (GetWeapon(0))
		return weapons[0]->IsDrone();

	return false;
}

bool WeaponGroup::IsDecoy() const
{
	if (GetWeapon(0))
		return weapons[0]->IsDecoy();

	return false;
}

bool WeaponGroup::IsProbe() const
{
	if (GetWeapon(0))
		return weapons[0]->IsProbe();

	return false;
}

bool WeaponGroup::IsMissile() const
{
	if (GetWeapon(0))
		return weapons[0]->IsMissile();

	return false;
}

bool WeaponGroup::IsBeam() const
{
	if (GetWeapon(0))
		return weapons[0]->IsBeam();

	return false;
}

// +--------------------------------------------------------------------+

void WeaponGroup::AddWeapon(Weapon* w)
{
    if(w && !weapons.contains(w))
    {
        weapons.append(w);
        // Nine spare belts per installation, pooled across this ship's Phalanx mounts.
        if (w->Design() && w->Design()->name == "Phalanx Cannon")
            PhalanxReserve += 9 * FMath::Max(0, int32(w->Design()->ammo)) * w->GetTurretBarrelCount();
        w->OnStoresChanged.AddRaw(this,&WeaponGroup::InvalidateStores);
        InvalidateStores();
    }
}

int32 WeaponGroup::LoadPhalanxBelt(Weapon& Mount)
{
    if (PhalanxReserve <= 0 || Mount.Ammo()!=0 || !Contains(&Mount) ||
        !Mount.Design() || Mount.Design()->name != "Phalanx Cannon") return 0;
    const int32 Count = FMath::Min(PhalanxReserve, int32(Mount.Design()->ammo) * Mount.GetTurretBarrelCount());
    if (Count<=0) return 0;
    PhalanxReserve -= Count;
    Mount.SetAmmo(Count);
    return Count;
}

int WeaponGroup::NumWeapons() const
{
	return weapons.size();
}

List<Weapon>& WeaponGroup::GetWeapons()
{
	return weapons;
}

bool WeaponGroup::Contains(const Weapon* w) const
{
	return weapons.contains(w) ? true : false;
}

// +--------------------------------------------------------------------+

void WeaponGroup::SelectWeapon(int n)
{
	if (n >= 0 && n < weapons.size())
		selected = n;
}

void WeaponGroup::CycleWeapon()
{
	selected++;

	if (selected >= weapons.size())
		selected = 0;
}

Weapon* WeaponGroup::GetWeapon(int n) const
{
	if (n >= 0 && n < weapons.size())
		return weapons[n];

	return 0;
}

Weapon* WeaponGroup::GetSelected() const
{
	return selected>=0 && selected<weapons.size() ? weapons[selected] : nullptr;
}

bool WeaponGroup::CanTarget(uint32 tgt_class) const
{
	if (GetSelected())
		return weapons[selected]->CanTarget(tgt_class);

	return false;
}

// +--------------------------------------------------------------------+

void WeaponGroup::ExecFrame(double seconds)
{
    for(ListIter<Weapon> Weapons=weapons;++Weapons;)
        if(auto* Weapon=Weapons.value()) Weapon->ExecFrame(seconds);
    // Totals are refreshed on demand after an ammo/loadout event, not per frame.
}

void WeaponGroup::CheckAmmo()
{
    bStoresDirty=false;
#if WITH_DEV_AUTOMATION_TESTS
    ++StoresRebuildCount;
#endif

	ammo = 0;
	mass = 0.0f;
	resist = 0.0f;

	ListIter<Weapon> iter = weapons;
	while (++iter) {
		Weapon* w = iter.value();
        if (!w) continue;

		ammo += w->Ammo();
		mass += w->Mass();
		resist += w->Resistance();
	}
}

// +--------------------------------------------------------------------+

void WeaponGroup::SetTarget(SimObject* target, SimSystem* subtarget)
{
	ListIter<Weapon> w = weapons;
	while (++w)
        if (w.value()) w->SetTarget(target, subtarget);
}

SimObject* WeaponGroup::GetTarget() const
{
	SimObject* target = 0;

	if (GetWeapon(0))
		target = weapons[0]->GetTarget();

	return target;
}

SimSystem* WeaponGroup::GetSubTarget() const
{
	SimSystem* subtarget = 0;

	if (GetWeapon(0))
		subtarget = weapons[0]->GetSubTarget();

	return subtarget;
}

void WeaponGroup::DropTarget()
{
	ListIter<Weapon> w = weapons;
	while (++w)
        if (w.value()) w->SetTarget(0, 0);
}

// +--------------------------------------------------------------------+

WeaponDesign* WeaponGroup::GetDesign() const
{
	if (GetSelected())
		return (WeaponDesign*)weapons[selected]->Design();

	return 0;
}

// +--------------------------------------------------------------------+

SYSTEM_STATUS WeaponGroup::GetStatus() const
{
	SYSTEM_STATUS status = SYSTEM_STATUS::NOMINAL;
	int critical = true;

	ListIter<Weapon> iter = (List<Weapon>&)weapons; // cast-away const
	while (++iter) {
		Weapon* w = iter.value();
        if (!w) continue;

		if (w->GetStatus() < SYSTEM_STATUS::NOMINAL)
			status = SYSTEM_STATUS::DEGRADED;

		if (w->GetStatus() > SYSTEM_STATUS::CRITICAL)
			critical = false;
	}

	if (critical)
		return SYSTEM_STATUS::CRITICAL;

	return status;
}

// +--------------------------------------------------------------------+

void WeaponGroup::SetFiringOrders(WeaponsOrders o)
{
	orders = o;

	ListIter<Weapon> w = weapons;
	while (++w)
		w->SetFiringOrders(orders);
}

void WeaponGroup::SetControlMode(WeaponsControl m)
{
	control = m;

	ListIter<Weapon> w = weapons;
	while (++w)
		w->SetControlMode(control);
}

void WeaponGroup::SetSweep(WeaponsSweep s)
{
	sweep = s;

	ListIter<Weapon> w = weapons;
	while (++w)
		w->SetSweep(sweep);
}

// +--------------------------------------------------------------------+

void WeaponGroup::SetPowerOff()
{
	ListIter<Weapon> w = weapons;
	while (++w)
		w->SetPowerOff();
}

void WeaponGroup::SetPowerOn()
{
	ListIter<Weapon> w = weapons;
	while (++w)
		w->SetPowerOn();
}

// +--------------------------------------------------------------------+

int WeaponGroup::Value() const
{
	int result = 0;

	for (int i = 0; i < weapons.size(); i++) {
		const Weapon* w = weapons[i];
		if (w) result += w->GetValue();
	}

	return result;
}
