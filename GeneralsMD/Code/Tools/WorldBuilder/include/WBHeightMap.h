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

#pragma once

#include "W3DDevice/GameClient/FlatHeightMap.h"
#include "W3DDevice/GameClient/HeightMap.h"
#define dont_USE_FLAT_HEIGHT_MAP // Use the original height map for mission disk. jba. [4/15/2003]
#ifdef USE_FLAT_HEIGHT_MAP
class WBHeightMap : public FlatHeightMapRenderObjClass
#else
class WBHeightMap : public HeightMapRenderObjClass
#endif
{

public:
	WBHeightMap();

	/////////////////////////////////////////////////////////////////////////////
	// Render Object Interface (W3D methods)
	/////////////////////////////////////////////////////////////////////////////
	virtual void					Render(RenderInfoClass & rinfo) override;
	virtual Bool					Cast_Ray(RayCollisionTestClass & raytest) override;

	virtual Real getHeightMapHeight(Real x, Real y, Coord3D* normal);	///<return height and normal at given point
	virtual Real getMaxCellHeight(Real x, Real y);	///< returns maximum height of the 4 cell corners.

	void setDrawEntireMap(Bool entire) {m_drawEntireMap = entire;};
	Bool getDrawEntireMap() {return m_drawEntireMap;};
	void setFlattenHeights(Bool flat);
	// TheSuperHackers @feature Nemellud 11/06/2026 EmbeddedMode: force a full terrain rebuild so a
	// lighting change re-lights every vertex now (same path setFlattenHeights uses on a view toggle).
	//
	// TheSuperHackers @bugfix Nemellud 24/12/2026 WorldBuilder: the point lights of the map go along.
	// The rebuild used to run without them, which wiped every light pool off the ground.
	void forceRelight(RefRenderObjListIterator *pLightsIterator);

	// Some rebuilds have no light list at hand (the view toggle, a lost device). Those only note that
	// the ground lacks its point lights; WbView3d::redraw() then calls forceRelight() once.
	void markRelight() {m_needRelight = true;}
	Bool needsRelight() const {return m_needRelight;}
	virtual void ReAcquireResources() override;

protected:
	void flattenHeights();
protected:
	Bool m_drawEntireMap;
	Bool m_flattenHeights;
	Bool m_needRelight;	///< the ground was rebuilt without the map's point lights
};
