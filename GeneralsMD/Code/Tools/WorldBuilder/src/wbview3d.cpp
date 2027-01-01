/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2025 Electronic Arts Inc.
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

// wbview3d.cpp : implementation file
//

#include "StdAfx.h"
#include "resource.h"
#include "wwmath.h"
#include "ww3d.h"
#include "scene.h"
#include "rendobj.h"
#include "camera.h"
#include "intersec.h"
#include "W3DDevice/GameClient/W3DAssetManager.h"
#include "W3DDevice/GameClient/Module/W3DModelDraw.h"
#include "W3DDevice/GameClient/Module/W3DTreeDraw.h"
#include "agg_def.h"
#include "part_ldr.h"
#include "hanim.h"
#include "dx8wrapper.h"
#include "dx8indexbuffer.h"
#include "dx8vertexbuffer.h"
#include "dx8renderer.h"
#include "dx8fvf.h"
#include "vertmaterial.h"
#include "font3d.h"
#include "render2d.h"
#include "rddesc.h"
#include "textdraw.h"
#include "rect.h"
#include "mesh.h"
#include "meshmdl.h"
#include "line3d.h"
#include "dynamesh.h"
#include "sphereobj.h"
#include "ringobj.h"
#include "surfaceclass.h"
#include "vector2i.h"
#include "bmp2d.h"
#include "decalsys.h"
#include "shattersystem.h"
#include "light.h"
#include "texproject.h"
#include "MapSettings.h"
#include "predlod.h"
#include "SelectMacrotexture.h"
#include "WorldBuilderView.h"
#include "WHeightMapEdit.h"
#include "WorldBuilderDoc.h"
#include "MainFrm.h"
#include "W3DDevice/GameClient/WorldHeightMap.h"
#include "W3DDevice/GameClient/W3DShaderManager.h"
#include "WBHeightMap.h"
#include "W3DDevice/GameClient/W3DScene.h"
#include "W3DDevice/Common/W3DConvert.h"
#include "W3DDevice/GameClient/W3DShadow.h"
#include "DrawObject.h"
#include "Common/MapObject.h"
#include "Common/GlobalData.h"
#include "ShadowOptions.h"
#include "WorldBuilder.h"
#include "wbview3d.h"
#include "Common/Debug.h"
#include "Common/FramePacer.h"
#include "Common/ThingFactory.h"
#include "GameClient/Water.h"
#include "Common/WellKnownKeys.h"
#include "Common/ThingTemplate.h"
#include "Common/Language.h"
#include "Common/FileSystem.h"
#include "Common/PlayerTemplate.h"
#include "GameLogic/PolygonTrigger.h"
#include "GameLogic/SidesList.h"
#include "GameLogic/TerrainLogic.h"
#include "GameClient/View.h"
#include "GlobalLightOptions.h"
#include "LayersList.h"
#include "ImpassableOptions.h"
#include "ShapeFillTool.h"
#include "ShapeFillOptions.h"
#include "GameClient/ParticleSys.h"
#include "WW3D2/sortingrenderer.h"
#include "W3DDevice/GameClient/W3DDisplay.h"
#include "GameClient/GameClient.h"
#include <map>
#include <set>
#include <vector>

#include <d3dx8.h>


// ----------------------------------------------------------------------------
// Misc. Forward Declarations
// ----------------------------------------------------------------------------
class SkeletonSceneClass;

// ----------------------------------------------------------------------------
// Constants:
// ----------------------------------------------------------------------------
#define MAX_LOADSTRING			100
#define WINDOW_WIDTH				640
#define WINDOW_HEIGHT				480
#define UPDATE_TIME					100  /* 10 frames a second */
#define MOUSE_WHEEL_FACTOR	32

// TheSuperHackers @feature Nemellud 09/08/2026 WorldBuilder: show map.ini particle effects
//
// The effects a map.ini hangs on an object (ParticleSysBone on a replaced Draw module) are
// invisible in the editor: WorldBuilder draws map objects as bare W3D models via
// MapObject::getRenderObj, never as game Drawables, so no Draw module is ever instantiated
// and no bone line is ever read. You had to launch the game to see whether a waterfall was
// in the right place.
//
// The particle machinery itself is already here - WorldBuilder.cpp inits a
// W3DParticleSystemManager, and ParticleSystemManager::init() loads Data\INI\ParticleSystem
// on its own, so every template the game knows is already loaded. Two things are missing:
// nothing advances the simulation, and nothing draws it. Drawing needs a RenderInfoClass,
// which only exists inside a render pass - the game gets one because RTS3DScene::
// Customized_Render calls DoParticles(rinfo), and WorldBuilder uses a plain
// SkeletonSceneClass that does not.
//
// So: a render object that does nothing but forward the rinfo it is handed. Put last in the
// overlay scene, it draws after the terrain and the objects, which is where particles belong.

extern void DoParticles(RenderInfoClass & rinfo);


class ParticlePreviewRenderObj : public RenderObjClass
{
public:
	virtual RenderObjClass* Clone() const override { return NEW_REF(ParticlePreviewRenderObj, ()); }
	virtual int  Class_ID() const override { return RenderObjClass::CLASSID_UNKNOWN; }
	virtual void Render(RenderInfoClass& rinfo) override
	{
		// Guarded, and not only to save work: running the particle pass unconditionally
		// crashed the editor at startup (exit code 0xC0000409) the moment the first frame
		// was drawn, before any effect existed. The game sets up render state around this
		// pass that WorldBuilder does not, so it must stay off unless asked for.
		if (!WbView3d::getShowEffects()) return;
		if (TheParticleSystemManager == nullptr) return;
		// doParticles reads TheTerrainRenderObject->getMaximumVisibleBox and TheGlobalData;
		// in the editor the terrain object only exists once a map is open.
		if (TheTerrainRenderObject == nullptr) return;
		static Bool loggedOnce = false;
		TheParticleSystemManager->queueParticleRender();
		DoParticles(rinfo);
		// The game pairs these two (RTS3DScene::Customized_Render): DoParticles queues the
		// sprites into the sorting renderer, and only the flush writes them out with the
		// blend state their shader asked for. Without it the alpha never lands and every
		// particle shows the square edge of its own quad.
		SortingRendererClass::Flush();
		static Bool r2 = false;
	}
	// Never cull this away: the particles it draws are anywhere on the map, and their extent
	// has nothing to do with where this object happens to sit.
	virtual void Get_Obj_Space_Bounding_Sphere(SphereClass& sphere) const override
	{
		sphere.Init(Vector3(0, 0, 0), 100000.0f);
	}
	virtual void Get_Obj_Space_Bounding_Box(AABoxClass& box) const override
	{
		box.Init(Vector3(0, 0, 0), Vector3(100000.0f, 100000.0f, 100000.0f));
	}
};

// Starts off and is switched on when a map is applied, not at construction. Effects need
// terrain to sit on, and the particle pass wants a render path that only exists once a map
// is open - running it before that crashed the editor on its first frame.
Bool WbView3d::m_showEffects = false;

// What the user last asked for, which is a different question from what is running now.
// On, because a map's effects are part of what it looks like; someone who turns them off
// keeps them off across maps for the rest of the session.
Bool WbView3d::m_effectsWanted = true;

// TheSuperHackers @feature Nemellud 09/08/2026 WorldBuilder: map.ini effect preview
//
// Turning the preview off has to stop the systems as well as the drawing, or the particles
// already in flight hang in the air for as long as their lifetime says. Rebuilding them on
// the way back in is cheap - they are emitters, not state worth keeping.
void WbView3d::setShowEffects(Bool s)
{
	m_effectsWanted = s;                 // an explicit choice outlives the map it was made on
	if (m_showEffects == s) return;
	m_showEffects = s;
	if (TheParticleSystemManager == nullptr) return;
	if (s) startMapIniEffects();
	else   TheParticleSystemManager->reset();
	CWorldBuilderDoc* pDoc = CWorldBuilderDoc::GetActiveDoc();
	if (pDoc) pDoc->updateAllViews();
}

// Read the map.ini next to the open map and start every particle system it hangs on an
// object, at the position of each such object on the map.
//
// Deliberately a hand-rolled scan rather than the INI parser. Feeding these blocks to INI
// would install real Object overrides in the editor's template store, which is exactly what
// applyMapIni refuses to do (see MAPINI_PREVIEW_BLOCKS in WorldBuilderDoc.cpp): the object
// palette is cached and published over the REST API, and it must keep describing the game's
// objects, not this map's dressing. Here nothing is registered - the names are read and used
// to spawn emitters, and the store never hears about it.
//
// Only ParticleSysBone is read. The bone itself is ignored: these effect objects carry
// Model = NONE, so there is no skeleton to look a bone up in, and the object's own position
// is the only anchor there is.
static void collectEffectObjects(const char* iniPath,
                                 std::map<AsciiString, std::vector<AsciiString> >& out)
{
	FILE* f = fopen(iniPath, "rt");
	if (f == nullptr) return;

	char line[1028];                       // INI_MAX_CHARS_PER_LINE
	AsciiString currentObject;
	while (fgets(line, sizeof(line), f) != nullptr) {
		char* p = line;
		while (*p == ' ' || *p == '\t') p++;
		if (*p == ';' || *p == '\0') continue;

		char word[256] = "", rest[512] = "";
		if (sscanf(p, "%255s %511[^\r\n]", word, rest) < 1) continue;

		if (stricmp(word, "Object") == 0) {
			char name[256] = "";
			if (sscanf(rest, "%255s", name) == 1) currentObject = name;
			continue;
		}
		if (stricmp(word, "End") == 0) continue;   // blocks nest; only Object..ParticleSysBone matters
		if (currentObject.isEmpty()) continue;

		if (stricmp(word, "ParticleSysBone") == 0) {
			// "ParticleSysBone = <bone> <system>". The '=' is optional in this format and
			// the maps in the wild use it, so skip it rather than counting it as the bone -
			// doing that reads the bone as the system name and finds no template at all.
			const char* v = rest;
			while (*v == ' ' || *v == '\t') v++;
			if (*v == '=') { v++; while (*v == ' ' || *v == '\t') v++; }

			char bone[256] = "", sys[256] = "";
			if (sscanf(v, "%255s %255s", bone, sys) == 2 && stricmp(sys, "NONE") != 0) {
				out[currentObject].push_back(AsciiString(sys));
			}
		}
	}
	fclose(f);
}


// The emitters started from map.ini, in the order the map objects were walked. Kept so a
// dragged or turned marker takes its effect with it: without this the systems held the
// transform they were born with, and moving the object moved a red marker away from an
// effect that stayed put - which reads as the marker not being connected to anything.
// Only IDs are stored, never MapObject pointers: those die whenever the user deletes one.
static std::vector<ParticleSystemID> s_fxSystems;

// Objects this map.ini turns into effect emitters. Kept apart from the running systems
// because it is needed even with the effect view switched off - it decides where their
// marker is drawn, and a marker you cannot see or click is worse than no marker at all.
static std::set<AsciiString> s_fxHosts;

// TheSuperHackers @feature Nemellud 09/08/2026 WorldBuilder: effect carrier markers on top
Bool WbView3d::isEffectCarrier(const AsciiString& name)
{
	return s_fxHosts.find(name) != s_fxHosts.end();
}

static void rememberEffectHosts(const std::map<AsciiString, std::vector<AsciiString> >& effects)
{
	s_fxHosts.clear();
	for (std::map<AsciiString, std::vector<AsciiString> >::const_iterator it = effects.begin();
	     it != effects.end(); ++it) {
		s_fxHosts.insert(it->first);
	}
}

// ----------------------------------------------------------------------------
/** Re-read which objects this map turns into emitters, without starting anything.
 *
 * Separate from startMapIniEffects because the marker position depends on this and the
 * markers are drawn whether or not the effect view is on.
 */
void WbView3d::refreshEffectHosts(const char* mapPath0)
{
	s_fxHosts.clear();
	CString mapPath;
	if (mapPath0 != nullptr && mapPath0[0] != 0) {
		mapPath = mapPath0;
	} else {
		CWorldBuilderDoc* pDoc = CWorldBuilderDoc::GetActiveDoc();
		if (pDoc == nullptr) return;
		mapPath = pDoc->GetPathName();
	}
	if (mapPath.IsEmpty()) return;
	Int slash = mapPath.ReverseFind('\\');
	if (slash < 0) return;

	std::map<AsciiString, std::vector<AsciiString> > effects;
	collectEffectObjects((LPCTSTR)(mapPath.Left(slash + 1) + "map.ini"), effects);
	rememberEffectHosts(effects);
}

// Position and heading in one matrix. Assembling it fresh each time is what makes it safe to
// reapply every frame; the rotate helpers on ParticleSystem compose instead of replace.
static Matrix3D fxTransform(const Coord3D& loc, Real angle)
{
	Matrix3D m(true);
	m.Rotate_Z(angle);
	m.Set_Translation(Vector3(loc.x, loc.y, loc.z));
	return m;
}

void WbView3d::startMapIniEffects(const char* mapPath0)
{
	if (TheParticleSystemManager == nullptr) return;
	TheParticleSystemManager->reset();
	s_fxSystems.clear();

	// The caller may know the path when the document does not. Opening a map runs this from
	// applyMapIni, before GetPathName() has been set, so asking the document there gave an
	// empty string and started nothing: the view said the effects were on and the map stayed
	// still until you toggled it off and on again.
	CString mapPath;
	if (mapPath0 != nullptr && mapPath0[0] != 0) {
		mapPath = mapPath0;
	} else {
		CWorldBuilderDoc* pDoc = CWorldBuilderDoc::GetActiveDoc();
		if (pDoc == nullptr) return;
		mapPath = pDoc->GetPathName();
	}
	if (mapPath.IsEmpty()) return;

	Int slash = mapPath.ReverseFind('\\');
	if (slash < 0) return;
	CString iniPath = mapPath.Left(slash + 1) + "map.ini";

	std::map<AsciiString, std::vector<AsciiString> > effects;
	collectEffectObjects((LPCTSTR)iniPath, effects);
	rememberEffectHosts(effects);
	if (effects.empty()) return;

	Int started = 0, missing = 0;
	for (MapObject* pObj = MapObject::getFirstMapObject(); pObj != nullptr; pObj = pObj->getNext()) {
		std::map<AsciiString, std::vector<AsciiString> >::const_iterator it =
			effects.find(pObj->getName());
		if (it == effects.end()) continue;

		for (size_t i = 0; i < it->second.size(); i++) {
			const ParticleSystemTemplate* tmpl = TheParticleSystemManager->findTemplate(it->second[i]);
			if (tmpl == nullptr) {                    // a system this map names but the game does not have
				missing++;
				continue;
			}
			// nieuwe build kost. Leeg of afwezig = alles.
			ParticleSystem* sys = TheParticleSystemManager->createParticleSystem(tmpl);
			if (sys == nullptr) continue;

			// A map object's stored z is an offset above the ground, not a world height. The
			// game adds the terrain height to it when it spawns the object
			// (GameLogic.cpp, "pos.z += TheTerrainLogic->getGroundHeight"), and matching that
			// exactly is the whole point: authors sink these carriers on purpose - Sakura
			// Forest's waterfall sits at -40 so its mist wells up out of the river - and an
			// emitter placed anywhere else shows the map maker something the player will not
			// see. Taking the stored z as an absolute world height, which is what this did at
			// first, put every effect on a normal carrier 18 units under the terrain.
			Coord3D loc = *pObj->getLocation();
			if (TheTerrainRenderObject != nullptr) {
				loc.z += TheTerrainRenderObject->getHeightMapHeight(loc.x, loc.y, nullptr);
			}
			// And face the way the object faces. A bow wake or a drain pipe is directional:
			// the map author turned the carrier to aim the flow, and dropping that made the
			// river run the wrong way.
			//
			// Built as one transform rather than setPosition + rotateLocalTransformZ: the
			// rotate call multiplies into whatever is already there, so the same pair applied
			// again every frame - which syncMapIniEffects does - would spin the system.
			Matrix3D xform = fxTransform(loc, pObj->getAngle());
			sys->setLocalTransform(&xform);
			s_fxSystems.push_back(sys->getSystemID());
			started++;
		}
	}
}

// ----------------------------------------------------------------------------
/** Keep the running emitters on their markers, once per repaint.
 *
 * Dragging a marker or turning it has to move the effect with it, or the marker is not a
 * handle on anything - which is exactly how it looked. Walking the objects again each frame
 * is cheap at editor scale (a few hundred objects) and avoids holding MapObject pointers
 * across frames, which would dangle the moment one is deleted.
 *
 * If the count no longer lines up - an object added or removed - restart rather than guess
 * which emitter belongs to what. That costs one visible reset, and only when the map changed
 * shape.
 */
void WbView3d::syncMapIniEffects(void)
{
	if (TheParticleSystemManager == nullptr || s_fxSystems.empty()) return;

	CWorldBuilderDoc* pDoc = CWorldBuilderDoc::GetActiveDoc();
	if (pDoc == nullptr) return;
	CString mapPath = pDoc->GetPathName();
	if (mapPath.IsEmpty()) return;
	Int slash = mapPath.ReverseFind('\\');
	if (slash < 0) return;
	CString iniPath = mapPath.Left(slash + 1) + "map.ini";

	std::map<AsciiString, std::vector<AsciiString> > effects;
	collectEffectObjects((LPCTSTR)iniPath, effects);
	if (effects.empty()) return;

	size_t idx = 0;
	for (MapObject* pObj = MapObject::getFirstMapObject(); pObj != nullptr; pObj = pObj->getNext()) {
		std::map<AsciiString, std::vector<AsciiString> >::const_iterator it =
			effects.find(pObj->getName());
		if (it == effects.end()) continue;

		Coord3D loc = *pObj->getLocation();
		if (TheTerrainRenderObject != nullptr) {
			loc.z += TheTerrainRenderObject->getHeightMapHeight(loc.x, loc.y, nullptr);
		}

		for (size_t i = 0; i < it->second.size(); i++) {
			if (TheParticleSystemManager->findTemplate(it->second[i]) == nullptr) continue;
			if (idx >= s_fxSystems.size()) { startMapIniEffects(); return; }

			ParticleSystem* sys = TheParticleSystemManager->findParticleSystem(s_fxSystems[idx]);
			if (sys == nullptr) { startMapIniEffects(); return; }
			Matrix3D xform = fxTransform(loc, pObj->getAngle());
			sys->setLocalTransform(&xform);
			idx++;
		}
	}
	if (idx != s_fxSystems.size()) startMapIniEffects();
}

// ----------------------------------------------------------------------------
// TheSuperHackers @feature Nemellud 13/12/2026 WorldBuilder: fire and smoke on damaged buildings
//
// In the game a damaged building burns and smokes because ActiveBody::updateBodyParticleSystems
// hangs particle systems on bones of its current model named FireS01, FireS02 ... (also FireM,
// FireL, SmokeS, SmokeM, SmokeL), at most AutoFireParticleSmallMax and so on per group, with the
// templates GameData.ini names. That is game logic, which the editor does not run, so a pub at 9%
// stood here as a cold shell while in the game its roof was on fire. This applies the same rule
// to the models the view draws.
//
// Which bones: ActiveBody::createParticleSystems draws a random index in [0, max - i - 1] among
// the bones not used yet, which always lands on the first max bones of the series, only in a
// different order. So the first max bones it is.
//
// No MapObject pointers are kept (they die when the user deletes one). The render objects the
// systems sit on are kept, but only read after the walk below has seen each of them drawn now.

namespace
{
	enum { DAMAGE_FX_GROUPS = 6, DAMAGE_FX_MAX_BONES = 16 };   // 16 = MAX_BONES in createParticleSystems

	struct DamageFxEntry
	{
		RenderObjClass* robj;
		Int bone;
		ParticleSystemID id;
		AsciiString system;
	};

	struct DamageFxBones
	{
		std::vector<Int> bones[DAMAGE_FX_GROUPS];
		Bool any;
	};

	std::vector<DamageFxEntry> s_damageFx;
	std::vector<RenderObjClass*> s_damageFxOwners;             // drawn objects the list was built for
	std::map<AsciiString, DamageFxBones> s_damageFxBones;      // per model: same model, same skeleton

	void damageFxGroup(Int g, AsciiString& prefix, AsciiString& system, Int& max)
	{
		const GlobalData* d = TheGlobalData;
		switch (g) {
			case 0: prefix = d->m_autoFireParticleSmallPrefix;   system = d->m_autoFireParticleSmallSystem;   max = d->m_autoFireParticleSmallMax;   break;
			case 1: prefix = d->m_autoFireParticleMediumPrefix;  system = d->m_autoFireParticleMediumSystem;  max = d->m_autoFireParticleMediumMax;  break;
			case 2: prefix = d->m_autoFireParticleLargePrefix;   system = d->m_autoFireParticleLargeSystem;   max = d->m_autoFireParticleLargeMax;   break;
			case 3: prefix = d->m_autoSmokeParticleSmallPrefix;  system = d->m_autoSmokeParticleSmallSystem;  max = d->m_autoSmokeParticleSmallMax;  break;
			case 4: prefix = d->m_autoSmokeParticleMediumPrefix; system = d->m_autoSmokeParticleMediumSystem; max = d->m_autoSmokeParticleMediumMax; break;
			default: prefix = d->m_autoSmokeParticleLargePrefix; system = d->m_autoSmokeParticleLargeSystem;  max = d->m_autoSmokeParticleLargeMax;  break;
		}
	}

