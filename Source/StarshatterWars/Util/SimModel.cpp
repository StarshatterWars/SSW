/*  Starshatter Wars
    Fractal Dev Studios
    Copyright (C) 2025–2026. All Rights Reserved.

    ORIGINAL AUTHOR AND STUDIO:
    John DiCamillo, Destroyer Studios LLC

    SUBSYSTEM: nGenEx.lib
    FILE: SimModel.cpp
    AUTHOR: Carlos Bott

    OVERVIEW
    ========
    Model mesh container + MAG loaders (MAG5/MAG6).
    - UE-friendly math types (FVector) are already used by VertexSet/Plane/etc.
    - No OPCODE (collision is handled elsewhere via UE/native methods).
*/

#include "SimModel.h"
#include "Bitmap.h"
#include "Surface.h"
#include "Segment.h"
#include "ModelFile.h"
#include "GameStructs.h"
#include "List.h"

#include "CoreMinimal.h"
#include "Math/Vector.h"
#include "Math/Color.h"

#include <cstdlib>   // qsort

DEFINE_LOG_CATEGORY_STATIC(LogStarshatterModel, Log, All);

// +--------------------------------------------------------------------+
// Helpers (local to this TU)

static inline FColor ScaleColor(const FColor& In, float Scalar)
{
    FLinearColor Lin = FLinearColor::FromSRGBColor(In);
    Lin *= Scalar;

    Lin.R = FMath::Clamp(Lin.R, 0.0f, 1.0f);
    Lin.G = FMath::Clamp(Lin.G, 0.0f, 1.0f);
    Lin.B = FMath::Clamp(Lin.B, 0.0f, 1.0f);
    Lin.A = FMath::Clamp(Lin.A, 0.0f, 1.0f);

    return Lin.ToFColor(true);
}

static inline FColor ColorBytes(uint8 r, uint8 g, uint8 b, uint8 a = 255)
{
    return FColor(r, g, b, a);
}

inline bool Collinear(const double* a, const double* b, const double* c)
{
    const FVector ab((float)(b[0] - a[0]), (float)(b[1] - a[1]), (float)(b[2] - a[2]));
    const FVector ac((float)(c[0] - a[0]), (float)(c[1] - a[1]), (float)(c[2] - a[2]));
    const FVector cross = FVector::CrossProduct(ab, ac);
    return cross.IsNearlyZero();
}

SimModel::SimModel()
    : nverts(0)
    , npolys(0)
    , radius(0.0f)
    , luminous(false)
    , dynamic(false)
{
    FMemory::Memset(name, 0, sizeof(name));
    extents[0] = extents[1] = extents[2] = extents[3] = extents[4] = extents[5] = 0.0f;
}

SimModel::SimModel(const SimModel& m)
    : nverts(0)
    , npolys(0)
    , radius(0.0f)
    , luminous(false)
    , dynamic(false)
{
    FMemory::Memset(name, 0, sizeof(name));
    extents[0] = extents[1] = extents[2] = extents[3] = extents[4] = extents[5] = 0.0f;

    operator=(m);
}

SimModel::~SimModel()
{
    surfaces.destroy();
    materials.destroy();
}

SimModel& SimModel::operator=(const SimModel& m)
{
    if (this == &m)
        return *this;

    surfaces.destroy();
    materials.destroy();

    FMemory::Memcpy(name, m.name, NAMELEN);

    nverts = m.nverts;
    npolys = m.npolys;
    radius = m.radius;
    luminous = m.luminous;
    dynamic = m.dynamic;

    extents[0] = m.extents[0];
    extents[1] = m.extents[1];
    extents[2] = m.extents[2];
    extents[3] = m.extents[3];
    extents[4] = m.extents[4];
    extents[5] = m.extents[5];

    // Deep copy materials:
    SimModel* src = (SimModel*)&m;
    ListIter<Material> m_iter = src->materials;
    while (++m_iter) {
        Material* matl1 = m_iter.value();
        Material* matl2 = new Material;

        FMemory::Memcpy(matl2, matl1, sizeof(Material));
        matl2->thumbnail = nullptr;

        materials.append(matl2);
    }

    // Deep copy surfaces (Surface::Copy will remap materials by name):
    ListIter<Surface> s_iter = src->surfaces;
    while (++s_iter) {
        Surface* surf1 = s_iter.value();
        Surface* surf2 = new Surface;

        surf2->Copy(*surf1, this);
        surfaces.append(surf2);
    }

    return *this;
}

int SimModel::NumSegments() const
{
    int nsegments = 0;

    for (int i = 0; i < surfaces.size(); i++) {
        const Surface* s = surfaces[i];
        nsegments += s ? s->GetNumSegments() : 0;
    }

    return nsegments;
}

const Material* SimModel::FindMaterial(const char* mtl_name) const
{
    if (!mtl_name || !mtl_name[0])
        return nullptr;

    SimModel* self = (SimModel*)this;
    ListIter<Material> iter = self->materials;
    while (++iter) {
        Material* m = iter.value();
        if (m && FCStringAnsi::Strcmp(m->name, mtl_name) == 0)
            return m;
    }

    return nullptr;
}

