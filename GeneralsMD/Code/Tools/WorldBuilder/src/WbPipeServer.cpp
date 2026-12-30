/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2025 Electronic Arts Inc.
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
*/

// TheSuperHackers @feature Nemellud 24/05/2026 EmbeddedMode: named pipe server
// TheSuperHackers @feature Nemellud 25/05/2026 EmbeddedMode: full tool + map read-back protocol v5
// TheSuperHackers @feature Nemellud 30/05/2026 EmbeddedMode: mouse_wheel direct to view, synthetic right-mouse for pan

#include "StdAfx.h"
#include "WbPipeServer.h"
#include "ShapeFillTool.h"
#include "wbview3d.h"
#include "MainFrm.h"
#include "GameClient/ParticleSys.h"
#include "resource.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

// Tier I shared state — written by pipe thread before SendMessage, read by main-thread handler.
// Safe: pipe allows max 1 connection, SendMessage is synchronous.
ShapeDef     g_wbPipeCreateShape;
bool         g_wbPipeCreateApply = false;
int          g_wbSfGetLineId     = -1;
int          g_wbSfGetShapeId    = -1;
WbOverlayRef g_wbOverlay        = { NULL, 0 };
WbHeightRect g_wbPipeHeightRect  = {0,0,0,0,0};
WbPlaceReq      g_wbPlaceReq        = {0};
WbFxPreviewReq  g_wbFxPreview       = {0};
char            g_wbDelObjResult[128] = "";
WbLinkReq       g_wbLinkReq         = {0};
WbSelectAtReq   g_wbSelectAtReq     = {0};
float           g_wbRotateAngleDeg  = 0.0f;
WbPlantTreeReq  g_wbPlantTreeReq    = {0};
WbPlantGroveReq g_wbPlantGroveReq   = {0};
// TheSuperHackers @feature Nemellud 06/06/2026 EmbeddedMode: new map / resize map structs
WbNewMapReq    g_wbNewMapReq    = {0,0,0,0,false};
// TheSuperHackers @feature Nemellud 10/06/2026 EmbeddedMode: save-to-path path buffer
char           g_wbSavePath[260] = "";
WbResizeMapReq g_wbResizeMapReq = {0,0,0,0,false,false,false,false,false};
// TheSuperHackers @feature Nemellud 07/06/2026 EmbeddedMode: del_road sync struct
struct WbDelRoadReq { float x1, y1; bool bridge; };
WbDelRoadReq   g_wbDelRoadReq   = {0,0,false};
// TheSuperHackers @feature Nemellud 04/07/2026 EmbeddedMode: floodfill_at shared request
WbFloodfillAtReq g_wbFloodfillAtReq = {0,0,-1,0};
// TheSuperHackers @feature Nemellud 17/07/2026 EmbeddedMode: height blit shared request
WbHeightBlitReq g_wbHeightBlitReq = {0,0,0,0,1,1,nullptr};
// TheSuperHackers @feature Nemellud 17/07/2026 EmbeddedMode: texture blit shared request
WbTextureBlitReq g_wbTextureBlitReq = {0,0,0,0,1,1,0,nullptr};
// TheSuperHackers @feature Nemellud 05/12/2026 EmbeddedMode: impassable blit shared request
WbImpassableBlitReq g_wbImpassableBlitReq = {0,0,0,0,1,1,nullptr};
// TheSuperHackers @feature Nemellud 07/12/2026 EmbeddedMode: camera_goto shared request
WbCameraGotoReq g_wbCameraGotoReq = {0,0,0};
extern int   g_wbScreenQuerySx;
extern int   g_wbTexturemapBase;
extern int   g_wbScreenQuerySy;

// Resource IDs for WM_COMMAND dispatch
#define WB_ID_TERRAIN    32771
#define WB_ID_TEXTURE    32902
#define WB_ID_OBJECTS    32918
#define WB_ID_WAYPOINTS  32964
#define WB_ID_SCRIPTS    32959
#define WB_ID_SHAPEFILL  33347
#define WB_ID_UNDO       57643
#define WB_ID_REDO       57644
#define WB_ID_SAVE       57603
#define WB_ID_VIEW_3D    32943
#define WB_ID_VIEW_2D    32944

HANDLE WbPipeServer::s_thread  = NULL;
HWND   WbPipeServer::s_hwnd    = NULL;
volatile bool WbPipeServer::s_running = false;

volatile bool WbPipeServer::s_viewTopDown  = true;
volatile bool WbPipeServer::s_displayOn    = true;
volatile bool WbPipeServer::s_sfToolActive = false;
char WbPipeServer::s_activeTool[32] = "unknown";

/*static*/ void WbPipeServer::setViewTopDown(bool v) { s_viewTopDown  = v; }
/*static*/ void WbPipeServer::setSfToolActive(bool v) { s_sfToolActive = v; }
/*static*/ void WbPipeServer::setDisplayOn(bool v) { s_displayOn = v; }
/*static*/ void WbPipeServer::setActiveTool(const char* name) {
	strncpy(s_activeTool, name, sizeof(s_activeTool) - 1);
	s_activeTool[sizeof(s_activeTool) - 1] = '\0';
}

static const char* PIPE_NAME = "\\\\.\\pipe\\wb-engine";

void WbPipeServer::Start(HWND mainHwnd)
{
	if (s_thread != NULL)
		return;

	// TheSuperHackers @fix Nemellud 06/06/2026 EmbeddedMode: force ShowEntireMap=1 so the 3D view always renders the full map.
	// Profile may have stored 0 from a previous partial-view session via the View menu.
	::AfxGetApp()->WriteProfileInt("MainFrame", "ShowEntireMap", 1);

	// TheSuperHackers @bugfix Nemellud 11/12/2026 EmbeddedMode: have Windows tell the main frame when the
	// display goes off and on (it reports the current state at once). See WbWakeDisplay.
	::RegisterPowerSettingNotification(mainHwnd, &WB_GUID_CONSOLE_DISPLAY_STATE, DEVICE_NOTIFY_WINDOW_HANDLE);

	s_hwnd    = mainHwnd;
	s_running = true;
	s_thread  = CreateThread(NULL, 0, ThreadProc, NULL, 0, NULL);
}

void WbPipeServer::Stop()
{
	s_running = false;
	HANDLE dummy = CreateFile(PIPE_NAME, GENERIC_READ | GENERIC_WRITE,
	                          0, NULL, OPEN_EXISTING, 0, NULL);
	if (dummy != INVALID_HANDLE_VALUE)
		CloseHandle(dummy);

	if (s_thread) {
		WaitForSingleObject(s_thread, 2000);
		CloseHandle(s_thread);
		s_thread = NULL;
	}
}

// TheSuperHackers @bugfix Nemellud 11/12/2026 EmbeddedMode: the 3D view stood still while the pipe went on.
// With the display off (idle timeout) the editor keeps drawing and the Direct3D device is not lost
// (TestCooperativeLevel stays D3D_OK, measured), but Windows no longer brings the frames to the window:
// it keeps its last picture, and a screenshot after a camera move was the previous picture. So before a
// pipe client looks at the view: if the display is off, tell Windows it is needed (ES_DISPLAY_REQUIRED
// switches it back on, measured on Windows 10) and wait until Windows reports it on. This runs on the
// pipe thread, so the main thread keeps pumping messages and receives that report. Only on request: an
// editor left open must not keep the display on by itself. Returns false when the display did not come
// on in time.
static const DWORD WB_DISPLAY_WAKE_MS = 6000;
static bool WbWakeDisplay(bool* asked)
{
	*asked = false;
	if (WbPipeServer::s_displayOn)
		return true;
	*asked = true;
	::SetThreadExecutionState(ES_DISPLAY_REQUIRED);
	const DWORD start = ::GetTickCount();
	while (!WbPipeServer::s_displayOn && ::GetTickCount() - start < WB_DISPLAY_WAKE_MS)
		::Sleep(50);
	if (!WbPipeServer::s_displayOn)
		return false;
	::Sleep(400);	// the compositor needs a moment before a frame reaches the window again
	return true;
}

static void WbWriteDisplayOff(char* buf, int len, const char* consequence)
{
	_snprintf(buf, len,
		"{\"ok\":false,\"displayOn\":false,\"askedForDisplay\":true,"
		"\"error\":\"the display is off, so the editor window keeps its last picture. The editor asked Windows for the display "
		"and waited %d s; it did not come on (session locked?), so %s. Wake or unlock the pc and try again.\"}",
		(int)(WB_DISPLAY_WAKE_MS / 1000), consequence);
	buf[len - 1] = 0;
}

DWORD WINAPI WbPipeServer::ThreadProc(LPVOID /*param*/)
{
	while (s_running) {
		HANDLE pipe = CreateNamedPipeA(
			PIPE_NAME,
			PIPE_ACCESS_DUPLEX,
			PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
			1, 65536, 65536, 0, NULL);

		if (pipe == INVALID_HANDLE_VALUE)
			break;

		BOOL connected = ConnectNamedPipe(pipe, NULL);
		if (!connected && GetLastError() != ERROR_PIPE_CONNECTED) {
			CloseHandle(pipe);
			continue;
		}

		if (s_running)
			HandleClient(pipe, s_hwnd);

		DisconnectNamedPipe(pipe);
		CloseHandle(pipe);
	}
	return 0;
}

static bool ReadLine(HANDLE pipe, char* buf, int maxLen)
{
	int pos = 0;
	while (pos < maxLen - 1) {
		char ch;
		DWORD read = 0;
		if (!ReadFile(pipe, &ch, 1, &read, NULL) || read == 0)
			return false;
		if (ch == '\n')
			break;
		if (ch != '\r')
			buf[pos++] = ch;
	}
	buf[pos] = '\0';
	return pos > 0;
}

void WbPipeServer::HandleClient(HANDLE pipe, HWND hwnd)
{
	// 64KB input matches pipe buffer; scripts with conditions can exceed 4096 bytes
	static char line[65536];
	// 1MB static buffer — single-threaded per connection, safe
	static char response[1048576];

	while (s_running && ReadLine(pipe, line, sizeof(line))) {
		response[0] = '\0';
		DispatchCommand(line, hwnd, response, sizeof(response));

		DWORD written = 0;
		int len = (int)strlen(response);
		response[len] = '\n';
		WriteFile(pipe, response, len + 1, &written, NULL);
	}
}

// ── Minimal JSON helpers ──────────────────────────────────────────────────────

static bool JsonGetInt(const char* json, const char* key, int* out)
{
	char search[64];
	_snprintf(search, sizeof(search), "\"%s\"", key);
	const char* p = strstr(json, search);
	if (!p) return false;
	p += strlen(search);
	while (*p == ' ' || *p == ':') p++;
	if (*p == '"') p++;
	if ((*p >= '0' && *p <= '9') || *p == '-') { *out = atoi(p); return true; }
	return false;
}

static bool JsonGetBool(const char* json, const char* key, bool* out)
{
	char search[64];
	_snprintf(search, sizeof(search), "\"%s\"", key);
	const char* p = strstr(json, search);
	if (!p) return false;
	p += strlen(search);
	while (*p == ' ' || *p == ':') p++;
	if (*p == '"') p++;
	if (strncmp(p, "true",  4) == 0) { *out = true;  return true; }
	if (strncmp(p, "false", 5) == 0) { *out = false; return true; }
	return false;
}