	// The bones of each group, numbered from 01 and stopping at the first one missing, as
	// W3DModelDraw::getPristineBonePositionsForConditionState looks them up.
	const DamageFxBones& damageFxBonesOf(RenderObjClass* robj)
	{
		AsciiString model(robj->Get_Name());
		std::map<AsciiString, DamageFxBones>::iterator it = s_damageFxBones.find(model);
		if (it != s_damageFxBones.end()) return it->second;

		DamageFxBones b;
		b.any = false;
		for (Int g = 0; g < DAMAGE_FX_GROUPS; g++) {
			AsciiString prefix, system;
			Int max = 0;
			damageFxGroup(g, prefix, system, max);
			if (prefix.isEmpty()) continue;
			for (Int i = 1; i <= 99 && (Int)b.bones[g].size() < DAMAGE_FX_MAX_BONES; i++) {
				char name[256];
				snprintf(name, sizeof(name), "%s%02d", prefix.str(), i);
				Int idx = robj->Get_Bone_Index(name);   // 0 = not found (bone 0 is the root)
				if (idx <= 0) break;
				b.bones[g].push_back(idx);
			}
			if (!b.bones[g].empty()) b.any = true;
		}
		return s_damageFxBones[model] = b;
	}

	void stopDamageEffects()
	{
		for (size_t i = 0; i < s_damageFx.size(); i++) {
			ParticleSystem* sys = TheParticleSystemManager->findParticleSystem(s_damageFx[i].id);
			if (sys != nullptr) sys->destroy();
		}
		s_damageFx.clear();
		s_damageFxOwners.clear();
	}
}

void WbView3d::syncDamageEffects(void)
{
	if (TheParticleSystemManager == nullptr || TheGlobalData == nullptr) return;

	std::vector<RenderObjClass*> owners;
	for (MapObject* pObj = MapObject::getFirstMapObject(); pObj != nullptr; pObj = pObj->getNext()) {
		RenderObjClass* robj = pObj->getRenderObj();
		if (robj == nullptr || robj->Get_Name() == nullptr) continue;
		if (damageFxBonesOf(robj).any) owners.push_back(robj);
	}

	// Start over when another set of models is drawn (an object placed, removed, damaged or
	// repaired), or when something else cleared the systems (a map.ini effects restart resets
	// the whole manager).
	Bool rebuild = (owners != s_damageFxOwners);
	for (size_t i = 0; !rebuild && i < s_damageFx.size(); i++) {
		if (TheParticleSystemManager->findParticleSystem(s_damageFx[i].id) == nullptr) rebuild = true;
	}
	if (rebuild) {
		stopDamageEffects();
		for (size_t o = 0; o < owners.size(); o++) {
			const DamageFxBones& b = damageFxBonesOf(owners[o]);
			for (Int g = 0; g < DAMAGE_FX_GROUPS; g++) {
				AsciiString prefix, system;
				Int max = 0;
				damageFxGroup(g, prefix, system, max);
				const ParticleSystemTemplate* tmpl = TheParticleSystemManager->findTemplate(system);
				if (tmpl == nullptr) continue;
				for (Int i = 0; i < max && i < (Int)b.bones[g].size(); i++) {
					ParticleSystem* sys = TheParticleSystemManager->createParticleSystem(tmpl);
					if (sys == nullptr) continue;
					DamageFxEntry e;
					e.robj = owners[o];
					e.bone = b.bones[g][i];
					e.id = sys->getSystemID();
					e.system = system;
					s_damageFx.push_back(e);
				}
			}
		}
		s_damageFxOwners = owners;
	}

	// Every frame: on the bone, facing the way the building faces (the game attaches the system
	// to the object at the bone's position), so a dragged or turned building takes its fire along.
	for (size_t i = 0; i < s_damageFx.size(); i++) {
		ParticleSystem* sys = TheParticleSystemManager->findParticleSystem(s_damageFx[i].id);
		if (sys == nullptr) continue;
		Matrix3D xform = s_damageFx[i].robj->Get_Transform();
		xform.Set_Translation(s_damageFx[i].robj->Get_Bone_Transform(s_damageFx[i].bone).Get_Translation());
		sys->setLocalTransform(&xform);
	}
}

Int WbView3d::damageEffectsOf(MapObject* pObj, char* buf, Int len)
{
	if (len > 0) buf[0] = 0;
	RenderObjClass* robj = pObj ? pObj->getRenderObj() : nullptr;
	if (robj == nullptr || len <= 0) return 0;
	Int n = 0, used = 0;
	for (size_t i = 0; i < s_damageFx.size(); i++) {
		if (s_damageFx[i].robj != robj) continue;
		if (TheParticleSystemManager == nullptr || TheParticleSystemManager->findParticleSystem(s_damageFx[i].id) == nullptr) continue;
		Int w = _snprintf(buf + used, len - used, "%s\"%s\"", n ? "," : "", s_damageFx[i].system.str());
		if (w < 0 || used + w >= len) break;
		used += w;
		n++;
	}
	return n;
}

// ----------------------------------------------------------------------------
// Global Variables:
// ----------------------------------------------------------------------------

// ----------------------------------------------------------------------------
// Static Functions
// ----------------------------------------------------------------------------

static void		WWDebug_Message_Callback(DebugType type, const char * message);
static void		WWAssert_Callback(const char * message);
static void		Debug_Refs();

// ----------------------------------------------------------------------------
static void WWDebug_Message_Callback(DebugType type, const char * message)
{
#ifdef RTS_DEBUG
	::OutputDebugString(message);
	::OutputDebugString("\n");
#endif
}

// ----------------------------------------------------------------------------
static void WWAssert_Callback(const char * message)
{
#ifdef RTS_DEBUG
	::OutputDebugString(message);
	::OutputDebugString("\n");
	::DebugBreak();
#endif
}


// The W3DShadowManager accesses TheTacticalView, so we have to create
// a stub class & object in Worldbuilder for it to access.
class PlaceholderView : public View
{
protected:
	Int m_width, m_height;																			///< Dimensions of the view
	Int m_originX, m_originY;																		///< Location of top/left view corner

protected:
	virtual View *prependViewToList( View *list ) override {return nullptr;};		///< Prepend this view to the given list, return the new list
	virtual View *getNextView() override { return nullptr; }				///< Return next view in the set
public:

	virtual void init() override {};

	virtual UnsignedInt getID() override { return 1; }

	virtual Drawable *pickDrawable( const ICoord2D *screen, Bool forceAttack, PickType pickType ) override {return nullptr;};			///< pick drawable given the screen pixel coords

	/// all drawables in the 2D screen region will call the 'callback'
	virtual Int iterateDrawablesInRegion( IRegion2D *screenRegion,
																				Bool (*callback)( Drawable *draw, void *userData ),
																				void *userData ) override {return 0;};
  virtual WorldToScreenReturn worldToScreenTriReturn( const Coord3D *w, ICoord2D *s ) override { return WTS_INVALID; };	///< Transform world coordinate "w" into screen coordinate "s"
	virtual void screenToTerrain( const ICoord2D *screen, Coord3D *world ) override {};  ///< transform screen coord to a point on the 3D terrain
	virtual void screenToWorldAtZ( const ICoord2D *s, Coord3D *w, Real z ) override {};  ///< transform screen point to world point at the specified world Z value
	virtual void getScreenCornerWorldPointsAtZ( Coord3D *topLeft, Coord3D *topRight,
																							Coord3D *bottomRight, Coord3D *bottomLeft,
																							Real z ) override {};

	virtual void drawView() override {};															///< Render the world visible in this view.
	virtual void updateView() override {};															///< Render the world visible in this view.
	virtual void stepView() override {}; ///< Update view for every fixed time step

	virtual void setZoomLimited( Bool limit ) override {}			///< limit the zoom height
	virtual Bool isZoomLimited() const override { return TRUE; }							///< get status of zoom limit

	virtual void setWidth( Int width ) override { m_width = width; }
	virtual Int getWidth() override { return m_width; }
	virtual void setHeight( Int height ) override { m_height = height; }
	virtual Int getHeight() override { return m_height; }
	virtual void setOrigin( Int x, Int y) override { m_originX=x; m_originY=y;}				///< Sets location of top-left view corner on display
	virtual void getOrigin( Int *x, Int *y) override { *x=m_originX; *y=m_originY;}			///< Return location of top-left view corner on display

	virtual void forceRedraw() override { }

	virtual Bool isDoingScriptedCamera() override { return false; }
	virtual void stopDoingScriptedCamera() override {}

	virtual void lookAt( const Coord3D *o ) override {};											///< Center the view on the given coordinate
	virtual void initHeightForMap() override {};												///<  Init the camera height for the map at the current position.
	virtual void scrollBy( Coord2D *delta ){};														///< Shift the view by the given delta
	virtual void moveCameraTo(const Coord3D *o, Int frames, Int shutter,
														Bool orient, Real easeIn, Real easeOut) override {lookAt(o);};
	virtual void moveCameraAlongWaypointPath(Waypoint *way, Int frames, Int shutter,
														Bool orient, Real easeIn, Real easeOut) override {};
	virtual Bool isCameraMovementFinished() override {return true;};
	virtual void resetCamera(const Coord3D *location, Int frames, Real easeIn, Real easeOut) override {}; ///< Move camera to location, and reset to default angle & zoom.
	virtual void rotateCamera(Real rotations, Int frames, Real easeIn, Real easeOut) override {}; ///< Rotate camera about current viewpoint.
	virtual void rotateCameraTowardObject(ObjectID id, Int milliseconds, Int holdMilliseconds, Real easeIn, Real easeOut) override {};	///< Rotate camera to face an object, and hold on it
	virtual void cameraModFinalZoom(Real finalZoom, Real easeIn, Real easeOut) override {};			 ///< Final zoom for current camera movement.
	virtual void cameraModRollingAverage(Int framesToAverage) override {}; ///< Number of frames to average movement for current camera movement.
	virtual void cameraModFinalTimeMultiplier(Int finalMultiplier) override {}; ///< Final time multiplier for current camera movement.
	virtual void cameraModFinalPitch(Real finalPitch, Real easeIn, Real easeOut) override {};		 ///< Final pitch for current camera movement.
	virtual void cameraModFreezeTime() override {}					///< Freezes time during the next camera movement.
	virtual void cameraModFreezeAngle() override {}					///< Freezes time during the next camera movement.
	virtual void cameraModLookToward(Coord3D *pLoc) override {}			///< Sets a look at point during camera movement.
	virtual void cameraModFinalLookToward(Coord3D *pLoc) override {}			///< Sets a look at point during camera movement.
	virtual void cameraModFinalMoveTo(Coord3D *pLoc) override { };			///< Sets a final move to.
	virtual Bool isTimeFrozen() override { return false;}					///< Freezes time during the next camera movement.
	virtual Int	 getTimeMultiplier() override {return 1;};				///< Get the time multiplier.
	virtual void setTimeMultiplier(Int multiple) override {}; ///< Set the time multiplier.
	virtual void setDefaultView(Real pitch, Real angle, Real maxHeight) override {};
	virtual void zoomCamera( Real finalZoom, Int milliseconds, Real easeIn, Real easeOut ) override {};
	virtual void pitchCamera( Real finalPitch, Int milliseconds, Real easeIn, Real easeOut ) override {};

	virtual void setAngle( Real angle ) override {};																///< Rotate the view around the up axis to the given angle
	virtual Real getAngle() override { return 0; }
	virtual void setPitch( Real angle ) override {};																	///< Rotate the view around the horizontal axis to the given angle
	virtual Real getPitch() override { return 0; }							///< Return current camera pitch
	virtual void setAngleToDefault() override {}											///< Set the view angle back to default
	virtual void setPitchToDefault() override {}											///< Set the view pitch back to default
	virtual void getPosition(Coord3D *pos) {}											///< Return camera position

	virtual Real getHeightAboveGround() override { return 1; }
	virtual void setHeightAboveGround(Real z) override { }
	virtual Real getZoom() override { return 1; }
	virtual void setZoom(Real z) override { }
	virtual void zoomIn() {  }																			///< Zoom in, closer to the ground, limit to min
	virtual void zoomOut() {  }																		///< Zoom out, farther away from the ground, limit to max
	virtual void setZoomToDefault() override { }														///< Set zoom to default value
	virtual Real getMaxZoom() { return 0.0f; }
	virtual void setOkToAdjustHeight( Bool val ) override { }						///< Set this to adjust camera height

	virtual Real getTerrainHeightAtPivot() override { return 0.0f; }
	virtual Real getCurrentHeightAboveGround() override { return 0.0f; }

	virtual void getLocation ( ViewLocation *location ) override {};								///< write the view's current location in to the view location object
	virtual void setLocation ( const ViewLocation *location ) override {};								///< set the view's current location from to the view location object

	virtual ObjectID getCameraLock() const override { return INVALID_ID; }
	virtual void setCameraLock(ObjectID id) override {  }
	virtual void snapToCameraLock() override {  }
	virtual void setSnapMode( CameraLockType lockType, Real lockDist ) override {  }

	virtual Drawable *getCameraLockDrawable() const override { return nullptr; }
	virtual void setCameraLockDrawable(Drawable *drawable) override { }

	virtual void setMouseLock( Bool mouseLocked ) override {}					///< lock/unlock the mouse input to the tactical view
	virtual Bool isMouseLocked() override { return FALSE; }			///< is the mouse input locked to the tactical view?

	virtual void setFieldOfView( Real angle ) override {};							///< Set the horizontal field of view angle
	virtual Real getFieldOfView() override {return 0;};										///< Get the horizontal field of view angle

	virtual Bool setViewFilterMode(enum FilterModes) override {return FALSE;}	///<stub
	virtual void setViewFilterPos(const Coord3D *pos) override {};	///<stub
	virtual void setFadeParameters(Int fadeFrames, Int direction) override {};	///<stub
	virtual void set3DWireFrameMode(Bool enable) override { }; ///<stub
	virtual Bool setViewFilter(		enum FilterTypes m_viewFilterMode) override { return FALSE;}	///<stub
	virtual enum FilterModes	 getViewFilterMode() override {return (enum FilterModes)0;}			///< Turns on viewport special effect (black & white mode)
	virtual enum FilterTypes	 getViewFilterType() override {return (enum FilterTypes)0;}			///< Turns on viewport special effect (black & white mode)

	virtual void shake( const Coord3D *epicenter, CameraShakeType shakeType ) override {};

	virtual Real getFXPitch() const override { return 1.0f; }
	virtual void forceCameraAreaConstraintRecalc() override { }
	virtual void rotateCameraTowardPosition(const Coord3D *pLoc, Int milliseconds, Real easeIn, Real easeOut, Bool reverseRotation) override {};	///< Rotate camera to face an object, and hold on it

	virtual void setGuardBandBias( const Coord2D *gb ) override {};

};

PlaceholderView bogusTacticalView;



// ----------------------------------------------------------------------------
// Customized scene for worldbuilder preview window.
// ----------------------------------------------------------------------------

class SkeletonSceneClass : public RTS3DScene
{
public:
	SkeletonSceneClass() : m_testPass(nullptr) { }
	virtual ~SkeletonSceneClass() override { REF_PTR_RELEASE(m_testPass); }

	void					Set_Material_Pass(MaterialPassClass * pass)	{ REF_PTR_SET(m_testPass, pass); }
	virtual void Remove_Render_Object(RenderObjClass * obj) override;

	Bool safeContains(RenderObjClass *obj);

protected:
	MaterialPassClass *m_testPass;
};


Bool SkeletonSceneClass::safeContains(RenderObjClass *obj)
{
	Bool found = false;
	SceneIterator *sceneIter = Create_Iterator();
	sceneIter->First();
	while(!sceneIter->Is_Done()) {
		if (obj==sceneIter->Current_Item()) {
			found = true;
			break;
		}
		sceneIter->Next();
	}
	Destroy_Iterator(sceneIter);
	return found;
}

// ----------------------------------------------------------------------------

void SkeletonSceneClass::Remove_Render_Object(RenderObjClass * obj)
{
	if (RenderList.Contains(obj)) {
		RenderObjClass *refPtr = nullptr;
		REF_PTR_SET(refPtr, obj); // ref it, as when it gets removed from the scene, may get deleted otherwise.
		RTS3DScene::Remove_Render_Object(obj);
		REF_PTR_RELEASE(refPtr);
	}
}


void WbView3d::setObjTracking(MapObject *pMapObj,  Coord3D pos, Real angle, Bool show)
{
	m_showObjToolTrackingObj = show;
	if (!show) return;
	Real scale;
	AsciiString modelName = getModelNameAndScale(pMapObj, &scale, BODY_PRISTINE);
	if (modelName != m_objectToolTrackingModelName) {
		m_objectToolTrackingModelName = modelName;
		REF_PTR_RELEASE(m_objectToolTrackingObj);
		m_objectToolTrackingObj = m_assetManager->Create_Render_Obj( modelName.str(), scale, 0);
	}
	if (m_objectToolTrackingObj == nullptr) {
		return;
	}
	pos.z += m_heightMapRenderObj->getHeightMapHeight(pos.x, pos.y, nullptr);
	Matrix3D renderObjPos(true);	// init to identity
	renderObjPos.Translate(pos.x, pos.y, pos.z);
	renderObjPos.Rotate_Z(angle);
	m_objectToolTrackingObj->Set_Transform( renderObjPos );
}

// ----------------------------------------------------------------------------
// WbView3d
// ----------------------------------------------------------------------------

// ----------------------------------------------------------------------------
IMPLEMENT_DYNCREATE(WbView3d, WbView)

// TheSuperHackers @feature Nemellud 25/05/2026 EmbeddedMode: direct view access bypassing MDI state
WbView3d* WbView3d::s_instance = nullptr;

// ----------------------------------------------------------------------------
WbView3d::WbView3d() :
	m_assetManager(nullptr),
	m_scene(nullptr),
	m_overlayScene(nullptr),
	m_transparentObjectsScene(nullptr),
	m_baseBuildScene(nullptr),
	m_objectToolTrackingObj(nullptr),
	m_showObjToolTrackingObj(false),
	m_camera(nullptr),
	m_heightMapRenderObj(nullptr),
	m_mouseWheelOffset(0),
	m_actualWinSize(0, 0),
	m_cameraAngle(0.0),
	m_FXPitch(1.0f),
	m_actualHeightAboveGround(0.0f),
	m_doPitch(false),
	m_theta(0.0),
	m_time(0),
	m_updateCount(0),
	m_lightSignature(0),
	m_needToLoadRoads(0),
	m_shoreLineKey(0),
	m_timer(0),
	m_drawObject(nullptr),
	m_particleRenderObj(nullptr),
	m_layer(nullptr),
	m_buildLayer(nullptr),
	m_intersector(nullptr),
	m_showEntireMap(false),
	m_partialMapSize(129),
	m_showWireframe(false),
	m_projection(false),
	m_showShadows(false),
	m_firstPaint(true),
	m_groundLevel(10),
	m_curTrackingZ(10),
	m_ww3dInited(false),
	m_showLayersList(false),
	m_showMapBoundaries(false),
	m_showBoundingBoxes(false),
	m_showSightRanges(false),
	m_showWeaponRanges(false),
	m_highlightTestArt(false),
	m_showLetterbox(false),
  m_showSoundCircles(false)
{
	TheTacticalView = &bogusTacticalView;
	m_actualWinSize.x = ::AfxGetApp()->GetProfileInt(MAIN_FRAME_SECTION, "Width", THREE_D_VIEW_WIDTH);
	m_actualWinSize.y = ::AfxGetApp()->GetProfileInt(MAIN_FRAME_SECTION, "Height", THREE_D_VIEW_HEIGHT);
	m_cameraOffset.x = m_cameraOffset.y = m_cameraOffset.z = 1;

	for (Int i=0; i<MAX_GLOBAL_LIGHTS; i++)
	{
		m_globalLight[i] = NEW_REF( LightClass, (LightClass::DIRECTIONAL) );
		m_lightFeedbackMesh[i]=nullptr;
	}

	m_showWireframe = (::AfxGetApp()->GetProfileInt(MAIN_FRAME_SECTION, "ShowWireframe", 0) != 0);
	// TheSuperHackers @fix Nemellud 06/06/2026 EmbeddedMode: always show entire map on init — partial modes visible via View menu but not persisted.
	m_showEntireMap = true;
	(void)(::AfxGetApp()->GetProfileInt(MAIN_FRAME_SECTION, "ShowEntireMap", 1)); // kept for compat but value ignored
	m_projection = (::AfxGetApp()->GetProfileInt(MAIN_FRAME_SECTION, "ShowTopDownView", 0) != 0);
	// TheSuperHackers @feature Nemellud 25/05/2026 EmbeddedMode: always start in top-down
	if (CWorldBuilderApp::IsEmbedded()) m_projection = true;
	m_showShadows = (::AfxGetApp()->GetProfileInt(MAIN_FRAME_SECTION, "ShowShadows", 1) != 0);
	TheWritableGlobalData->m_useShadowDecals = m_showShadows;
	TheWritableGlobalData->m_useShadowVolumes = m_showShadows;
	TheWritableGlobalData->m_showSoftWaterEdge = (::AfxGetApp()->GetProfileInt(MAIN_FRAME_SECTION, "ShowSoftWater", 1) != 0);
	TheWritableGlobalData->m_use3WayTerrainBlends = (::AfxGetApp()->GetProfileInt(MAIN_FRAME_SECTION, "ShowExtraBlends", 1) > 1 ? 2 : 1);
	setShowModels(::AfxGetApp()->GetProfileInt(MAIN_FRAME_SECTION, "ShowModels", 1) != 0);
	setShowBoundingBoxes(::AfxGetApp()->GetProfileInt(MAIN_FRAME_SECTION, "ShowBoundingBoxes", 0) != 0);
	setShowSightRanges(::AfxGetApp()->GetProfileInt(MAIN_FRAME_SECTION, "ShowSightRanges", 0) != 0);
	setShowWeaponRanges(::AfxGetApp()->GetProfileInt(MAIN_FRAME_SECTION, "ShowWeaponRanges", 0) != 0);
	setShowGarrisoned(::AfxGetApp()->GetProfileInt(MAIN_FRAME_SECTION, "ShowGarrisoned", 0) != 0);
	setHighlightTestArt(::AfxGetApp()->GetProfileInt(MAIN_FRAME_SECTION, "HighlightTestArt", 0) != 0);
	setShowLetterbox(::AfxGetApp()->GetProfileInt(MAIN_FRAME_SECTION, "ShowLetterbox", 0) != 0);
	s_instance = this;
}