const Material* SimModel::ReplaceMaterial(const Material* mtl)
{
    if (!mtl)
        return nullptr;

    Material* existing = (Material*)FindMaterial(mtl->name);
    if (existing) {
        // Preserve the existing thumbnail pointer (do not overwrite ownership)
        Bitmap* thumb = existing->thumbnail;

        FMemory::Memcpy(existing, mtl, sizeof(Material));

        existing->thumbnail = thumb;
        return existing;
    }

    Material* clone = new Material;
    FMemory::Memcpy(clone, mtl, sizeof(Material));

    // Do not copy/own thumbnails by default
    clone->thumbnail = nullptr;

    materials.append(clone);
    return clone;
}

void SimModel::GetAllTextures(List<Bitmap>& textures)
{
    ListIter<Material> m_iter = materials;
    while (++m_iter) {
        Material* m = m_iter.value();
        if (!m) continue;

        if (m->tex_diffuse && !textures.contains(m->tex_diffuse))   textures.append(m->tex_diffuse);
        if (m->tex_specular && !textures.contains(m->tex_specular))  textures.append(m->tex_specular);
        if (m->tex_emissive && !textures.contains(m->tex_emissive))  textures.append(m->tex_emissive);
        if (m->tex_bumpmap && !textures.contains(m->tex_bumpmap))   textures.append(m->tex_bumpmap);
        if (m->tex_detail && !textures.contains(m->tex_detail))    textures.append(m->tex_detail);
    }
}


void SimModel::AddSurface(Surface* s)
{
    if (!s)
        return;

    s->model = this;
    surfaces.append(s);
}

Poly* SimModel::AddPolys(int nsurf, int nadd_polys, int nadd_verts)
{
    nverts = 0;
    npolys = 0;
    
    if (nsurf < 0 || nadd_polys <= 0 || nadd_verts <= 0)
        return nullptr;

    // Ensure surface exists:
    while (surfaces.size() <= nsurf)
    {
        Surface* s = new Surface;
        if (!s)
            return nullptr;

        s->model = this;
        s->SetName("surface");
        surfaces.append(s);
    }

    Surface* target = surfaces[nsurf];
    if (!target)
        return nullptr;

    // Ensure backing storage exists:
    if (!target->vertex_set)
        target->CreateVerts(0);

    if (!target->polys)
        target->CreatePolys(0);

    Poly* added = target->AddPolys(nadd_polys, nadd_verts);

    // Recompute aggregate counters:
    

    for (int i = 0; i < surfaces.size(); i++)
    {
        Surface* s = surfaces[i];
        if (!s) continue;

        nverts += s->GetNumVerts();
        npolys += s->GetNumPolys();
    }

    return added;
}

void SimModel::OptimizeMaterials()
{
    // Keep as-is for now (MAG material indices are meaningful).
}

void SimModel::ScaleBy(double factor)
{
    ListIter<Surface> iter = surfaces;
    while (++iter) {
        Surface* s = iter.value();
        if (s) s->ScaleBy(factor);
    }

    radius *= (float)factor;
    for (int i = 0; i < 6; i++)
        extents[i] *= (float)factor;
}

void SimModel::Normalize()
{
    ListIter<Surface> iter = surfaces;
    while (++iter) {
        Surface* s = iter.value();
        if (s) s->Normalize();
    }
}

void SimModel::SelectPolys(List<Poly>& out, Material* mtl)
{
    ListIter<Surface> iter = surfaces;
    while (++iter) {
        Surface* s = iter.value();
        if (s) s->SelectPolys(out, mtl);
    }
}

void SimModel::SelectPolys(List<Poly>& out, FVector loc)
{
    ListIter<Surface> iter = surfaces;
    while (++iter) {
        Surface* s = iter.value();
        if (s) s->SelectPolys(out, loc);
    }
}

void SimModel::ComputeTangents()
{
    ListIter<Surface> iter = surfaces;
    while (++iter) {
        Surface* s = iter.value();
        if (s) s->ComputeTangents();
    }
}

void SimModel::DeletePrivateData()
{
    ListIter<Surface> s_iter = surfaces;
    while (++s_iter) {
        Surface* s = s_iter.value();
        if (!s) continue;

        if (VideoPrivateData* vpd = s->GetVideoPrivateData()) {
            delete vpd;
            s->SetVideoPrivateData(nullptr);
        }

        ListIter<Segment> seg_iter = s->GetSegments();
        while (++seg_iter) {
            Segment* seg = seg_iter.value();
            if (!seg) continue;

            if (VideoPrivateData* svpd = seg->GetVideoPrivateData()) {
                delete svpd;
                seg->SetVideoPrivateData(nullptr);
            }
        }
    }
}

// +--------------------------------------------------------------------+
// Loading

bool SimModel::Load(ModelFile* mod_file, double scale)
{
    return mod_file ? mod_file->Load(this, scale) : false;
}

// +--------------------------------------------------------------------+
