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

// LightOptions.cpp : implementation file
//

#include "StdAfx.h"
#include "resource.h"
#include "Lib/BaseType.h"
#include "LightOptions.h"
#include "WorldBuilderView.h"
#include "WorldBuilderDoc.h"
#include "wbview3d.h"
#include "Common/WellKnownKeys.h"

LightOptions *LightOptions::m_staticThis = nullptr;
/////////////////////////////////////////////////////////////////////////////
/// LightOptions dialog trivial constructor - Create does the real work.


LightOptions::LightOptions(CWnd* pParent /*=nullptr*/)
	: m_updating(false)
{
	//{{AFX_DATA_INIT(LightOptions)
		// NOTE: the ClassWizard will add member initialization here
	//}}AFX_DATA_INIT
}

/// Windows default stuff.
void LightOptions::DoDataExchange(CDataExchange* pDX)
{
	CDialog::DoDataExchange(pDX);
	//{{AFX_DATA_MAP(LightOptions)
		// NOTE: the ClassWizard will add DDX and DDV calls here
	//}}AFX_DATA_MAP
}

MapObject *LightOptions::getSingleSelectedLight()
{
	MapObject *pMapObj;
	MapObject *theMapObj = nullptr;
//	Bool found = false;
	Int selCount=0;
	for (pMapObj = MapObject::getFirstMapObject(); pMapObj; pMapObj = pMapObj->getNext()) {
		if (pMapObj->isSelected()) {
			if (pMapObj->isLight()) {
				theMapObj = pMapObj;
			}
			selCount++;
		}
	}
	if (selCount==1 && theMapObj) {
		return theMapObj;
	}
	return(nullptr);
}


void LightOptions::updateTheUI()
{
	MapObject *theMapObj = getSingleSelectedLight();
	if (!theMapObj) return;
	Dict *props = theMapObj->getProperties();

	CString str;

	Real lightHeightAboveTerrain, lightInnerRadius, lightOuterRadius;
	RGBColor lightAmbientColor, lightDiffuseColor;

	lightHeightAboveTerrain = props->getReal(TheKey_lightHeightAboveTerrain);
	lightInnerRadius = props->getReal(TheKey_lightInnerRadius);
	lightOuterRadius = props->getReal(TheKey_lightOuterRadius);
	lightAmbientColor.setFromInt(props->getInt(TheKey_lightAmbientColor));
	lightDiffuseColor.setFromInt(props->getInt(TheKey_lightDiffuseColor));

	m_updating = true;
	CWnd *pEdit = m_staticThis->GetDlgItem(IDC_RA_EDIT);
	if (pEdit) {
		str.Format("%.2f", lightAmbientColor.red);
		pEdit->SetWindowText(str);
	}
	pEdit = m_staticThis->GetDlgItem(IDC_GA_EDIT);
	if (pEdit) {
		str.Format("%.2f", lightAmbientColor.green);
		pEdit->SetWindowText(str);
	}
	pEdit = m_staticThis->GetDlgItem(IDC_BA_EDIT);
	if (pEdit) {
		str.Format("%.2f", lightAmbientColor.blue);
		pEdit->SetWindowText(str);
	}
	pEdit = m_staticThis->GetDlgItem(IDC_HEIGHT_EDIT);
	if (pEdit) {
		str.Format("%.2f", lightHeightAboveTerrain);
		pEdit->SetWindowText(str);
	}
	pEdit = m_staticThis->GetDlgItem(IDC_RADIUS_EDIT);
	if (pEdit) {
		str.Format("%.2f", lightOuterRadius);
		pEdit->SetWindowText(str);
	}
	m_updating = false;
}

void LightOptions::update()
{
	if (m_staticThis) {
		m_staticThis->updateTheUI();
	}
}

/////////////////////////////////////////////////////////////////////////////
// LightOptions message handlers

/// Dialog UI initialization.
/** Creates the slider controls, and sets the initial values for
width and feather in the ui controls. */
BOOL LightOptions::OnInitDialog()
{
	CDialog::OnInitDialog();

	m_updating = true;

	m_staticThis = this;
	m_updating = false;
	return TRUE;  // return TRUE unless you set the focus to a control
	              // EXCEPTION: OCX Property Pages should return FALSE
}


BEGIN_MESSAGE_MAP(LightOptions, COptionsPanel)
	//{{AFX_MSG_MAP(LightOptions)
	ON_CONTROL_RANGE(EN_CHANGE, IDC_RA_EDIT, IDC_RA_EDIT, OnChangeLightEdit)
	ON_CONTROL_RANGE(EN_CHANGE, IDC_GA_EDIT, IDC_GA_EDIT, OnChangeLightEdit)
	ON_CONTROL_RANGE(EN_CHANGE, IDC_BA_EDIT, IDC_BA_EDIT, OnChangeLightEdit)
	ON_CONTROL_RANGE(EN_CHANGE, IDC_HEIGHT_EDIT, IDC_HEIGHT_EDIT, OnChangeLightEdit)
	ON_CONTROL_RANGE(EN_CHANGE, IDC_RADIUS_EDIT, IDC_RADIUS_EDIT, OnChangeLightEdit)
	ON_EN_KILLFOCUS(IDC_RADIUS_EDIT, OnKillFocusRadiusEdit)
	//}}AFX_MSG_MAP
END_MESSAGE_MAP()


// TheSuperHackers @bugfix Nemellud 31/12/2026 WorldBuilder: selecting a light no longer changes it
//
// Filling the fields sends EN_CHANGE as well, so selecting a light wrote it back from the text: colors
// rounded to two decimals, no diffuse color, and half the outer radius as the inner radius. Now only an
// edit by the user writes, and only the property of the field that was edited.
void LightOptions::OnChangeLightEdit(UINT nID)
{
	if (m_updating) return;

	MapObject *theMapObj = getSingleSelectedLight();
	if (!theMapObj) return;

	CWnd *pEdit = GetDlgItem(nID);
	if (!pEdit) return;

	CString str;
	Real value;
	pEdit->GetWindowText(str);
	if (1 != sscanf(str, "%f", &value)) return;

	Dict *props = theMapObj->getProperties();
	if (nID == IDC_HEIGHT_EDIT) {
		props->setReal(TheKey_lightHeightAboveTerrain, value);
	} else if (nID == IDC_RADIUS_EDIT) {
		// Also seen while typing: "1" on the way to "115" must not touch the inner radius.
		if (value <= props->getReal(TheKey_lightInnerRadius)) return;
		props->setReal(TheKey_lightOuterRadius, value);
	} else {
		if (value < 0.0f || value > 1.0f) return;
		// Replace one channel of the packed color; the other two keep their exact value.
		const Int shift = (nID == IDC_RA_EDIT) ? 16 : (nID == IDC_GA_EDIT) ? 8 : 0;
		const Int channel = (Int)(value * 255.0f + 0.5f);
		const Int color = props->getInt(TheKey_lightAmbientColor);
		props->setInt(TheKey_lightAmbientColor, (color & ~(0xFF << shift)) | (channel << shift));
	}

	WbView3d * pView = CWorldBuilderDoc::GetActive3DView();
	if (pView) {
		pView->invalObjectInView(theMapObj);
	}
}

/// A radius that was refused does not stay in the field: show what the light really has.
void LightOptions::OnKillFocusRadiusEdit()
{
	updateTheUI();
}