// ----------------------------------------------------------------------------
WbView3d::~WbView3d()
{
	if (s_instance == this) s_instance = nullptr;
	for (Int i=0; i<MAX_GLOBAL_LIGHTS; i++)
	{
		if (m_lightFeedbackMesh[i] != nullptr)
		{	m_lightFeedbackMesh[i]->Remove();
			REF_PTR_RELEASE(m_lightFeedbackMesh[i]);
		}
	}
	REF_PTR_RELEASE(m_drawObject) ;
	REF_PTR_RELEASE(m_heightMapRenderObj);
	W3DShaderManager::shutdown();
	shutdownWW3D();
}
// ----------------------------------------------------------------------------
void WbView3d::shutdownWW3D()
{
	delete m_intersector;
	m_intersector = nullptr;

	delete m_layer;
	m_layer = nullptr;

	delete m_buildLayer;
	m_buildLayer = nullptr;

	if (m3DFont) {
		m3DFont->Release();
		m3DFont = nullptr;
	}
	if (m_ww3dInited) {
		m_lightList.Reset_List();

		if (m_assetManager) {
			PredictiveLODOptimizerClass::Free();	/// @todo: where does this need to be done?
			m_assetManager->Free_Assets();
			delete m_assetManager;
			m_assetManager = nullptr;
		}

		if (TheW3DShadowManager)
		{
			TheW3DShadowManager->removeAllShadows();
			delete TheW3DShadowManager;
			TheW3DShadowManager=nullptr;
		}
		REF_PTR_RELEASE(m_transparentObjectsScene);
		REF_PTR_RELEASE(m_overlayScene);
		REF_PTR_RELEASE(m_baseBuildScene);
		REF_PTR_RELEASE(m_objectToolTrackingObj);
		REF_PTR_RELEASE(m_scene);
		REF_PTR_RELEASE(m_camera);
		REF_PTR_RELEASE(m_heightMapRenderObj);
		REF_PTR_RELEASE(m_drawObject);
		for (Int i=0; i<MAX_GLOBAL_LIGHTS; i++)
			REF_PTR_RELEASE(m_globalLight[i]);
		WW3D::Shutdown();

		WWMath::Shutdown();
	}
	m_ww3dInited = false;
}

//=============================================================================
// WbView3d::ReleaseResources
//=============================================================================
/** Releases all w3d assets, to prepare for Reset device call. */
//=============================================================================
void WbView3d::ReleaseResources()
{
	if (TheTerrainRenderObject) {
		TheTerrainRenderObject->ReleaseResources();
	}
	if (m3DFont) {
		m3DFont->Release();
	}
	m3DFont = nullptr;
	if (m_drawObject) {
		m_drawObject->freeMapResources();
	}
}

//=============================================================================
// WbView3d::ReAcquireResources
//=============================================================================
/** Reallocates all W3D assets after a reset.. */
//=============================================================================
void WbView3d::ReAcquireResources()
{
	if (TheTerrainRenderObject) {
		TheTerrainRenderObject->ReAcquireResources();
		TheTerrainRenderObject->loadRoadsAndBridges(nullptr,FALSE);
		TheTerrainRenderObject->worldBuilderUpdateBridgeTowers( m_assetManager, m_scene );
	}
	m_drawObject->initData();
	IDirect3DDevice8* pDev = DX8Wrapper::_Get_D3D_Device8();
	if (pDev) {

//		CDC* pDC = GetDC();
		LOGFONT logFont;
		logFont.lfHeight = 20;
		logFont.lfWidth = 0;
		logFont.lfEscapement = 0;
		logFont.lfOrientation = 0;
		logFont.lfWeight = FW_REGULAR;
		logFont.lfItalic = FALSE;
		logFont.lfUnderline = FALSE;
		logFont.lfStrikeOut = FALSE;
		logFont.lfCharSet = ANSI_CHARSET;
		logFont.lfOutPrecision = OUT_DEFAULT_PRECIS;
		logFont.lfClipPrecision = CLIP_DEFAULT_PRECIS;
		logFont.lfQuality = DEFAULT_QUALITY;
		logFont.lfPitchAndFamily = DEFAULT_PITCH;
		strcpy(logFont.lfFaceName, "Arial");

		HFONT hFont = CreateFontIndirect(&logFont);
		if (hFont) {
			D3DXCreateFont(pDev, hFont, &m3DFont);
			DeleteObject(hFont);
		} else {
			m3DFont = nullptr;
		}

	} else {
		m3DFont = nullptr;
	}

}

// ----------------------------------------------------------------------------
void WbView3d::killTheTimer()
{
	if (m_timer != 0) {
		KillTimer(m_timer);
		m_timer = 0;
	}
}

// ----------------------------------------------------------------------------
void WbView3d::reset3dEngineDisplaySize(Int width, Int height)
{
	if (m_actualWinSize.x == width &&
		m_actualWinSize.y == height) {
		return;
	}
	bogusTacticalView.setWidth(width);
	bogusTacticalView.setHeight(height);
	bogusTacticalView.setOrigin(0,0);
	m_actualWinSize.x = width;
	m_actualWinSize.y = height;
	if (m_ww3dInited) {
		WW3D::Set_Device_Resolution(m_actualWinSize.x, m_actualWinSize.y, true);
	}
}

// ----------------------------------------------------------------------------
void WbView3d::initAssets()
{

	m_assetManager = new W3DAssetManager;
	m_assetManager->Register_Prototype_Loader(&_ParticleEmitterLoader );
	m_assetManager->Register_Prototype_Loader(&_AggregateLoader);
	m_assetManager->Set_WW3D_Load_On_Demand(true);

	// TheSuperHackers @feature Nemellud 09/08/2026 WorldBuilder: map.ini effect preview.
	//
	// The editor owns its asset manager and never creates a W3DDisplay, so the static
	// W3DDisplay::m_assetManager stays null. W3DParticleSystemManager::doParticles fetches
	// every particle's texture through exactly that static, so the first particle that
	// actually reached the screen took the editor down - which read as "particles crash
	// WorldBuilder" while the real answer was that nothing had told the particle renderer
	// where to load textures from.
	//
	// Point it at ours. Nothing else in the editor uses this static, and the game sets it
	// from its own display long before any particle exists.
	if (W3DDisplay::m_assetManager == nullptr) {
		W3DDisplay::m_assetManager = m_assetManager;
	}
}

// ----------------------------------------------------------------------------
#define TERRAIN_SAMPLE_SIZE 40.0f
static Real getHeightAroundPos(WBHeightMap *heightMap, Real x, Real y)
{
	Real terrainHeight = heightMap->getHeightMapHeight(x, y, nullptr);

	// find best approximation of max terrain height we can see
	Real terrainHeightMax = terrainHeight;
	terrainHeightMax = max(terrainHeightMax, heightMap->getHeightMapHeight(x+TERRAIN_SAMPLE_SIZE, y-TERRAIN_SAMPLE_SIZE, nullptr));
	terrainHeightMax = max(terrainHeightMax, heightMap->getHeightMapHeight(x-TERRAIN_SAMPLE_SIZE, y-TERRAIN_SAMPLE_SIZE, nullptr));
	terrainHeightMax = max(terrainHeightMax, heightMap->getHeightMapHeight(x+TERRAIN_SAMPLE_SIZE, y+TERRAIN_SAMPLE_SIZE, nullptr));
	terrainHeightMax = max(terrainHeightMax, heightMap->getHeightMapHeight(x-TERRAIN_SAMPLE_SIZE, y+TERRAIN_SAMPLE_SIZE, nullptr));

	return terrainHeightMax;
}

// ----------------------------------------------------------------------------
void WbView3d::setupCamera()
{
	Matrix3D camtransform(1);
	float zOffset = - m_mouseWheelOffset / 1200;
	Real zoom = 1.0f;
	if (zOffset != 0) {
		Real zPos = (m_cameraOffset.length()-m_groundLevel)/m_cameraOffset.length();
		Real zAbs = zOffset + zPos;
		if (zAbs<0) zAbs = -zAbs;
		if (zAbs<0.01) zAbs = 0.01f;
		//DEBUG_LOG(("zOffset = %.2f, zAbs = %.2f, zPos = %.2f", zOffset, zAbs, zPos));
		if (zOffset > 0) {
			zOffset *= zAbs;
		}	else if (zOffset < -0.3f) {
			zOffset = -0.15f + zOffset/2.0f;
		}
		if (zOffset < -0.6f) {
			zOffset = -0.3f + zOffset/2.0f;
		}
		//DEBUG_LOG(("zOffset = %.2f", zOffset));
		zoom = zAbs;
	}

/////////////////////////////////////////////////////////////////
	Vector3 sourcePos, targetPos;

	Real angle = m_cameraAngle;
	Real pitch = 0;
	Coord3D pos;
	pos.x = m_centerPt.X* MAP_XY_FACTOR;
	pos.y = m_centerPt.Y* MAP_XY_FACTOR;
	pos.z = m_centerPt.Z* MAP_XY_FACTOR;

	Real groundLevel = m_heightMapRenderObj?getHeightAroundPos(m_heightMapRenderObj, pos.x, pos.y) : 0;

	// set position of camera itself
	/*
	sourcePos.X = m_cameraOffset.x;
	sourcePos.Y = m_cameraOffset.y;
	sourcePos.Z = m_cameraOffset.z;
	*/
	sourcePos.X = m_cameraOffset.x * zoom;
	sourcePos.Y = m_cameraOffset.y * zoom;
	sourcePos.Z = m_cameraOffset.z * zoom;

	// camera looking at origin
	targetPos.X = 0;
	targetPos.Y = 0;
	targetPos.Z = 0;


	Real factor = 1.0 - (groundLevel/sourcePos.Z );

	// construct a matrix to rotate around the up vector by the given angle
	Matrix3D angleTransform( Vector3( 0.0f, 0.0f, 1.0f ), angle );

	// construct a matrix to rotate around the horizontal vector by the given angle
	Matrix3D pitchTransform( Vector3( 1.0f, 0.0f, 0.0f ), pitch );

	// rotate camera position (pitch, then angle)
#ifdef ALLOW_TEMPORARIES
	sourcePos = pitchTransform * sourcePos;
	sourcePos = angleTransform * sourcePos;
#else
	pitchTransform.mulVector3(sourcePos);
	angleTransform.mulVector3(sourcePos);
#endif
	//sourcePos *= factor+zOffset;
	sourcePos *= factor;

	// translate to current XY position
	sourcePos.X += pos.x;
	sourcePos.Y += pos.y;
	sourcePos.Z += pos.z+groundLevel;

	targetPos.X += pos.x;
	targetPos.Y += pos.y;
	targetPos.Z += pos.z+groundLevel;

	// do fxPitch adjustment
	Real height = sourcePos.Z - targetPos.Z;
	height *= m_FXPitch;
	targetPos.Z = sourcePos.Z - height;

	// Just for kicks, lets see how high we are above the ground
	m_actualHeightAboveGround = m_cameraOffset.z * zoom - groundLevel;
	m_cameraSource = sourcePos;
	m_cameraTarget = targetPos;
	/*
	DEBUG_LOG(("Camera: pos=(%g,%g) height=%g pitch=%g FXPitch=%g yaw=%g groundLevel=%g",
		targetPos.X, targetPos.Y,
		m_actualHeightAboveGround,
		pitch,
		m_FXPitch,
		angle, m_groundLevel));
		*/

	// build new camera transform
	camtransform.Make_Identity();
	if (factor < 0) { //WST 11/11/02. Fix camera flipping over when near the ground too early
		targetPos = sourcePos + (sourcePos-targetPos);
	}
	camtransform.Look_At( sourcePos, targetPos, 0 );
	/////////////////////////////////////////////////////////////
	targetPos.Z = 0;
	Real lookDistance = (targetPos-sourcePos).Length();
	Real nearZ, farZ;
	if (lookDistance < 300) lookDistance = 300;
	m_camera->Get_Clip_Planes(nearZ, farZ);
	m_camera->Set_Clip_Planes(lookDistance/200, lookDistance*3);

	if (m_heightMapRenderObj) {
		if (m_projection) {
			camtransform.Make_Identity();
			camtransform.Set_Translation(Vector3(targetPos.X, targetPos.Y, lookDistance));
			m_heightMapRenderObj->setFlattenHeights(true);
			//m_camera->Set_Projection_Type(CameraClass::ORTHO);
		} else {
			m_heightMapRenderObj->setFlattenHeights(false);
			//m_camera->Set_Projection_Type(CameraClass::PERSPECTIVE);
		}
	}
	m_camera->Set_Transform( camtransform );
	if (m_heightMapRenderObj) {
		m_heightMapRenderObj->setDrawEntireMap(m_showEntireMap);
	}
// not needed, handled in OnSize
//	m_camera->Set_Aspect_Ratio((float)m_actualWinSize.x/(float)m_actualWinSize.y);
}

// ----------------------------------------------------------------------------
// TheSuperHackers @bugfix Nemellud 31/12/2026 WorldBuilder: the yellow sample light is gone. It hung at
// (211, 363) on every map and lit the ground there, with no light on the map to explain it.
void WbView3d::init3dScene()
{
	// build scene
	REF_PTR_RELEASE(m_overlayScene);
	REF_PTR_RELEASE(m_transparentObjectsScene);
	REF_PTR_RELEASE(m_baseBuildScene);
	REF_PTR_RELEASE(m_scene);
	REF_PTR_RELEASE(m_camera);
	REF_PTR_RELEASE(m_heightMapRenderObj);

	m_scene = NEW_REF(SkeletonSceneClass,());
	m_overlayScene = NEW_REF(SkeletonSceneClass,());
	m_baseBuildScene = NEW_REF(SkeletonSceneClass,());
	m_transparentObjectsScene = NEW_REF(SkeletonSceneClass,());
//	m_scene->Set_Polygon_Mode(SceneClass::LINE);
	m_scene->Set_Ambient_Light(Vector3(0.5f,0.5f,0.5f));
	m_overlayScene->Set_Ambient_Light(Vector3(0.5f,0.5f,0.5f));
	m_baseBuildScene->Set_Ambient_Light(Vector3(0.5f,0.5f,0.5f));

	// Scene needs camera to be rendered with ----------------------------------
	m_camera = NEW_REF(CameraClass,());

}

// ----------------------------------------------------------------------------
void WbView3d::resetRenderObjects()
{
	if (!m_scene) return;
	if (TheW3DShadowManager) {
		TheW3DShadowManager->removeAllShadows();
	}

	SceneIterator *sceneIter = m_scene->Create_Iterator();
	sceneIter->First();
	while(!sceneIter->Is_Done()) {
		RenderObjClass * robj = sceneIter->Current_Item();
		robj->Add_Ref();
		m_scene->Remove_Render_Object(robj);
		robj->Release_Ref();
		sceneIter->Next();
	}
	m_scene->Destroy_Iterator(sceneIter);
	sceneIter = m_baseBuildScene->Create_Iterator();
	sceneIter->First();
	while(!sceneIter->Is_Done()) {
		RenderObjClass * robj = sceneIter->Current_Item();
		robj->Add_Ref();
		m_baseBuildScene->Remove_Render_Object(robj);
		robj->Release_Ref();
		sceneIter->Next();
	}
	m_baseBuildScene->Destroy_Iterator(sceneIter);
	MapObject *pMapObj = MapObject::getFirstMapObject();
	// Erase references to render objs that have been removed.
	while (pMapObj)
	{
		pMapObj->setRenderObj(nullptr);
		pMapObj = pMapObj->getNext();
	}

	Int i;
	for (i=0; i<TheSidesList->getNumSides(); i++) {
		SidesInfo *pSide = TheSidesList->getSideInfo(i);
		BuildListInfo *pBuild = pSide->getBuildList();
		while (pBuild) {
			pBuild->setRenderObj(nullptr);
			pBuild = pBuild->getNext();
		}
	}

	m_needToLoadRoads = true; // load roads next time we redraw.

	if (TheW3DShadowManager)
		TheW3DShadowManager->Reset();

	updateLights();
	if (m_heightMapRenderObj) {
		m_scene->Add_Render_Object(m_heightMapRenderObj);
		m_heightMapRenderObj->removeAllTrees();
		m_heightMapRenderObj->removeAllProps();
	}
}

// ----------------------------------------------------------------------------
void WbView3d::stepTimeOfDay()
{
	TheWritableGlobalData->m_timeOfDay = (TimeOfDay)(TheGlobalData->m_timeOfDay+1);
	if (TheGlobalData->m_timeOfDay >= TIME_OF_DAY_COUNT) {
		TheWritableGlobalData->m_timeOfDay = TIME_OF_DAY_FIRST;
	}
	resetRenderObjects();
	invalObjectInView(nullptr);
}

// ----------------------------------------------------------------------------
// TheSuperHackers @feature Nemellud 11/06/2026 EmbeddedMode: re-light the terrain and render now.
// setLighting marks m_needFullUpdate on the terrain, but in embedded mode the change only became
// visible after a 2D/3D toggle (setTopDownProjection forced a rebuild). This forces the rebuild +
// a synchronous redraw directly, so pipe-driven lighting edits show immediately.
void WbView3d::refreshLightingNow()
{
	if (m_heightMapRenderObj) {
		// staticLightingChanged() alone only flags m_needFullUpdate; the deferred redraw path did not
		// re-light the terrain in embedded mode. forceRelight() runs the full updateBlock rebuild now.
		m_heightMapRenderObj->staticLightingChanged();
		RefRenderObjListIterator lightListIt(&m_lightList);
		m_heightMapRenderObj->forceRelight(&lightListIt);
	}
	invalObjectInView(nullptr);
	Invalidate(false);
	redraw();
}

// ----------------------------------------------------------------------------
void WbView3d::setLighting(const GlobalData::TerrainLighting *tl, Int whichLighting, Int whichLight)
{
	if (whichLighting == GlobalLightOptions::K_TERRAIN) {
		TheWritableGlobalData->m_terrainLighting[TheGlobalData->m_timeOfDay][whichLight]= *tl;
	} else if (whichLighting == GlobalLightOptions::K_OBJECTS) {
		TheWritableGlobalData->m_terrainObjectsLighting[TheGlobalData->m_timeOfDay][whichLight]	= *tl;
	} else if (whichLighting == GlobalLightOptions::K_BOTH) {
		TheWritableGlobalData->m_terrainObjectsLighting[TheGlobalData->m_timeOfDay][whichLight]	= *tl;
		TheWritableGlobalData->m_terrainLighting[TheGlobalData->m_timeOfDay][whichLight]	= *tl;
	}
	const GlobalData::TerrainLighting *ol = &TheGlobalData->m_terrainObjectsLighting[TheGlobalData->m_timeOfDay][whichLight];
	TheWritableGlobalData->setTimeOfDay(TheGlobalData->m_timeOfDay);
	if( m_globalLight ) {
		m_globalLight[whichLight]->Set_Ambient( Vector3( 0.0f, 0.0f, 0.0f ) );
		m_globalLight[whichLight]->Set_Diffuse( Vector3(ol->diffuse.red, ol->diffuse.green, ol->diffuse.blue ) );
		m_globalLight[whichLight]->Set_Specular( Vector3(0,0,0) );
		Matrix3D mtx;
		mtx.Set(Vector3(1,0,0), Vector3(0,1,0), Vector3(ol->lightPos.x, ol->lightPos.y, ol->lightPos.z), Vector3(0,0,0));
		m_globalLight[whichLight]->Set_Transform(mtx);
		if( m_scene && whichLight == 0) {	//only let the first light contribute to ambient
			m_scene->Set_Ambient_Light( Vector3(ol->ambient.red, ol->ambient.green, ol->ambient.blue) );
			m_baseBuildScene->Set_Ambient_Light( Vector3(ol->ambient.red, ol->ambient.green, ol->ambient.blue) );
		}
	}
	if(TheTerrainRenderObject) {
		TheTerrainRenderObject->setTimeOfDay(TheGlobalData->m_timeOfDay);
	}
	if (TheW3DShadowManager) {
		TheW3DShadowManager->setTimeOfDay(TheGlobalData->m_timeOfDay);
	}
	m_needToLoadRoads = true; // load roads next time we redraw.
	Invalidate(false);
}