static bool JsonGetStr(const char* json, const char* key, char* out, int outLen)
{
	char search[64];
	_snprintf(search, sizeof(search), "\"%s\"", key);
	const char* p = strstr(json, search);
	if (!p) return false;
	p += strlen(search);
	while (*p == ' ' || *p == ':') p++;
	if (*p == '"') {
		p++;
		int i = 0;
		while (*p && *p != '"' && i < outLen - 1)
			out[i++] = *p++;
		out[i] = '\0';
		return true;
	}
	return false;
}

// Window handles do not fit a float's mantissa without rounding, and a rounded handle is a
// handle to somebody else's window. Read them as 64-bit integers.
static bool JsonGetI64(const char* json, const char* key, __int64* out)
{
	char search[64];
	_snprintf(search, sizeof(search), "\"%s\"", key);
	const char* p = strstr(json, search);
	if (!p) return false;
	p += strlen(search);
	while (*p == ' ' || *p == ':') p++;
	if (*p == '"') p++;
	if ((*p >= '0' && *p <= '9') || *p == '-') { *out = _atoi64(p); return true; }
	return false;
}

static bool JsonGetFloat(const char* json, const char* key, float* out)
{
	char search[64];
	_snprintf(search, sizeof(search), "\"%s\"", key);
	const char* p = strstr(json, search);
	if (!p) return false;
	p += strlen(search);
	while (*p == ' ' || *p == ':') p++;
	if (*p == '"') p++;
	if ((*p >= '0' && *p <= '9') || *p == '-') { *out = (float)atof(p); return true; }
	return false;
}

// TheSuperHackers @feature Nemellud 02/08/2026 ShapeFillTool: read "key":[{"x":N,"y":M},...] so a
// polygon shape can be built from the pipe. Without this shapefill_create accepts type:"polygon"
// but leaves points empty, producing a shape rasterizePolygon silently ignores.
// Same hand-rolled scan as OnWbAddTrigger uses for polygon triggers: walk to the '[', then take
// one point per '}'-delimited block.
static int JsonGetPointArray(const char* json, const char* key,
                             std::vector<ShapeVertex>& out, int maxPts)
{
	char search[64];
	_snprintf(search, sizeof(search), "\"%s\"", key);
	const char* p = strstr(json, search);
	if (!p) return 0;
	p = strchr(p, '[');
	if (!p) return 0;
	p++;
	out.clear();
	while (*p && *p != ']' && (int)out.size() < maxPts) {
		const char* endObj = strchr(p, '}');
		if (!endObj) break;
		const char* px = strstr(p, "\"x\"");
		const char* py = strstr(p, "\"y\"");
		if (px && px < endObj && py && py < endObj) {
			const char* cx = strchr(px, ':');
			const char* cy = strchr(py, ':');
			if (cx && cy) {
				ShapeVertex v;
				v.tx = atoi(cx + 1);
				v.ty = atoi(cy + 1);
				out.push_back(v);
			}
		}
		p = endObj + 1;
		if (*p == ',') p++;
	}
	return (int)out.size();
}

// TheSuperHackers @feature Nemellud 17/07/2026 EmbeddedMode: base64 decode for map_height_blit payloads
static int Base64DecodeChar(char c)
{
	if (c >= 'A' && c <= 'Z') return c - 'A';
	if (c >= 'a' && c <= 'z') return c - 'a' + 26;
	if (c >= '0' && c <= '9') return c - '0' + 52;
	if (c == '+') return 62;
	if (c == '/') return 63;
	return -1;
}

// Decodes base64 from src up to the first '"', '=' or NUL. Returns bytes written, or -1 on overflow.
static int Base64Decode(const char* src, unsigned char* dst, int dstMax)
{
	int acc = 0, bits = 0, n = 0;
	for (; *src && *src != '"' && *src != '='; src++) {
		int v = Base64DecodeChar(*src);
		if (v < 0) continue;
		acc = (acc << 6) | v;
		bits += 6;
		if (bits >= 8) {
			bits -= 8;
			if (n >= dstMax) return -1;
			dst[n++] = (unsigned char)((acc >> bits) & 0xFF);
		}
	}
	return n;
}

// ── View toggle lookup table ──────────────────────────────────────────────────

struct NamedCmd { const char* name; UINT id; };

static const NamedCmd VIEW_TOGGLES[] = {
	{"show_grid",          32772},
	{"show_texture",       32927},
	{"show_terrain",       33342},
	{"show_objects",       32926},
	{"show_waypoints",     32966},
	{"show_triggers",      32969},
	{"show_shadows",       32976},
	{"show_labels",        33003},
	{"show_models",        33004},
	{"show_bounding_boxes",33008},
	{"show_sight_ranges",  33009},
	{"show_weapon_ranges", 33010},
	{"show_garrisoned",    33326},
	{"show_map_boundaries",33331},
	{"show_letterbox",     33012},
	{"show_sound_flags",   33340},
	{"show_sound_circles", 33346},
	{"highlight_test_art", 33011},
	{"show_impassable",    32981},
	{"show_wireframe",     32934},
	{"show_top_down",      32944},
	{"show_extra_blends",  33339},
	// TheSuperHackers @feature Nemellud 09/08/2026 WorldBuilder: map.ini effect preview.
	// Reachable over the pipe because embedded mode strips the menu bar entirely
	// (WS_POPUP, no caption - WorldBuilder.cpp), so a View menu item alone is unreachable
	// for anyone driving the editor from the shell.
	{"show_effects",       33349},
	{"show_clouds",        32945},
	{"show_soft_water",    33335},
	{"show_macrotexture",  32956},
	{"snap_to_grid",       32939},
	{"show_brush_feedback",32954},
	{"show_contours",      32930},
	{"reload_textures",    32974},
	{"show_all_3d",        32943},
	{"partial_96",         32989},
	{"partial_128",        32990},
	{"partial_160",        32991},
	{"partial_192",        32992},
	// Texture Sizing menu
	{"remove_cliff_mapping",33014},
	{"optimize_tiles",     32994},
	// Window menu
	{"window_640",         32949},
	{"window_800",         32950},
	{"window_1024",        32951},
	{"window_reset",       32947},
	{nullptr, 0}
};

// ── Edit operations lookup table ──────────────────────────────────────────────

static const NamedCmd EDIT_OPS[] = {
	{"cut",              0xE122},  // ID_EDIT_CUT
	{"copy",             0xE123},  // ID_EDIT_COPY
	{"paste",            0xE125},  // ID_EDIT_PASTE
	{"delete",           32931},
	{"select_duplicate", 32940},
	{"select_similar",   32988},
	{"pick_anything",    33001},
	{"pick_structures",  32994},
	{"pick_infantry",    32995},
	{"pick_vehicles",    32996},
	{"pick_shrubbery",   32997},
	{"pick_manmade",     32998},
	{"pick_natural",     32999},
	{"pick_roads",       33327},
	{"pick_waypoints",   33002},
	{"validate_map",     33337},
	{"fix_teams",        33338},
	{nullptr, 0}
};

// ── Layer operations lookup table ─────────────────────────────────────────────

static const NamedCmd LAYER_OPS[] = {
	{"new",           33017},
	{"delete",        33018},
	{"hide",          33324},
	{"select_object", 33344},
	{"select_active", 33345},
	{nullptr, 0}
};

// ── Dialog operations lookup table ───────────────────────────────────────────

static const NamedCmd DIALOG_OPS[] = {
	{"players",       32970},
	{"teams",         32978},
	{"scripts",       32977},
	{"global_light",  32928},
	{"camera",        32928}, // same dialog, shown differently by WB
	{"impassable",    32953},
	{"contour",       32930},
	{nullptr, 0}
};

// ── Full tool name→ID map ─────────────────────────────────────────────────────

static const NamedCmd TOOL_MAP[] = {
	{"brush",         32771},
	{"terrain",       32771},
	{"mound",         32900},
	{"dig",           32901},
	{"texture",       32902},
	{"bigtexture",    32792},
	{"feather",       32791},
	{"scorch",        33007},
	{"ramp",          61467},
	{"meshmold",      32955},
	{"water",         32986},
	{"road",          32937},
	{"fence",         32979},
	{"grove",         32924},
	{"polygon",       32968},
	{"pointer",       32921},
	{"eyedropper",    32913},
	{"floodfill",     32903},
	{"ruler",         32958},
	{"scroll",        32973},
	{"objects",       32918},
	{"waypoints",     32964},
	{"scripts",       32959},
	{"shapefill",     33347},
	{nullptr, 0}
};

static UINT lookupCmd(const NamedCmd* table, const char* name)
{
	for (int i = 0; table[i].name; i++)
		if (strcmp(table[i].name, name) == 0)
			return table[i].id;
	return 0;
}

// TheSuperHackers @bugfix Nemellud 25/10/2026 EmbeddedMode: a failed save says why, in words a
// user can act on - the UI shows this text as it is.
static void writeSaveResult(char* responseBuf, int responseBufLen, LRESULT r)
{
	const char* error = nullptr;
	switch (r) {
		case WB_SAVE_OK:        break;
		case WB_SAVE_UNTITLED:  error = "untitled: the map has no file yet, use Save As"; break;
		case WB_SAVE_READ_ONLY: error = "the map file is read-only"; break;
		case WB_SAVE_LOCKED:    error = "the map file is in use by another program or cannot be written"; break;
		case WB_SAVE_NO_FOLDER: error = "the folder for this map does not exist"; break;
		default:                error = "the editor could not write the map"; break;
	}
	if (error)
		_snprintf(responseBuf, responseBufLen, "{\"ok\":false,\"error\":\"%s\"}", error);
	else
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
}

// ── Main dispatcher ───────────────────────────────────────────────────────────

