/*  Starshatter Wars
	Fractal Dev Studios
	Copyright (C) 2025-2026. All Rights Reserved.

	Original Author and Studio:
	John DiCamillo, Destroyer Studios LLC
	Copyright (C) 1997-2004. All Rights Reserved.

	SUBSYSTEM:    Stars.exe
	FILE:         CombatZone.cpp
	AUTHOR:       Carlos Bott


	OVERVIEW
	========
	CombatZone is used by the dynamic campaign strategy
	and logistics algorithms to assign forces to locations
	within the campaign.  A CombatZone is a collection of
	closely related sectors, and the assets contained
	within them.
*/

#include "CombatZone.h"

#include "CombatGroup.h"
#include "CombatUnit.h"
#include "Campaign.h"
#include "ShipDesign.h"
#include "Ship.h"

#include "Game.h"
#include "ParseUtil.h"
#include "GameStructs.h"

// Unreal logging (replaces Print):
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogStarshatterCombatZone, Log, All);

// +----------------------------------------------------------------------+

CombatZone::CombatZone()
{
}

CombatZone::~CombatZone()
{
	regions.destroy();
	forces.destroy();
}

// +--------------------------------------------------------------------+

void
CombatZone::Clear()
{
	forces.destroy();
}

// +--------------------------------------------------------------------+

void
CombatZone::AddGroup(CombatGroup* group)
{
	if (group) {
		int iff = group->GetIFF();
		ZoneForce* f = FindForce(iff);
		f->AddGroup(group);
		group->SetCurrentZone(this);
	}
}

void
CombatZone::RemoveGroup(CombatGroup* group)
{
	if (group) {
		int iff = group->GetIFF();
		ZoneForce* f = FindForce(iff);
		f->RemoveGroup(group);
		group->SetCurrentZone(0);
	}
}

bool
CombatZone::HasGroup(CombatGroup* group)
{
	if (group) {
		int iff = group->GetIFF();
		ZoneForce* f = FindForce(iff);
		return f->HasGroup(group);
	}

	return false;
}

// +--------------------------------------------------------------------+

void
CombatZone::AddRegion(const char* rgn)
{
	if (rgn && *rgn) {
		regions.append(new  Text(rgn));

		if (name.length() < 1)
			name = rgn;
	}
}

// +--------------------------------------------------------------------+

bool
CombatZone::HasRegion(const char* rgn)
{
	if (!rgn || !*rgn || regions.size() == 0)
	{
		return false;
	}

	ListIter<Text> iter = regions;
	while (++iter)
	{
		Text* Region = iter.value();
		if (!Region)
		{
			continue;
		}

		if (_stricmp(Region->data(), rgn) == 0)
		{
			return true;
		}
	}

	return false;
}
// +--------------------------------------------------------------------+

ZoneForce*
CombatZone::FindForce(int iff)
{
	ListIter<ZoneForce> f = forces;
	while (++f) {
		if (f->GetIFF() == iff)
			return f.value();
	}

	return MakeForce(iff);
}

// +--------------------------------------------------------------------+

ZoneForce*
CombatZone::MakeForce(int iff)
{
	ZoneForce* f = new ZoneForce(iff);
	forces.append(f);
	return f;
}

// +--------------------------------------------------------------------+


// +--------------------------------------------------------------------+

ZoneForce::ZoneForce(int i)
{
	iff = i;

	for (int n = 0; n < 8; n++)
		need[n] = 0;
}

void
ZoneForce::AddGroup(CombatGroup* group)
{
	if (group)
		groups.append(group);
}

void
ZoneForce::RemoveGroup(CombatGroup* group)
{
	if (group)
		groups.remove(group);
}

bool
ZoneForce::HasGroup(CombatGroup* group)
{
	if (group)
		return groups.contains(group);

	return false;
}

int
ZoneForce::GetNeed(ECOMBATGROUP_TYPE group_type) const
{
	switch (group_type) {
	case ECOMBATGROUP_TYPE::CARRIER_GROUP:       return need[0];
	case ECOMBATGROUP_TYPE::BATTLE_GROUP:        return need[1];
	case ECOMBATGROUP_TYPE::DESTROYER_SQUADRON:  return need[2];
	case ECOMBATGROUP_TYPE::ATTACK_SQUADRON:     return need[3];
	case ECOMBATGROUP_TYPE::FIGHTER_SQUADRON:    return need[4];
	case ECOMBATGROUP_TYPE::INTERCEPT_SQUADRON:  return need[5];
	}

	return 0;
}

void
ZoneForce::SetNeed(ECOMBATGROUP_TYPE group_type, int needed)
{
	switch (group_type) {
	case ECOMBATGROUP_TYPE::CARRIER_GROUP:       need[0] = needed; break;
	case ECOMBATGROUP_TYPE::BATTLE_GROUP:        need[1] = needed; break;
	case ECOMBATGROUP_TYPE::DESTROYER_SQUADRON:  need[2] = needed; break;
	case ECOMBATGROUP_TYPE::ATTACK_SQUADRON:     need[3] = needed; break;
	case ECOMBATGROUP_TYPE::FIGHTER_SQUADRON:    need[4] = needed; break;
	case ECOMBATGROUP_TYPE::INTERCEPT_SQUADRON:  need[5] = needed; break;
	}
}

void
ZoneForce::AddNeed(ECOMBATGROUP_TYPE group_type, int needed)
{
	switch (group_type) {
	case ECOMBATGROUP_TYPE::CARRIER_GROUP:       need[0] += needed; break;
	case ECOMBATGROUP_TYPE::BATTLE_GROUP:        need[1] += needed; break;
	case ECOMBATGROUP_TYPE::DESTROYER_SQUADRON:  need[2] += needed; break;
	case ECOMBATGROUP_TYPE::ATTACK_SQUADRON:     need[3] += needed; break;
	case ECOMBATGROUP_TYPE::FIGHTER_SQUADRON:    need[4] += needed; break;
	case ECOMBATGROUP_TYPE::INTERCEPT_SQUADRON:  need[5] += needed; break;
	}
}