// ----------------------------------------------------------------------------
void WbView3d::updateLights()
{
	++m_updateCount;

	// Update lights list.
	m_lightList.Reset_List();

	{
		TheWritableGlobalData->setTimeOfDay(TheGlobalData->m_timeOfDay);
		const GlobalData::TerrainLighting *ol = &TheGlobalData->m_terrainObjectsLighting[TheGlobalData->m_timeOfDay][0];

		if( m_scene )
		{
			m_scene->Set_Ambient_Light( Vector3(ol->ambient.red, ol->ambient.green, ol->ambient.blue) );
			m_baseBuildScene->Set_Ambient_Light( Vector3(ol->ambient.red, ol->ambient.green, ol->ambient.blue) );
		}

		if (TheW3DShadowManager) {
			TheW3DShadowManager->setTimeOfDay(TheGlobalData->m_timeOfDay);
		}

		for (Int i=0; i<MAX_GLOBAL_LIGHTS; i++)
		{

			if( m_globalLight[i] )
			{
				ol = &TheGlobalData->m_terrainObjectsLighting[TheGlobalData->m_timeOfDay][i];
				m_globalLight[i]->Set_Ambient( Vector3( 0.0f, 0.0f, 0.0f ) );
				m_globalLight[i]->Set_Diffuse( Vector3(ol->diffuse.red, ol->diffuse.green, ol->diffuse.blue ) );
				m_globalLight[i]->Set_Specular( Vector3(0,0,0) );
				Matrix3D mtx;
				mtx.Set(Vector3(1,0,0), Vector3(0,1,0), Vector3(ol->lightPos.x, ol->lightPos.y, ol->lightPos.z), Vector3(0,0,0));
				m_globalLight[i]->Set_Transform(mtx);
 				m_scene->setGlobalLight(m_globalLight[i],i);
 				m_baseBuildScene->setGlobalLight(m_globalLight[i],i);
			}
		}
		if(TheTerrainRenderObject) {
			TheTerrainRenderObject->setTimeOfDay(TheGlobalData->m_timeOfDay);
		}


	}

	// TheSuperHackers @bugfix Nemellud 24/12/2026 WorldBuilder: note when the set of lights changed
	//
	// The ground is lit when its vertices are written, so adding, removing or moving a light shows only
	// after a rebuild. updateLights() runs on every general refresh, also between brush strokes, so the
	// rebuild is asked for only when a light really differs from the last time.
	UnsignedInt signature = 0;

	MapObject *pMapObj = MapObject::getFirstMapObject();
	while (pMapObj && m_heightMapRenderObj) {
		if (pMapObj->isLight()) {
			Coord3D loc = *pMapObj->getLocation();
			loc.z += m_heightMapRenderObj->getHeightMapHeight(loc.x, loc.y, nullptr);
			RenderObjClass *renderObj= pMapObj->getRenderObj();
			if (renderObj) {
				m_scene->Remove_Render_Object(renderObj);
				pMapObj->setRenderObj(nullptr);
			}
			// It is a light, and handled at the device level.  jba.
			LightClass* lightP = NEW_REF(LightClass, (LightClass::POINT));

			Dict *props = pMapObj->getProperties();

			Real lightHeightAboveTerrain, lightInnerRadius, lightOuterRadius;
			RGBColor lightAmbientColor, lightDiffuseColor;
			lightHeightAboveTerrain = props->getReal(TheKey_lightHeightAboveTerrain);
			lightInnerRadius = props->getReal(TheKey_lightInnerRadius);
			lightOuterRadius = props->getReal(TheKey_lightOuterRadius);
			lightAmbientColor.setFromInt(props->getInt(TheKey_lightAmbientColor));
			lightDiffuseColor.setFromInt(props->getInt(TheKey_lightDiffuseColor));

			lightP->Set_Ambient( Vector3( lightAmbientColor.red, lightAmbientColor.green, lightAmbientColor.blue ) );
			lightP->Set_Diffuse( Vector3(  lightDiffuseColor.red, lightDiffuseColor.green, lightDiffuseColor.blue) );

			lightP->Set_Position(Vector3(loc.x, loc.y, loc.z+lightHeightAboveTerrain));

			lightP->Set_Far_Attenuation_Range(lightInnerRadius, lightOuterRadius);

			const Real parts[] = {
				loc.x, loc.y, loc.z + lightHeightAboveTerrain, lightInnerRadius, lightOuterRadius,
				lightAmbientColor.red, lightAmbientColor.green, lightAmbientColor.blue,
				lightDiffuseColor.red, lightDiffuseColor.green, lightDiffuseColor.blue
			};
			const UnsignedByte *bytes = (const UnsignedByte *)parts;
			UnsignedInt hash = 2166136261u;	// FNV-1a
			for (size_t b = 0; b < sizeof(parts); b++) {
				hash = (hash ^ bytes[b]) * 16777619u;
			}
			signature += hash;	// a sum, so the order in the object list does not matter

			m_lightList.Add(lightP);
 			m_scene->Add_Render_Object(lightP);
			pMapObj->setRenderObj(lightP);
			REF_PTR_RELEASE( lightP );
		}
		pMapObj = pMapObj->getNext();
	}

	if (m_heightMapRenderObj && signature != m_lightSignature) {
		m_lightSignature = signature;
		m_heightMapRenderObj->markRelight();
	}

	--m_updateCount;
}

// ----------------------------------------------------------------------------
void WbView3d::updateScorches()
{
	TheTerrainRenderObject->clearAllScorches();
	MapObject *pMapObj;
	for (pMapObj = MapObject::getFirstMapObject(); pMapObj; pMapObj = pMapObj->getNext())
	{
		if (pMapObj->isScorch())
		{
			const Coord3D *pos = pMapObj->getLocation();
			Real radius = pMapObj->getProperties()->getReal(TheKey_objectRadius);
			Scorches type = (Scorches) pMapObj->getProperties()->getInt(TheKey_scorchType);

			Vector3 loc(pos->x, pos->y, pos->z);
			TheTerrainRenderObject->addScorch(loc, radius, type);
		}
	}
}

// ----------------------------------------------------------------------------
void WbView3d::updateTrees()
{
	TheTerrainRenderObject->removeAllTrees();
	TheTerrainRenderObject->removeAllProps();
	MapObject *pMapObj;
	for (pMapObj = MapObject::getFirstMapObject(); pMapObj; pMapObj = pMapObj->getNext())
	{
		const ThingTemplate *tTemplate;

		tTemplate = pMapObj->getThingTemplate();
		if (tTemplate && tTemplate->isKindOf(KINDOF_OPTIMIZED_TREE) )
		{
			Real scale = tTemplate->getAssetScale();
			const ModuleInfo& mi = tTemplate->getDrawModuleInfo();
			if (mi.getCount() > 0)
			{
				const ModuleData* mdd = mi.getNthData(0);
				AsciiString name = KEYNAME(mdd->getModuleTagNameKey());
				const W3DTreeDrawModuleData* md = mdd ? mdd->getAsW3DTreeDrawModuleData(): nullptr;
				if (md)
				{
					Coord3D pos = *pMapObj->getLocation();
					if (m_heightMapRenderObj) {
						pos.z += m_heightMapRenderObj->getHeightMapHeight(pos.x, pos.y, nullptr);
						TheTerrainRenderObject->addTree((DrawableID)(Int)pMapObj, pos, scale, pMapObj->getAngle(),
							0.0f /*no random scaling*/, md);
					}
				}
			}
		}
	}
}

// ----------------------------------------------------------------------------
void WbView3d::invalidateCellInView(int xIndex, int yIndex)
{
	Invalidate(false);	/// @todo be smarter about invaling the area
}

// ----------------------------------------------------------------------------
void WbView3d::updateFenceListObjects(MapObject *pObject)
{
	MapObject *pMapObj;
	for (pMapObj = pObject; pMapObj; pMapObj = pMapObj->getNext())
	{

		Coord3D loc = *pMapObj->getLocation();
		loc.z += m_heightMapRenderObj->getHeightMapHeight(loc.x, loc.y, nullptr);

		RenderObjClass *renderObj=nullptr;
		REF_PTR_SET( renderObj, pMapObj->getRenderObj() );
		if (!renderObj) {
			Real scale = 1.0;
			AsciiString modelName = getModelNameAndScale(pMapObj, &scale, BODY_PRISTINE);
			// set render object, or create if we need to
			if( renderObj == nullptr && modelName.isEmpty() == FALSE &&
					strncmp( modelName.str(), "No ", 3 ) )
			{

				renderObj = m_assetManager->Create_Render_Obj( modelName.str(), scale, 0);

			}
		}

		if (renderObj) {
			pMapObj->setRenderObj(renderObj);

			// set item's position to loc, and get scale from item and apply it.

			Matrix3D renderObjPos(true);	// init to identity
			renderObjPos.Translate(loc.x, loc.y, loc.z);
			renderObjPos.Rotate_Z(pMapObj->getAngle());
			renderObj->Set_Transform( renderObjPos );


			m_scene->Add_Render_Object(renderObj);

			REF_PTR_RELEASE(renderObj); // belongs to m_scene now.
		}
	}

	Invalidate(false);
}


// ----------------------------------------------------------------------------
void WbView3d::removeFenceListObjects(MapObject *pObject)
{
	MapObject *pMapObj;
	for (pMapObj = pObject; pMapObj; pMapObj = pMapObj->getNext())
	{
		if (pMapObj->getRenderObj()) {
			m_scene->Remove_Render_Object(pMapObj->getRenderObj());
			pMapObj->setRenderObj(nullptr);
		}
	}

	Invalidate(false);
}

// ----------------------------------------------------------------------------
/// @todo srj -- this is a terrible hack, since things can have multiple models, and it's private info. fix later.
AsciiString WbView3d::getBestModelName(const ThingTemplate* tt, const ModelConditionFlags& c)
{
	if (tt)
	{
		const ModuleInfo& mi = tt->getDrawModuleInfo();
		if (mi.getCount() > 0)
		{
//		const W3DModelDrawModuleData* md = dynamic_cast<const W3DModelDrawModuleData*>(mi->getNthData(0));
			const ModuleData* mdd = mi.getNthData(0);
			const W3DModelDrawModuleData* md = mdd ? mdd->getAsW3DModelDrawModuleData() : nullptr;
			if (md)
			{
				return md->getBestModelNameForWB(c);
			}

			// TheSuperHackers @bugfix ViTeXFTW 15/02/2026 Fix tree objects not showing a preview in
			// WB object placer. The W3DTreeDraw module stores its model name differently from W3DModelDraw.
			const W3DTreeDrawModuleData* treeData = mdd ? mdd->getAsW3DTreeDrawModuleData() : nullptr;
			if (treeData)
			{
				return treeData->m_modelName;
			}
		}
	}
	// removing this crash as sounds can (and should) have no model - jkmcd
	return AsciiString::TheEmptyString;
}

// ----------------------------------------------------------------------------
void WbView3d::invalBuildListItemInView(BuildListInfo *pBuildToInval)
{
	Int i;
	Bool found = false;

	for (i=0; i<TheSidesList->getNumSides(); i++) {
		SidesInfo *pSide = TheSidesList->getSideInfo(i);

		// find which player color we should use
		Int playerColor = 0xFFFFFF;
		const Dict *sideDict = pSide->getDict();
		if (sideDict)
		{
			Bool exists = false;
			Int color = sideDict->getInt(TheKey_playerColor, &exists);
			if (exists)
			{
				playerColor = color;
			}
		}


		for (BuildListInfo *pBuild = pSide->getBuildList(); pBuild; pBuild = pBuild->getNext()) {
			if (pBuildToInval == pBuild) {
				found = true;
			}
			if (!found && pBuildToInval) {
				continue;
			}
			if (!BuildListTool::isActive() && !pBuild->isInitiallyBuilt()) {
				continue;
			}
			// Update.
			Coord3D loc = *pBuild->getLocation();
			loc.z += m_heightMapRenderObj->getHeightMapHeight(loc.x, loc.y, nullptr);
			RenderObjClass *renderObj=nullptr;
			Shadow			*shadowObj=nullptr;
			// Build list render obj is not refcounted, so check & make sure it exists in the scene.
			if (pBuild->getRenderObj()) {
				if (!m_baseBuildScene->safeContains(pBuild->getRenderObj())) {
					pBuild->setRenderObj(nullptr);
				}
			}

			REF_PTR_SET(renderObj, pBuild->getRenderObj());
			if (!renderObj) {
				Real scale = 1.0;
				AsciiString thingName = pBuild->getTemplateName();
				const ThingTemplate *tTemplate = TheThingFactory->findTemplate(thingName);

				AsciiString modelName = "No Model Name";
				if (tTemplate) {
					ModelConditionFlags state;
					state.clear();
					modelName = getBestModelName(tTemplate, state);
					scale = tTemplate->getAssetScale();
				}
				// set render object, or create if we need to
				if( renderObj == nullptr && modelName.isEmpty() == FALSE &&
						strncmp( modelName.str(), "No ", 3 ) )
				{

					renderObj = m_assetManager->Create_Render_Obj( modelName.str(), scale, playerColor);
					if( m_showShadows  && tTemplate->getShadowType() != SHADOW_NONE)
					{
						//add correct type of shadow
						Shadow::ShadowTypeInfo shadowInfo;
						shadowInfo.allowUpdates=FALSE;	//shadow image will never update
						shadowInfo.allowWorldAlign=TRUE;	//shadow image will wrap around world objects
						strlcpy(shadowInfo.m_ShadowName, tTemplate->getShadowTextureName().str(), ARRAY_SIZE(shadowInfo.m_ShadowName));
						DEBUG_ASSERTCRASH(shadowInfo.m_ShadowName[0] != '\0', ("this should be validated in ThingTemplate now"));
						shadowInfo.m_type=(ShadowType)tTemplate->getShadowType();
						shadowInfo.m_sizeX=tTemplate->getShadowSizeX();
						shadowInfo.m_sizeY=tTemplate->getShadowSizeY();
						shadowInfo.m_offsetX=tTemplate->getShadowOffsetX();
						shadowInfo.m_offsetY=tTemplate->getShadowOffsetY();
						shadowObj=TheW3DShadowManager->addShadow(renderObj, &shadowInfo);
					}
				}
			}
			if (renderObj) {
				pBuild->setRenderObj(renderObj);
				pBuild->setShadowObj(shadowObj);
				// set item's position to loc.
				Matrix3D renderObjPos(true);	// init to identity
				renderObjPos.Translate(loc.x, loc.y, loc.z);
				renderObjPos.Rotate_Z(pBuild->getAngle());
				renderObj->Set_Transform( renderObjPos );

				m_baseBuildScene->Add_Render_Object(renderObj);

				REF_PTR_RELEASE(renderObj); // belongs to m_scene now.
			}
			if (found) break;
		}
	}

	// Build list render obj is not refcounted, so check & make sure it exists in the scene.
	if (!found && pBuildToInval && pBuildToInval->getRenderObj()) {
		if (!m_baseBuildScene->safeContains(pBuildToInval->getRenderObj())) {
			pBuildToInval->setRenderObj(nullptr);
		}
	}
	if (!found && pBuildToInval && pBuildToInval->getRenderObj()) {
		m_baseBuildScene->Remove_Render_Object(pBuildToInval->getRenderObj());
		pBuildToInval->setRenderObj(nullptr);
	}
	Invalidate(false);
}


AsciiString WbView3d::getModelNameAndScale(MapObject *pMapObj, Real *scale, BodyDamageType curDamageState)
{
	ModelConditionFlags state;
	switch (curDamageState)
	{
			case BODY_PRISTINE:
			default:
				state.clear();
				break;

			case BODY_DAMAGED:
				state.set(MODELCONDITION_DAMAGED);
				break;

			case BODY_REALLYDAMAGED:
				state.set(MODELCONDITION_REALLY_DAMAGED);
				break;

			case BODY_RUBBLE:
				state.set(MODELCONDITION_RUBBLE);
				break;
	}

	if (getShowGarrisoned())
	{
		state.set(MODELCONDITION_GARRISONED);
	}
	Int objWeather = 0;
	Bool exists;
	if (pMapObj && pMapObj->getProperties())
	{
		objWeather = pMapObj->getProperties()->getInt(TheKey_objectWeather, &exists);
	}
	switch (objWeather)
	{
		default:
		case 0:
			if (TheGlobalData->m_weather == WEATHER_SNOWY)
			{
				state.set(MODELCONDITION_SNOW);
			}
			break;
		case 2:
			state.set(MODELCONDITION_SNOW);
			break;
	}

	Int objTime = 0;
	if (pMapObj && pMapObj->getProperties())
	{
		objTime = pMapObj->getProperties()->getInt(TheKey_objectTime, &exists);
	}
	switch (objTime)
	{
		default:
		case 0:
			if (TheGlobalData->m_timeOfDay == TIME_OF_DAY_NIGHT)
			{
				state.set(MODELCONDITION_NIGHT);
			}
			break;
		case 2:
			state.set(MODELCONDITION_NIGHT);
			break;
	}

	AsciiString modelName;
	*scale = 1.0f;

#ifdef LOAD_TEST_ASSETS
	char buffer[ _MAX_PATH ];

	if (strncmp(TEST_STRING, pMapObj->getName().str(), strlen(TEST_STRING)) == 0)
	{
		/* Handle test art models here */
		strlcpy(buffer, pMapObj->getName().str(), ARRAY_SIZE(buffer));

		Int i;
		for (i=0; buffer[i]; i++) {
			if (buffer[i] == '/') {
				i++;
				break;
			}
		}
		modelName = buffer+i;
	}
#endif

	if (modelName.isEmpty())
	{
		modelName = "No Model Name"; // must be this while GDF exists (it's the default)
		const ThingTemplate *tTemplate;

		tTemplate = pMapObj->getThingTemplate();
		if( tTemplate && !(pMapObj->getFlags() & FLAG_DONT_RENDER))
		{

			// get visual data from the thing template
			modelName = getBestModelName(tTemplate, state);
			*scale = tTemplate->getAssetScale();

		}
	}
	return modelName;
}

// ----------------------------------------------------------------------------
// TheSuperHackers @bugfix Nemellud 13/12/2026 WorldBuilder: redraw an object whose damage changed
//
// The model of an object is chosen once, when its render object is made. Placing an object and then
// setting its health (the pipe's set_prop, which place/objects uses) left the pristine model standing
// until the map was loaded again: a building at 9% looked whole here and was a burnt shell in the game.
BodyDamageType WbView3d::damageStateOf(MapObject *pMapObj)
{
	Bool exists = false;
	Int health = 100;
	if (pMapObj && pMapObj->getProperties())
		health = pMapObj->getProperties()->getInt(TheKey_objectInitialHealth, &exists);
	Real ratio = health/100.0;
	if (ratio > TheGlobalData->m_unitDamagedThresh)
		return BODY_PRISTINE;
	if (ratio > TheGlobalData->m_unitReallyDamagedThresh)
		return BODY_DAMAGED;
	if (ratio > 0.0f)
		return BODY_REALLYDAMAGED;
	return BODY_RUBBLE;
}

Bool WbView3d::isModelStale(MapObject *pMapObj)
{
	if (!pMapObj) return false;
	RenderObjClass *robj = pMapObj->getRenderObj();
	if (!robj || !robj->Get_Name()) return false;
	Real scale = 1.0f;
	AsciiString want = getModelNameAndScale(pMapObj, &scale, damageStateOf(pMapObj));
	if (want.isEmpty() || strncmp(want.str(), "No ", 3) == 0) return false;
	return _stricmp(want.str(), robj->Get_Name()) != 0;
}