bool WbPipeServer::DispatchCommand(const char* json, HWND hwnd,
                                   char* responseBuf, int responseBufLen)
{
	char cmd[64] = "";
	if (!JsonGetStr(json, "cmd", cmd, sizeof(cmd))) {
		_snprintf(responseBuf, responseBufLen, "{\"ok\":false,\"error\":\"missing cmd\"}");
		return false;
	}

	// {"cmd":"status"}
	if (strcmp(cmd, "status") == 0) {
		const char* viewMode = s_viewTopDown ? "2d" : "3d";
		// Whether the two windows are still stacked together, and what got between them
		// if not. Read here rather than guessed from focus events, which is what made the
		// old arrangement unfixable.
		char glueInfo[256] = "";
		WbDescribeZOrderGlue(glueInfo, sizeof(glueInfo));
		_snprintf(responseBuf, responseBufLen,
			// showEffects is reported, not guessed: fx_preview turns the flag on directly, so a
			// panel that tracks its own idea of it ends up inverted - the user clicks "on" and
			// switches it off. Same lesson as the impassable overlay.
			// particles is a diagnostic that pays for itself: every "I see no effects" so far has
			// been one of several unrelated causes - buried objects, an inverted toggle, effects
			// never restarted - and a live count separates "nothing is running" from "it runs but
			// is off screen" in one call.
			// TheSuperHackers @bugfix Nemellud 11/12/2026 EmbeddedMode: displayOn is false while the display
			// is off: the window then keeps its last picture and a screenshot of it is not news.
			"{\"ok\":true,\"ready\":%s,\"viewMode\":\"%s\",\"activeTool\":\"%s\",\"showEffects\":%s,\"displayOn\":%s,\"particles\":%d%s}",
			hwnd ? "true" : "false", viewMode, s_activeTool,
			WbView3d::getShowEffects() ? "true" : "false",
			s_displayOn ? "true" : "false",
			TheParticleSystemManager != nullptr
				? (int)TheParticleSystemManager->getParticleCount() : -1,
			glueInfo);
		return true;
	}

	if (!hwnd) {
		_snprintf(responseBuf, responseBufLen, "{\"ok\":false,\"error\":\"no window\"}");
		return false;
	}

	// ── Tier A — simple WM_COMMAND dispatchers ─────────────────────────────────

	if (strcmp(cmd, "undo") == 0) {
		PostMessage(hwnd, WM_COMMAND, WB_ID_UNDO, 0);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}
	if (strcmp(cmd, "redo") == 0) {
		PostMessage(hwnd, WM_COMMAND, WB_ID_REDO, 0);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}
	// TheSuperHackers @bugfix Nemellud 25/10/2026 EmbeddedMode: save synchronously, like save_to.
	// It used to post ID_FILE_SAVE and answer {"ok":true} at once, so a save that failed - or one
	// that opened a native dialog nobody could reach - still told the user their map was safe.
	if (strcmp(cmd, "save") == 0) {
		LRESULT r = SendMessage(hwnd, WM_WB_SAVE_TO_PATH, 1, 0);
		writeSaveResult(responseBuf, responseBufLen, r);
		return (r == WB_SAVE_OK);
	}
	// TheSuperHackers @feature Nemellud 23/11/2026 EmbeddedMode: see WM_WB_CLIFF_ADJUST
	if (strcmp(cmd, "map_cliff_adjust") == 0) {
		int x = -1, y = -1;
		if (!JsonGetInt(json, "x", &x) || !JsonGetInt(json, "y", &y)) {
			_snprintf(responseBuf, responseBufLen, "{\"ok\":false,\"error\":\"need x and y (grid cell, border included)\"}");
			return false;
		}
		LRESULT r = SendMessage(hwnd, WM_WB_CLIFF_ADJUST, (WPARAM)x, (LPARAM)y);
		if (r == -1)
			_snprintf(responseBuf, responseBufLen, "{\"ok\":false,\"error\":\"no map, or the cell is outside it\"}");
		else if (r == -2)
			_snprintf(responseBuf, responseBufLen, "{\"ok\":true,\"adjusted\":false}");
		else
			_snprintf(responseBuf, responseBufLen, "{\"ok\":true,\"adjusted\":true,\"cliffCells\":%d}", (int)r);
		return (r != -1);
	}
	// TheSuperHackers @bugfix Nemellud 25/10/2026 EmbeddedMode: see WM_WB_MARK_MODIFIED
	if (strcmp(cmd, "mark_modified") == 0) {
		LRESULT r = SendMessage(hwnd, WM_WB_MARK_MODIFIED, 0, 0);
		_snprintf(responseBuf, responseBufLen, r ? "{\"ok\":true}" : "{\"ok\":false,\"error\":\"no map\"}");
		return (r != 0);
	}
	// TheSuperHackers @feature Nemellud 27/12/2026 EmbeddedMode: see WM_WB_MAP_MARK
	if (strcmp(cmd, "map_mark") == 0) {
		strncpy(responseBuf, json, responseBufLen - 1); responseBuf[responseBufLen - 1] = '\0';
		return SendMessage(hwnd, WM_WB_MAP_MARK, (WPARAM)responseBufLen, (LPARAM)responseBuf) != 0;
	}
	// TheSuperHackers @feature Nemellud 30/12/2026 EmbeddedMode: see WM_WB_MAP_WEATHER
	if (strcmp(cmd, "map_weather") == 0) {
		strncpy(responseBuf, json, responseBufLen - 1); responseBuf[responseBufLen - 1] = '\0';
		return SendMessage(hwnd, WM_WB_MAP_WEATHER, (WPARAM)responseBufLen, (LPARAM)responseBuf) != 0;
	}
	// TheSuperHackers @feature Nemellud 05/12/2026 EmbeddedMode: see WM_WB_EDITOR_WARNINGS. Only reads:
	// the flags stay set, so the user still gets the editor's own message on their next click.
	if (strcmp(cmd, "editor_warnings") == 0) {
		WbWarningsReq* req = new WbWarningsReq;
		req->refs = 2;
		req->done = CreateEvent(nullptr, TRUE, FALSE, nullptr);
		req->json[0] = '\0';
		if (!req->done || !PostMessage(hwnd, WM_WB_EDITOR_WARNINGS, 0, (LPARAM)req)) {
			if (req->done) CloseHandle(req->done);
			delete req;
			_snprintf(responseBuf, responseBufLen, "{\"ok\":false,\"error\":\"could not ask the editor\"}");
			return false;
		}
		bool answered = (WaitForSingleObject(req->done, 5000) == WAIT_OBJECT_0);
		if (answered)
			_snprintf(responseBuf, responseBufLen, "%s", req->json);
		else
			_snprintf(responseBuf, responseBufLen, "{\"ok\":false,\"error\":\"the editor is busy and did not answer within 5 s\"}");
		WbWarningsReqRelease(req);
		return answered;
	}
	// TheSuperHackers @feature Nemellud 10/06/2026 EmbeddedMode: save to explicit path (no dialog)
	if (strcmp(cmd, "save_to") == 0) {
		char path[MAX_PATH] = "";
		JsonGetStr(json, "path", path, sizeof(path));
		if (path[0] == '\0') {
			_snprintf(responseBuf, responseBufLen, "{\"ok\":false,\"error\":\"missing path\"}");
			return false;
		}
		strncpy(g_wbSavePath, path, sizeof(g_wbSavePath) - 1);
		g_wbSavePath[sizeof(g_wbSavePath) - 1] = '\0';
		LRESULT r = SendMessage(hwnd, WM_WB_SAVE_TO_PATH, 0, 0);
		writeSaveResult(responseBuf, responseBufLen, r);
		return (r == WB_SAVE_OK);
	}

	if (strcmp(cmd, "tool") == 0) {
		char name[64] = "";
		JsonGetStr(json, "name", name, sizeof(name));
		UINT id = lookupCmd(TOOL_MAP, name);
		if (!id) {
			_snprintf(responseBuf, responseBufLen, "{\"ok\":false,\"error\":\"unknown tool\"}");
			return false;
		}
		PostMessage(hwnd, WM_COMMAND, id, 0);
		setActiveTool(name);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true,\"tool\":\"%s\"}", name);
		return true;
	}

	if (strcmp(cmd, "view") == 0) {
		char mode[16] = "";
		JsonGetStr(json, "mode", mode, sizeof(mode));
		WPARAM topDown = (strcmp(mode, "2d") == 0) ? 1 : 0;
		PostMessage(hwnd, WM_WB_SET_PROJECTION, topDown, 0);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true,\"mode\":\"%s\"}", mode);
		return true;
	}

	if (strcmp(cmd, "load") == 0) {
		char path[MAX_PATH] = "";
		JsonGetStr(json, "path", path, sizeof(path));
		if (path[0] == '\0') {
			_snprintf(responseBuf, responseBufLen, "{\"ok\":false,\"error\":\"missing path\"}");
			return false;
		}
		char* heapPath = (char*)malloc(strlen(path) + 1);
		if (heapPath) {
			strcpy(heapPath, path);
			PostMessage(hwnd, WM_WB_PIPE_CMD, 1 /* SUBCMD_LOAD */, (LPARAM)heapPath);
		}
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}

	if (strcmp(cmd, "view_toggle") == 0) {
		char name[64] = "";
		JsonGetStr(json, "name", name, sizeof(name));
		UINT id = lookupCmd(VIEW_TOGGLES, name);
		if (!id) {
			_snprintf(responseBuf, responseBufLen, "{\"ok\":false,\"error\":\"unknown toggle\"}");
			return false;
		}
		PostMessage(hwnd, WM_COMMAND, id, 0);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true,\"name\":\"%s\"}", name);
		return true;
	}

	// TheSuperHackers @feature Nemellud 03/07/2026 EmbeddedMode: absolute get/set of the
	// impassable-areas overlay. Unlike view_toggle (blind WM_COMMAND flip) this reports
	// the actual engine state, so the Electron UI can resync after a refresh.
	if (strcmp(cmd, "impassable_view") == 0) {
		int state = -1;  // -1 = query only
		JsonGetInt(json, "state", &state);
		int cur = (int)SendMessage(hwnd, WM_WB_IMPASSABLE_VIEW, (WPARAM)state, 0);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true,\"state\":%d}", cur);
		return true;
	}

	if (strcmp(cmd, "edit") == 0) {
		char op[64] = "";
		JsonGetStr(json, "op", op, sizeof(op));
		UINT id = lookupCmd(EDIT_OPS, op);
		if (!id) {
			_snprintf(responseBuf, responseBufLen, "{\"ok\":false,\"error\":\"unknown edit op\"}");
			return false;
		}
		PostMessage(hwnd, WM_COMMAND, id, 0);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}

	if (strcmp(cmd, "layer") == 0) {
		char op[64] = "";
		JsonGetStr(json, "op", op, sizeof(op));
		UINT id = lookupCmd(LAYER_OPS, op);
		if (!id) {
			_snprintf(responseBuf, responseBufLen, "{\"ok\":false,\"error\":\"unknown layer op\"}");
			return false;
		}
		PostMessage(hwnd, WM_COMMAND, id, 0);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}

	if (strcmp(cmd, "dialog") == 0) {
		char name[64] = "";
		JsonGetStr(json, "name", name, sizeof(name));
		UINT id = lookupCmd(DIALOG_OPS, name);
		if (!id) {
			_snprintf(responseBuf, responseBufLen, "{\"ok\":false,\"error\":\"unknown dialog\"}");
			return false;
		}
		PostMessage(hwnd, WM_COMMAND, id, 0);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}

	if (strcmp(cmd, "camera_action") == 0) {
		char action[32] = "";
		JsonGetStr(json, "action", action, sizeof(action));
		if      (strcmp(action, "view_home")            == 0) PostMessage(hwnd, WM_COMMAND, 33334, 0);
		else if (strcmp(action, "toggle_pitch_rotate")  == 0) PostMessage(hwnd, WM_COMMAND, 33332, 0);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}

	// TheSuperHackers @feature Nemellud 07/12/2026 EmbeddedMode: see WM_WB_CAMERA_GOTO. Sent, not posted,
	// so the answer can say where the camera really went.
	if (strcmp(cmd, "camera_goto") == 0) {
		float wx = 0, wy = 0, angle = 0;
		if (!JsonGetFloat(json, "wx", &wx) || !JsonGetFloat(json, "wy", &wy)) {
			_snprintf(responseBuf, responseBufLen, "{\"ok\":false,\"error\":\"need wx and wy (world coordinates)\"}");
			return false;
		}
		JsonGetFloat(json, "angle", &angle);
		g_wbCameraGotoReq.wx = wx;
		g_wbCameraGotoReq.wy = wy;
		g_wbCameraGotoReq.angleDeg = angle;
		// TheSuperHackers @bugfix Nemellud 11/12/2026 EmbeddedMode: with the display off the camera moved and
		// this answered ok, while the window kept its old picture. Get the display back first.
		bool askedForDisplay = false;
		if (!WbWakeDisplay(&askedForDisplay)) {
			WbWriteDisplayOff(responseBuf, responseBufLen, "the camera was not moved");
			return false;
		}
		responseBuf[0] = '\0';
		LRESULT r = SendMessage(hwnd, WM_WB_CAMERA_GOTO, (WPARAM)responseBufLen, (LPARAM)responseBuf);
		if (responseBuf[0] == '\0')
			_snprintf(responseBuf, responseBufLen, "{\"ok\":false,\"error\":\"the editor did not answer\"}");
		return (r != 0);
	}

	// ── Existing ShapeFill commands ────────────────────────────────────────────

	// TheSuperHackers @bugfix Nemellud 11/12/2026 EmbeddedMode: asked before a screenshot. Gets the display
	// back if it is off (WbWakeDisplay), then has the view draw a frame, so the picture is from now.
	if (strcmp(cmd, "view_wake") == 0) {
		bool askedForDisplay = false;
		if (!WbWakeDisplay(&askedForDisplay)) {
			WbWriteDisplayOff(responseBuf, responseBufLen, "no picture was taken");
			return false;
		}
		SendMessage(hwnd, WM_WB_VIEW_WAKE, 0, 0);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true,\"displayOn\":true,\"askedForDisplay\":%s}",
			askedForDisplay ? "true" : "false");
		return true;
	}

	if (strcmp(cmd, "shapefill_mode") == 0) {
		char mode[32] = "";
		JsonGetStr(json, "mode", mode, sizeof(mode));
		int modeId = -1;
		if      (strcmp(mode, "rect")    == 0) modeId = 0;
		else if (strcmp(mode, "circle")  == 0) modeId = 1;
		else if (strcmp(mode, "polygon") == 0) modeId = 2;
		else if (strcmp(mode, "select")  == 0) modeId = 3;
		else if (strcmp(mode, "line")    == 0) modeId = 4;
		else if (strcmp(mode, "fill")    == 0) modeId = 5;
		else if (strcmp(mode, "edit")    == 0) modeId = 6;
		if (modeId < 0) {
			_snprintf(responseBuf, responseBufLen, "{\"ok\":false,\"error\":\"unknown mode\"}");
			return false;
		}
		PostMessage(hwnd, WM_WB_SF_MODE, (WPARAM)modeId, 0);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true,\"mode\":\"%s\"}", mode);
		return true;
	}

	// TheSuperHackers @feature Nemellud 03/08/2026 ShapeFillTool: hand back the points of a
	// drawn line. shapefill_get_state only reports how many there are, so a caller could see
	// that a line exists but not where it runs.
	if (strcmp(cmd, "shapefill_get_line") == 0) {
		g_wbSfGetLineId = -1;
		JsonGetInt(json, "id", &g_wbSfGetLineId);
		SendMessage(hwnd, WM_WB_SF_GET_LINE, (WPARAM)responseBufLen, (LPARAM)responseBuf);
		return true;
	}

	if (strcmp(cmd, "shapefill_get_shape") == 0) {
		g_wbSfGetShapeId = -1;
		JsonGetInt(json, "id", &g_wbSfGetShapeId);
		SendMessage(hwnd, WM_WB_SF_GET_SHAPE, (WPARAM)responseBufLen, (LPARAM)responseBuf);
		return true;
	}

	if (strcmp(cmd, "shapefill_get_state") == 0) {
		SendMessage(hwnd, WM_WB_SF_GET_STATE, (WPARAM)responseBufLen, (LPARAM)responseBuf);
		return true;
	}

	if (strcmp(cmd, "shapefill_set") == 0) {
		bool anySet = false;
		int  ival;
		bool bval;
		if (JsonGetInt(json,  "innerHeight",       &ival)) { PostMessage(hwnd, WM_WB_SF_SETINT, SF_PROP_INNER_HEIGHT,        (LPARAM)ival); anySet = true; }
		if (JsonGetInt(json,  "borderWidth",       &ival)) { PostMessage(hwnd, WM_WB_SF_SETINT, SF_PROP_BORDER_WIDTH,        (LPARAM)ival); anySet = true; }
		if (JsonGetBool(json, "autoBlend",         &bval)) { PostMessage(hwnd, WM_WB_SF_SETINT, SF_PROP_AUTO_BLEND,          (LPARAM)(bval?1:0)); anySet = true; }
		if (JsonGetBool(json, "blendInward",       &bval)) { PostMessage(hwnd, WM_WB_SF_SETINT, SF_PROP_BLEND_INWARD,        (LPARAM)(bval?1:0)); anySet = true; }
		if (JsonGetInt(json,  "innerTexClass",     &ival)) { PostMessage(hwnd, WM_WB_SF_SETINT, SF_PROP_INNER_TEX,           (LPARAM)ival); anySet = true; }
		if (JsonGetInt(json,  "borderTexClass",    &ival)) { PostMessage(hwnd, WM_WB_SF_SETINT, SF_PROP_BORDER_TEX,          (LPARAM)ival); anySet = true; }
		if (JsonGetBool(json, "fillAutoBlend",     &bval)) { PostMessage(hwnd, WM_WB_SF_SETINT, SF_PROP_FILL_AUTO_BLEND,     (LPARAM)(bval?1:0)); anySet = true; }
		if (JsonGetBool(json, "fillBlendInward",   &bval)) { PostMessage(hwnd, WM_WB_SF_SETINT, SF_PROP_FILL_BLEND_INWARD,   (LPARAM)(bval?1:0)); anySet = true; }
		if (JsonGetBool(json, "innerAutoBlend",    &bval)) { PostMessage(hwnd, WM_WB_SF_SETINT, SF_PROP_INNER_AUTO_BLEND,    (LPARAM)(bval?1:0)); anySet = true; }
		if (JsonGetBool(json, "innerBlendInward",  &bval)) { PostMessage(hwnd, WM_WB_SF_SETINT, SF_PROP_INNER_BLEND_INWARD,  (LPARAM)(bval?1:0)); anySet = true; }
		if (JsonGetBool(json, "autoSave",          &bval)) { PostMessage(hwnd, WM_WB_SF_SETINT, SF_PROP_AUTO_SAVE,           (LPARAM)(bval?1:0)); anySet = true; }
		if (JsonGetInt(json,  "linePreviewWidth",  &ival)) { PostMessage(hwnd, WM_WB_SF_SETINT, SF_PROP_LINE_PREVIEW_WIDTH,  (LPARAM)ival); anySet = true; }
		if (JsonGetInt(json,  "lineFoldX",         &ival)) { PostMessage(hwnd, WM_WB_SF_SETINT, SF_PROP_LINE_FOLD_X,         (LPARAM)ival); anySet = true; }
		if (JsonGetInt(json,  "lineFoldY",         &ival)) { PostMessage(hwnd, WM_WB_SF_SETINT, SF_PROP_LINE_FOLD_Y,         (LPARAM)ival); anySet = true; }
		_snprintf(responseBuf, responseBufLen, "{\"ok\":%s}", anySet ? "true" : "false");
		return anySet;
	}

	if (strcmp(cmd, "shapefill_action") == 0) {
		char action[32] = "";
		JsonGetStr(json, "action", action, sizeof(action));
		WPARAM act = 0;
		if      (strcmp(action, "apply")       == 0) act = SF_ACT_APPLY;
		else if (strcmp(action, "delete")      == 0) act = SF_ACT_DELETE;
		else if (strcmp(action, "duplicate")   == 0) act = SF_ACT_DUPLICATE;
		else if (strcmp(action, "copy")        == 0) act = SF_ACT_COPY;
		else if (strcmp(action, "paste")       == 0) act = SF_ACT_PASTE;
		else if (strcmp(action, "flip_h")      == 0) act = SF_ACT_FLIP_H;
		else if (strcmp(action, "flip_v")      == 0) act = SF_ACT_FLIP_V;
		else if (strcmp(action, "finish_poly") == 0) act = SF_ACT_FINISH_POLY;
		else if (strcmp(action, "finish_line") == 0) act = SF_ACT_FINISH_LINE;
		else if (strcmp(action, "clear_lines") == 0) act = SF_ACT_CLEAR_LINES;
		else if (strcmp(action, "rotate")      == 0) act = SF_ACT_ROTATE;
		if (!act) {
			_snprintf(responseBuf, responseBufLen, "{\"ok\":false,\"error\":\"unknown action\"}");
			return false;
		}
		PostMessage(hwnd, WM_WB_SF_ACTION, act, 0);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}

	if (strcmp(cmd, "shapefill_open_tex") == 0) {
		char which[16] = "";
		JsonGetStr(json, "which", which, sizeof(which));
		WPARAM w = (strcmp(which, "border") == 0) ? 1 : 0;
		PostMessage(hwnd, WM_WB_SF_OPEN_TEX, w, 0);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}

	if (strcmp(cmd, "get_texture_list") == 0) {
		SendMessage(hwnd, WM_WB_SF_GET_TEX_LIST, (WPARAM)responseBufLen, (LPARAM)responseBuf);
		return true;
	}

	if (strcmp(cmd, "shapefill_select") == 0) {
		int id = -1;
		JsonGetInt(json, "id", &id);
		// TheSuperHackers @feature Nemellud 12/06/2026 ShapeFill: kind:"line" selecteert een lijn i.p.v. shape
		char kind[16] = "";
		JsonGetStr(json, "kind", kind, sizeof(kind));
		LPARAM isLine = (strcmp(kind, "line") == 0) ? 1 : 0;
		PostMessage(hwnd, WM_WB_SF_SELECT, (WPARAM)id, isLine);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}

	// ── Tier B — BrushTool ────────────────────────────────────────────────────

	if (strcmp(cmd, "brush_get_state") == 0) {
		SendMessage(hwnd, WM_WB_BRUSH_GET_STATE, (WPARAM)responseBufLen, (LPARAM)responseBuf);
		return true;
	}

	if (strcmp(cmd, "brush_set") == 0) {
		int ival;
		if (JsonGetInt(json, "width",   &ival)) PostMessage(hwnd, WM_WB_BRUSH_SET, BRUSH_PROP_WIDTH,   (LPARAM)ival);
		if (JsonGetInt(json, "feather", &ival)) PostMessage(hwnd, WM_WB_BRUSH_SET, BRUSH_PROP_FEATHER, (LPARAM)ival);
		if (JsonGetInt(json, "height",  &ival)) PostMessage(hwnd, WM_WB_BRUSH_SET, BRUSH_PROP_HEIGHT,  (LPARAM)ival);
		if (JsonGetInt(json, "shape",   &ival)) PostMessage(hwnd, WM_WB_BRUSH_SET, BRUSH_PROP_SHAPE,   (LPARAM)ival);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}

	// ── Tier B — MoundTool ────────────────────────────────────────────────────

	if (strcmp(cmd, "mound_get_state") == 0) {
		SendMessage(hwnd, WM_WB_MOUND_GET_STATE, (WPARAM)responseBufLen, (LPARAM)responseBuf);
		return true;
	}

	if (strcmp(cmd, "mound_set") == 0) {
		int ival;
		if (JsonGetInt(json, "width",   &ival)) PostMessage(hwnd, WM_WB_MOUND_SET, MOUND_PROP_WIDTH,   (LPARAM)ival);
		if (JsonGetInt(json, "feather", &ival)) PostMessage(hwnd, WM_WB_MOUND_SET, MOUND_PROP_FEATHER, (LPARAM)ival);
		if (JsonGetInt(json, "amount",  &ival)) PostMessage(hwnd, WM_WB_MOUND_SET, MOUND_PROP_AMOUNT,  (LPARAM)ival);
		if (JsonGetInt(json, "shape",   &ival)) PostMessage(hwnd, WM_WB_MOUND_SET, MOUND_PROP_SHAPE,   (LPARAM)ival);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}

	// ── Tier B — TerrainMaterial (texture painter) ────────────────────────────

	if (strcmp(cmd, "texture_get_state") == 0) {
		SendMessage(hwnd, WM_WB_TEX_GET_STATE, (WPARAM)responseBufLen, (LPARAM)responseBuf);
		return true;
	}

	if (strcmp(cmd, "texture_set") == 0) {
		int ival;
		bool bval;
		if (JsonGetInt(json, "fgClass",  &ival)) PostMessage(hwnd, WM_WB_TEX_SET, TEX_PROP_FG_CLASS, (LPARAM)ival);
		if (JsonGetInt(json, "bgClass",  &ival)) PostMessage(hwnd, WM_WB_TEX_SET, TEX_PROP_BG_CLASS, (LPARAM)ival);
		if (JsonGetInt(json, "width",    &ival)) PostMessage(hwnd, WM_WB_TEX_SET, TEX_PROP_WIDTH,    (LPARAM)ival);
		if (JsonGetInt(json, "mode",     &ival)) PostMessage(hwnd, WM_WB_TEX_SET, TEX_PROP_MODE,     (LPARAM)ival);
		if (JsonGetInt(json, "passable", &ival)) PostMessage(hwnd, WM_WB_TEX_SET, TEX_PROP_PASSABLE, (LPARAM)ival);
		if (JsonGetBool(json, "pathing", &bval)) PostMessage(hwnd, WM_WB_TEX_SET, TEX_PROP_MODE,     (LPARAM)(bval?1:0));
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}

	if (strcmp(cmd, "texture_swap") == 0) {
		PostMessage(hwnd, WM_WB_TEX_ACTION, TEX_ACT_SWAP, 0);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}

	// ── Tier C — FeatherTool ──────────────────────────────────────────────────

	if (strcmp(cmd, "feather_get_state") == 0) {
		SendMessage(hwnd, WM_WB_FEATHER_GET, (WPARAM)responseBufLen, (LPARAM)responseBuf);
		return true;
	}

	if (strcmp(cmd, "feather_set") == 0) {
		int ival;
		if (JsonGetInt(json, "amount", &ival)) PostMessage(hwnd, WM_WB_FEATHER_SET, FEATHER_PROP_AMOUNT, (LPARAM)ival);
		if (JsonGetInt(json, "radius", &ival)) PostMessage(hwnd, WM_WB_FEATHER_SET, FEATHER_PROP_RADIUS, (LPARAM)ival);
		if (JsonGetInt(json, "rate",   &ival)) PostMessage(hwnd, WM_WB_FEATHER_SET, FEATHER_PROP_RATE,   (LPARAM)ival);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}

	// ── Tier C — ScorchTool ───────────────────────────────────────────────────

	if (strcmp(cmd, "scorch_get_state") == 0) {
		SendMessage(hwnd, WM_WB_SCORCH_GET, (WPARAM)responseBufLen, (LPARAM)responseBuf);
		return true;
	}

	if (strcmp(cmd, "scorch_set") == 0) {
		int ival;
		float fval;
		if (JsonGetInt(json, "type", &ival))   PostMessage(hwnd, WM_WB_SCORCH_SET, SCORCH_PROP_TYPE, (LPARAM)ival);
		if (JsonGetFloat(json, "size", &fval)) PostMessage(hwnd, WM_WB_SCORCH_SET, SCORCH_PROP_SIZE, (LPARAM)(int)(fval * 100.0f));
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}

	// ── Tier C — MeshMoldTool ─────────────────────────────────────────────────

	if (strcmp(cmd, "meshmold_get_state") == 0) {
		SendMessage(hwnd, WM_WB_MESHMOLD_GET, (WPARAM)responseBufLen, (LPARAM)responseBuf);
		return true;
	}

	if (strcmp(cmd, "meshmold_set") == 0) {
		int ival;
		float fval;
		// TheSuperHackers @feature Nemellud 04/07/2026 EmbeddedMode: all props via SendMessage so they are committed before meshmold_action fires
		if (JsonGetFloat(json, "scale",  &fval)) SendMessage(hwnd, WM_WB_MESHMOLD_SET, MESHMOLD_PROP_SCALE,     (LPARAM)(int)(fval * 100.0f));
		if (JsonGetFloat(json, "height", &fval)) SendMessage(hwnd, WM_WB_MESHMOLD_SET, MESHMOLD_PROP_HEIGHT,    (LPARAM)(int)(fval * 100.0f));
		if (JsonGetInt(json,   "angle",  &ival)) SendMessage(hwnd, WM_WB_MESHMOLD_SET, MESHMOLD_PROP_ANGLE,     (LPARAM)ival);
		if (JsonGetInt(json,   "raiseOnly", &ival)) SendMessage(hwnd, WM_WB_MESHMOLD_SET, MESHMOLD_PROP_RAISEONLY, (LPARAM)ival);
		if (JsonGetInt(json,   "lowerOnly", &ival)) SendMessage(hwnd, WM_WB_MESHMOLD_SET, MESHMOLD_PROP_LOWERONLY, (LPARAM)ival);
		char model[128] = "";
		if (JsonGetStr(json, "model", model, sizeof(model))) {
			char* heap = new char[strlen(model) + 1];
			strcpy(heap, model);
			SendMessage(hwnd, WM_WB_MESHMOLD_SET, MESHMOLD_PROP_MODEL, (LPARAM)heap);
		}
		if (JsonGetFloat(json, "posX", &fval)) SendMessage(hwnd, WM_WB_MESHMOLD_SET, MESHMOLD_PROP_POS_X, (LPARAM)(int)(fval * 100.0f));
		if (JsonGetFloat(json, "posY", &fval)) SendMessage(hwnd, WM_WB_MESHMOLD_SET, MESHMOLD_PROP_POS_Y, (LPARAM)(int)(fval * 100.0f));
		if (JsonGetFloat(json, "posZ", &fval)) SendMessage(hwnd, WM_WB_MESHMOLD_SET, MESHMOLD_PROP_POS_Z, (LPARAM)(int)(fval * 100.0f));
		if (JsonGetFloat(json, "scaleX", &fval)) SendMessage(hwnd, WM_WB_MESHMOLD_SET, MESHMOLD_PROP_SCALE_X, (LPARAM)(int)(fval * 100.0f));
		if (JsonGetFloat(json, "scaleY", &fval)) SendMessage(hwnd, WM_WB_MESHMOLD_SET, MESHMOLD_PROP_SCALE_Y, (LPARAM)(int)(fval * 100.0f));
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}

	if (strcmp(cmd, "meshmold_list") == 0) {
		SendMessage(hwnd, WM_WB_MESHMOLD_LIST, (WPARAM)responseBufLen, (LPARAM)responseBuf);
		return true;
	}

	if (strcmp(cmd, "meshmold_action") == 0) {
		SendMessage(hwnd, WM_WB_MESHMOLD_ACTION, MESHMOLD_ACT_APPLY, 0);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}

	// TheSuperHackers @feature Nemellud 04/07/2026 EmbeddedMode: activate mold tool in WB from pipe
	if (strcmp(cmd, "meshmold_activate") == 0) {
		PostMessage(hwnd, WM_COMMAND, ID_MOLD_TOOL, 0);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}

	if (strcmp(cmd, "floodfill_at") == 0) {
		float fval;
		int ival;
		g_wbFloodfillAtReq = {0, 0, -1, 0};
		if (JsonGetFloat(json, "wx", &fval)) g_wbFloodfillAtReq.wx = fval;
		if (JsonGetFloat(json, "wy", &fval)) g_wbFloodfillAtReq.wy = fval;
		if (JsonGetInt(json, "texClass", &ival)) g_wbFloodfillAtReq.texClass = ival;
		if (JsonGetInt(json, "exact",    &ival)) g_wbFloodfillAtReq.exact    = ival;
		int ok = (int)SendMessage(hwnd, WM_WB_FLOODFILL_AT, 0, 0);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":%s}", ok ? "true" : "false");
		return true;
	}

	// ── Tier C — WaterTool ────────────────────────────────────────────────────

	if (strcmp(cmd, "water_get_state") == 0) {
		SendMessage(hwnd, WM_WB_WATER_GET, (WPARAM)responseBufLen, (LPARAM)responseBuf);
		return true;
	}

	if (strcmp(cmd, "water_set") == 0) {
		int ival;
		if (JsonGetInt(json, "height",  &ival)) PostMessage(hwnd, WM_WB_WATER_SET, WATER_PROP_HEIGHT,  (LPARAM)ival);
		if (JsonGetInt(json, "spacing", &ival)) PostMessage(hwnd, WM_WB_WATER_SET, WATER_PROP_SPACING, (LPARAM)ival);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}

	// ── Tier C — RampTool ────────────────────────────────────────────────────

	if (strcmp(cmd, "ramp_get_state") == 0) {
		SendMessage(hwnd, WM_WB_RAMP_GET, (WPARAM)responseBufLen, (LPARAM)responseBuf);
		return true;
	}

	if (strcmp(cmd, "ramp_set") == 0) {
		float fval;
		if (JsonGetFloat(json, "width", &fval)) PostMessage(hwnd, WM_WB_RAMP_SET, RAMP_PROP_WIDTH, (LPARAM)(int)(fval * 100.0f));
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}

	// ── Tier D — Contour ─────────────────────────────────────────────────────

	if (strcmp(cmd, "contour_get_state") == 0) {
		SendMessage(hwnd, WM_WB_CONTOUR_GET, (WPARAM)responseBufLen, (LPARAM)responseBuf);
		return true;
	}

	if (strcmp(cmd, "contour_set") == 0) {
		int ival;
		if (JsonGetInt(json, "step",   &ival)) PostMessage(hwnd, WM_WB_CONTOUR_SET, CONTOUR_PROP_STEP,   (LPARAM)ival);
		if (JsonGetInt(json, "offset", &ival)) PostMessage(hwnd, WM_WB_CONTOUR_SET, CONTOUR_PROP_OFFSET, (LPARAM)ival);
		if (JsonGetInt(json, "width",  &ival)) PostMessage(hwnd, WM_WB_CONTOUR_SET, CONTOUR_PROP_WIDTH,  (LPARAM)ival);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}

	// ── Tier I — Programmatic terrain write ──────────────────────────────────

	if (strcmp(cmd, "shapefill_create") == 0) {
		// Build ShapeDef from JSON fields
		ShapeDef def;
		char typeStr[16] = "rect";
		JsonGetStr(json, "type", typeStr, sizeof(typeStr));
		def.type = (strcmp(typeStr, "circle") == 0) ? SHAPE_CIRCLE
		         : (strcmp(typeStr, "polygon") == 0) ? SHAPE_POLYGON
		         : SHAPE_RECT;
		int ival;
		if (JsonGetInt(json, "x0", &ival))          def.x0          = ival;
		if (JsonGetInt(json, "y0", &ival))          def.y0          = ival;
		if (JsonGetInt(json, "x1", &ival))          def.x1          = ival;
		if (JsonGetInt(json, "y1", &ival))          def.y1          = ival;
		if (JsonGetInt(json, "cx", &ival))          def.cx          = ival;
		if (JsonGetInt(json, "cy", &ival))          def.cy          = ival;
		if (JsonGetInt(json, "r",  &ival))          def.r           = ival;
		if (JsonGetInt(json, "innerHeight", &ival)) def.innerHeight = ival;
		if (JsonGetInt(json, "borderWidth", &ival)) def.borderWidth = ival;
		if (JsonGetInt(json, "innerTex",    &ival)) def.innerTexClass  = ival;
		if (JsonGetInt(json, "borderTex",   &ival)) def.borderTexClass = ival;
		bool bval;
		if (JsonGetBool(json, "autoBlend", &bval)) def.autoBlendOuter = bval ? TRUE : FALSE;
		JsonGetBool(json, "apply", &g_wbPipeCreateApply);
		// Read last: the scalar getters strstr over the whole document, so keeping the point
		// arrays at the end keeps their "x"/"y" keys out of their way.
		JsonGetPointArray(json, "points",      def.points,      1024);
		JsonGetPointArray(json, "innerPoints", def.innerPoints, 1024);
		g_wbPipeCreateShape = def;
		int newId = (int)SendMessage(hwnd, WM_WB_SF_CREATE_PIPE, 0, 0);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true,\"id\":%d}", newId);
		return true;
	}

	if (strcmp(cmd, "map_height_set") == 0) {
		int ival;
		g_wbPipeHeightRect = {0,0,0,0,20};
		if (JsonGetInt(json, "x",     &ival)) g_wbPipeHeightRect.x   = ival;
		if (JsonGetInt(json, "y",     &ival)) g_wbPipeHeightRect.y   = ival;
		if (JsonGetInt(json, "w",     &ival)) g_wbPipeHeightRect.w   = ival;
		if (JsonGetInt(json, "h",     &ival)) g_wbPipeHeightRect.h   = ival;
		if (JsonGetInt(json, "value", &ival)) g_wbPipeHeightRect.val = ival;
		SendMessage(hwnd, WM_WB_MAP_HEIGHT_SET, 0, 0);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}

	// TheSuperHackers @feature Nemellud 17/07/2026 EmbeddedMode: blit height field row band via pipe
	if (strcmp(cmd, "map_height_blit") == 0) {
		int ival;
		g_wbHeightBlitReq = {0,0,0,0,0,1,nullptr};
		if (JsonGetInt(json, "x",      &ival)) g_wbHeightBlitReq.x      = ival;
		if (JsonGetInt(json, "y",      &ival)) g_wbHeightBlitReq.y      = ival;
		if (JsonGetInt(json, "w",      &ival)) g_wbHeightBlitReq.w      = ival;
		if (JsonGetInt(json, "h",      &ival)) g_wbHeightBlitReq.h      = ival;
		if (JsonGetInt(json, "first",  &ival)) g_wbHeightBlitReq.first  = ival;
		if (JsonGetInt(json, "commit", &ival)) g_wbHeightBlitReq.commit = ival;

		int expect = g_wbHeightBlitReq.w * g_wbHeightBlitReq.h;
		if (expect <= 0 || expect > 1024 * 1024) {
			_snprintf(responseBuf, responseBufLen, "{\"ok\":false,\"error\":\"bad dimensions\"}");
			return true;
		}
		const char* p = strstr(json, "\"data\"");
		if (p) { p += 6; while (*p == ' ' || *p == ':') p++; if (*p == '"') p++; else p = nullptr; }
		if (!p) {
			_snprintf(responseBuf, responseBufLen, "{\"ok\":false,\"error\":\"missing data\"}");
			return true;
		}
		unsigned char* buf = new unsigned char[expect];
		int decoded = Base64Decode(p, buf, expect);
		if (decoded != expect) {
			delete[] buf;
			_snprintf(responseBuf, responseBufLen,
			          "{\"ok\":false,\"error\":\"data length %d != w*h %d\"}", decoded, expect);
			return true;
		}
		g_wbHeightBlitReq.data = buf;
		int written = (int)SendMessage(hwnd, WM_WB_HEIGHT_BLIT, 0, 0);
		g_wbHeightBlitReq.data = nullptr;
		delete[] buf;
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true,\"cells\":%d}", written);
		return true;
	}

	// TheSuperHackers @feature Nemellud 17/07/2026 EmbeddedMode: blit texture-class field row band via pipe
	if (strcmp(cmd, "map_texture_blit") == 0) {
		int ival;
		g_wbTextureBlitReq = {0,0,0,0,0,1,0,nullptr};
		if (JsonGetInt(json, "x",      &ival)) g_wbTextureBlitReq.x      = ival;
		if (JsonGetInt(json, "y",      &ival)) g_wbTextureBlitReq.y      = ival;
		if (JsonGetInt(json, "w",      &ival)) g_wbTextureBlitReq.w      = ival;
		if (JsonGetInt(json, "h",      &ival)) g_wbTextureBlitReq.h      = ival;
		if (JsonGetInt(json, "first",  &ival)) g_wbTextureBlitReq.first  = ival;
		if (JsonGetInt(json, "commit", &ival)) g_wbTextureBlitReq.commit = ival;
		if (JsonGetInt(json, "blend",  &ival)) g_wbTextureBlitReq.blend  = ival;

		int expect = g_wbTextureBlitReq.w * g_wbTextureBlitReq.h;
		if (expect <= 0 || expect > 1024 * 1024) {
			_snprintf(responseBuf, responseBufLen, "{\"ok\":false,\"error\":\"bad dimensions\"}");
			return true;
		}
		const char* p = strstr(json, "\"data\"");
		if (p) { p += 6; while (*p == ' ' || *p == ':') p++; if (*p == '"') p++; else p = nullptr; }
		if (!p) {
			_snprintf(responseBuf, responseBufLen, "{\"ok\":false,\"error\":\"missing data\"}");
			return true;
		}
		unsigned char* buf = new unsigned char[expect];
		int decoded = Base64Decode(p, buf, expect);
		if (decoded != expect) {
			delete[] buf;
			_snprintf(responseBuf, responseBufLen,
			          "{\"ok\":false,\"error\":\"data length %d != w*h %d\"}", decoded, expect);
			return true;
		}
		g_wbTextureBlitReq.data = buf;
		int written = (int)SendMessage(hwnd, WM_WB_TEXTURE_BLIT, 0, 0);
		g_wbTextureBlitReq.data = nullptr;
		delete[] buf;
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true,\"cells\":%d}", written);
		return true;
	}

	// TheSuperHackers @feature Nemellud 05/12/2026 EmbeddedMode: mark cells impassable via pipe, in row bands
	if (strcmp(cmd, "map_impassable_blit") == 0) {
		int ival;
		g_wbImpassableBlitReq = {0,0,0,0,1,1,nullptr};
		if (JsonGetInt(json, "x",      &ival)) g_wbImpassableBlitReq.x      = ival;
		if (JsonGetInt(json, "y",      &ival)) g_wbImpassableBlitReq.y      = ival;
		if (JsonGetInt(json, "w",      &ival)) g_wbImpassableBlitReq.w      = ival;
		if (JsonGetInt(json, "h",      &ival)) g_wbImpassableBlitReq.h      = ival;
		if (JsonGetInt(json, "first",  &ival)) g_wbImpassableBlitReq.first  = ival;
		if (JsonGetInt(json, "commit", &ival)) g_wbImpassableBlitReq.commit = ival;

		int expect = g_wbImpassableBlitReq.w * g_wbImpassableBlitReq.h;
		if (expect <= 0 || expect > 1024 * 1024) {
			_snprintf(responseBuf, responseBufLen, "{\"ok\":false,\"error\":\"bad dimensions\"}");
			return true;
		}
		const char* p = strstr(json, "\"data\"");
		if (p) { p += 6; while (*p == ' ' || *p == ':') p++; if (*p == '"') p++; else p = nullptr; }
		if (!p) {
			_snprintf(responseBuf, responseBufLen, "{\"ok\":false,\"error\":\"missing data\"}");
			return true;
		}
		unsigned char* buf = new unsigned char[expect];
		int decoded = Base64Decode(p, buf, expect);
		if (decoded != expect) {
			delete[] buf;
			_snprintf(responseBuf, responseBufLen,
			          "{\"ok\":false,\"error\":\"data length %d != w*h %d\"}", decoded, expect);
			return true;
		}
		g_wbImpassableBlitReq.data = buf;
		int written = (int)SendMessage(hwnd, WM_WB_IMPASSABLE_BLIT, 0, 0);
		g_wbImpassableBlitReq.data = nullptr;
		delete[] buf;
		if (written < 0) {
			_snprintf(responseBuf, responseBufLen, "{\"ok\":false,\"error\":\"no map open\"}");
			return true;
		}
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true,\"cells\":%d}", written);
		return true;
	}

	if (strcmp(cmd, "place_waypoint") == 0) {
		float fval;
		g_wbPlaceReq = {0};
		if (JsonGetFloat(json, "wx", &fval)) g_wbPlaceReq.wx = fval;
		if (JsonGetFloat(json, "wy", &fval)) g_wbPlaceReq.wy = fval;
		JsonGetStr(json, "name",      g_wbPlaceReq.name,      sizeof(g_wbPlaceReq.name));
		JsonGetStr(json, "team",      g_wbPlaceReq.team,      sizeof(g_wbPlaceReq.team));
		JsonGetStr(json, "pathLabel", g_wbPlaceReq.pathLabel, sizeof(g_wbPlaceReq.pathLabel));
		int ok = (int)SendMessage(hwnd, WM_WB_PLACE_WAYPOINT, 0, 0);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":%s}", ok ? "true" : "false");
		return true;
	}

	if (strcmp(cmd, "link_waypoints") == 0) {
		g_wbLinkReq = {0};
		JsonGetStr(json, "name1", g_wbLinkReq.name1, sizeof(g_wbLinkReq.name1));
		JsonGetStr(json, "name2", g_wbLinkReq.name2, sizeof(g_wbLinkReq.name2));
		int ok = (int)SendMessage(hwnd, WM_WB_LINK_WAYPOINTS, 0, 0);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":%s}", ok ? "true" : "false");
		return true;
	}

	// TheSuperHackers @feature Nemellud 22/08/2026 EmbeddedMode: unlink two waypoints
	if (strcmp(cmd, "unlink_waypoints") == 0) {
		g_wbLinkReq = {0};
		JsonGetStr(json, "name1", g_wbLinkReq.name1, sizeof(g_wbLinkReq.name1));
		JsonGetStr(json, "name2", g_wbLinkReq.name2, sizeof(g_wbLinkReq.name2));
		int ok = (int)SendMessage(hwnd, WM_WB_UNLINK_WAYPOINTS, 0, 0);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":%s}", ok ? "true" : "false");
		return true;
	}

	// TheSuperHackers @feature Nemellud 22/08/2026 EmbeddedMode: select the object nearest a position,
	// which is the only way to reach one that carries no name.
	if (strcmp(cmd, "select_map_object_at") == 0) {
		float fval;
		g_wbSelectAtReq = {0};
		if (JsonGetFloat(json, "wx", &fval))     g_wbSelectAtReq.wx     = fval;
		if (JsonGetFloat(json, "wy", &fval))     g_wbSelectAtReq.wy     = fval;
		if (JsonGetFloat(json, "radius", &fval)) g_wbSelectAtReq.radius = fval;
		JsonGetStr(json, "template", g_wbSelectAtReq.templateName, sizeof(g_wbSelectAtReq.templateName));
		int ok = (int)SendMessage(hwnd, WM_WB_SELECT_OBJECT_AT, 0, 0);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":%s}", ok ? "true" : "false");
		return true;
	}

	if (strcmp(cmd, "place_object") == 0) {
		float fval;
		g_wbPlaceReq = {0};
		if (JsonGetFloat(json, "wx",    &fval)) g_wbPlaceReq.wx    = fval;
		if (JsonGetFloat(json, "wy",    &fval)) g_wbPlaceReq.wy    = fval;
		if (JsonGetFloat(json, "angle", &fval)) g_wbPlaceReq.angle = fval;
		JsonGetStr(json, "template", g_wbPlaceReq.name, sizeof(g_wbPlaceReq.name));
		JsonGetStr(json, "team",     g_wbPlaceReq.team, sizeof(g_wbPlaceReq.team));
		JsonGetInt(json, "scorchType", &g_wbPlaceReq.scorchType);
		if (JsonGetFloat(json, "radius", &fval)) g_wbPlaceReq.radius = fval;
		if (JsonGetFloat(json, "lightHeight", &fval)) g_wbPlaceReq.lightHeight = fval;
		if (JsonGetFloat(json, "innerRadius", &fval)) g_wbPlaceReq.innerRadius = fval;
		if (JsonGetFloat(json, "outerRadius", &fval)) g_wbPlaceReq.outerRadius = fval;
		JsonGetInt(json, "ambient", &g_wbPlaceReq.ambient);
		JsonGetInt(json, "diffuse", &g_wbPlaceReq.diffuse);
		int ok = (int)SendMessage(hwnd, WM_WB_PLACE_OBJECT_PIPE, 0, 0);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":%s}", ok ? "true" : "false");
		return true;
	}

	// TheSuperHackers @feature Nemellud 07/06/2026 EmbeddedMode: road and bridge placement via pipe
	// TheSuperHackers @feature Nemellud 09/08/2026 WorldBuilder: effect picker preview
	if (strcmp(cmd, "fx_preview") == 0) {
		float fval;
		g_wbFxPreview = {0};
		if (JsonGetFloat(json, "wx", &fval)) g_wbFxPreview.wx = fval;
		if (JsonGetFloat(json, "wy", &fval)) g_wbFxPreview.wy = fval;
		JsonGetStr(json, "name", g_wbFxPreview.name, sizeof(g_wbFxPreview.name));
		int ok = (int)SendMessage(hwnd, WM_WB_FX_PREVIEW, 0, 0);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":%s}", ok ? "true" : "false");
		return true;
	}

	if (strcmp(cmd, "set_overlay_hwnd") == 0) {
		// Sent on every pipe connect, not once at startup: the connection already retries, so
		// a restarted overlay re-arms the glue by itself.
		__int64 h = 0, p = 0;
		JsonGetI64(json, "hwnd", &h);
		JsonGetI64(json, "pid",  &p);
		g_wbOverlay.hwnd = (HWND)(LONG_PTR)h;
		g_wbOverlay.pid  = (DWORD)p;
		int ok = (int)SendMessage(hwnd, WM_WB_SET_OVERLAY, 0, 0);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":%s}", ok ? "true" : "false");
		return true;
	}

	if (strcmp(cmd, "glue_zorder") == 0) {
		SendMessage(hwnd, WM_WB_GLUE_ZORDER, 0, 0);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}

	if (strcmp(cmd, "set_palette_object") == 0) {
		// 1 = selected in the fence list (drawable), 2 = palette only, 0 = unknown name.
		int r = (int)SendMessage(hwnd, WM_WB_SET_PALETTE_OBJ, 0, (LPARAM)json);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":%s,\"fenceable\":%s}",
		          r ? "true" : "false", r == 1 ? "true" : "false");
		return true;
	}

	if (strcmp(cmd, "delete_objects_by_template") == 0) {
		SendMessage(hwnd, WM_WB_DEL_OBJ_BY_TMPL, (WPARAM)responseBufLen, (LPARAM)json);
		strncpy(responseBuf, g_wbDelObjResult, responseBufLen);
		return true;
	}

	if (strcmp(cmd, "place_road") == 0) {
		char* heap = new char[strlen(json) + 1];
		strcpy(heap, json);
		PostMessage(hwnd, WM_WB_PLACE_ROAD, 0, (LPARAM)heap);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}
	if (strcmp(cmd, "map_get_roads") == 0) {
		SendMessage(hwnd, WM_WB_LIST_ROADS, (WPARAM)responseBufLen, (LPARAM)responseBuf);
		return true;
	}
	if (strcmp(cmd, "del_road") == 0) {
		// Synchronous so a list query immediately after sees the updated state.
		// Pre-fill global struct (pipe allows max 1 connection, SendMessage is sync).
		float fx1 = 0, fy1 = 0; int bridge = 0;
		JsonGetFloat(json, "x1", &fx1); JsonGetFloat(json, "y1", &fy1);
		JsonGetInt(json, "bridge", &bridge);
		g_wbDelRoadReq.x1 = fx1; g_wbDelRoadReq.y1 = fy1; g_wbDelRoadReq.bridge = !!bridge;
		int ok = (int)SendMessage(hwnd, WM_WB_DEL_ROAD, (WPARAM)responseBufLen, (LPARAM)responseBuf);
		if (!responseBuf[0]) _snprintf(responseBuf, responseBufLen, "{\"ok\":%s}", ok ? "true" : "false");
		return true;
	}
	if (strcmp(cmd, "sel_road") == 0) {
		char* heap = new char[strlen(json) + 1];
		strcpy(heap, json);
		PostMessage(hwnd, WM_WB_SEL_ROAD, 0, (LPARAM)heap);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}
	if (strcmp(cmd, "place_bridge") == 0) {
		char* heap = new char[strlen(json) + 1];
		strcpy(heap, json);
		PostMessage(hwnd, WM_WB_PLACE_BRIDGE, 0, (LPARAM)heap);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}
	if (strcmp(cmd, "map_get_bridges") == 0) {
		SendMessage(hwnd, WM_WB_LIST_BRIDGES, (WPARAM)responseBufLen, (LPARAM)responseBuf);
		return true;
	}
	if (strcmp(cmd, "set_bridge_name") == 0) {
		char* heap = new char[strlen(json) + 1];
		strcpy(heap, json);
		PostMessage(hwnd, WM_WB_SET_BRIDGE_NAME, 0, (LPARAM)heap);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}
	if (strcmp(cmd, "set_road_tool") == 0) {
		char* heap = new char[strlen(json) + 1];
		strcpy(heap, json);
		PostMessage(hwnd, WM_WB_SET_ROAD_TOOL, 0, (LPARAM)heap);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}

	// TheSuperHackers @feature Nemellud 30/05/2026 EmbeddedMode: scatter vegetation over a circular area
	if (strcmp(cmd, "plant_grove") == 0) {
		float fval; int ival;
		g_wbPlantGroveReq = {0};
		g_wbPlantGroveReq.radius     = 60.0f;
		g_wbPlantGroveReq.density    = 0.3f;
		g_wbPlantGroveReq.minSpacing = 15.0f;
		g_wbPlantGroveReq.skipWater  = 1;
		g_wbPlantGroveReq.skipSteep  = 1;
		g_wbPlantGroveReq.randRot    = 1;
		g_wbPlantGroveReq.seed       = -1;
		if (JsonGetFloat(json, "cx",          &fval)) g_wbPlantGroveReq.cx         = fval;
		if (JsonGetFloat(json, "cy",          &fval)) g_wbPlantGroveReq.cy         = fval;
		if (JsonGetFloat(json, "radius",      &fval)) g_wbPlantGroveReq.radius     = fval;
		if (JsonGetFloat(json, "density",     &fval)) g_wbPlantGroveReq.density    = fval;
		if (JsonGetFloat(json, "min_spacing", &fval)) g_wbPlantGroveReq.minSpacing = fval;
		if (JsonGetInt  (json, "skip_water",  &ival)) g_wbPlantGroveReq.skipWater  = ival;
		if (JsonGetInt  (json, "skip_steep",  &ival)) g_wbPlantGroveReq.skipSteep  = ival;
		if (JsonGetInt  (json, "rand_rot",    &ival)) g_wbPlantGroveReq.randRot    = ival;
		if (JsonGetInt  (json, "mix",         &ival)) g_wbPlantGroveReq.mix        = ival;
		if (JsonGetInt  (json, "seed",        &ival)) g_wbPlantGroveReq.seed       = ival;
		JsonGetStr(json, "type", g_wbPlantGroveReq.name, sizeof(g_wbPlantGroveReq.name));
		int planted = (int)SendMessage(hwnd, WM_WB_PLANT_GROVE, 0, 0);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":%s,\"planted\":%d}", planted > 0 ? "true" : "false", planted);
		return true;
	}

	// TheSuperHackers @feature Nemellud 30/05/2026 EmbeddedMode: plant vegetation/tree at world position
	if (strcmp(cmd, "plant_tree") == 0) {
		float fval;
		g_wbPlantTreeReq = {0};
		g_wbPlantTreeReq.angle = -1.0f; // default: random rotation
		if (JsonGetFloat(json, "wx",    &fval)) g_wbPlantTreeReq.wx    = fval;
		if (JsonGetFloat(json, "wy",    &fval)) g_wbPlantTreeReq.wy    = fval;
		if (JsonGetFloat(json, "angle", &fval)) g_wbPlantTreeReq.angle = fval;
		JsonGetStr(json, "type", g_wbPlantTreeReq.name, sizeof(g_wbPlantTreeReq.name));
		int ok = (int)SendMessage(hwnd, WM_WB_PLANT_TREE, 0, 0);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":%s}", ok ? "true" : "false");
		return true;
	}

	// ── Tier H — Map data read-back ───────────────────────────────────────────

	if (strcmp(cmd, "rotate_selected") == 0) {
		float fval = 0;
		JsonGetFloat(json, "angle", &fval);
		g_wbRotateAngleDeg = fval;
		int ok = (int)SendMessage(hwnd, WM_WB_ROTATE_SELECTED, 0, 0);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":%s}", ok > 0 ? "true" : "false");
		return true;
	}

	if (strcmp(cmd, "screen_to_world") == 0) {
		float fval = 0;
		if (JsonGetFloat(json, "sx", &fval)) g_wbScreenQuerySx = (int)fval;
		if (JsonGetFloat(json, "sy", &fval)) g_wbScreenQuerySy = (int)fval;
		SendMessage(hwnd, WM_WB_GET_VIEW_STATE, (WPARAM)responseBufLen, (LPARAM)responseBuf);
		return true;
	}

	if (strcmp(cmd, "mouse_wheel") == 0) {
		int delta = 0;
		JsonGetInt(json, "delta", &delta);
		WPARAM wp = (WPARAM)(((short)delta) << 16);
		HWND viewHwnd = (WbView3d::s_instance && WbView3d::s_instance->m_hWnd) ? WbView3d::s_instance->m_hWnd : hwnd;
		PostMessage(viewHwnd, WM_MOUSEWHEEL, wp, MAKELPARAM(0, 0));
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}

	if (strcmp(cmd, "synthetic_rmouse") == 0) {
		char action[16] = "";
		JsonGetStr(json, "action", action, sizeof(action));
		int sx = 0, sy = 0;
		JsonGetInt(json, "sx", &sx);
		JsonGetInt(json, "sy", &sy);
		HWND viewHwnd = (WbView3d::s_instance && WbView3d::s_instance->m_hWnd) ? WbView3d::s_instance->m_hWnd : hwnd;
		POINT pt = { sx, sy };
		ScreenToClient(viewHwnd, &pt);
		LPARAM lp = MAKELPARAM(pt.x, pt.y);
		if (strcmp(action, "down") == 0)
			PostMessage(viewHwnd, WM_RBUTTONDOWN, MK_RBUTTON, lp);
		else if (strcmp(action, "move") == 0)
			PostMessage(viewHwnd, WM_MOUSEMOVE, MK_RBUTTON, lp);
		else if (strcmp(action, "up") == 0)
			PostMessage(viewHwnd, WM_RBUTTONUP, 0, lp);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}

	if (strcmp(cmd, "map_get_info") == 0) {
		SendMessage(hwnd, WM_WB_GET_MAP_INFO, (WPARAM)responseBufLen, (LPARAM)responseBuf);
		return true;
	}

	// TheSuperHackers @feature Nemellud 01/08/2026 MapINI: re-read map.ini after it changed
	// on disk, so the 3D view picks up a new water look without reopening the map.
	if (strcmp(cmd, "reload_map_ini") == 0) {
		SendMessage(hwnd, WM_WB_RELOAD_MAP_INI, (WPARAM)responseBufLen, (LPARAM)responseBuf);
		return true;
	}

	if (strcmp(cmd, "map_get_heightmap") == 0) {
		SendMessage(hwnd, WM_WB_GET_HEIGHTMAP, (WPARAM)responseBufLen, (LPARAM)responseBuf);
		return true;
	}

	if (strcmp(cmd, "map_get_impassable") == 0) {
		SendMessage(hwnd, WM_WB_GET_IMPASSABLE, (WPARAM)responseBufLen, (LPARAM)responseBuf);
		return true;
	}

	if (strcmp(cmd, "map_get_texturemap") == 0) {
		char mode[16] = "blended";
		JsonGetStr(json, "mode", mode, sizeof(mode));
		g_wbTexturemapBase = (strcmp(mode, "base") == 0) ? 1 : 0;
		SendMessage(hwnd, WM_WB_GET_TEXTUREMAP, (WPARAM)responseBufLen, (LPARAM)responseBuf);
		return true;
	}

	if (strcmp(cmd, "map_get_objects") == 0) {
		SendMessage(hwnd, WM_WB_GET_OBJECTS, (WPARAM)responseBufLen, (LPARAM)responseBuf);
		return true;
	}

	if (strcmp(cmd, "map_get_waypoints") == 0) {
		SendMessage(hwnd, WM_WB_GET_WAYPOINTS, (WPARAM)responseBufLen, (LPARAM)responseBuf);
		return true;
	}

	if (strcmp(cmd, "trigger_get_selected") == 0) {
		SendMessage(hwnd, WM_WB_GET_SEL_TRIGGER, (WPARAM)responseBufLen, (LPARAM)responseBuf);
		return true;
	}

	if (strcmp(cmd, "map_get_triggers") == 0) {
		SendMessage(hwnd, WM_WB_GET_TRIGGERS, (WPARAM)responseBufLen, (LPARAM)responseBuf);
		return true;
	}

	if (strcmp(cmd, "map_get_teams") == 0) {
		SendMessage(hwnd, WM_WB_GET_TEAMS, (WPARAM)responseBufLen, (LPARAM)responseBuf);
		return true;
	}

	// TheSuperHackers @feature Nemellud 30/05/2026 EmbeddedMode: SidesList wizard — full JSON + CRUD
	if (strcmp(cmd, "sidelist_get") == 0) {
		SendMessage(hwnd, WM_WB_GET_SIDELIST, (WPARAM)responseBufLen, (LPARAM)responseBuf);
		return true;
	}

	if (strcmp(cmd, "sidelist_player_set") == 0) {
		char* heap = new char[strlen(json) + 1];
		strcpy(heap, json);
		PostMessage(hwnd, WM_WB_SET_PLAYER, 0, (LPARAM)heap);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}

	if (strcmp(cmd, "sidelist_player_new") == 0) {
		char* heap = new char[strlen(json) + 1];
		strcpy(heap, json);
		PostMessage(hwnd, WM_WB_ADD_PLAYER, 0, (LPARAM)heap);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}

	if (strcmp(cmd, "sidelist_player_del") == 0) {
		char* heap = new char[strlen(json) + 1];
		strcpy(heap, json);
		PostMessage(hwnd, WM_WB_DEL_PLAYER, 0, (LPARAM)heap);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}

	if (strcmp(cmd, "del_waypoint") == 0) {
		char* heap = new char[strlen(json) + 1];
		strcpy(heap, json);
		PostMessage(hwnd, WM_WB_DEL_WAYPOINT, 0, (LPARAM)heap);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}

	if (strcmp(cmd, "trigger_add") == 0) {
		char* heap = new char[strlen(json) + 1];
		strcpy(heap, json);
		PostMessage(hwnd, WM_WB_ADD_TRIGGER, 0, (LPARAM)heap);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}

	if (strcmp(cmd, "trigger_del") == 0) {
		char* heap = new char[strlen(json) + 1];
		strcpy(heap, json);
		PostMessage(hwnd, WM_WB_DEL_TRIGGER, 0, (LPARAM)heap);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}

	if (strcmp(cmd, "trigger_set") == 0) {
		char* heap = new char[strlen(json) + 1];
		strcpy(heap, json);
		PostMessage(hwnd, WM_WB_SET_TRIGGER, 0, (LPARAM)heap);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}

	if (strcmp(cmd, "sidelist_team_set") == 0) {
		char* heap = new char[strlen(json) + 1];
		strcpy(heap, json);
		PostMessage(hwnd, WM_WB_SET_TEAM, 0, (LPARAM)heap);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}

	if (strcmp(cmd, "sidelist_team_del") == 0) {
		char* heap = new char[strlen(json) + 1];
		strcpy(heap, json);
		PostMessage(hwnd, WM_WB_DEL_TEAM, 0, (LPARAM)heap);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}

	if (strcmp(cmd, "sidelist_script_set") == 0) {
		// SendMessage (sync): copy json into responseBuf, handler reads + writes result back
		strncpy(responseBuf, json, responseBufLen - 1); responseBuf[responseBufLen - 1] = '\0';
		SendMessage(hwnd, WM_WB_SET_SCRIPT, (WPARAM)responseBufLen, (LPARAM)responseBuf);
		return true;
	}

	// TheSuperHackers @feature Nemellud 10/06/2026 EmbeddedMode: global lighting via pipe
	if (strcmp(cmd, "lighting_get") == 0) {
		SendMessage(hwnd, WM_WB_GET_LIGHTING, (WPARAM)responseBufLen, (LPARAM)responseBuf);
		return true;
	}

	if (strcmp(cmd, "lighting_set") == 0) {
		strncpy(responseBuf, json, responseBufLen - 1); responseBuf[responseBufLen - 1] = '\0';
		SendMessage(hwnd, WM_WB_SET_LIGHTING, (WPARAM)responseBufLen, (LPARAM)responseBuf);
		return true;
	}

	if (strcmp(cmd, "lighting_reset") == 0) {
		SendMessage(hwnd, WM_WB_RESET_LIGHTING, (WPARAM)responseBufLen, (LPARAM)responseBuf);
		return true;
	}

	if (strcmp(cmd, "sidelist_script_del") == 0) {
		strncpy(responseBuf, json, responseBufLen - 1); responseBuf[responseBufLen - 1] = '\0';
		SendMessage(hwnd, WM_WB_DEL_SCRIPT, (WPARAM)responseBufLen, (LPARAM)responseBuf);
		return true;
	}

	if (strcmp(cmd, "sidelist_group_set") == 0) {
		strncpy(responseBuf, json, responseBufLen - 1); responseBuf[responseBufLen - 1] = '\0';
		SendMessage(hwnd, WM_WB_SET_GROUP, (WPARAM)responseBufLen, (LPARAM)responseBuf);
		return true;
	}

	// TheSuperHackers @feature Nemellud 16/08/2026 EmbeddedMode: session blobs
	if (strcmp(cmd, "session_get_blob") == 0 || strcmp(cmd, "session_set_blob") == 0) {
		const bool setting = (cmd[8] == 's' && cmd[9] == 'e' && cmd[10] == 't');
		strncpy(responseBuf, json, responseBufLen - 1); responseBuf[responseBufLen - 1] = '\0';
		SendMessage(hwnd, setting ? WM_WB_SET_BLOB : WM_WB_GET_BLOB,
		            (WPARAM)responseBufLen, (LPARAM)responseBuf);
		return true;
	}

	// TheSuperHackers @feature Nemellud 16/08/2026 EmbeddedMode: remove a script group
	if (strcmp(cmd, "sidelist_group_del") == 0) {
		strncpy(responseBuf, json, responseBufLen - 1); responseBuf[responseBufLen - 1] = '\0';
		SendMessage(hwnd, WM_WB_DEL_GROUP, (WPARAM)responseBufLen, (LPARAM)responseBuf);
		return true;
	}

	if (strcmp(cmd, "sidelist_add_skirmish") == 0) {
		SendMessage(hwnd, WM_WB_ADD_SKIRMISH, (WPARAM)responseBufLen, (LPARAM)responseBuf);
		return true;
	}

	if (strcmp(cmd, "map_get_selected") == 0) {
		SendMessage(hwnd, WM_WB_GET_SELECTED, (WPARAM)responseBufLen, (LPARAM)responseBuf);
		return true;
	}

	if (strcmp(cmd, "obj_get_props") == 0) {
		SendMessage(hwnd, WM_WB_OBJ_GET_PROPS, (WPARAM)responseBufLen, (LPARAM)responseBuf);
		return true;
	}

	if (strcmp(cmd, "obj_set_prop") == 0) {
		char *heap = new char[strlen(json) + 1];
		strcpy(heap, json);
		PostMessage(hwnd, WM_WB_OBJ_SET_PROP, 0, (LPARAM)heap);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}

	if (strcmp(cmd, "select_map_object") == 0) {
		char *heap = new char[strlen(json) + 1];
		strcpy(heap, json);
		PostMessage(hwnd, WM_WB_SELECT_OBJECT, 0, (LPARAM)heap);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}

	// TheSuperHackers @feature Nemellud 06/06/2026 EmbeddedMode: create new map via pipe (no native dialog)
	if (strcmp(cmd, "new_map") == 0) {
		int ival;
		g_wbNewMapReq = {0,0,0,0,false};
		g_wbNewMapReq.x      = 200; // defaults
		g_wbNewMapReq.y      = 200;
		g_wbNewMapReq.border = 10;
		g_wbNewMapReq.height = 20;
		if (JsonGetInt(json, "x",      &ival)) g_wbNewMapReq.x      = ival;
		if (JsonGetInt(json, "y",      &ival)) g_wbNewMapReq.y      = ival;
		if (JsonGetInt(json, "border", &ival)) g_wbNewMapReq.border = ival;
		if (JsonGetInt(json, "height", &ival)) g_wbNewMapReq.height = ival;
		g_wbNewMapReq.valid = true;
		PostMessage(hwnd, WM_WB_NEW_MAP, 0, 0);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}

	// TheSuperHackers @feature Nemellud 06/06/2026 EmbeddedMode: resize map via pipe (no native dialog)
	if (strcmp(cmd, "resize_map") == 0) {
		int ival;
		char anchor[4] = "mc";
		g_wbResizeMapReq = {0,0,0,0,false,false,false,false,false};
		g_wbResizeMapReq.border = 10;
		g_wbResizeMapReq.height = 20;
		if (JsonGetInt(json, "x",      &ival))   g_wbResizeMapReq.x      = ival;
		if (JsonGetInt(json, "y",      &ival))   g_wbResizeMapReq.y      = ival;
		if (JsonGetInt(json, "border", &ival))   g_wbResizeMapReq.border = ival;
		if (JsonGetInt(json, "height", &ival))   g_wbResizeMapReq.height = ival;
		JsonGetStr(json, "anchor", anchor, sizeof(anchor));
		// anchor: char[0]='t'|'m'|'b', char[1]='l'|'c'|'r'
		g_wbResizeMapReq.anchorTop    = (anchor[0] == 't');
		g_wbResizeMapReq.anchorBottom = (anchor[0] == 'b');
		g_wbResizeMapReq.anchorLeft   = (anchor[1] == 'l');
		g_wbResizeMapReq.anchorRight  = (anchor[1] == 'r');
		g_wbResizeMapReq.valid = true;
		PostMessage(hwnd, WM_WB_RESIZE_MAP, 0, 0);
		_snprintf(responseBuf, responseBufLen, "{\"ok\":true}");
		return true;
	}

	_snprintf(responseBuf, responseBufLen, "{\"ok\":false,\"error\":\"unknown cmd\"}");
	return false;
}