// ----------------------------------------------------------------------------
void WbView3d::invalObjectInView(MapObject *pMapObjIn)
{
	++m_updateCount;
	Bool updateAllTrees = false;
	if (m_heightMapRenderObj == nullptr) {
		m_heightMapRenderObj = NEW_REF(WBHeightMap,());
		m_heightMapRenderObj->setFlattenHeights(m_projection);
		m_scene->Add_Render_Object(m_heightMapRenderObj);
	}
	if (pMapObjIn == nullptr) {
		invalBuildListItemInView(nullptr);
	}
	Bool found = false;
	Bool isRoad = false;
	Bool isLight = false;
	Bool isScorch = false;
	if (pMapObjIn == nullptr) {
		isScorch = true;
		// TheSuperHackers @bugfix Nemellud 24/12/2026 WorldBuilder: a new map without lights is built while
		// the list still holds those of the map before it, and nothing on it would ask for an update.
		isLight = !m_lightList.Is_Empty();
	}
	MapObject *pMapObj;
	for (pMapObj = MapObject::getFirstMapObject(); pMapObj; pMapObj = pMapObj->getNext())
	{
		if (found) break;
		if (pMapObjIn == pMapObj)
			found = true;
		if (pMapObjIn != nullptr && !found) {
			continue;
		}
		if (pMapObj->getFlags() & (FLAG_ROAD_FLAGS|FLAG_BRIDGE_FLAGS)) {
			isRoad = true;
			continue; // Roads don't create drawable objects.
		}
		if (pMapObj->isLight() ) {
			isLight = true;
			continue; // Lights don't create drawable objects.
		}
		if (pMapObj->isScorch()) {
			if (pMapObj == pMapObjIn) {
				isScorch = true;
			}
			continue;
		}


		Coord3D loc = *pMapObj->getLocation();
		// TheSuperHackers @feature Nemellud 09/08/2026 WorldBuilder: effect carrier markers on top
		//
		// An object's stored z is normally an offset above the ground, and adding it is right
		// for anything you can see. An effect carrier is different: it has no model in the
		// game, only a marker here, and map authors sink them deliberately - Sakura Forest's
		// waterfall sits at -40, which put its marker 21 units inside the terrain where it
		// could be neither seen nor clicked. A handle you cannot reach is not a handle, and
		// nothing is lost by lifting it: the game draws nothing there at all.
		if (isEffectCarrier(pMapObj->getName())) {
			loc.z = m_heightMapRenderObj->getHeightMapHeight(loc.x, loc.y, nullptr);
		} else {
			loc.z += m_heightMapRenderObj->getHeightMapHeight(loc.x, loc.y, nullptr);
		}

		const ThingTemplate *tTemplate = pMapObj->getThingTemplate();
		if (tTemplate && tTemplate->isKindOf(KINDOF_OPTIMIZED_TREE)) {
			if (!m_heightMapRenderObj->updateTreePosition((DrawableID)(Int)pMapObj, loc, pMapObj->getAngle())) {
				// Couldn't find it, so update them all. [5/27/2003]
				updateAllTrees = true;
			}
			if (found) break;
		}

		RenderObjClass *renderObj=nullptr;
		Shadow		   *shadowObj=nullptr;

		REF_PTR_SET( renderObj, pMapObj->getRenderObj() );
		Int playerColor = 0xFFFFFF;
		BodyDamageType curDamageState = BODY_PRISTINE;
		Bool isVehicle = false;

		Bool exists;
		if (tTemplate && !(pMapObj->getFlags() & FLAG_DONT_RENDER))
		{
			isVehicle = tTemplate->isKindOf(KINDOF_VEHICLE);
			AsciiString objectTeamName = pMapObj->getProperties()->getAsciiString(TheKey_originalOwner, &exists);
			if (exists) {
				TeamsInfo *teamInfo = TheSidesList->findTeamInfo(objectTeamName);
				if (teamInfo) {
					AsciiString teamOwner = teamInfo->getDict()->getAsciiString(TheKey_teamOwner);
					SidesInfo* pSide = TheSidesList->findSideInfo(teamOwner);
					if (pSide) {
						Bool hasColor = false;
						Int color = pSide->getDict()->getInt(TheKey_playerColor, &hasColor);
						if (hasColor) {
							playerColor = color;
						} else {
							AsciiString tmplname = pSide->getDict()->getAsciiString(TheKey_playerFaction);
							const PlayerTemplate* pt = ThePlayerTemplateStore->findPlayerTemplate(NAMEKEY(tmplname));
							if (pt) {
								playerColor = pt->getPreferredColor()->getAsInt();
							}
						}
					}
				}
			}
		}
		curDamageState = damageStateOf(pMapObj);


		if (!renderObj) {
			Real scale = 1.0;
			AsciiString modelName = getModelNameAndScale(pMapObj, &scale, curDamageState);
			// set render object, or create if we need to
			if( renderObj == nullptr && modelName.isEmpty() == FALSE &&
					strncmp( modelName.str(), "No ", 3 ) )
			{

				if (!getShowModels()) {
					continue;
				}
				renderObj = m_assetManager->Create_Render_Obj( modelName.str(), scale, playerColor);
				if( m_showShadows )
				{
					Shadow::ShadowTypeInfo shadowInfo;
					shadowInfo.allowUpdates=FALSE;	//shadow image will never update
					shadowInfo.allowWorldAlign=TRUE;	//shadow image will wrap around world objects
					if (tTemplate && tTemplate->getShadowType() != SHADOW_NONE && !(pMapObj->getFlags() & FLAG_DONT_RENDER))
					{	//add correct type of shadow
						strlcpy(shadowInfo.m_ShadowName, tTemplate->getShadowTextureName().str(), ARRAY_SIZE(shadowInfo.m_ShadowName));
						DEBUG_ASSERTCRASH(shadowInfo.m_ShadowName[0] != '\0', ("this should be validated in ThingTemplate now"));
						shadowInfo.m_type=(ShadowType)tTemplate->getShadowType();
						shadowInfo.m_sizeX=tTemplate->getShadowSizeX();
						shadowInfo.m_sizeY=tTemplate->getShadowSizeY();
						shadowInfo.m_offsetX=tTemplate->getShadowOffsetX();
						shadowInfo.m_offsetY=tTemplate->getShadowOffsetY();
						shadowObj=TheW3DShadowManager->addShadow(renderObj, &shadowInfo);
					} else if (!tTemplate) {
						shadowInfo.m_type=(ShadowType)SHADOW_VOLUME;
						shadowObj=TheW3DShadowManager->addShadow(renderObj, &shadowInfo);
					}
				}
			}
		}

		if (renderObj && !(pMapObj->getFlags() & FLAG_DONT_RENDER)) {
			pMapObj->setRenderObj(renderObj);
			pMapObj->setShadowObj(shadowObj);

			// set item's position to loc, and get scale from item and apply it.

			Matrix3D renderObjPos(true);	// init to identity
			renderObjPos.Translate(loc.x, loc.y, loc.z);
			renderObjPos.Rotate_Z(pMapObj->getAngle());
			renderObj->Set_Transform( renderObjPos );

			if (isVehicle) {
				// note that this affects our orientation, but NOT our position... specifically,
				// it does NOT force us to "stick" to the ground!
				Matrix3D mtx;
				Coord3D terrainNormal;
				m_heightMapRenderObj->getHeightMapHeight(loc.x, loc.y, &terrainNormal );
				makeAlignToNormalMatrix(pMapObj->getAngle(), loc, terrainNormal, mtx);
				renderObj->Set_Transform( mtx );
			}

			m_scene->Add_Render_Object(renderObj);

			REF_PTR_RELEASE(renderObj); // belongs to m_scene now.
		} else if (renderObj) {
			m_scene->Remove_Render_Object(renderObj);
		}
		if (found) break;
	}
	if (!found && pMapObjIn) {
		if (pMapObjIn->getFlags() & (FLAG_ROAD_FLAGS|FLAG_BRIDGE_FLAGS)) {
			isRoad = true;
		}
		const ThingTemplate *tTemplate = pMapObjIn->getThingTemplate();
		if (tTemplate && tTemplate->isKindOf(KINDOF_OPTIMIZED_TREE)) {
			updateAllTrees = true;
		}
		// TheSuperHackers @bugfix Nemellud 24/12/2026 WorldBuilder: undoing the placement of a light
		if (pMapObjIn->isLight()) {
			isLight = true;
		}
	}
	if (!found && pMapObjIn && pMapObjIn->getRenderObj()) {
		if( m_showShadows ) {
			resetRenderObjects();
			invalObjectInView(nullptr);
			--m_updateCount;
			return;
		}
		m_scene->Remove_Render_Object(pMapObjIn->getRenderObj());
		pMapObjIn->setRenderObj(nullptr);
	}

	if (isRoad) {
		m_needToLoadRoads = true; // load roads next time we redraw.
	}
	if (updateAllTrees) {
		updateTrees();
	}
	if (isLight) {
		updateLights();
	}
	if (isScorch) {
		updateScorches();
	}
	Invalidate(false);

	--m_updateCount;
}


// ----------------------------------------------------------------------------
// TheSuperHackers @bugfix Nemellud 01/01/2027 The shoreline tiles are computed from the heights, the water transparency
// and the water areas, but only a height change recomputed them. Opening a map reads its map.ini after that, so the
// shore kept the transparency of the previously opened map, and a new water area had no soft edge at all.
// This is a fingerprint of everything but the heights; redraw() recomputes the tiles when it changes.
static UnsignedInt getShoreLineKey()
{
	UnsignedInt key = 2166136261u;	// FNV-1a
	const auto add = [&key](const void *data, size_t size) {
		const UnsignedByte *bytes = static_cast<const UnsignedByte *>(data);
		for (size_t i = 0; i < size; ++i)
			key = (key ^ bytes[i]) * 16777619u;
	};

	add(&TheWaterTransparency->m_transparentWaterDepth, sizeof(Real));
	add(&TheWaterTransparency->m_minWaterOpacity, sizeof(Real));
	for (const PolygonTrigger *pTrig = PolygonTrigger::getFirstPolygonTrigger(); pTrig; pTrig = pTrig->getNext()) {
		if (!pTrig->isWaterArea())
			continue;
		const Int numPoints = pTrig->getNumPoints();
		add(&numPoints, sizeof(numPoints));
		for (Int i = 0; i < numPoints; ++i)
			add(pTrig->getPoint(i), sizeof(ICoord3D));
	}
	return key;
}

void WbView3d::updateHeightMapInView(WorldHeightMap *htMap, Bool partial, const IRegion2D &partialRange)
{
	if (htMap == nullptr)
		return;
	++m_updateCount;

	if (m_heightMapRenderObj == nullptr) {
		m_heightMapRenderObj = NEW_REF(WBHeightMap,());
		m_scene->Add_Render_Object(m_heightMapRenderObj);
		partial = false;
	}


	if (m_heightMapRenderObj) {

		Int curTicks = ::GetTickCount();

		RefRenderObjListIterator lightListIt(&m_lightList);
		if (partial) {
			m_heightMapRenderObj->doPartialUpdate(partialRange, htMap, &lightListIt);
		} else {
			if (m_showEntireMap) {
				htMap->setDrawOrg(0, 0);
				htMap->setDrawWidth(htMap->getXExtent());
				htMap->setDrawHeight(htMap->getYExtent());
				m_heightMapRenderObj->initHeightData(htMap->getXExtent(), htMap->getYExtent(), htMap, &lightListIt);
			} else {
				htMap->setDrawWidth(std::min(m_partialMapSize, htMap->getXExtent()));
				htMap->setDrawHeight(std::min(m_partialMapSize, htMap->getYExtent()));
				m_heightMapRenderObj->initHeightData(htMap->getDrawWidth(), htMap->getDrawHeight(), htMap, &lightListIt);
			}
			m_heightMapRenderObj->updateViewImpassableAreas();
			m_shoreLineKey = getShoreLineKey();	// initHeightData just computed all shoreline tiles
		}
		curTicks = GetTickCount() - curTicks;
		if (curTicks < 1) curTicks = 1;
	}

	invalObjectInView(nullptr);	// update all the map objects, to account for ground changes

	--m_updateCount;
}

// ----------------------------------------------------------------------------
void WbView3d::setCenterInView(Real x, Real y)
{
	if (x != m_centerPt.X || y != m_centerPt.Y) {
		m_centerPt.X = x;
		m_centerPt.Y = y;
		constrainCenterPt();
		redraw();
		updateHysteresis();
		drawLabels();
		CMainFrame::GetMainFrame()->handleCameraChange();
	}
}

//=============================================================================
// WbView3d::picked3dObjectInView
//=============================================================================
/** Returns true if the pixel location picks the object. */
//=============================================================================
MapObject *WbView3d::picked3dObjectInView(CPoint viewPt)
{
	// This code picks on all 3d objects.
	if (m_intersector && m_layer) {
		CRect client;
		this->GetClientRect(&client);
		float logX = (Real)viewPt.x / (Real)client.Width();
		float logY = (Real)viewPt.y / (Real)client.Height();
		//m_intersector->Result.CollisionType = COLLISION_TYPE_0|COLLISION_TYPE_1;
		// do the intersection using W3D intersector class
		Bool hit = m_intersector->Intersect_Screen_Point_Layer( logX, logY, *m_layer );
		if( hit )
		{
			MapObject *pObj;
			for (pObj = MapObject::getFirstMapObject(); pObj; pObj = pObj->getNext()) {
				if (pObj->getRenderObj() == m_intersector->Result.IntersectedRenderObject) {
					return pObj;
				}
			}
		}
	}

	return nullptr;
}

//=============================================================================
// WbView3d::pickedBuildObjectInView
//=============================================================================
/** Returns true if the pixel location picks the object. */
//=============================================================================
BuildListInfo *WbView3d::pickedBuildObjectInView(CPoint viewPt)
{
	Coord3D cpt;
	Int i;
	viewToDocCoords(viewPt, &cpt, false);
 	for (i=0; i<TheSidesList->getNumSides(); i++) {
		SidesInfo *pSide = TheSidesList->getSideInfo(i);
		for (BuildListInfo *pBuild = pSide->getBuildList(); pBuild; pBuild = pBuild->getNext()) {
			Coord3D center = *pBuild->getLocation();
			center.x -= cpt.x;
			center.y -= cpt.y;
			center.z = 0;
			Real len = center.length();
			// Check and see if we are within 1.5 cell size of the center.
			if (len < 1.5f*MAP_XY_FACTOR) {
				return pBuild;
			}
		}
	}
	// This code picks on all 3d build objects.
	if (m_intersector && m_buildLayer) {
		CRect client;
		this->GetClientRect(&client);
		float logX = (Real)viewPt.x / (Real)client.Width();
		float logY = (Real)viewPt.y / (Real)client.Height();

		// do the intersection using W3D intersector class
		Bool hit = m_intersector->Intersect_Screen_Point_Layer( logX, logY, *m_buildLayer );
		if( hit ) {
 			for (i=0; i<TheSidesList->getNumSides(); i++) {
				SidesInfo *pSide = TheSidesList->getSideInfo(i);
				for (BuildListInfo *pBuild = pSide->getBuildList(); pBuild; pBuild = pBuild->getNext()) {
					if (pBuild->getRenderObj() == m_intersector->Result.IntersectedRenderObject) {
						return pBuild;
					}
				}
			}
		}
	}

	return nullptr;
}

// ----------------------------------------------------------------------------
Bool WbView3d::viewToDocCoords(CPoint curPt, Coord3D *newPt, Bool constrain)
{
	DEBUG_ASSERTCRASH((this),("oops"));
//	const Int VIEW_BORDER = 3000;  // keeps you from falling off the edge of the world.
	Bool result = false;
	CRect client;
	this->GetClientRect(&client);

	// get our "logical" or relative screen coords
	float logX = (Real)curPt.x / (Real)client.Width();
	float logY = (Real)curPt.y / (Real)client.Height();
	Vector3 intersection(0,0,0);
	// determine the ray corresponding to the camera and distance to projection plane
	Matrix3D camera_matrix = m_camera->Get_Transform();

	Vector3 camera_location  = m_camera->Get_Position();

	Vector3 rayLocation;
	Vector3 rayDirection;
	Vector3 rayDirectionPt;
	// the projected ray has the same origin as the camera
	rayLocation = camera_location;
	// determine the location of the screen coordinate in camera-model space
	const ViewportClass &viewport = m_camera->Get_Viewport();

	Vector2 min,max;
	m_camera->Get_View_Plane(min,max);
	float xscale = (max.X - min.X);
	float yscale = (max.Y - min.Y);

	float zmod = -1.0; // Scene->vpd; // Note: view plane distance is now always 1.0 from the camera
	float xmod = (-logX + 0.5 + viewport.Min.X) * zmod * xscale;// / aspect;
	float ymod = (logY - 0.5 - viewport.Min.Y) * zmod * yscale;// * aspect;

	// transform the screen coordinates by the camera's matrix into world coordinates.
	float x = zmod * camera_matrix[0][2] + xmod * camera_matrix[0][0] + ymod * camera_matrix[0][1];
	float y = zmod * camera_matrix[1][2] + xmod * camera_matrix[1][0] + ymod * camera_matrix[1][1];
	float z = zmod * camera_matrix[2][2] + xmod * camera_matrix[2][0] + ymod * camera_matrix[2][1];

	rayDirection.Set(x,y,z);
	rayDirection.Normalize();
	float MaxDistance =  m_camera->Get_Depth()*MAP_XY_FACTOR;
	rayDirectionPt = rayLocation + rayDirection*MaxDistance;

	LineSegClass ray(rayLocation, rayDirectionPt);

	// Note - there are 2 ways to track.  One is for tools (like paint texture)
	// that follow the terrain.  They want to track the terrain, so the texturing
	// follows the cursor.  Most tools, however, don't want to jump up & down clifs
	// and such.  So they use a fixed z plane when tracking, so things don't move
	// depending what you move over.
	Bool followTerrain = true;
	if (WbApp()->isCurToolLocked()) {
		followTerrain = WbApp()->getCurTool()->followsTerrain();
	}
	if (followTerrain && TheTerrainRenderObject) {
		CastResultStruct castResult;
		RayCollisionTestClass rayCollide(ray, &castResult) ;
		if( TheTerrainRenderObject->Cast_Ray(rayCollide) )
		{
			// get the point of intersection according to W3D
			intersection = castResult.ContactPoint;
			m_curTrackingZ = intersection.Z;
			result = true;
		}
	}
	if (!result) {
		intersection.X = Vector3::Find_X_At_Z(m_curTrackingZ, rayLocation, rayDirectionPt);
		intersection.Y = Vector3::Find_Y_At_Z(m_curTrackingZ, rayLocation, rayDirectionPt);
		result = true;
	}
	newPt->x = intersection.X;
	newPt->y = intersection.Y;
	newPt->z = MAGIC_GROUND_Z;
	if (constrain) {
#if 1
		if (m_doLockAngle) {
			Real dy = fabs(m_mouseDownDocPoint.y - newPt->y);
			Real dx = fabs(m_mouseDownDocPoint.x - newPt->x);
			if (dx>2*dy) {
				// lock to dx.
				newPt->y = m_mouseDownDocPoint.y;
			} else if (dy>2*dx) {
				//lock to dy.
				newPt->x = m_mouseDownDocPoint.x;
			} else {
				// Lock to 45 degree.
				dx = (dx+dy)/2;
				dy = dx;
				if (newPt->x < m_mouseDownDocPoint.x) dx = -dx;
				if (newPt->y < m_mouseDownDocPoint.y) dy = -dy;
				newPt->x = m_mouseDownDocPoint.x+dx;
				newPt->y = m_mouseDownDocPoint.y+dy;
			}
		}
#else
		if (m_cameraAngle > PI) {
			m_cameraAngle -= 2*PI;
		}
		if (m_cameraAngle < -PI) {
			m_cameraAngle += 2*PI;
		}
		Bool flip = false;
		// If we are looking sideways, flip the locks.
		if (PI/4<m_cameraAngle && m_cameraAngle < 3*PI/4) {
			flip = true;
		}
		if (-PI/4>m_cameraAngle && m_cameraAngle > -3*PI/4) {
			flip = true;
		}

		if (flip) {
			if (m_doLockVertical) {
				newPt->y = m_mouseDownDocPoint.y;
			} else if (m_doLockHorizontal) {
				newPt->x = m_mouseDownDocPoint.x;
			}
		} else {
			if (m_doLockHorizontal) {
				newPt->y = m_mouseDownDocPoint.y;
			} else if (m_doLockVertical) {
				newPt->x = m_mouseDownDocPoint.x;
			}
		}
#endif
	}
	return result;
}

// ----------------------------------------------------------------------------
Bool WbView3d::viewToDocCoordZ(CPoint curPt, Coord3D *newPt, Real theZ)
{
	DEBUG_ASSERTCRASH((this),("oops"));
	CRect client;
	this->GetClientRect(&client);

	// get our "logical" or relative screen coords
	float logX = (Real)curPt.x / (Real)client.Width();
	float logY = (Real)curPt.y / (Real)client.Height();
	Vector3 intersection(0,0,0);
	// determine the ray corresponding to the camera and distance to projection plane
	Matrix3D camera_matrix = m_camera->Get_Transform();

	Vector3 camera_location  = m_camera->Get_Position();

	Vector3 rayLocation;
	Vector3 rayDirection;
	Vector3 rayDirectionPt;
	// the projected ray has the same origin as the camera
	rayLocation = camera_location;
	// determine the location of the screen coordinate in camera-model space
	const ViewportClass &viewport = m_camera->Get_Viewport();

	Vector2 min,max;
	m_camera->Get_View_Plane(min,max);
	float xscale = (max.X - min.X);
	float yscale = (max.Y - min.Y);

	float zmod = -1.0; // Scene->vpd; // Note: view plane distance is now always 1.0 from the camera
	float xmod = (-logX + 0.5 + viewport.Min.X) * zmod * xscale;// / aspect;
	float ymod = (logY - 0.5 - viewport.Min.Y) * zmod * yscale;// * aspect;

	// transform the screen coordinates by the camera's matrix into world coordinates.
	float x = zmod * camera_matrix[0][2] + xmod * camera_matrix[0][0] + ymod * camera_matrix[0][1];
	float y = zmod * camera_matrix[1][2] + xmod * camera_matrix[1][0] + ymod * camera_matrix[1][1];
	float z = zmod * camera_matrix[2][2] + xmod * camera_matrix[2][0] + ymod * camera_matrix[2][1];

	rayDirection.Set(x,y,z);
	rayDirection.Normalize();
	float MaxDistance =  m_camera->Get_Depth()*MAP_XY_FACTOR;
	rayDirectionPt = rayLocation + rayDirection*MaxDistance;

	LineSegClass ray(rayLocation, rayDirectionPt);

	intersection.X = Vector3::Find_X_At_Z(theZ, rayLocation, rayDirectionPt);
	intersection.Y = Vector3::Find_Y_At_Z(theZ, rayLocation, rayDirectionPt);

	newPt->x = intersection.X;
	newPt->y = intersection.Y;
	newPt->z = theZ;
	return true;
}

// ----------------------------------------------------------------------------
void WbView3d::updateHysteresis()
{
	CRect client;
	GetClientRect(&client);
	CPoint curPt;
	curPt.x = (client.left+client.right)/2;
	curPt.y = (client.bottom+client.top)/2;
	// get our "logical" or relative screen coords
	float logX = (Real)curPt.x / (Real)client.Width();
	float logY = (Real)curPt.y / (Real)client.Height();
	Vector3 intersection(0,0,0);
	// determine the ray corresponding to the camera and distance to projection plane
	Matrix3D camera_matrix = m_camera->Get_Transform();

	Vector3 camera_location  = m_camera->Get_Position();

	Vector3 rayLocation;
	Vector3 rayDirection;
	Vector3 rayDirectionPt;
	// the projected ray has the same origin as the camera
	rayLocation = camera_location;
	// determine the location of the screen coordinate in camera-model space
	const ViewportClass &viewport = m_camera->Get_Viewport();

	Vector2 min,max;
	m_camera->Get_View_Plane(min,max);
	float xscale = (max.X - min.X);
	float yscale = (max.Y - min.Y);

	float zmod = -1.0; // Scene->vpd; // Note: view plane distance is now always 1.0 from the camera
	float xmod = (-logX + 0.5 + viewport.Min.X) * zmod * xscale;// / aspect;
	float ymod = (logY - 0.5 - viewport.Min.Y) * zmod * yscale;// * aspect;

	// transform the screen coordinates by the camera's matrix into world coordinates.
	float x = zmod * camera_matrix[0][2] + xmod * camera_matrix[0][0] + ymod * camera_matrix[0][1];
	float y = zmod * camera_matrix[1][2] + xmod * camera_matrix[1][0] + ymod * camera_matrix[1][1];
	float z = zmod * camera_matrix[2][2] + xmod * camera_matrix[2][0] + ymod * camera_matrix[2][1];

	rayDirection.Set(x,y,z);
	rayDirectionPt = rayLocation + rayDirection;

	intersection.X = Vector3::Find_X_At_Z(m_curTrackingZ, rayLocation, rayDirectionPt);
	intersection.Y = Vector3::Find_Y_At_Z(m_curTrackingZ, rayLocation, rayDirectionPt);

	// Calculate the point offset by 3 pixels.
	logX = (Real)(curPt.x+3) / (Real)client.Width();
	Vector3 offset(0,0,0);

	xmod = (-logX + 0.5 + viewport.Min.X) * zmod * xscale;// / aspect;
	ymod = (logY - 0.5 - viewport.Min.Y) * zmod * yscale;// * aspect;

	// transform the screen coordinates by the camera's matrix into world coordinates.
	x = zmod * camera_matrix[0][2] + xmod * camera_matrix[0][0] + ymod * camera_matrix[0][1];
	y = zmod * camera_matrix[1][2] + xmod * camera_matrix[1][0] + ymod * camera_matrix[1][1];
	z = zmod * camera_matrix[2][2] + xmod * camera_matrix[2][0] + ymod * camera_matrix[2][1];
	rayDirection.Set(x,y,z);
	rayDirectionPt = rayLocation + rayDirection;
	offset.X = Vector3::Find_X_At_Z(m_curTrackingZ, rayLocation, rayDirectionPt);
	offset.Y = Vector3::Find_Y_At_Z(m_curTrackingZ, rayLocation, rayDirectionPt);
	offset = offset - intersection;
	m_hysteresis = offset.Length();

	logX = (Real)(curPt.x) / (Real)client.Width();
	logY = (Real)(curPt.y+3) / (Real)client.Height();

	xmod = (-logX + 0.5 + viewport.Min.X) * zmod * xscale;// / aspect;
	ymod = (logY - 0.5 - viewport.Min.Y) * zmod * yscale;// * aspect;

	// transform the screen coordinates by the camera's matrix into world coordinates.
	x = zmod * camera_matrix[0][2] + xmod * camera_matrix[0][0] + ymod * camera_matrix[0][1];
	y = zmod * camera_matrix[1][2] + xmod * camera_matrix[1][0] + ymod * camera_matrix[1][1];
	z = zmod * camera_matrix[2][2] + xmod * camera_matrix[2][0] + ymod * camera_matrix[2][1];
	rayDirection.Set(x,y,z);
	rayDirectionPt = rayLocation + rayDirection;
	offset.X = Vector3::Find_X_At_Z(m_curTrackingZ, rayLocation, rayDirectionPt);
	offset.Y = Vector3::Find_Y_At_Z(m_curTrackingZ, rayLocation, rayDirectionPt);
	offset = offset - intersection;
	if (m_hysteresis < offset.Length()) m_hysteresis = offset.Length();

	CPoint pt1, pt2;
	Coord3D loc;
	loc.x = intersection.X;
	loc.y = intersection.Y;
	loc.z = intersection.Z;
	this->docToViewCoords(loc, &pt1);
	loc.x += MAP_XY_FACTOR*0.4f;
	loc.y += MAP_XY_FACTOR*0.4f;
	this->docToViewCoords(loc, &pt2);
	Int dx = pt1.x-pt2.x;
	if (dx<0) dx = -dx;
	Int dy = pt1.y-pt2.y;
	if (dy<0) dy = -dy;
	if (dx<dy) dx = dy;
	if (dx<4) dx = 3;
	m_pickPixels = dx+3;

}

// ----------------------------------------------------------------------------
Bool WbView3d::docToViewCoords(Coord3D curPt, CPoint* newPt)
{
	Bool coordInsideFrustum = true;
	Vector3 world;
	Vector3 screen;
	newPt->x = -1000;
	newPt->y = -1000;
	if (m_heightMapRenderObj) {
		curPt.z += m_heightMapRenderObj->getHeightMapHeight(curPt.x, curPt.y, nullptr);
	}

	world.Set( curPt.x, curPt.y, curPt.z );
	if (m_camera->Project( screen, world ) != CameraClass::INSIDE_FRUSTUM) {
		coordInsideFrustum = false;
	} else {
		coordInsideFrustum = true;
	}

	CRect rClient;
	GetClientRect(&rClient);

	//
	// note that the screen coord returned from the project W3D camera
	// gave us a screen coords that range from (-1,-1) bottom left to
	// (1,1) top right ... we are turning that into (0,0) upper left
	// coords now
	//
	Int sx, sy;
	W3DLogicalScreenToPixelScreen( screen.X, screen.Y,
																 &sx, &sy,
																 rClient.right-rClient.left, rClient.bottom-rClient.top );

	newPt->x = rClient.left + sx;
	newPt->y = rClient.top + sy;

	return coordInsideFrustum;
}

// ----------------------------------------------------------------------------
void WbView3d::redraw()
{
	if (m_updateCount > 0) {
		return;
	}
	if (IsIconic()) {
		return;
	}
	if (!IsWindowVisible()) {
		return;
	}
	if (!m_ww3dInited) {
		return;
	}

	setupCamera();

	DEBUG_ASSERTCRASH((m_heightMapRenderObj),("oops"));
	if (m_heightMapRenderObj) {
		if (m_needToLoadRoads) {
			m_heightMapRenderObj->loadRoadsAndBridges(nullptr,FALSE);
			m_heightMapRenderObj->worldBuilderUpdateBridgeTowers( m_assetManager, m_scene );
			m_needToLoadRoads = false;
		}
		const UnsignedInt shoreLineKey = getShoreLineKey();
		if (shoreLineKey != m_shoreLineKey) {
			m_heightMapRenderObj->setShoreLineDetail();
			m_shoreLineKey = shoreLineKey;
		}
		++m_updateCount;
		Int curTicks = GetTickCount();
		RefRenderObjListIterator lightListIt(&m_lightList);
		m_heightMapRenderObj->updateCenter(m_camera, &m_cameraTarget, &lightListIt);
		if (m_heightMapRenderObj->needsRelight()) {
			m_heightMapRenderObj->forceRelight(&lightListIt);
		}
		m_heightMapRenderObj->On_Frame_Update();
		--m_updateCount;

		curTicks = GetTickCount()-curTicks;
//		if (curTicks>2) {
//			WWDEBUG_SAY(("%d ms for updateCenter, %d FPS", curTicks, 1000/curTicks));
//		}
	}
	if (m_drawObject) {
		m_drawObject->setDrawObjects(m_showObjects,
			m_showWaypoints || WaypointTool::isActive(),
			m_showPolygonTriggers || PolygonTool::isActive(),
      m_showBoundingBoxes, m_showSightRanges, m_showWeaponRanges, m_showSoundCircles, m_highlightTestArt, m_showLetterbox);
	}

	WW3D::Update_Logic_Frame_Time(TheFramePacer->getLogicTimeStepMilliseconds());
	WW3D::Sync(WW3D::Get_Fractional_Sync_Milliseconds() >= WWSyncMilliseconds);

	m_buildRedMultiplier += (GetTickCount()-m_time)/500.0f;
	if (m_buildRedMultiplier>4.0f || m_buildRedMultiplier<0) {
		m_buildRedMultiplier = 0;
	}

	render();

	TheFramePacer->update();

	m_time = ::GetTickCount();
}

// ----------------------------------------------------------------------------
void WbView3d::render()
{
	++m_updateCount;

	if (TheParticleSystemManager != nullptr && m_showEffects) {
		// Markers first: an emitter that has been dragged should emit from where it is now,
		// not from where it was when the map was opened.
		syncMapIniEffects();
		syncDamageEffects();
		// The manager falls back to its own clock when there is no GameLogic
		// (ParticleSys.cpp getParticleFrame), so this is safe in the editor.
		TheParticleSystemManager->update();
	}

	// Advance the particle simulation. The editor has no game loop, so this is the only
	// heartbeat there is - one step per repaint, driven by the existing UPDATE_TIME timer
	// at roughly 10 frames a second. Slower than the game's 30, so effects play at about a
	// third speed; that is fine for judging placement and shape, which is what this is for.

	if (WW3D::Begin_Render(true,true,Vector3(0.5f,0.5f,0.5f), TheWaterTransparency->m_minWaterOpacity) == WW3D_ERROR_OK)
	{

		DEBUG_ASSERTCRASH((m_heightMapRenderObj),("oops"));


		if (m_heightMapRenderObj) {
			m_heightMapRenderObj->Set_Hidden((m_showTerrain ? 0 : 1));
			m_heightMapRenderObj->doTextures(true);
		}
		m_scene->Set_Polygon_Mode(SceneClass::FILL);
		// Render 3D scene
		WW3D::Render(m_scene,m_camera);
		Vector3 amb = m_baseBuildScene->Get_Ambient_Light();
		Vector3 newAmb(amb);
		Real mul = m_buildRedMultiplier;
		if (mul>2.0f) mul = 4.0f-mul;
		Real gMul = 2.0-mul;
		newAmb.X *= mul;
		newAmb.Y *= gMul;
		if (newAmb.X>1) newAmb.X = 1;
		m_baseBuildScene->Set_Ambient_Light(newAmb);
		WW3D::Render(m_baseBuildScene,m_camera);
		m_baseBuildScene->Set_Ambient_Light(amb);

		if (m_showWireframe) {
			if (m_heightMapRenderObj) {
				m_heightMapRenderObj->doTextures(false);
				m_scene->Set_Polygon_Mode(SceneClass::LINE);
				// Render 3D scene
				WW3D::Render(m_scene,m_camera);
				WW3D::Render(m_baseBuildScene,m_camera);
				m_heightMapRenderObj->doTextures(true);
			}
		}
		if (m_showObjToolTrackingObj && m_objectToolTrackingObj) {
			m_transparentObjectsScene->Add_Render_Object(m_objectToolTrackingObj);
			DX8TextureCategoryClass::SetForceMultiply(true);
			TheDX8MeshRenderer.Enable_Lighting(false);
			Real lightLevel = 1.0f;
			m_transparentObjectsScene->Set_Ambient_Light(Vector3(lightLevel,lightLevel,lightLevel));
			WW3D::Render(m_transparentObjectsScene, m_camera);
			TheDX8MeshRenderer.Enable_Lighting(true);
			DX8TextureCategoryClass::SetForceMultiply(false);
			m_transparentObjectsScene->Remove_Render_Object(m_objectToolTrackingObj);
		}

		// Draw the 3d obj icons on top of the rest of the data.
		WW3D::Render(m_overlayScene,m_camera);
		//if (mytext) mytext->Render();
		if (m3DFont) {
			drawLabels(nullptr);
		}


		WW3D::End_Render();
	}
	--m_updateCount;
}

// ----------------------------------------------------------------------------
BEGIN_MESSAGE_MAP(WbView3d, WbView)
	//{{AFX_MSG_MAP(WbView3d)
	ON_WM_CREATE()
	ON_WM_PAINT()
	ON_WM_SIZE()
	ON_WM_MOUSEWHEEL()
	ON_WM_TIMER()
	ON_WM_DESTROY()
	ON_WM_SHOWWINDOW()
	ON_COMMAND(ID_VIEW_SHOWWIREFRAME, OnViewShowwireframe)
	ON_UPDATE_COMMAND_UI(ID_VIEW_SHOWWIREFRAME, OnUpdateViewShowwireframe)
	ON_WM_ERASEBKGND()
	ON_COMMAND(ID_VIEW_SHOWENTIRE3DMAP, OnViewShowentire3dmap)
	ON_UPDATE_COMMAND_UI(ID_VIEW_SHOWENTIRE3DMAP, OnUpdateViewShowentire3dmap)
	ON_COMMAND(ID_VIEW_SHOWTOPDOWNVIEW, OnViewShowtopdownview)
	ON_UPDATE_COMMAND_UI(ID_VIEW_SHOWTOPDOWNVIEW, OnUpdateViewShowtopdownview)
	ON_COMMAND(ID_VIEW_SHOWCLOUDS, OnViewShowclouds)
	ON_UPDATE_COMMAND_UI(ID_VIEW_SHOWCLOUDS, OnUpdateViewShowclouds)
	ON_COMMAND(ID_VIEW_SHOWMACROTEXTURE, OnViewShowmacrotexture)
	ON_UPDATE_COMMAND_UI(ID_VIEW_SHOWMACROTEXTURE, OnUpdateViewShowmacrotexture)
	ON_COMMAND(ID_EDIT_SELECTMACROTEXTURE, OnEditSelectmacrotexture)
	ON_COMMAND(ID_VIEW_SHOWSOFTWATER, OnViewShowSoftWater)
	ON_UPDATE_COMMAND_UI(ID_VIEW_SHOWEXTRABLENDS, OnUpdateViewShowExtraBlends)
	ON_COMMAND(ID_VIEW_SHOWEXTRABLENDS, OnViewExtraBlends)
	ON_UPDATE_COMMAND_UI(ID_VIEW_SHOWSOFTWATER, OnUpdateViewShowSoftWater)
	ON_COMMAND(ID_VIEW_SHOWSHADOWS, OnViewShowshadows)
	ON_UPDATE_COMMAND_UI(ID_VIEW_SHOWSHADOWS, OnUpdateViewShowshadows)
	ON_COMMAND(ID_EDIT_SHADOWS, OnEditShadows)
	ON_COMMAND(ID_EDIT_MAPSETTINGS, OnEditMapSettings)
	ON_COMMAND(ID_VIEW_SHOWIMPASSABLEAREAS, OnViewShowimpassableareas)
	ON_UPDATE_COMMAND_UI(ID_VIEW_SHOWIMPASSABLEAREAS, OnUpdateViewShowimpassableareas)
	ON_COMMAND(ID_VIEW_IMPASSABLEAREAOPTIONS, OnImpassableAreaOptions)
	ON_COMMAND(ID_VIEW_PARTIALMAPSIZE_96X96, OnViewPartialmapsize96x96)
	ON_UPDATE_COMMAND_UI(ID_VIEW_PARTIALMAPSIZE_96X96, OnUpdateViewPartialmapsize96x96)
	ON_COMMAND(ID_VIEW_PARTIALMAPSIZE_192X192, OnViewPartialmapsize192x192)
	ON_UPDATE_COMMAND_UI(ID_VIEW_PARTIALMAPSIZE_192X192, OnUpdateViewPartialmapsize192x192)
	ON_COMMAND(ID_VIEW_PARTIALMAPSIZE_160X160, OnViewPartialmapsize160x160)
	ON_UPDATE_COMMAND_UI(ID_VIEW_PARTIALMAPSIZE_160X160, OnUpdateViewPartialmapsize160x160)
	ON_COMMAND(ID_VIEW_PARTIALMAPSIZE_128X128, OnViewPartialmapsize128x128)
	ON_UPDATE_COMMAND_UI(ID_VIEW_PARTIALMAPSIZE_128X128, OnUpdateViewPartialmapsize128x128)
	ON_COMMAND(ID_VIEW_SHOWMODELS, OnViewShowModels)
	ON_UPDATE_COMMAND_UI(ID_VIEW_SHOWMODELS, OnUpdateViewShowModels)
	ON_COMMAND(ID_VIEW_BOUNDINGBOXES, OnViewBoundingBoxes)
	ON_UPDATE_COMMAND_UI(ID_VIEW_BOUNDINGBOXES, OnUpdateViewBoundingBoxes)
	ON_COMMAND(ID_VIEW_SIGHTRANGES, OnViewSightRanges)
	ON_UPDATE_COMMAND_UI(ID_VIEW_SIGHTRANGES, OnUpdateViewSightRanges)
	ON_COMMAND(ID_VIEW_WEAPONRANGES, OnViewWeaponRanges)
	ON_UPDATE_COMMAND_UI(ID_VIEW_WEAPONRANGES, OnUpdateViewWeaponRanges)
	ON_COMMAND(ID_HIGHLIGHT_TESTART, OnHighlightTestArt)
	ON_UPDATE_COMMAND_UI(ID_HIGHLIGHT_TESTART, OnUpdateHighlightTestArt)
	ON_COMMAND(ID_SHOW_LETTERBOX, OnShowLetterbox)
	ON_UPDATE_COMMAND_UI(ID_SHOW_LETTERBOX, OnUpdateShowLetterbox)
	ON_COMMAND(ID_VIEW_GARRISONED, OnViewGarrisoned)
	ON_UPDATE_COMMAND_UI(ID_VIEW_GARRISONED, OnUpdateViewGarrisoned)
	ON_COMMAND(ID_VIEW_LAYERS_LIST, OnViewLayersList)
	ON_UPDATE_COMMAND_UI(ID_VIEW_LAYERS_LIST, OnUpdateViewLayersList)
	ON_COMMAND(ID_VIEW_SHOWMAPBOUNDARIES, OnViewShowMapBoundaries)
	ON_UPDATE_COMMAND_UI(ID_VIEW_SHOWMAPBOUNDARIES, OnUpdateViewShowMapBoundaries)
	ON_COMMAND(ID_VIEW_SHOWAMBIENTSOUNDS, OnViewShowAmbientSounds)
	ON_UPDATE_COMMAND_UI(ID_VIEW_SHOWAMBIENTSOUNDS, OnUpdateViewShowAmbientSounds)
  ON_COMMAND(ID_VIEW_SHOW_SOUND_CIRCLES, OnViewShowSoundCircles)
  ON_UPDATE_COMMAND_UI(ID_VIEW_SHOW_SOUND_CIRCLES, OnUpdateViewShowSoundCircles)
	ON_COMMAND(ID_VIEW_SHOWWAYPOINTS,        OnViewShowwaypointsRefresh)
	ON_COMMAND(ID_VIEW_SHOWPOLYGONTRIGGERS,  OnViewShowpolygontriggersRefresh)
	//}}AFX_MSG_MAP
END_MESSAGE_MAP()

// ----------------------------------------------------------------------------
// WbView3d drawing

void WbView3d::OnDraw(CDC* pDC)
{
	// Not used.  See OnPaint.
}

// ----------------------------------------------------------------------------
// WbView3d diagnostics

#ifdef RTS_DEBUG
// ----------------------------------------------------------------------------
void WbView3d::AssertValid() const
{
	WbView::AssertValid();
}

// ----------------------------------------------------------------------------
void WbView3d::Dump(CDumpContext& dc) const
{
	WbView::Dump(dc);
}
#endif //RTS_DEBUG

// ----------------------------------------------------------------------------
void WbView3d::initWW3D()
{
	// only want to do once per instance, but do lazily.
	if (!m_ww3dInited) {



		m_ww3dInited = true;

		WWMath::Init();

		WW3D::Set_Prelit_Mode(WW3D::PRELIT_MODE_VERTEX);

		initAssets();
		WW3D::Init(m_hWnd);
		WW3D::Set_Prelit_Mode( WW3D::PRELIT_MODE_LIGHTMAP_MULTI_PASS );
		WW3D::Set_Collision_Box_Display_Mask(0x00);	///<set to 0xff to make collision boxes visible

		bogusTacticalView.setWidth(m_actualWinSize.x);
		bogusTacticalView.setHeight(m_actualWinSize.y);
		bogusTacticalView.setOrigin(0,0);
		if (WW3D::Set_Render_Device(0, m_actualWinSize.x, m_actualWinSize.y, 32, true, true) != WW3D_ERROR_OK)
		{
			// Getting the device at the default bit depth (32) didn't work, so try
			// getting a 16 bit display.  (Voodoo 1-3 only supported 16 bit.) jba.
			if (WW3D::Set_Render_Device(0, m_actualWinSize.x, m_actualWinSize.y, 16, true, true) != WW3D_ERROR_OK)
			{
				DEBUG_CRASH(("Couldn't set render device."));
			}
		}

		IDirect3DDevice8* pDev = DX8Wrapper::_Get_D3D_Device8();
		if (pDev) {

//			CDC* pDC = GetDC();
			LOGFONT logFont;
			logFont.lfHeight = 20;
			logFont.lfWidth = 0;
			logFont.lfEscapement = 0;
			logFont.lfOrientation = 0;
			logFont.lfWeight = FW_REGULAR;
			logFont.lfItalic = FALSE;
			logFont.lfUnderline = FALSE;
			logFont.lfStrikeOut = FALSE;
			logFont.lfCharSet = ANSI_CHARSET;
			logFont.lfOutPrecision = OUT_DEFAULT_PRECIS;
			logFont.lfClipPrecision = CLIP_DEFAULT_PRECIS;
			logFont.lfQuality = DEFAULT_QUALITY;
			logFont.lfPitchAndFamily = DEFAULT_PITCH;
			strcpy(logFont.lfFaceName, "Arial");

			HFONT hFont = CreateFontIndirect(&logFont);
			if (hFont) {
				D3DXCreateFont(pDev, hFont, &m3DFont);
				DeleteObject(hFont);
			} else {
				m3DFont = nullptr;
			}

		} else {
			m3DFont = nullptr;
		}

		WW3D::Enable_Static_Sort_Lists(true);
		WW3D::Set_Thumbnail_Enabled(false);
		WW3D::Set_Screen_UV_Bias( TRUE );  ///< this makes text look good :)

		W3DShaderManager::init();
		init3dScene();
		m_layer = new LayerClass( m_scene, m_camera );
		m_buildLayer = new LayerClass( m_baseBuildScene, m_camera );
		m_intersector = new IntersectionClass();
		m_drawObject = new DrawObject();
		m_overlayScene->Add_Render_Object(m_drawObject);
		// Added after m_drawObject so particles land on top of the editor's own overlay.
		m_particleRenderObj = NEW_REF(ParticlePreviewRenderObj, ());
		m_overlayScene->Add_Render_Object(m_particleRenderObj);

#if 1
		TheWritableGlobalData->m_useShadowVolumes = true;
		TheWritableGlobalData->m_useShadowDecals = true;
		TheWritableGlobalData->m_enableBehindBuildingMarkers = false;	//this is only for the game.
		if (TheW3DShadowManager==nullptr)
		{	TheW3DShadowManager = new W3DShadowManager;
 			TheW3DShadowManager->init();
		}
#endif
		updateLights();
		resetRenderObjects();
	}
}

// ----------------------------------------------------------------------------
// WbView3d message handlers

// ----------------------------------------------------------------------------
int WbView3d::OnCreate(LPCREATESTRUCT lpCreateStruct)
{
	if (WbView::OnCreate(lpCreateStruct) == -1)
		return -1;

	// install debug callbacks
	WWDebug_Install_Message_Handler(WWDebug_Message_Callback);
	WWDebug_Install_Assert_Handler(WWAssert_Callback);

	m_timer = SetTimer(0, UPDATE_TIME, nullptr);

	initWW3D();
	TheWritableGlobalData->m_useCloudMap = AfxGetApp()->GetProfileInt("GameOptions", "cloudMap", 0);
	AfxGetApp()->WriteProfileInt("GameOptions", "cloudMap", TheGlobalData->m_useCloudMap);	// Just in case it wasn't already there
 	m_partialMapSize = AfxGetApp()->GetProfileInt("GameOptions", "partialMapSize", 97);

	m_showLayersList = AfxGetApp()->GetProfileInt(MAIN_FRAME_SECTION, "ShowLayersList", 0);
	m_showMapBoundaries = AfxGetApp()->GetProfileInt(MAIN_FRAME_SECTION, "ShowMapBoundaries", 0);
	m_showAmbientSounds = AfxGetApp()->GetProfileInt(MAIN_FRAME_SECTION, "ShowAmbientSounds", 0);
  m_showSoundCircles = AfxGetApp()->GetProfileInt(MAIN_FRAME_SECTION, "ShowSoundCircles", 0);

	DrawObject::setDoBoundaryFeedback(m_showMapBoundaries);
	DrawObject::setDoAmbientSoundFeedback(m_showAmbientSounds);
	return 0;
}

// ----------------------------------------------------------------------------
void WbView3d::OnPaint()
{

	PAINTSTRUCT ps;
	HDC hdc = ::BeginPaint(m_hWnd, &ps);
	if (!m_firstPaint) {
		redraw();
	}
	drawLabels(hdc);
	::EndPaint(m_hWnd, &ps);
	if (m_firstPaint) {
		CMainFrame::GetMainFrame()->adjustWindowSize();
		m_firstPaint = false;
	}
	DX8Wrapper::SetCleanupHook(this);

}

//////////////////////////////////////////////////////////////////////////
/// Draw a (not very good) circle into the hdc
void WbView3d::drawCircle( HDC hdc, const Coord3D & centerPoint, Real radius, COLORREF color )
{
  CPoint rulerPoints[2];
  Coord3D pnt;
  Real angle = 0.0f;
  Real inc = PI/4.0f;

  // Create and select a correctly colored pen. Remember the old one so that it can be restored.
  HPEN pen = CreatePen(PS_SOLID, 2, color);
  HPEN penOld = (HPEN)SelectObject(hdc, pen);


  // Get the starting point on the circumference of the circle.
  pnt.x = centerPoint.x + radius * (Real)cosf(angle);
  pnt.y = centerPoint.y + radius * (Real)sinf(angle);
  pnt.z = centerPoint.z;
  docToViewCoords(pnt, &rulerPoints[0]);

  angle += inc;
  for(; angle <= 2.0f * PI; angle += inc) {
		// Get a new point on the circumference of the circle.
		pnt.x = centerPoint.x + radius * (Real)cosf(angle);
    pnt.y = centerPoint.y + radius * (Real)sinf(angle);
    pnt.z = centerPoint.z;

    docToViewCoords(pnt, &rulerPoints[1]);

    ::Polyline(hdc, rulerPoints, 2);

    // Remember the last point to use as the starting point for the next line.
    rulerPoints[0].x = rulerPoints[1].x;
    rulerPoints[0].y = rulerPoints[1].y;
  }

  // Restore previous pen.
  SelectObject(hdc, penOld);
  // Delete new pen.
  DeleteObject(pen);
}


void WbView3d::drawLabels()
{
	CDC * pDC = GetDC();
	drawLabels(pDC->m_hDC);
	ReleaseDC(pDC);
}

/// This is actually draw any 2d graphics and/or feedback.
void WbView3d::drawLabels(HDC hdc)
{
	Coord3D selectedPos;	//position of selected object
	Real	selectedRadius=120.0f;	//default distance of lightfeeback model from object
	selectedPos.x=0;selectedPos.y=0;selectedPos.z=0;

	// Draw labels.
	MapObject *pMapObj;
	if (isNamesVisible())
	{
		for (pMapObj = MapObject::getFirstMapObject(); pMapObj; pMapObj = pMapObj->getNext()) {
			AsciiString name;
			Coord3D pos;

			if (pMapObj->getFlags() & FLAG_DONT_RENDER) {
				continue;
			}

			if (m_doLightFeedback && pMapObj->isSelected())
			{	//find out position of selected object in order to use it for light feedback tracking.
				selectedPos=*pMapObj->getLocation();
				selectedPos.z = m_heightMapRenderObj->getHeightMapHeight(selectedPos.x, selectedPos.y, nullptr);
				RenderObjClass *selRobj=pMapObj->getRenderObj();
				if (selRobj)
				{
					SphereClass sphere;
					selRobj->Get_Obj_Space_Bounding_Sphere(sphere);
					selectedRadius=sphere.Radius + sphere.Center.Length()+20.0f;
				}

			}

			if (pMapObj->isWaypoint() && m_showWaypoints) {
				name = pMapObj->getWaypointName();
				pos = *pMapObj->getLocation();
				pos.z = m_heightMapRenderObj->getHeightMapHeight(pos.x, pos.y, nullptr);
			} else if (pMapObj->getThingTemplate() && !(pMapObj->getFlags() & (FLAG_ROAD_FLAGS|FLAG_BRIDGE_FLAGS)) &&
								 pMapObj->getRenderObj() == nullptr && !pMapObj->getThingTemplate()->isKindOf(KINDOF_OPTIMIZED_TREE)) {
				name = pMapObj->getThingTemplate()->getName();
				pos = *pMapObj->getLocation();
				pos.z += m_heightMapRenderObj->getHeightMapHeight(pos.x, pos.y, nullptr);
			}
			Int i;
			for (i=0; i<4; i++) {
				Bool exists;
				switch(i) {
					case 0 : break;
					case 1: name = pMapObj->getProperties()->getAsciiString(TheKey_waypointPathLabel1, &exists); break;
					case 2: name = pMapObj->getProperties()->getAsciiString(TheKey_waypointPathLabel2, &exists); break;
					case 3: name = pMapObj->getProperties()->getAsciiString(TheKey_waypointPathLabel3, &exists); break;
					default: name.clear();
				}
				if (!name.isEmpty() && m_showWaypoints) {
					CPoint pt;
					Vector3 world, screen;
					world.Set( pos.x+MAP_XY_FACTOR/2, pos.y, pos.z );
					if (CameraClass::INSIDE_FRUSTUM != m_camera->Project( screen, world )) {
						continue;
					}
					if (!name.isEmpty()) {
						CPoint pt;
						Vector3 world, screen;
						world.Set( pos.x+MAP_XY_FACTOR/2, pos.y, pos.z );
						if (CameraClass::INSIDE_FRUSTUM != m_camera->Project( screen, world )) {
							continue;
						}

						CRect rClient;
						GetClientRect(&rClient);

						//
						// note that the screen coord returned from the project W3D camera
						// gave us a screen coords that range from (-1,-1) bottom left to
						// (1,1) top right ... we are turning that into (0,0) upper left
						// coords now
						//
						Int sx, sy;
						W3DLogicalScreenToPixelScreen( screen.X, screen.Y,
																					 &sx, &sy,
																					 rClient.right-rClient.left, rClient.bottom-rClient.top );
						pt.x = rClient.left+sx;
						pt.y = rClient.top+sy;
						pt.y += i*15;

						Int red, green;
						if (i==0) {
							red = 0; green = 255;
						} else {
							red = 255, green = 0;
						}

						if (m3DFont && !hdc) {
							RECT rct;
							pt.y -= 5;
							pt.x += 1;
							rct.top = rct.bottom = pt.y;
							rct.left = rct.right = pt.x;
							m3DFont->DrawText(name.str(), name.getLength(), &rct,
								DT_LEFT | DT_NOCLIP | DT_TOP | DT_SINGLELINE, 0xAF000000 + (red<<16) + (green<<8));

						} else if (!m3DFont) {
							//docToViewCoords(pos, &pt);
							::SetBkMode(hdc, TRANSPARENT);
							pt.y -= 5;
							pt.x += 1;
							::SetTextColor(hdc, RGB(red,green,0));
							::TextOut(hdc, pt.x, pt.y, name.str(), name.getLength());
						}
					}
				}
			}
		}
	}

	// Draw tracking box.
	if (hdc && m_doRectFeedback) {
		CBrush brush;
		// green brush for drawing the grid.
		brush.CreateSolidBrush(RGB(0,255,0));
		::FrameRect(hdc, &m_feedbackBox, (HBRUSH)brush.GetSafeHandle());
	}

	if (hdc && m_doRulerFeedback) {
		if (m_doRulerFeedback == RULER_LINE) {
      // Change world coords to screen viewport coords.
      CPoint rulerPoints[2];
      docToViewCoords(m_rulerPoints[0], &rulerPoints[0]);
      docToViewCoords(m_rulerPoints[1], &rulerPoints[1]);

      // Create and select a green pen. Remember the old one so that it can be restored.
      HPEN pen = CreatePen(PS_SOLID, 2, RGB(0,255,0));
      HPEN penOld = (HPEN)SelectObject(hdc, pen);
      // Draw the line ruler.
			::Polyline(hdc, rulerPoints, 2);

      // Restore previous pen.
      SelectObject(hdc, penOld);
      // Delete new pen.
      DeleteObject(pen);
		} else if (m_doRulerFeedback == RULER_CIRCLE) {
      drawCircle( hdc, m_rulerPoints[0], m_rulerLength, RGB( 0, 255, 0 ) );
		}
	}

	if (hdc && m_doLightFeedback)
	{	//Draw Lines to indicate the direction of each light source
//		Int LightColors[MAX_GLOBAL_LIGHTS]={RGB(255,0,0),RGB(0,255,0),RGB(0,0,255)};

		for (Int lIndex=0; lIndex<MAX_GLOBAL_LIGHTS; lIndex++)
		{
			Vector3 worldStart, screenStart;	//start of line
			Vector3 worldEnd,	screenEnd;		//end of line

			worldStart.Set( selectedPos.x, selectedPos.y, selectedPos.z );
			worldEnd.Set(selectedPos.x - m_lightDirection[lIndex].x*selectedRadius,
						selectedPos.y - m_lightDirection[lIndex].y*selectedRadius,
						selectedPos.z - m_lightDirection[lIndex].z*selectedRadius);

			if (m_lightFeedbackMesh[lIndex] == nullptr)
			{	char nameBuf[64];
				snprintf(nameBuf, ARRAY_SIZE(nameBuf), "WB_LIGHT%d", lIndex+1);
				m_lightFeedbackMesh[lIndex]=WW3DAssetManager::Get_Instance()->Create_Render_Obj(nameBuf);
			}
			if (m_lightFeedbackMesh[lIndex]==nullptr) {
				break;
			}
			Matrix3D lightMat;

			lightMat.Look_At(worldEnd,worldStart,0);
			lightMat.Set_Translation(worldEnd);

			m_lightFeedbackMesh[lIndex]->Add(m_scene);
			m_lightFeedbackMesh[lIndex]->Set_Transform(lightMat);
#ifdef DRAW_LIGHT_DIRECTION_RAYS
			if (CameraClass::INSIDE_FRUSTUM == m_camera->Project( screenStart, worldStart ) &&
				CameraClass::INSIDE_FRUSTUM == m_camera->Project( screenEnd, worldEnd ))
			{
				CRect rClient;
				GetClientRect(&rClient);

				//
				// note that the screen coord returned from the project W3D camera
				// gave us a screen coords that range from (-1,-1) bottom left to
				// (1,1) top right ... we are turning that into (0,0) upper left
				// coords now
				//
				Int sxStart, syStart;
				Int sxEnd, syEnd;

				W3DLogicalScreenToPixelScreen( screenStart.X, screenStart.Y, &sxStart, &syStart,rClient.right-rClient.left, rClient.bottom-rClient.top );
				W3DLogicalScreenToPixelScreen( screenEnd.X, screenEnd.Y, &sxEnd, &syEnd,rClient.right-rClient.left, rClient.bottom-rClient.top );

				POINT rayPoints[2];

				rayPoints[0].x = rClient.left+sxStart;
				rayPoints[0].y= rClient.top+syStart;

				rayPoints[1].x = rClient.left+sxEnd;
				rayPoints[1].y= rClient.top+syEnd;

				HPEN pen=CreatePen( PS_SOLID,2, LightColors[lIndex]);
				HPEN penOld = (HPEN)SelectObject(hdc, pen);
				Polyline(hdc,rayPoints,2);
				SelectObject(hdc, penOld);	//restore previous pen
				DeleteObject(pen);	//delete new pen
			}
#endif	//DRAW_LIGHT_DIRECTION_RAYS
		}
	}
	else
	{	if (!m_doLightFeedback)
		{	//not in light feedback mode.  Make sure the temporary feedback models are gone

			for (Int lIndex=0; lIndex<MAX_GLOBAL_LIGHTS; lIndex++)
			{
				if (m_lightFeedbackMesh[lIndex] != nullptr)
				{	m_lightFeedbackMesh[lIndex]->Remove();
					REF_PTR_RELEASE(m_lightFeedbackMesh[lIndex]);
				}
			}
		}
	}

	ShapeFillTool::drawOverlayStatic(nullptr, this);
}


// ----------------------------------------------------------------------------
void WbView3d::OnSize(UINT nType, int cx, int cy)
{
	WbView::OnSize(nType, cx, cy);

}

// ----------------------------------------------------------------------------
BOOL WbView3d::OnMouseWheel(UINT nFlags, short zDelta, CPoint pt)
{
	if (m_trackingMode == TRACK_NONE) {

		//WST 11/21/02 New Triple speed camera zoom request by designers
		if (getCurrentZoom() > 2.0f)
		{
			m_mouseWheelOffset += zDelta;
		}
		else if (getCurrentZoom() > 1.0f)
		{
			m_mouseWheelOffset += zDelta/2;
		}
		else
		{
			m_mouseWheelOffset += zDelta/8;
		}

		MSG msg;
		while (::PeekMessage(&msg, m_hWnd, WM_MOUSEWHEEL, WM_MOUSEWHEEL, PM_REMOVE)) {
			zDelta = (short) HIWORD(msg.wParam);    // wheel rotation
			m_mouseWheelOffset += zDelta;
		}
		redraw();
		updateHysteresis();
		drawLabels();
		CMainFrame::GetMainFrame()->handleCameraChange();
	}
	return true;
}

// ----------------------------------------------------------------------------
void WbView3d::setDefaultCamera()
{

	m_mouseWheelOffset = 0;
	m_cameraAngle = 0;
	m_FXPitch = 1.0f;
	if (m_centerPt.X < 0) m_centerPt.X = 0;
	if (m_centerPt.Y < 0) m_centerPt.Y = 0;
	CWorldBuilderDoc *pDoc = CWorldBuilderDoc::GetActiveDoc();
	if (pDoc) {
		WorldHeightMapEdit *pMap = pDoc->GetHeightMap();
		if (pMap) {
			if (m_centerPt.X > pMap->getXExtent()) {
				m_centerPt.X = pMap->getXExtent();
			}
			if (m_centerPt.Y > pMap->getYExtent()) {
				m_centerPt.Y = pMap->getYExtent();
			}
		}
	}
	m_groundLevel = 10.0;
	Coord3D pos;
	pos.x = m_centerPt.X;
	pos.y = m_centerPt.Y;
	pos.z = m_centerPt.Z;
	AsciiString startingCamName = TheNameKeyGenerator->keyToName(TheKey_InitialCameraPosition);
	MapObject *pMapObj = MapObject::getFirstMapObject();
	while (pMapObj) {
		if (pMapObj->isWaypoint()) {
			if (startingCamName == pMapObj->getWaypointName()) {
				pos = *pMapObj->getLocation();
			}
		}
		pMapObj = pMapObj->getNext();
	}

	if (m_heightMapRenderObj) {
		m_groundLevel = m_heightMapRenderObj->getHeightMapHeight(pos.x, pos.y, nullptr);
	}

	//m_cameraOffset.z = m_groundLevel+TheGlobalData->m_cameraHeight;
	m_cameraOffset.z = m_groundLevel+TheGlobalData->m_maxCameraHeight;
	m_cameraOffset.y = -(m_cameraOffset.z / tan(TheGlobalData->m_cameraPitch * (PI / 180.0)));
	m_cameraOffset.x = -(m_cameraOffset.y * tan(TheGlobalData->m_cameraYaw * (PI / 180.0)));

	m_cameraOffset.x *= 1.0f;
	m_cameraOffset.y *= 1.0f;
	m_cameraOffset.z *= 1.0f;
	/*
	m_cameraOffset.x *= TheGlobalData->m_maxZoom;
	m_cameraOffset.y *= TheGlobalData->m_maxZoom;
	m_cameraOffset.z *= TheGlobalData->m_maxZoom;
	*/

	redraw();
	drawLabels();
	CMainFrame::GetMainFrame()->handleCameraChange();
}

// ----------------------------------------------------------------------------
void WbView3d::rotateCamera(Real delta)
{
	if (m_projection) return; // camera doesn't rotate in top down view.
	m_cameraAngle += delta;
	redraw();
	drawLabels();
	CMainFrame::GetMainFrame()->handleCameraChange();
}

// ----------------------------------------------------------------------------
void WbView3d::pitchCamera(Real delta)
{
	if (m_projection) return; // camera doesn't pitch in top down view.
	m_FXPitch += delta;
	redraw();
	drawLabels();
	CMainFrame::GetMainFrame()->handleCameraChange();
}

// ----------------------------------------------------------------------------
void WbView3d::setCameraPitch(Real absolutePitch)
{
	if (m_projection) return; // camera doesn't pitch in top down view.
	m_FXPitch = absolutePitch;
	redraw();
	drawLabels();
	CMainFrame::GetMainFrame()->handleCameraChange();
}

// ----------------------------------------------------------------------------
// TheSuperHackers @feature Nemellud 07/12/2026 EmbeddedMode: the camera of setDefaultCamera, but at a
// chosen spot. setDefaultCamera takes its ground height from InitialCameraPosition when the map has
// one and clamps the centre out of the border, so it cannot aim anywhere else. The ground height is
// taken the way setupCamera takes it, so the camera ends up m_maxCameraHeight above that ground.
Real WbView3d::setGameCameraAt(Real worldX, Real worldY, Real angleRad)
{
	m_mouseWheelOffset = 0;
	m_cameraAngle = angleRad;
	m_FXPitch = 1.0f;
	// m_centerPt is in cells from the corner of the playable area, like a map object's location / 10
	m_centerPt.X = worldX / MAP_XY_FACTOR;
	m_centerPt.Y = worldY / MAP_XY_FACTOR;
	constrainCenterPt();

	m_groundLevel = 10.0;
	if (m_heightMapRenderObj) {
		m_groundLevel = getHeightAroundPos(m_heightMapRenderObj, worldX, worldY);
	}
	m_cameraOffset.z = m_groundLevel+TheGlobalData->m_maxCameraHeight;
	m_cameraOffset.y = -(m_cameraOffset.z / tan(TheGlobalData->m_cameraPitch * (PI / 180.0)));
	m_cameraOffset.x = -(m_cameraOffset.y * tan(TheGlobalData->m_cameraYaw * (PI / 180.0)));

	redraw();
	updateHysteresis();
	drawLabels();
	CMainFrame::GetMainFrame()->handleCameraChange();
	return m_cameraOffset.z - m_groundLevel;
}

// ----------------------------------------------------------------------------
Real WbView3d::getCameraPitch()
{
	return m_FXPitch;
}


//WST 10.17.2002 ----------------------------------------------------------------------------
Real WbView3d::getCurrentZoom()
{
	float zOffset = - m_mouseWheelOffset / 1200; //WST 11/21/02 new triple speed camera zoom.
	Real zoom = 1.0f;
	if (zOffset != 0) {
		Real zPos = (m_cameraOffset.length()-m_groundLevel)/m_cameraOffset.length();
		Real zAbs = zOffset + zPos;
		if (zAbs<0) zAbs = -zAbs;
		if (zAbs<0.01) zAbs = 0.01f;
		//DEBUG_LOG(("zOffset = %.2f, zAbs = %.2f, zPos = %.2f", zOffset, zAbs, zPos));
		if (zOffset > 0) {
			zOffset *= zAbs;
		}	else if (zOffset < -0.3f) {
			zOffset = -0.15f + zOffset/2.0f;
		}
		if (zOffset < -0.6f) {
			zOffset = -0.3f + zOffset/2.0f;
		}
		//DEBUG_LOG(("zOffset = %.2f", zOffset));
		zoom = zAbs;
	}
	return zoom;
}

// ----------------------------------------------------------------------------
void WbView3d::OnTimer(UINT nIDEvent)
{
	// The z-order glue rides along on this tick. The foreground hook that normally keeps
	// the map under its panels only delivers when this thread pumps messages, and a
	// terrain Apply or a map resize runs to completion without pumping at all - so
	// something can slide between the two windows and stay there. Two GetWindow calls
	// ten times a second close that gap.
	{
		CMainFrame* pFrame = (CMainFrame*)AfxGetMainWnd();
		if (pFrame != NULL) pFrame->checkZOrderGlue();
	}

	if (getLastDrawTime()+UPDATE_TIME<::GetTickCount())
	{
		Invalidate(false);
	}
}

// ----------------------------------------------------------------------------
void WbView3d::OnDestroy()
{
	killTheTimer();
	WbView::OnDestroy();
}

// ----------------------------------------------------------------------------
void WbView3d::OnShowWindow(BOOL bShow, UINT nStatus)
{
	WbView::OnShowWindow(bShow, nStatus);
}

//=============================================================================
// CWorldBuilderView::scroll
//=============================================================================
/** Scrolls the window. */
//=============================================================================
void WbView3d::scrollInView(Real xScroll, Real yScroll, Bool end)
{
	m_centerPt.X += xScroll;
	m_centerPt.Y += yScroll;
	constrainCenterPt();
	redraw();
	drawLabels();
	if (end)
		WbDoc()->syncViewCenters(m_centerPt.X, m_centerPt.Y);
	CMainFrame::GetMainFrame()->handleCameraChange();
}

void WbView3d::OnViewShowwireframe()
{
	m_showWireframe = !m_showWireframe;
	::AfxGetApp()->WriteProfileInt(MAIN_FRAME_SECTION, "ShowWireframe", m_showWireframe?1:0);
}

void WbView3d::OnUpdateViewShowwireframe(CCmdUI* pCmdUI)
{
	pCmdUI->SetCheck(m_showWireframe?1:0);

}

BOOL WbView3d::OnEraseBkgnd(CDC* pDC)
{
	// Never erase the background.  The 3d view always draws the entire
	// window, so erasing just makes it flicker.  jba.
	return true; // act like we erased.
}

void WbView3d::OnViewShowentire3dmap()
{
	m_showEntireMap = !m_showEntireMap;
	IRegion2D range = {0,0,0,0};
	this->updateHeightMapInView(WbDoc()->GetHeightMap(), false, range);
	Invalidate(false);
	::AfxGetApp()->WriteProfileInt(MAIN_FRAME_SECTION, "ShowEntireMap", m_showEntireMap?1:0);
}

void WbView3d::OnUpdateViewShowentire3dmap(CCmdUI* pCmdUI)
{
	pCmdUI->SetCheck(m_showEntireMap?1:0);
}

void WbView3d::OnViewShowtopdownview()
{
	m_projection = !m_projection;
	m_heightMapRenderObj->setFlattenHeights(m_projection);
	invalObjectInView(nullptr);
	::AfxGetApp()->WriteProfileInt(MAIN_FRAME_SECTION, "ShowTopDownView", m_projection?1:0);
	ShapeFillOptions::updateTopDownState();
}

void WbView3d::OnUpdateViewShowtopdownview(CCmdUI* pCmdUI)
{
	pCmdUI->SetCheck(m_projection?1:0);
}

void WbView3d::setTopDownProjection(bool enable)
{
	if (m_projection == enable) return;
	m_projection = enable;
	if (m_heightMapRenderObj) m_heightMapRenderObj->setFlattenHeights(m_projection);
	invalObjectInView(nullptr);
	::AfxGetApp()->WriteProfileInt(MAIN_FRAME_SECTION, "ShowTopDownView", m_projection?1:0);
	ShapeFillOptions::updateTopDownState();
}

void WbView3d::OnViewShowclouds()
{
	TheWritableGlobalData->m_useCloudMap = !TheGlobalData->m_useCloudMap;
	AfxGetApp()->WriteProfileInt("GameOptions", "cloudMap", TheGlobalData->m_useCloudMap);
}

void WbView3d::OnUpdateViewShowclouds(CCmdUI* pCmdUI)
{
	pCmdUI->SetCheck(TheGlobalData->m_useCloudMap?1:0);
}

void WbView3d::OnViewShowmacrotexture()
{
	Bool show = !TheGlobalData->m_useLightMap;
	TheWritableGlobalData->m_useLightMap = show;
}

void WbView3d::OnUpdateViewShowmacrotexture(CCmdUI* pCmdUI)
{
	pCmdUI->SetCheck(TheGlobalData->m_useLightMap?1:0);
}

void WbView3d::OnEditSelectmacrotexture()
{
	SelectMacrotexture dlg;

	// The macrotexture dialog sets the macrotexture in the 3d engine.
	dlg.DoModal();

}

void WbView3d::OnViewShowshadows()
{
	m_showShadows = !m_showShadows;

	TheWritableGlobalData->m_useShadowDecals = m_showShadows;
	TheWritableGlobalData->m_useShadowVolumes = m_showShadows;

	if (m_showShadows) {
		int w,h,bits;
		Bool windowed;
		WW3D::Get_Device_Resolution(w,h,bits,windowed);

		if (bits != 32) {
			::AfxMessageBox("Shadows require a 32 bit color desktop.", IDOK);
			m_showShadows = false;
			TheWritableGlobalData->m_useShadowDecals = false;
			TheWritableGlobalData->m_useShadowVolumes = false;
		} else {
			resetRenderObjects();
			invalObjectInView(nullptr);
			redraw();
		}
	} else {
		TheW3DShadowManager->removeAllShadows();
	}
	::AfxGetApp()->WriteProfileInt(MAIN_FRAME_SECTION, "ShowShadows", m_showShadows?1:0);
}

void WbView3d::OnUpdateViewShowshadows(CCmdUI* pCmdUI)
{
	pCmdUI->SetCheck(m_showShadows?1:0);
}

void WbView3d::OnViewShowSoftWater()
{
	TheWritableGlobalData->m_showSoftWaterEdge = !TheGlobalData->m_showSoftWaterEdge;
	if (TheGlobalData->m_showSoftWaterEdge)
	{	//we just turned it on, so recompute shoreline tiles since they may not exist.
		TheTerrainRenderObject->updateShorelineTiles(0,0,WbDoc()->GetHeightMap()->getXExtent()-1,WbDoc()->GetHeightMap()->getYExtent()-1,
			WbDoc()->GetHeightMap());
	}

	::AfxGetApp()->WriteProfileInt(MAIN_FRAME_SECTION, "ShowSoftWater", TheGlobalData->m_showSoftWaterEdge ? 1 : 0);
}

void WbView3d::OnUpdateViewShowSoftWater(CCmdUI* pCmdUI)
{
	pCmdUI->SetCheck(TheGlobalData->m_showSoftWaterEdge ? 1 : 0);
}

void WbView3d::OnViewExtraBlends()
{
	if (TheGlobalData->m_use3WayTerrainBlends==1)
		TheWritableGlobalData->m_use3WayTerrainBlends = 2;	//debug mode which draws the tiles in black
	else
		TheWritableGlobalData->m_use3WayTerrainBlends = 1;

	::AfxGetApp()->WriteProfileInt(MAIN_FRAME_SECTION, "ShowExtraBlends", TheGlobalData->m_use3WayTerrainBlends > 1 ? 1 : 0);
}

void WbView3d::OnUpdateViewShowExtraBlends(CCmdUI* pCmdUI)
{
	pCmdUI->SetCheck(TheGlobalData->m_use3WayTerrainBlends > 1 ? 1 : 0);
}

void WbView3d::OnEditMapSettings()
{
	MapSettings dlg;

	if (dlg.DoModal() == IDOK) {
		resetRenderObjects();
		invalObjectInView(nullptr);
	}
}

void WbView3d::OnEditShadows()
{
	if (!m_showShadows) {
		OnViewShowshadows(); // turn them on.
	}
	ShadowOptions dlg;
	dlg.DoModal();
}

void WbView3d::OnViewShowModels()
{
	setShowModels(!getShowModels());
	::AfxGetApp()->WriteProfileInt(MAIN_FRAME_SECTION, "ShowModels", getShowModels()?1:0);
	resetRenderObjects();
	invalObjectInView(nullptr);
	Invalidate(false);
}
void WbView3d::OnUpdateViewShowModels(CCmdUI* pCmdUI)
{
	pCmdUI->SetCheck(getShowModels()?1:0);
}

// MLL C&C3
void WbView3d::OnViewBoundingBoxes()
{
	setShowBoundingBoxes(!getShowBoundingBoxes());
	::AfxGetApp()->WriteProfileInt(MAIN_FRAME_SECTION, "ShowBoundingBoxes", getShowBoundingBoxes()?1:0);
	resetRenderObjects();
	invalObjectInView(nullptr);
	Invalidate(false);
}
// MLL C&C3
void WbView3d::OnUpdateViewBoundingBoxes(CCmdUI* pCmdUI)
{
	pCmdUI->SetCheck(getShowBoundingBoxes()?1:0);
}


// MLL C&C3
void WbView3d::OnViewSightRanges()
{
	setShowSightRanges(!getShowSightRanges());
	::AfxGetApp()->WriteProfileInt(MAIN_FRAME_SECTION, "ShowSightRanges", getShowSightRanges()?1:0);
	resetRenderObjects();
	invalObjectInView(nullptr);
	Invalidate(false);
}
// MLL C&C3
void WbView3d::OnUpdateViewSightRanges(CCmdUI* pCmdUI)
{
	pCmdUI->SetCheck(getShowSightRanges()?1:0);
}

// MLL C&C3
void WbView3d::OnViewWeaponRanges()
{
	setShowWeaponRanges(!getShowWeaponRanges());
	::AfxGetApp()->WriteProfileInt(MAIN_FRAME_SECTION, "ShowWeaponRanges", getShowWeaponRanges()?1:0);
	resetRenderObjects();
	invalObjectInView(nullptr);
	Invalidate(false);
}
// MLL C&C3
void WbView3d::OnUpdateViewWeaponRanges(CCmdUI* pCmdUI)
{
	pCmdUI->SetCheck(getShowWeaponRanges()?1:0);
}

// MLL C&C3
void WbView3d::OnHighlightTestArt()
{
	setHighlightTestArt(!getHighlightTestArt());
	::AfxGetApp()->WriteProfileInt(MAIN_FRAME_SECTION, "HighlightTestArt", getHighlightTestArt()?1:0);
	resetRenderObjects();
	invalObjectInView(nullptr);
	Invalidate(false);
}
// MLL C&C3
void WbView3d::OnUpdateHighlightTestArt(CCmdUI* pCmdUI)
{
	pCmdUI->SetCheck(getHighlightTestArt()?1:0);
}


// MLL C&C3
void WbView3d::OnShowLetterbox()
{
	setShowLetterbox(!getShowLetterbox());
	::AfxGetApp()->WriteProfileInt(MAIN_FRAME_SECTION, "ShowLetterBox", getShowLetterbox()?1:0);
}
// MLL C&C3
void WbView3d::OnUpdateShowLetterbox(CCmdUI* pCmdUI)
{
	pCmdUI->SetCheck(getShowLetterbox()?1:0);
}


void WbView3d::OnViewGarrisoned()
{
	setShowGarrisoned(!getShowGarrisoned());
	::AfxGetApp()->WriteProfileInt(MAIN_FRAME_SECTION, "ShowGarrisoned", getShowGarrisoned()?1:0);
	resetRenderObjects();
	invalObjectInView(nullptr);
	Invalidate(false);
}
void WbView3d::OnUpdateViewGarrisoned(CCmdUI* pCmdUI)
{
	pCmdUI->SetCheck(getShowGarrisoned()?1:0);
}

void WbView3d::OnViewShowwaypointsRefresh()
{
	WbView::OnViewShowwaypoints();
	invalObjectInView(nullptr);
	Invalidate(false);
}

void WbView3d::OnViewShowpolygontriggersRefresh()
{
	WbView::OnViewShowpolygontriggers();
	invalObjectInView(nullptr);
	Invalidate(false);
}

void WbView3d::OnViewShowimpassableareas()
{
	Bool showImpassable = false;
	if (TheTerrainRenderObject) {
		showImpassable = TheTerrainRenderObject->getShowImpassableAreas();
		TheTerrainRenderObject->setShowImpassableAreas(!showImpassable);
		// Force the entire terrain mesh to be rerendered.
		IRegion2D range = {0,0,0,0};
		updateHeightMapInView(WbDoc()->GetHeightMap(), false, range);
	}
}

void WbView3d::OnUpdateViewShowimpassableareas(CCmdUI* pCmdUI)
{
	Bool showImpassable = false;
	if (TheTerrainRenderObject) {
		showImpassable = TheTerrainRenderObject->getShowImpassableAreas();
	}
	pCmdUI->SetCheck(showImpassable?1:0);
}

void WbView3d::OnImpassableAreaOptions()
{
	if (TheTerrainRenderObject) {
		{
			ImpassableOptions opts;
			opts.SetDefaultSlopeToShow(TheTerrainRenderObject->getViewImpassableAreaSlope());
			if (opts.DoModal() == IDOK) {
				TheTerrainRenderObject->setViewImpassableAreaSlope(opts.GetSlopeToShow());
			} else {
				TheTerrainRenderObject->setViewImpassableAreaSlope(opts.GetDefaultSlope());
			}
		}

		IRegion2D range = {0,0,0,0};
		updateHeightMapInView(WbDoc()->GetHeightMap(), false, range);
	}
}

void WbView3d::OnViewPartialmapsize96x96()
{
	m_partialMapSize = 97;
	AfxGetApp()->WriteProfileInt("GameOptions", "partialMapSize", m_partialMapSize);
	m_showEntireMap = false;
	IRegion2D range = {0,0,0,0};
	WbDoc()->GetHeightMap()->setDrawOrg(0, 0);
	updateHeightMapInView(WbDoc()->GetHeightMap(), false, range);
	Invalidate(false);
}

void WbView3d::OnUpdateViewPartialmapsize96x96(CCmdUI* pCmdUI)
{
	pCmdUI->SetCheck(m_partialMapSize == 97?1:0);
}

void WbView3d::OnViewPartialmapsize192x192()
{
	m_partialMapSize = 192;
	AfxGetApp()->WriteProfileInt("GameOptions", "partialMapSize", m_partialMapSize);
	m_showEntireMap = false;
	IRegion2D range = {0,0,0,0};
	WbDoc()->GetHeightMap()->setDrawOrg(0, 0);
	updateHeightMapInView(WbDoc()->GetHeightMap(), false, range);
	Invalidate(false);
}

void WbView3d::OnUpdateViewPartialmapsize192x192(CCmdUI* pCmdUI)
{
	pCmdUI->SetCheck(m_partialMapSize == 192?1:0);
}

void WbView3d::OnViewPartialmapsize160x160()
{
	m_partialMapSize = 161;
	AfxGetApp()->WriteProfileInt("GameOptions", "partialMapSize", m_partialMapSize);
	m_showEntireMap = false;
	IRegion2D range = {0,0,0,0};
	WbDoc()->GetHeightMap()->setDrawOrg(0, 0);
	updateHeightMapInView(WbDoc()->GetHeightMap(), false, range);
	Invalidate(false);
}

void WbView3d::OnUpdateViewPartialmapsize160x160(CCmdUI* pCmdUI)
{
	pCmdUI->SetCheck(m_partialMapSize == 161?1:0);
}

void WbView3d::OnViewPartialmapsize128x128()
{
	m_partialMapSize = 129;
	AfxGetApp()->WriteProfileInt("GameOptions", "partialMapSize", m_partialMapSize);
	m_showEntireMap = false;
	IRegion2D range = {0,0,0,0};
	WbDoc()->GetHeightMap()->setDrawOrg(0, 0);
	updateHeightMapInView(WbDoc()->GetHeightMap(), false, range);
	Invalidate(false);
}

void WbView3d::OnUpdateViewPartialmapsize128x128(CCmdUI* pCmdUI)
{
	pCmdUI->SetCheck(m_partialMapSize == 129?1:0);
}

void WbView3d::OnViewLayersList()
{
	m_showLayersList = !m_showLayersList;
	::AfxGetApp()->WriteProfileInt(MAIN_FRAME_SECTION, "ShowLayersList", m_showLayersList ? 1 : 0);
	TheLayersList->ShowWindow(m_showLayersList ? SW_SHOW : SW_HIDE);
	if (m_showLayersList) {
		TheLayersList->enableUpdates();
	} else {
		TheLayersList->disableUpdates();
	}
}

void WbView3d::OnUpdateViewLayersList(CCmdUI* pCmdUI)
{
	pCmdUI->SetCheck(m_showLayersList ? 1 : 0);
}

void WbView3d::OnViewShowMapBoundaries()
{
	m_showMapBoundaries = !m_showMapBoundaries;
	::AfxGetApp()->WriteProfileInt(MAIN_FRAME_SECTION, "ShowMapBoundaries", m_showMapBoundaries ? 1 : 0);
	DrawObject::setDoBoundaryFeedback(m_showMapBoundaries);
}

void WbView3d::OnUpdateViewShowMapBoundaries(CCmdUI* pCmdUI)
{
	pCmdUI->SetCheck(m_showMapBoundaries ? 1 : 0);
}


void WbView3d::OnViewShowAmbientSounds()
{
	m_showAmbientSounds = !m_showAmbientSounds;
	::AfxGetApp()->WriteProfileInt(MAIN_FRAME_SECTION, "ShowAmbientSounds", m_showAmbientSounds ? 1 : 0);
	DrawObject::setDoAmbientSoundFeedback(m_showAmbientSounds);
}

void WbView3d::OnUpdateViewShowAmbientSounds(CCmdUI* pCmdUI)
{
	pCmdUI->SetCheck(m_showAmbientSounds ? 1 : 0);
}

void WbView3d::OnViewShowSoundCircles()
{
  m_showSoundCircles = !m_showSoundCircles;
  ::AfxGetApp()->WriteProfileInt(MAIN_FRAME_SECTION, "ShowSoundCircles", m_showSoundCircles ? 1 : 0);
  resetRenderObjects();
  invalObjectInView(nullptr);
}

void WbView3d::OnUpdateViewShowSoundCircles(CCmdUI* pCmdUI)
{
  pCmdUI->SetCheck(m_showSoundCircles ? 1 : 0);
}

