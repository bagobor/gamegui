#include "stdafx.h"
#include "renderer.h"
#include "renderhelper.h"
#include "window.h"
#include "panel.h"
#include "dragcontainer.h"
#include "tooltip.h"
#include "menu.h"
#include "windowmanager.h"
#include "system.h"

#include "label.h"
#include "imagebox.h"
#include "editbox.h"
#include "button.h"
#include "checkbox.h"
#include "radiobutton.h"
#include "tabcontainer.h"
#include "framewindow.h"
#include "progress.h"
#include "slider.h"
#include "scrollpane.h"
#include "list.h"
#include "virtuallist.h"
#include "combobox.h"
#include "markuptext.h"
#include "propertylist.h"

#include "utils.h"
#include "scriptbinding.h"
#include "scriptanimation.h"
#include "styleengine.h"

#include <LuaBridge/Vector.h>

#include <cstddef>

namespace gui
{

namespace
{
	struct ScriptConstant
	{
		const char* scope;
		const char* name;
		int value;
	};

	// Enumerators exposed as 'Class.Name', as the luabind enum_ blocks did.
	const ScriptConstant s_constants[] =
	{
		{ "Image", "Stretch", static_cast<int>(ImageOps::Stretch) },
		{ "Image", "Tile", static_cast<int>(ImageOps::Tile) },
		{ "Button", "Normal", static_cast<int>(Button::Normal) },
		{ "Button", "Hovered", static_cast<int>(Button::Hovered) },
		{ "Button", "Pushed", static_cast<int>(Button::Pushed) },
		{ "Button", "Disabled", static_cast<int>(Button::Disabled) },
		{ "Font", "LeftAligned", static_cast<int>(LeftAligned) },
		{ "Font", "RightAligned", static_cast<int>(RightAligned) },
		{ "Font", "Centred", static_cast<int>(Centred) },
		{ "Font", "Justified", static_cast<int>(Justified) },
		{ "Font", "WordWrapLeftAligned", static_cast<int>(WordWrapLeftAligned) },
		{ "Font", "WordWrapRightAligned", static_cast<int>(WordWrapRightAligned) },
		{ "Font", "WordWrapCentred", static_cast<int>(WordWrapCentred) },
		{ "Font", "WordWrapJustified", static_cast<int>(WordWrapJustified) },
		{ "EventArgs", "Up", static_cast<int>(EventArgs::Up) },
		{ "EventArgs", "Down", static_cast<int>(EventArgs::Down) },
		{ "EventArgs", "Left", static_cast<int>(EventArgs::Left) },
		{ "EventArgs", "Middle", static_cast<int>(EventArgs::Middle) },
		{ "EventArgs", "Right", static_cast<int>(EventArgs::Right) },
		{ "EventArgs", "K_LBUTTON", static_cast<int>(EventArgs::K_LBUTTON) },
		{ "EventArgs", "K_RBUTTON", static_cast<int>(EventArgs::K_RBUTTON) },
		{ "EventArgs", "K_CANCEL", static_cast<int>(EventArgs::K_CANCEL) },
		{ "EventArgs", "K_MBUTTON", static_cast<int>(EventArgs::K_MBUTTON) },
		{ "EventArgs", "K_XBUTTON1", static_cast<int>(EventArgs::K_XBUTTON1) },
		{ "EventArgs", "K_XBUTTON2", static_cast<int>(EventArgs::K_XBUTTON2) },
		{ "EventArgs", "K_BACK", static_cast<int>(EventArgs::K_BACK) },
		{ "EventArgs", "K_TAB", static_cast<int>(EventArgs::K_TAB) },
		{ "EventArgs", "K_CLEAR", static_cast<int>(EventArgs::K_CLEAR) },
		{ "EventArgs", "K_RETURN", static_cast<int>(EventArgs::K_RETURN) },
		{ "EventArgs", "K_SHIFT", static_cast<int>(EventArgs::K_SHIFT) },
		{ "EventArgs", "K_CONTROL", static_cast<int>(EventArgs::K_CONTROL) },
		{ "EventArgs", "K_MENU", static_cast<int>(EventArgs::K_MENU) },
		{ "EventArgs", "K_PAUSE", static_cast<int>(EventArgs::K_PAUSE) },
		{ "EventArgs", "K_CAPITAL", static_cast<int>(EventArgs::K_CAPITAL) },
		{ "EventArgs", "K_KANA", static_cast<int>(EventArgs::K_KANA) },
		{ "EventArgs", "K_HANGUEL", static_cast<int>(EventArgs::K_HANGUEL) },
		{ "EventArgs", "K_HANGUL", static_cast<int>(EventArgs::K_HANGUL) },
		{ "EventArgs", "K_JUNJA", static_cast<int>(EventArgs::K_JUNJA) },
		{ "EventArgs", "K_FINAL", static_cast<int>(EventArgs::K_FINAL) },
		{ "EventArgs", "K_HANJA", static_cast<int>(EventArgs::K_HANJA) },
		{ "EventArgs", "K_KANJI", static_cast<int>(EventArgs::K_KANJI) },
		{ "EventArgs", "K_ESCAPE", static_cast<int>(EventArgs::K_ESCAPE) },
		{ "EventArgs", "K_CONVERT", static_cast<int>(EventArgs::K_CONVERT) },
		{ "EventArgs", "K_NONCONVERT", static_cast<int>(EventArgs::K_NONCONVERT) },
		{ "EventArgs", "K_ACCEPT", static_cast<int>(EventArgs::K_ACCEPT) },
		{ "EventArgs", "K_MODECHANGE", static_cast<int>(EventArgs::K_MODECHANGE) },
		{ "EventArgs", "K_SPACE", static_cast<int>(EventArgs::K_SPACE) },
		{ "EventArgs", "K_PRIOR", static_cast<int>(EventArgs::K_PRIOR) },
		{ "EventArgs", "K_NEXT", static_cast<int>(EventArgs::K_NEXT) },
		{ "EventArgs", "K_END", static_cast<int>(EventArgs::K_END) },
		{ "EventArgs", "K_HOME", static_cast<int>(EventArgs::K_HOME) },
		{ "EventArgs", "K_LEFT", static_cast<int>(EventArgs::K_LEFT) },
		{ "EventArgs", "K_UP", static_cast<int>(EventArgs::K_UP) },
		{ "EventArgs", "K_RIGHT", static_cast<int>(EventArgs::K_RIGHT) },
		{ "EventArgs", "K_DOWN", static_cast<int>(EventArgs::K_DOWN) },
		{ "EventArgs", "K_SELECT", static_cast<int>(EventArgs::K_SELECT) },
		{ "EventArgs", "K_PRINT", static_cast<int>(EventArgs::K_PRINT) },
		{ "EventArgs", "K_EXECUTE", static_cast<int>(EventArgs::K_EXECUTE) },
		{ "EventArgs", "K_SNAPSHOT", static_cast<int>(EventArgs::K_SNAPSHOT) },
		{ "EventArgs", "K_INSERT", static_cast<int>(EventArgs::K_INSERT) },
		{ "EventArgs", "K_DELETE", static_cast<int>(EventArgs::K_DELETE) },
		{ "EventArgs", "K_HELP", static_cast<int>(EventArgs::K_HELP) },
		{ "EventArgs", "K_0", static_cast<int>(EventArgs::K_0) },
		{ "EventArgs", "K_1", static_cast<int>(EventArgs::K_1) },
		{ "EventArgs", "K_2", static_cast<int>(EventArgs::K_2) },
		{ "EventArgs", "K_3", static_cast<int>(EventArgs::K_3) },
		{ "EventArgs", "K_4", static_cast<int>(EventArgs::K_4) },
		{ "EventArgs", "K_5", static_cast<int>(EventArgs::K_5) },
		{ "EventArgs", "K_6", static_cast<int>(EventArgs::K_6) },
		{ "EventArgs", "K_7", static_cast<int>(EventArgs::K_7) },
		{ "EventArgs", "K_8", static_cast<int>(EventArgs::K_8) },
		{ "EventArgs", "K_9", static_cast<int>(EventArgs::K_9) },
		{ "EventArgs", "K_A", static_cast<int>(EventArgs::K_A) },
		{ "EventArgs", "K_B", static_cast<int>(EventArgs::K_B) },
		{ "EventArgs", "K_C", static_cast<int>(EventArgs::K_C) },
		{ "EventArgs", "K_D", static_cast<int>(EventArgs::K_D) },
		{ "EventArgs", "K_E", static_cast<int>(EventArgs::K_E) },
		{ "EventArgs", "K_F", static_cast<int>(EventArgs::K_F) },
		{ "EventArgs", "K_G", static_cast<int>(EventArgs::K_G) },
		{ "EventArgs", "K_H", static_cast<int>(EventArgs::K_H) },
		{ "EventArgs", "K_I", static_cast<int>(EventArgs::K_I) },
		{ "EventArgs", "K_J", static_cast<int>(EventArgs::K_J) },
		{ "EventArgs", "K_K", static_cast<int>(EventArgs::K_K) },
		{ "EventArgs", "K_L", static_cast<int>(EventArgs::K_L) },
		{ "EventArgs", "K_M", static_cast<int>(EventArgs::K_M) },
		{ "EventArgs", "K_N", static_cast<int>(EventArgs::K_N) },
		{ "EventArgs", "K_O", static_cast<int>(EventArgs::K_O) },
		{ "EventArgs", "K_P", static_cast<int>(EventArgs::K_P) },
		{ "EventArgs", "K_Q", static_cast<int>(EventArgs::K_Q) },
		{ "EventArgs", "K_R", static_cast<int>(EventArgs::K_R) },
		{ "EventArgs", "K_S", static_cast<int>(EventArgs::K_S) },
		{ "EventArgs", "K_T", static_cast<int>(EventArgs::K_T) },
		{ "EventArgs", "K_U", static_cast<int>(EventArgs::K_U) },
		{ "EventArgs", "K_V", static_cast<int>(EventArgs::K_V) },
		{ "EventArgs", "K_W", static_cast<int>(EventArgs::K_W) },
		{ "EventArgs", "K_X", static_cast<int>(EventArgs::K_X) },
		{ "EventArgs", "K_Y", static_cast<int>(EventArgs::K_Y) },
		{ "EventArgs", "K_Z", static_cast<int>(EventArgs::K_Z) },
		{ "EventArgs", "K_LWIN", static_cast<int>(EventArgs::K_LWIN) },
		{ "EventArgs", "K_RWIN", static_cast<int>(EventArgs::K_RWIN) },
		{ "EventArgs", "K_APPS", static_cast<int>(EventArgs::K_APPS) },
		{ "EventArgs", "K_SLEEP", static_cast<int>(EventArgs::K_SLEEP) },
		{ "EventArgs", "K_NUMPAD0", static_cast<int>(EventArgs::K_NUMPAD0) },
		{ "EventArgs", "K_NUMPAD1", static_cast<int>(EventArgs::K_NUMPAD1) },
		{ "EventArgs", "K_NUMPAD2", static_cast<int>(EventArgs::K_NUMPAD2) },
		{ "EventArgs", "K_NUMPAD3", static_cast<int>(EventArgs::K_NUMPAD3) },
		{ "EventArgs", "K_NUMPAD4", static_cast<int>(EventArgs::K_NUMPAD4) },
		{ "EventArgs", "K_NUMPAD5", static_cast<int>(EventArgs::K_NUMPAD5) },
		{ "EventArgs", "K_NUMPAD6", static_cast<int>(EventArgs::K_NUMPAD6) },
		{ "EventArgs", "K_NUMPAD7", static_cast<int>(EventArgs::K_NUMPAD7) },
		{ "EventArgs", "K_NUMPAD8", static_cast<int>(EventArgs::K_NUMPAD8) },
		{ "EventArgs", "K_NUMPAD9", static_cast<int>(EventArgs::K_NUMPAD9) },
		{ "EventArgs", "K_MULTIPLY", static_cast<int>(EventArgs::K_MULTIPLY) },
		{ "EventArgs", "K_ADD", static_cast<int>(EventArgs::K_ADD) },
		{ "EventArgs", "K_SEPARATOR", static_cast<int>(EventArgs::K_SEPARATOR) },
		{ "EventArgs", "K_SUBTRACT", static_cast<int>(EventArgs::K_SUBTRACT) },
		{ "EventArgs", "K_DECIMAL", static_cast<int>(EventArgs::K_DECIMAL) },
		{ "EventArgs", "K_DIVIDE", static_cast<int>(EventArgs::K_DIVIDE) },
		{ "EventArgs", "K_F1", static_cast<int>(EventArgs::K_F1) },
		{ "EventArgs", "K_F2", static_cast<int>(EventArgs::K_F2) },
		{ "EventArgs", "K_F3", static_cast<int>(EventArgs::K_F3) },
		{ "EventArgs", "K_F4", static_cast<int>(EventArgs::K_F4) },
		{ "EventArgs", "K_F5", static_cast<int>(EventArgs::K_F5) },
		{ "EventArgs", "K_F6", static_cast<int>(EventArgs::K_F6) },
		{ "EventArgs", "K_F7", static_cast<int>(EventArgs::K_F7) },
		{ "EventArgs", "K_F8", static_cast<int>(EventArgs::K_F8) },
		{ "EventArgs", "K_F9", static_cast<int>(EventArgs::K_F9) },
		{ "EventArgs", "K_F10", static_cast<int>(EventArgs::K_F10) },
		{ "EventArgs", "K_F11", static_cast<int>(EventArgs::K_F11) },
		{ "EventArgs", "K_F12", static_cast<int>(EventArgs::K_F12) },
		{ "EventArgs", "K_F13", static_cast<int>(EventArgs::K_F13) },
		{ "EventArgs", "K_F14", static_cast<int>(EventArgs::K_F14) },
		{ "EventArgs", "K_F15", static_cast<int>(EventArgs::K_F15) },
		{ "EventArgs", "K_F16", static_cast<int>(EventArgs::K_F16) },
		{ "EventArgs", "K_F17", static_cast<int>(EventArgs::K_F17) },
		{ "EventArgs", "K_F18", static_cast<int>(EventArgs::K_F18) },
		{ "EventArgs", "K_F19", static_cast<int>(EventArgs::K_F19) },
		{ "EventArgs", "K_F20", static_cast<int>(EventArgs::K_F20) },
		{ "EventArgs", "K_F21", static_cast<int>(EventArgs::K_F21) },
		{ "EventArgs", "K_F22", static_cast<int>(EventArgs::K_F22) },
		{ "EventArgs", "K_F23", static_cast<int>(EventArgs::K_F23) },
		{ "EventArgs", "K_F24", static_cast<int>(EventArgs::K_F24) },
		{ "EventArgs", "K_NUMLOCK", static_cast<int>(EventArgs::K_NUMLOCK) },
		{ "EventArgs", "K_SCROLL", static_cast<int>(EventArgs::K_SCROLL) },
		{ "EventArgs", "K_LSHIFT", static_cast<int>(EventArgs::K_LSHIFT) },
		{ "EventArgs", "K_RSHIFT", static_cast<int>(EventArgs::K_RSHIFT) },
		{ "EventArgs", "K_LCONTROL", static_cast<int>(EventArgs::K_LCONTROL) },
		{ "EventArgs", "K_RCONTROL", static_cast<int>(EventArgs::K_RCONTROL) },
		{ "EventArgs", "K_LMENU", static_cast<int>(EventArgs::K_LMENU) },
		{ "EventArgs", "K_RMENU", static_cast<int>(EventArgs::K_RMENU) },
		{ "EventArgs", "K_BROWSER_BACK", static_cast<int>(EventArgs::K_BROWSER_BACK) },
		{ "EventArgs", "K_BROWSER_FORWARD", static_cast<int>(EventArgs::K_BROWSER_FORWARD) },
		{ "EventArgs", "K_BROWSER_REFRESH", static_cast<int>(EventArgs::K_BROWSER_REFRESH) },
		{ "EventArgs", "K_BROWSER_STOP", static_cast<int>(EventArgs::K_BROWSER_STOP) },
		{ "EventArgs", "K_BROWSER_SEARCH", static_cast<int>(EventArgs::K_BROWSER_SEARCH) },
		{ "EventArgs", "K_BROWSER_FAVORITES", static_cast<int>(EventArgs::K_BROWSER_FAVORITES) },
		{ "EventArgs", "K_BROWSER_HOME", static_cast<int>(EventArgs::K_BROWSER_HOME) },
		{ "EventArgs", "K_VOLUME_MUTE", static_cast<int>(EventArgs::K_VOLUME_MUTE) },
		{ "EventArgs", "K_VOLUME_DOWN", static_cast<int>(EventArgs::K_VOLUME_DOWN) },
		{ "EventArgs", "K_VOLUME_UP", static_cast<int>(EventArgs::K_VOLUME_UP) },
		{ "EventArgs", "K_MEDIA_NEXT_TRACK", static_cast<int>(EventArgs::K_MEDIA_NEXT_TRACK) },
		{ "EventArgs", "K_MEDIA_PREV_TRACK", static_cast<int>(EventArgs::K_MEDIA_PREV_TRACK) },
		{ "EventArgs", "K_MEDIA_STOP", static_cast<int>(EventArgs::K_MEDIA_STOP) },
		{ "EventArgs", "K_MEDIA_PLAY_PAUSE", static_cast<int>(EventArgs::K_MEDIA_PLAY_PAUSE) },
		{ "EventArgs", "K_LAUNCH_MAIL", static_cast<int>(EventArgs::K_LAUNCH_MAIL) },
		{ "EventArgs", "K_LAUNCH_MEDIA_SELECT", static_cast<int>(EventArgs::K_LAUNCH_MEDIA_SELECT) },
		{ "EventArgs", "K_LAUNCH_APP1", static_cast<int>(EventArgs::K_LAUNCH_APP1) },
		{ "EventArgs", "K_LAUNCH_APP2", static_cast<int>(EventArgs::K_LAUNCH_APP2) },
		{ "EventArgs", "K_OEM_1", static_cast<int>(EventArgs::K_OEM_1) },
		{ "EventArgs", "K_OEM_PLUS", static_cast<int>(EventArgs::K_OEM_PLUS) },
		{ "EventArgs", "K_OEM_COMMA", static_cast<int>(EventArgs::K_OEM_COMMA) },
		{ "EventArgs", "K_OEM_MINUS", static_cast<int>(EventArgs::K_OEM_MINUS) },
		{ "EventArgs", "K_OEM_PERIOD", static_cast<int>(EventArgs::K_OEM_PERIOD) },
		{ "EventArgs", "K_OEM_2", static_cast<int>(EventArgs::K_OEM_2) },
		{ "EventArgs", "K_OEM_3", static_cast<int>(EventArgs::K_OEM_3) },
		{ "EventArgs", "K_OEM_4", static_cast<int>(EventArgs::K_OEM_4) },
		{ "EventArgs", "K_OEM_5", static_cast<int>(EventArgs::K_OEM_5) },
		{ "EventArgs", "K_OEM_6", static_cast<int>(EventArgs::K_OEM_6) },
		{ "EventArgs", "K_OEM_7", static_cast<int>(EventArgs::K_OEM_7) },
		{ "EventArgs", "K_OEM_8", static_cast<int>(EventArgs::K_OEM_8) },
		{ "EventArgs", "K_OEM_102", static_cast<int>(EventArgs::K_OEM_102) },
		{ "EventArgs", "K_PROCESSKEY", static_cast<int>(EventArgs::K_PROCESSKEY) },
		{ "EventArgs", "K_PACKET", static_cast<int>(EventArgs::K_PACKET) },
		{ "EventArgs", "K_ATTN", static_cast<int>(EventArgs::K_ATTN) },
		{ "EventArgs", "K_CRSEL", static_cast<int>(EventArgs::K_CRSEL) },
		{ "EventArgs", "K_EXSEL", static_cast<int>(EventArgs::K_EXSEL) },
		{ "EventArgs", "K_EREOF", static_cast<int>(EventArgs::K_EREOF) },
		{ "EventArgs", "K_PLAY", static_cast<int>(EventArgs::K_PLAY) },
		{ "EventArgs", "K_ZOOM", static_cast<int>(EventArgs::K_ZOOM) },
		{ "EventArgs", "K_PA1", static_cast<int>(EventArgs::K_PA1) },
		{ "EventArgs", "K_OEM_CLEAR", static_cast<int>(EventArgs::K_OEM_CLEAR) },
	};

	void registerConstants(lua_State* L)
	{
		for (const ScriptConstant& c : s_constants)
		{
			lua_getglobal(L, c.scope);
			if (lua_istable(L, -1))
			{
				lua_pushstring(L, c.name);
				lua_pushinteger(L, c.value);
				lua_rawset(L, -3);
			}
			lua_pop(L, 1);
		}
	}

	// A copy: a reference would reach the script as a read-only view of the
	// window's own area, one that outlives the window.
	Rect windowArea(const WindowBase* wnd) { return wnd->getArea(); }

	// The user data as scripts see it: signed, so that -1 can mean "none".
	std::ptrdiff_t windowTag(const WindowBase* wnd) { return static_cast<std::ptrdiff_t>(wnd->getUserData()); }
	void setWindowTag(WindowBase* wnd, std::ptrdiff_t tag) { wnd->setUserData(static_cast<size_t>(tag)); }
}

void System::makeLuaBinding(void)
{
	logEvent(log::system, "Making LUA bindings...");

	lua_State* state = m_scriptSys.getLuaState();

	// The indentation shows which class a member belongs to.
	// clang-format off
	luabridge::getGlobalNamespace(state)
		.beginClass<System>("System")
			.addProperty("root", &System::getRootWindow)
			.addProperty("cursor", +[](const System* self) { return &const_cast<System*>(self)->getCursor(); })
			.addProperty("tooltip", &System::getTooltip)
			.addProperty("dragcontainer", &System::getDragContainer)
			.addProperty("menu", &System::getMenu)
			.addProperty("tooltipdelay", &System::getTooltipDelay, &System::setTooltipDelay)
			.addProperty("tooltiplifetime", &System::getTooltipLifetime, &System::setTooltipLifetime)
			.addFunction("getRootWindow", &System::getRootWindow)
			.addFunction("getRenderer", &System::getRenderer)
			.addFunction("getWindowManager", &System::getWindowManager)
			.addFunction("schemeColor", &System::getSchemeColor)
			.addFunction("getCursor", &System::getCursor)
			.addFunction("getWindowWithFocus", &System::getWindowWithFocus)
			.addProperty("focusMarkShown", &System::isFocusMarkShown, &System::showFocusMark)
			.addFunction("focusNext", +[](System* system) { return system->focusNext(false); })
			.addFunction("focusPrevious", +[](System* system) { return system->focusNext(true); })
			.addFunction("focusLeft", +[](System* system) { return system->focusToward(nav_left); })
			.addFunction("focusRight", +[](System* system) { return system->focusToward(nav_right); })
			.addFunction("focusUp", +[](System* system) { return system->focusToward(nav_up); })
			.addFunction("focusDown", +[](System* system) { return system->focusToward(nav_down); })
			.addProperty("arrowKeyNavigation", &System::getArrowKeyNavigation, &System::setArrowKeyNavigation)
			.addProperty("wantsTextInput", &System::wantsTextInput)
			.addFunction("createWindow", &System::createWindow)
			.addFunction("log", &System::logEvent)
			.addFunction("find", &System::find)
			// { textures = { count, bytes }, cachedTextures, fonts, imagesets, drawCaches, scriptBytes, total }
			.addFunction("memoryStats", +[](System* self, lua_State* L) {
				const MemoryStats stats = self->getMemoryStats();
				luabridge::LuaRef out = luabridge::newTable(L);
				auto group = [L](const MemoryStats::Group& g) {
					luabridge::LuaRef t = luabridge::newTable(L);
					t["count"] = (double)g.count;
					t["bytes"] = (double)g.bytes;
					return t;
				};
				out["textures"] = group(stats.textures);
				out["cachedTextures"] = group(stats.cachedTextures);
				out["fonts"] = group(stats.fonts);
				out["imagesets"] = group(stats.imagesets);
				out["drawCaches"] = group(stats.drawCaches);
				out["scriptBytes"] = (double)stats.scriptBytes;
				out["total"] = (double)stats.total();
				return out;
			})
			// { tracks, paused, writes, layoutWrites, list = { { window, property, forever }, ... } }
			.addFunction("animationStats", +[](System* self, lua_State* L) { return script::animationStats(*self, L); })
			.addFunction("resetStyles", +[](System* self) { self->styles().resetAll(); })
			// loads a <Styles> file into a layer ("app" when none is given); false when it does not load
			.addFunction("loadStyles", +[](System* self, const std::string& file, const luabridge::LuaRef& layer) {
				std::shared_ptr<StyleSheet> sheet = StyleSheet::load(*self, file);
				if (!sheet) return false;
				self->styles().loadSheet(sheet, layer.isString() ? layer.unsafe_cast<std::string>() : std::string("app"));
				return true;
			})
			.addFunction("setVar", +[](System* self, const std::string& name, const std::string& value) { self->styles().setVar(name, value); })
			.addFunction("explainStyle", +[](System*, WindowBase* wnd, const std::string& property, lua_State* L) {
				return wnd ? script::explainStyle(*wnd, property, L) : luabridge::LuaRef(L);
			})
			.addFunction("startDrag", &System::startDrag)
			.addFunction("stopDrag", &System::stopDrag)
			.addFunction("freezeDrag", &System::freezeDrag)
			.addFunction("unfreezeDrag", &System::unfreezeDrag)
			.addFunction("isSysKeyPressed", &System::isSysKeyPressed)
			.addFunction("loadXml", (WindowBase*(System::*)(const std::string&))&System::loadXml)
			.addFunction("loadWindow", (WindowBase*(System::*)(WindowBase&, const std::string&))&System::loadXml)
			.addFunction("queryCaptureInput", &System::queryCaptureInput)
			.addFunction("getTargetWindow", &System::getTargetWindow)
			.addFunction("setShowCursor", &System::setShowCursor)
		.endClass()
		.beginClass<Cursor>("Cursor")
			.addProperty("type", &Cursor::getType, &Cursor::setType)
			.addProperty("position", &Cursor::getPosition, &Cursor::setPosition)
			.addProperty("visible", &Cursor::isVisible, &Cursor::setVisible)
			.addFunction("hide", &Cursor::hide)
			.addFunction("show", &Cursor::show)
		.endClass()
		.beginClass<Rect>("Rect")
			.addIndexMetaMethod(+[](Rect&, const luabridge::LuaRef& key, lua_State* L) { return script::getObjectField(L, key); })
			.addNewIndexMetaMethod(+[](Rect&, const luabridge::LuaRef& key, const luabridge::LuaRef& value, lua_State* L) {
				script::setObjectField(L, key, value);
				return luabridge::LuaRef(L);
			})
			.addConstructor<void(), void(float, float, float, float), void(point, Size)>()
			.addProperty("position", &Rect::getPosition, &Rect::setPosition)
			.addProperty("size", &Rect::getSize, &Rect::setSize)
			.addProperty("width", &Rect::getWidth, &Rect::setWidth)
			.addProperty("height", &Rect::getHeight, &Rect::setHeight)
			// the edges, e.g. a layout's padding: four insets in one Rect
			.addProperty("left", &Rect::m_left, &Rect::m_left)
			.addProperty("top", &Rect::m_top, &Rect::m_top)
			.addProperty("right", &Rect::m_right, &Rect::m_right)
			.addProperty("bottom", &Rect::m_bottom, &Rect::m_bottom)
			.addFunction("getPosition", &Rect::getPosition)
			.addFunction("getWidth", &Rect::getWidth)
			.addFunction("getHeight", &Rect::getHeight)
			.addFunction("getSize", &Rect::getSize)
			.addFunction("setWidth", &Rect::setWidth)
			.addFunction("setHeight", &Rect::setHeight)
			.addFunction("setSize", &Rect::setSize)
			.addFunction("getIntersection", &Rect::getIntersection)
			.addFunction("offset", &Rect::offset)
			.addFunction("isPointInRect", &Rect::isPointInRect)
			.addFunction("scale", &Rect::scale)
			.addFunction("scale_u", &Rect::scale_u)
		.endClass()
		.beginClass<point>("Point")
			.addIndexMetaMethod(+[](point&, const luabridge::LuaRef& key, lua_State* L) { return script::getObjectField(L, key); })
			.addNewIndexMetaMethod(+[](point&, const luabridge::LuaRef& key, const luabridge::LuaRef& value, lua_State* L) {
				script::setObjectField(L, key, value);
				return luabridge::LuaRef(L);
			})
			.addConstructor<void(), void(float, float)>()
			.addProperty("x", &point::x, &point::x)
			.addProperty("y", &point::y, &point::y)
		.endClass()
		.beginClass<Size>("Size")
			.addIndexMetaMethod(+[](Size&, const luabridge::LuaRef& key, lua_State* L) { return script::getObjectField(L, key); })
			.addNewIndexMetaMethod(+[](Size&, const luabridge::LuaRef& key, const luabridge::LuaRef& value, lua_State* L) {
				script::setObjectField(L, key, value);
				return luabridge::LuaRef(L);
			})
			.addConstructor<void(), void(float, float)>()
			.addProperty("width", &Size::width, &Size::width)
			.addProperty("height", &Size::height, &Size::height)
		.endClass()
		.beginClass<Color>("Color")
			.addIndexMetaMethod(+[](Color&, const luabridge::LuaRef& key, lua_State* L) { return script::getObjectField(L, key); })
			.addNewIndexMetaMethod(+[](Color&, const luabridge::LuaRef& key, const luabridge::LuaRef& value, lua_State* L) {
				script::setObjectField(L, key, value);
				return luabridge::LuaRef(L);
			})
			.addConstructor<void(), void(float, float, float, float), void(const Color&)>()
			.addProperty("r", &Color::getRed, &Color::setRed)
			.addProperty("g", &Color::getGreen, &Color::setGreen)
			.addProperty("b", &Color::getBlue, &Color::setBlue)
			.addProperty("a", &Color::getAlpha, &Color::setAlpha)
		.endClass()
		// Colours and the offset come back as copies, like the window's text
		// effect properties: assign a whole Color or Point to change one.
		.beginClass<TextEffects>("TextEffects")
			.addIndexMetaMethod(+[](TextEffects&, const luabridge::LuaRef& key, lua_State* L) { return script::getObjectField(L, key); })
			.addNewIndexMetaMethod(+[](TextEffects&, const luabridge::LuaRef& key, const luabridge::LuaRef& value, lua_State* L) {
				script::setObjectField(L, key, value);
				return luabridge::LuaRef(L);
			})
			.addConstructor<void(), void(const TextEffects&)>()
			.addProperty("outlineColor", +[](const TextEffects* fx) { return fx->outlineColor; }, +[](TextEffects* fx, Color c) { fx->outlineColor = c; })
			.addProperty("outlineWidth", &TextEffects::outlineWidth, &TextEffects::outlineWidth)
			.addProperty("glowColor", +[](const TextEffects* fx) { return fx->glowColor; }, +[](TextEffects* fx, Color c) { fx->glowColor = c; })
			.addProperty("glowSize", &TextEffects::glowSize, &TextEffects::glowSize)
			.addProperty("shadowColor", +[](const TextEffects* fx) { return fx->shadowColor; }, +[](TextEffects* fx, Color c) { fx->shadowColor = c; })
			.addProperty("shadowOffset", +[](const TextEffects* fx) { return fx->shadowOffset; }, +[](TextEffects* fx, point p) { fx->shadowOffset = p; })
			.addProperty("shadowSoftness", &TextEffects::shadowSoftness, &TextEffects::shadowSoftness)
			.addFunction("any", &TextEffects::any)
			.addFunction("extent", &TextEffects::extent)
		.endClass()
		.beginClass<log>("LogHelper")
			.addFunction("warn", &log::wrn)
			.addFunction("err", &log::err)
			.addFunction("msg", &log::msg)
			.addFunction("crit", &log::crit)
		.endClass()
		.beginClass<WindowManager>("WindowManager")
			.addFunction("getImageset", &WindowManager::getImageset)
			.addFunction("getFont", &WindowManager::getFont)
		.endClass()
		.beginClass<Image>("Image")
			.addFunction("getName", &Image::name)
			.addFunction("getSize", &Image::size)
			.addProperty("AdditiveBlend", &Image::getAdditiveBlend, &Image::setAdditiveBlend)
			.addFunction("setAdditiveBlend", &Image::setAdditiveBlend)
			.addFunction("getAdditiveBlend", &Image::getAdditiveBlend)
		.endClass()
		.beginClass<Imageset>("Imageset")
			.addFunction("getImage", &Imageset::GetImagePtr)
			.addFunction("getName", &Imageset::GetName)
			.addFunction("getImageCount", &Imageset::ImagesCount)
			.addFunction("getImageByIdx", &Imageset::GetImageByIdx)
		.endClass()
		.beginClass<ScriptObjectBase>("ScriptObject")
			.addFunction("scriptState", &ScriptObjectBase::getScriptRepl)
		.endClass()
		// what wnd:animate returns
		.beginClass<script::Animation>("Animation")
			.addFunction("isRunning", &script::Animation::isRunning)
			.addFunction("cancel", &script::Animation::cancel)
			.addFunction("finish", &script::Animation::finish)
			.addFunction("restore", &script::Animation::restore)
		.endClass()
		.deriveClass<WindowBase, ScriptObjectBase>("BaseWindow")
			// Anything that is not a bound member is a script-defined field of the window.
			.addIndexMetaMethod(+[](WindowBase& self, const luabridge::LuaRef& key, lua_State* L) {
				return self.getScriptField(key, L);
			})
			.addNewIndexMetaMethod(+[](WindowBase& self, const luabridge::LuaRef& key, const luabridge::LuaRef& value, lua_State* L) {
				self.setScriptField(key, value, L);
				return luabridge::LuaRef(L);
			})
			.addProperty("parent", (WindowBase* (WindowBase::*)() const)&WindowBase::getParentConst)
			.addProperty("area", &windowArea, &WindowBase::setArea)
			.addProperty("type", &WindowBase::getType)
			.addProperty("visible", &WindowBase::getVisible, &WindowBase::setVisible)
			.addProperty("enabled", &WindowBase::getEnabled, &WindowBase::setEnabled)
			.addProperty("backcolor", &WindowBase::getBackColor, &WindowBase::setBackColor)
			// the render-only properties: see docs/animation.md
			.addProperty("modulate", &WindowBase::getModulate, &WindowBase::setModulate)
			.addProperty("opacity", &WindowBase::getOpacity, &WindowBase::setOpacity)
			.addProperty("translate", &WindowBase::getTranslate, &WindowBase::setTranslate)
			.addProperty("scale", &WindowBase::getScale, &WindowBase::setScale)
			.addProperty("pivot", &WindowBase::getPivot, &WindowBase::setPivot)
			.addProperty("transformInput", &WindowBase::getTransformInput, &WindowBase::setTransformInput)
			.addProperty("forecolor", &WindowBase::getForeColor, &WindowBase::setForeColor)
			.addProperty("textOutlineColor", &WindowBase::getTextOutlineColor, &WindowBase::setTextOutlineColor)
			.addProperty("textOutlineWidth", &WindowBase::getTextOutlineWidth, &WindowBase::setTextOutlineWidth)
			.addProperty("textGlowColor", &WindowBase::getTextGlowColor, &WindowBase::setTextGlowColor)
			.addProperty("textGlowSize", &WindowBase::getTextGlowSize, &WindowBase::setTextGlowSize)
			.addProperty("textShadowColor", &WindowBase::getTextShadowColor, &WindowBase::setTextShadowColor)
			.addProperty("textShadowOffset", &WindowBase::getTextShadowOffset, &WindowBase::setTextShadowOffset)
			.addProperty("textShadowSoftness", &WindowBase::getTextShadowSoftness, &WindowBase::setTextShadowSoftness)
			// all of them at once, as a copy, e.g. for render:drawText in On_Draw
			.addProperty("textEffects",
				+[](const WindowBase* self) { return self->getTextEffects(); },
				+[](WindowBase* self, const TextEffects& fx) { self->setTextEffects(fx); })
			.addProperty("tag", &windowTag, &setWindowTag)
			.addProperty("alwaysOnTop", &WindowBase::getAlwaysOnTop, &WindowBase::setAlwaysOnTop)
			.addProperty("draggable", &WindowBase::isDraggable, &WindowBase::setDraggable)
			.addProperty("acceptDrop", &WindowBase::isAcceptDrop, &WindowBase::setAcceptDrop)
			.addProperty("disableRise", &WindowBase::getDisableRise, &WindowBase::setDisableRise)
			.addProperty("name", &WindowBase::getName, &WindowBase::setName)
			// layout: strings take the words and grammar of the XML properties;
			// a value that can't be read logs a warning and changes nothing
			.addProperty("layout",
				+[](const WindowBase* self) { return LayoutDirectionToString(self->getLayoutDirection()); },
				+[](WindowBase* self, const std::string& v) { self->setLayoutProperty("Layout", v); })
			// numbers go straight to the setters, which refuse (with a
			// warning) anything but finite values >= 0
			.addProperty("gap", &WindowBase::getLayoutGap, &WindowBase::setLayoutGap)
			.addProperty("padding", &WindowBase::getLayoutPadding, &WindowBase::setLayoutPadding)
			.addProperty("childAlign",
				+[](const WindowBase* self) { return AlignmentToString(self->getChildAlign()); },
				+[](WindowBase* self, const std::string& v) { self->setLayoutProperty("ChildAlign", v); })
			.addProperty("layoutWidth",
				+[](const WindowBase* self) { return SizeRuleToString(self->getLayoutWidth()); },
				+[](WindowBase* self, const std::string& v) { self->setLayoutProperty("Width", v); })
			.addProperty("layoutHeight",
				+[](const WindowBase* self) { return SizeRuleToString(self->getLayoutHeight()); },
				+[](WindowBase* self, const std::string& v) { self->setLayoutProperty("Height", v); })
			.addProperty("layoutIgnore", &WindowBase::getLayoutIgnore, &WindowBase::setLayoutIgnore)
			// read-only; measuring text is not const on the C++ side
			.addProperty("preferredSize", +[](const WindowBase* self) { return const_cast<WindowBase*>(self)->getPreferredSize(); })
			.addFunction("updateLayout", &WindowBase::updateLayout)
			.addFunction("getName", &WindowBase::getName)
			.addFunction("setName", &WindowBase::setName)
			.addFunction("getType", &WindowBase::getType)
			.addFunction("setArea", &WindowBase::setArea)
			.addFunction("getArea", &windowArea)
			.addFunction("isCursorInside", &WindowBase::isCursorInside)
			.addFunction("hitTest", &WindowBase::hitTest)
			.addFunction("setVisible", &WindowBase::setVisible)
			.addFunction("getVisible", &WindowBase::getVisible)
			.addFunction("setEnabled", &WindowBase::setEnabled)
			.addFunction("getEnabled", &WindowBase::getEnabled)
			.addFunction("isEnabled", &WindowBase::isEnabled)
			.addProperty("tabStop", &WindowBase::isTabStop, &WindowBase::setTabStop)
			.addProperty("tabIndex", &WindowBase::getTabIndex, &WindowBase::setTabIndex)
			.addProperty("focusLeft", &WindowBase::getFocusLeft, &WindowBase::setFocusLeft)
			.addProperty("focusRight", &WindowBase::getFocusRight, &WindowBase::setFocusRight)
			.addProperty("focusUp", &WindowBase::getFocusUp, &WindowBase::setFocusUp)
			.addProperty("focusDown", &WindowBase::getFocusDown, &WindowBase::setFocusDown)
			.addFunction("setBackColor", &WindowBase::setBackColor)
			.addFunction("getBackColor", &WindowBase::getBackColor)
			.addFunction("setForeColor", &WindowBase::setForeColor)
			.addFunction("getForeColor", &WindowBase::getForeColor)
			.addFunction("setUserData", &setWindowTag)
			.addFunction("getUserData", &windowTag)
			.addFunction("moveToFront", (void(WindowBase::*)(void))&WindowBase::moveToFront)
			.addFunction("bringToBack", (void(WindowBase::*)(void))&WindowBase::bringToBack)
			.addFunction("setAlwaysOnTop", &WindowBase::setAlwaysOnTop)
			.addFunction("getAlwaysOnTop", &WindowBase::getAlwaysOnTop)
			.addFunction("enableTooltip", &WindowBase::enableTooltip)
			.addFunction("hasTooltip", &WindowBase::hasTooltip)
			.addFunction("find", &WindowBase::findChildWindow)
			.addFunction("suspendLayout", &WindowBase::suspendLayout)
			.addFunction("resumeLayout", &WindowBase::resumeLayout)
			.addFunction("addChild", &WindowBase::addChildWindow)
			.addFunction("setInputFocus", &WindowBase::setInputFocus)
			.addFunction("resetInputFocus", &WindowBase::resetInputFocus)
			.addFunction("hasInputFocus", &WindowBase::hasInputFocus)
			.addFunction("setIgnoreInputEvents", &WindowBase::setIgnoreInputEvents)
			.addFunction("subscribe", &WindowBase::subscribeNamedEvent)
			.addFunction("unsubscribe", &WindowBase::unsubscribeNamedEvent)
			.addFunction("send", &WindowBase::sendNamedEvent)
			.addFunction("addScriptEventHandler", &WindowBase::addScriptEventHandler)
			.addFunction("startTick", &WindowBase::startTick)
			.addFunction("stopTick", &WindowBase::stopTick)
			.addFunction("setTransition", &WindowBase::setTransition)
			.addFunction("getTransition", &WindowBase::getTransition)
			.addFunction("setTransitionEasing", &WindowBase::setTransitionEasing)
			.addFunction("isTransitioning", &WindowBase::isTransitioning)
			.addFunction("transformToWndCoord", &WindowBase::transformToWndCoord)
			.addFunction("transformToRootCoord", &WindowBase::transformToRootCoord)
			.addFunction("animate", +[](WindowBase* self, const luabridge::LuaRef& spec) { return script::animate(*self, spec); })
			.addFunction("stopAnimations", +[](WindowBase* self) { self->getSystem().animator().cancelAll(*self); })
			.addFunction("setState", +[](WindowBase* self, const std::string& name, bool on) { script::setState(*self, name, on); })
			.addFunction("hasState", +[](WindowBase* self, const std::string& name) { return script::hasState(*self, name); })
			.addFunction("addClass", +[](WindowBase* self, const std::string& name) { self->addClass(name); })
			.addFunction("removeClass", +[](WindowBase* self, const std::string& name) { self->removeClass(name); })
			.addFunction("hasClass", +[](WindowBase* self, const std::string& name) { return self->hasClass(name); })
			.addFunction("setStyle", +[](WindowBase* self, const luabridge::LuaRef& spec) { script::setStyle(*self, spec); })
			.addFunction("resetStyles", +[](WindowBase* self) { self->getSystem().styles().resetStyles(*self); })
		.endClass()
		.addFunction("to_label", &window_caster<Label>::apply)
		.addFunction("to_imagebox", &window_caster<ImageBox>::apply)
		.addFunction("to_checkbox", &window_caster<Checkbox>::apply)
		.addFunction("to_radiobutton", &window_caster<RadioButton>::apply)
		.addFunction("to_tabcontainer", &window_caster<TabContainer>::apply)
		.addFunction("to_editbox", &window_caster<Editbox>::apply)
		.addFunction("to_button", &window_caster<Button>::apply)
		.addFunction("to_imagebutton", &window_caster<ImageButton>::apply)
		.addFunction("to_panel", &window_caster<Panel>::apply)
		.addFunction("to_framewindow", &window_caster<FrameWindow>::apply)
		.addFunction("to_progress", &window_caster<Progress>::apply)
		.addFunction("to_thumb", &window_caster<Thumb>::apply)
		.addFunction("to_slider", &window_caster<Slider>::apply)
		.addFunction("to_scrollbar", &window_caster<ScrollBar>::apply)
		.addFunction("to_scrollpane", &window_caster<ScrollPane>::apply)
		.addFunction("to_list", &window_caster<BaseList>::apply)
		.addFunction("to_listbox", &window_caster<ListBox>::apply)
		.addFunction("to_virtuallist", &window_caster<VirtualList>::apply)
		.addFunction("to_combobox", &window_caster<Combobox>::apply)
		.addFunction("to_propertylist", &window_caster<PropertyList>::apply)
		.addFunction("to_markup", &window_caster<MarkupBase>::apply)
		.addFunction("to_tooltip", &window_caster<Tooltip>::apply)
		.addFunction("to_dragcontainer", &window_caster<DragContainer>::apply)
		.addFunction("to_menu", &window_caster<Menu>::apply)
		.addFunction("to_catlist", &window_caster<CategorizedList>::apply)
		.addFunction("color2hex", &ColorToHexString)
		.addFunction("hex2color", &HexStringToColor)
		.deriveClass<Tooltip, WindowBase>("Tooltip")
			.addProperty("fadein", &Tooltip::getFadeIn, &Tooltip::setFadeIn)
			.addProperty("fadeout", &Tooltip::getFadeOut, &Tooltip::setFadeOut)
		.endClass()
		.deriveClass<DragContainer, WindowBase>("DragContainer")
		.endClass()
		.deriveClass<Label, WindowBase>("StaticText")
			.addProperty("text", &Label::getText, &Label::setText)
			.addProperty("spacing", &Label::getSpacing, &Label::setSpacing)
			.addProperty("overflow", &Label::getOverflowName, &Label::setOverflowName)
			.addProperty("textCut", +[](const Label* label) { return const_cast<Label*>(label)->isTextCut(); })
			.addProperty("formatting", &Label::getTextFormatting, &Label::setTextFormatting)
			.addProperty("font", &Label::getFontName, (void(Label::*)(const std::string& font))&Label::setFont)
			.addFunction("setFont", (void(Label::*)(const std::string& font))&Label::setFont)
			.addFunction("getFont", &Label::getFontName)
			.addFunction("setText", &Label::setText)
			.addFunction("appendText", &Label::appendText)
			.addFunction("getText", &Label::getText)
			.addFunction("setSpacing", &Label::setSpacing)
			.addFunction("getSpacing", &Label::getSpacing)
			.addFunction("setTextFormatting", &Label::setTextFormatting)
			.addFunction("getTextFormatting", &Label::getTextFormatting)
		.endClass()
		.deriveClass<ImageBox, WindowBase>("ImageBox")
			.addProperty("imageset", &ImageBox::getImageset, &ImageBox::setImageset)
			.addProperty("image", &ImageBox::getImage, &ImageBox::setImage)
			.addProperty("vformat", &ImageBox::getVertFormat, &ImageBox::setVertFormat)
			.addProperty("hformat", &ImageBox::getHorzFormat, &ImageBox::setHorzFormat)
			.addFunction("setImageset", &ImageBox::setImageset)
			.addFunction("getImageset", &ImageBox::getImageset)
			.addFunction("setImage", &ImageBox::setImage)
			.addFunction("getImage", &ImageBox::getImage)
			.addFunction("setVertFormat", &ImageBox::setVertFormat)
			.addFunction("getVertFormat", &ImageBox::getVertFormat)
			.addFunction("setHorzFormat", &ImageBox::setHorzFormat)
			.addFunction("getHorzFormat", &ImageBox::getHorzFormat)
		.endClass()
		.deriveClass<Panel, WindowBase>("Panel")
		.endClass()
		.deriveClass<FrameWindow, Panel>("FrameWindow")
			.addProperty("caption", &FrameWindow::getCaption, &FrameWindow::setCaption)
			.addProperty("movable", &FrameWindow::getMovable, &FrameWindow::setMovable)
			.addProperty("clamp", &FrameWindow::getClamp, &FrameWindow::setClamp)
			.addProperty("formatting", &FrameWindow::getCaptionFormatting, &FrameWindow::setCaptionFormatting)
			.addProperty("captioncolor", &FrameWindow::getCaptionColor, &FrameWindow::setCaptionColor)
			.addFunction("setCaption", &FrameWindow::setCaption)
			.addFunction("getCaption", &FrameWindow::getCaption)
			.addFunction("setMovable", &FrameWindow::setMovable)
			.addFunction("getMovable", &FrameWindow::getMovable)
			.addFunction("setClamp", &FrameWindow::setClamp)
			.addFunction("getClamp", &FrameWindow::getClamp)
			.addFunction("setCaptionFormatting", &FrameWindow::setCaptionFormatting)
			.addFunction("getCaptionFormatting", &FrameWindow::getCaptionFormatting)
			.addFunction("setCaptionColor", &FrameWindow::setCaptionColor)
			.addFunction("getCaptionColor", &FrameWindow::getCaptionColor)
		.endClass()
		.deriveClass<Editbox, Label>("Editbox")
			.addProperty("text", &Editbox::getText, &Editbox::setText)
			.addFunction("setText", &Editbox::setText)
			.addFunction("getText", &Editbox::getText)
			.addProperty("password", &Editbox::getPassword, &Editbox::setPassword)
			.addFunction("setPassword", &Editbox::setPassword)
			.addFunction("getPassword", &Editbox::getPassword)
			.addProperty("numeric", &Editbox::isNumeric, &Editbox::setNumeric)
			.addFunction("setNumeric", &Editbox::setNumeric)
			.addFunction("isNumeric", &Editbox::isNumeric)
			.addProperty("caretBlink", &Editbox::getCaretBlink, &Editbox::setCaretBlink)
			.addProperty("readOnly", &Editbox::getReadOnly, &Editbox::setReadOnly)
			.addProperty("placeholder", &Editbox::getPlaceholder, &Editbox::setPlaceholder)
			.addProperty("multiLine", &Editbox::getMultiLine, &Editbox::setMultiLine)
			.addProperty("lineCount", +[](const Editbox* box) { return const_cast<Editbox*>(box)->getLineCount(); })
			.addProperty("firstLine", +[](const Editbox* box) { return const_cast<Editbox*>(box)->getFirstLine(); })
			.addProperty("canUndo", &Editbox::canUndo)
			.addProperty("canRedo", &Editbox::canRedo)
			.addFunction("undo", &Editbox::undo)
			.addFunction("redo", &Editbox::redo)
			.addFunction("clearSelection", &Editbox::clearSelection)
			.addFunction("selectAll", &Editbox::selectAll)
			.addFunction("setSelection", &Editbox::setSelection)
			.addFunction("setCaretPos", &Editbox::setCaretPos)
			.addFunction("getMaxLength", &Editbox::getMaxLength)
			.addFunction("setMaxLength", &Editbox::setMaxLength)
		.endClass()
		.deriveClass<KeyBinder, Label>("KeyBinder")
		.endClass()
		.deriveClass<Combobox, Editbox>("Combobox")
			.addFunction("AddItem", &Combobox::AddItem)
			.addFunction("showList", &Combobox::showList)
			.addFunction("hideList", &Combobox::hideList)
			.addProperty("listShown", &Combobox::isListShown)
		.endClass()
		.deriveClass<Checkbox, Label>("Checkbox")
			.addProperty("checked", &Checkbox::isChecked, &Checkbox::setChecked)
			.addFunction("isChecked", &Checkbox::isChecked)
			.addFunction("setChecked", &Checkbox::setChecked)
		.endClass()
		.deriveClass<RadioButton, Checkbox>("RadioButton")
			.addProperty("group", &RadioButton::getGroup, &RadioButton::setGroup)
			.addFunction("checkedInGroup", &RadioButton::checkedInGroup)
		.endClass()
		.deriveClass<Progress, Label>("Progress")
			.addProperty("progress", &Progress::getProgress, &Progress::setProgress)
			.addFunction("getProgress", &Progress::getProgress)
			.addFunction("setProgress", &Progress::setProgress)
		.endClass()
		.deriveClass<Thumb, Label>("Thumb")
			.addProperty("progress", &Thumb::getProgress, &Thumb::setProgress)
			.addFunction("getProgress", &Thumb::getProgress)
			.addFunction("setProgress", &Thumb::setProgress)
			.addProperty("trackarea", &Thumb::getTrackarea, &Thumb::setTrackarea)
			.addFunction("getTrackarea", &Thumb::getTrackarea)
			.addFunction("setTrackarea", &Thumb::setTrackarea)
		.endClass()
		.deriveClass<ScrollThumb, Thumb>("ScrollThumb")
		.endClass()
		.deriveClass<Button, Label>("Button")
			.addFunction("getState", &Button::getState)
		.endClass()
		.deriveClass<ImageButton, Button>("ImageButton")
			.addFunction("getStateImage", &ImageButton::getStateImage)
			.addFunction("setStateImage", &ImageButton::setStateImage)
		.endClass()
		.deriveClass<Slider, WindowBase>("Slider")
			.addProperty("scroll", &Slider::getScrollPosition, &Slider::setScrollPosition)
			.addFunction("getScroll", &Slider::getScrollPosition)
			.addFunction("setScroll", &Slider::setScrollPosition)
			.addProperty("document", &Slider::getDocumentSize, &Slider::setDocumentSize)
			.addFunction("getDocumentSize", &Slider::getDocumentSize)
			.addFunction("setDocumentSize", &Slider::setDocumentSize)
			.addProperty("step", &Slider::getStepSize, &Slider::setStepSize)
			.addFunction("getStepSize", &Slider::getStepSize)
			.addFunction("setStepSize", &Slider::setStepSize)
			.addProperty("uservalue", &Slider::getUserValue, &Slider::setUserValue)
			.addFunction("getUserValue", &Slider::getUserValue)
			.addFunction("setUserValue", &Slider::setUserValue)
		.endClass()
		.deriveClass<ScrollBar, Slider>("ScrollBar")
		.endClass()
		.deriveClass<TabContainer, Panel>("TabContainer")
			.addProperty("selected", &TabContainer::getSelected, &TabContainer::setSelected)
			.addProperty("tabCount", &TabContainer::getTabCount)
			.addProperty("selectedPage", &TabContainer::getSelectedPage)
			.addFunction("getPage", &TabContainer::getPage)
			.addFunction("selectPage", &TabContainer::selectPage)
			.addFunction("getTabTitle", &TabContainer::getTabTitle)
			.addFunction("setTabTitle", &TabContainer::setTabTitle)
			.addFunction("isTabDisabled", &TabContainer::isTabDisabled)
			.addFunction("setTabDisabled", &TabContainer::setTabDisabled)
		.endClass()
		.deriveClass<ScrollPane, WindowBase>("ScrollPane")
			.addFunction("setTarget", &ScrollPane::setTarget)
			.addFunction("showRect", &ScrollPane::showRect)
		.endClass()
		.deriveClass<PropertyList, WindowBase>("PropertyList")
			.addFunction("setTarget", &PropertyList::setTarget)
			.addFunction("getTarget", &PropertyList::getTarget)
			.addProperty("target", &PropertyList::getTarget, &PropertyList::setTarget)
			.addFunction("refresh", &PropertyList::refresh)
			.addFunction("getPropertyNames", &PropertyList::getPropertyNames)
			.addFunction("getValue", &PropertyList::getValue)
			.addFunction("setValue", &PropertyList::setValue)
			.addProperty("labelwidth", &PropertyList::getLabelWidth, &PropertyList::setLabelWidth)
		.endClass()
		.deriveClass<BaseList, WindowBase>("BaseList")
			.addFunction("clear", &BaseList::clear)
			.addProperty("columns", &BaseList::getColumns, &BaseList::setColumns)
			.addFunction("getColumns", &BaseList::getColumns)
			.addFunction("setColumns", &BaseList::setColumns)
			.addProperty("columnwidth", &BaseList::getColumnWidth, &BaseList::setColumnWidth)
			.addFunction("getColumnWidth", &BaseList::getColumnWidth)
			.addFunction("setColumnWidth", &BaseList::setColumnWidth)
		.endClass()
		.deriveClass<ListBox, BaseList>("ListBox")
			.addFunction("addItem", &ListBox::addItem)
			.addFunction("getSelectedItem", &ListBox::getSelectedItem)
			.addProperty("selectedIndex", &ListBox::getSelectedIndex, &ListBox::setSelectedIndex)
			.addProperty("itemCount", &ListBox::getItemCount)
		.endClass()
		.deriveClass<VirtualList, Panel>("VirtualList")
			.addProperty("itemTemplate", &VirtualList::getItemTemplate, &VirtualList::setItemTemplate)
			.addProperty("itemCount", &VirtualList::getItemCount, &VirtualList::setItemCount)
			.addProperty("itemHeight", &VirtualList::getItemHeight, &VirtualList::setItemHeight)
			.addProperty("columns", &VirtualList::getColumns, &VirtualList::setColumns)
			.addProperty("columnwidth", &VirtualList::getColumnWidth, &VirtualList::setColumnWidth)
			.addProperty("selectedIndex", &VirtualList::getSelectedIndex, &VirtualList::setSelectedIndex)
			.addProperty("firstShown", &VirtualList::getFirstShown)
			.addProperty("shownCount", &VirtualList::getShownCount)
			.addFunction("refresh", &VirtualList::refresh)
			.addFunction("refreshItem", &VirtualList::refreshItem)
			.addFunction("scrollToItem", &VirtualList::scrollToItem)
			.addFunction("getItemIndex", &VirtualList::getItemIndex)
			.addFunction("getItemWindow", &VirtualList::getItemWindow)
		.endClass()
		.deriveClass<CategorizedList, BaseList>("CategorizedList")
			.addFunction("addCategory", &CategorizedList::addCategory)
			.addFunction("getCategoryByIndex", &CategorizedList::getCategoryByIndex)
			.addFunction("getCategoryCount", &CategorizedList::getCategoryCount)
			.addFunction("removeCategory", &CategorizedList::removeCategory)
			.addProperty("currentCategory", &CategorizedList::getCurrentCategory, &CategorizedList::setCurrentCategory)
		.endClass()
		.beginClass<CategorizedList::Category>("Category")
			.addFunction("rename", &CategorizedList::Category::rename)
			.addFunction("add", &CategorizedList::Category::add)
			.addFunction("remove", &CategorizedList::Category::remove)
			.addFunction("getWndByIndex", &CategorizedList::Category::getWndByIndex)
			.addFunction("getChildrenCount", &CategorizedList::Category::getChildrenCount)
			.addFunction("collapse", &CategorizedList::Category::collapse)
			.addFunction("expand", &CategorizedList::Category::expand)
			.addFunction("isCollapsed", &CategorizedList::Category::isCollapsed)
		.endClass()
		.deriveClass<MarkupBase, Label>("MarkupBase")
		.endClass()
		.deriveClass<MarkupText, MarkupBase>("MarkupText")
		.endClass()
		.beginClass<MenuItem>("MenuItem")
			.addConstructor<void()>()
			.addProperty("text", &MenuItem::text, &MenuItem::text)
			.addProperty("icon", &MenuItem::icon, &MenuItem::icon)
			.addProperty("col", &MenuItem::col, &MenuItem::col)
			.addProperty("selcol", &MenuItem::selcol, &MenuItem::selcol)
		.endClass()
		.deriveClass<Menu, Panel>("Menu")
			.addFunction("getItemById", (MenuItem*(Menu::*)(std::string))&Menu::getItem)
			.addFunction("getItem", (MenuItem*(Menu::*)(size_t))&Menu::getItem)
			.addFunction("addItem", &Menu::addItem)
			.addFunction("clear", &Menu::clear)
			.addFunction("show", &Menu::show)
			.addFunction("hide", &Menu::reset)
			.addProperty("selected", &Menu::getSelected)
			.addProperty("itemCount", &Menu::getItemCount)
			.addProperty("rowHeight", &Menu::getRowHeight)
			// any number: below 0 is the top, past the end the end
			.addProperty("scroll", &Menu::getScroll, +[](Menu* menu, double first) {
				menu->setScroll(first > 0.0 ? (first < 1e9 ? (size_t)first : (size_t)1e9) : 0);
			})
			.addProperty("visibleRows", &Menu::getVisibleRows)
			.addProperty("fadein", &Menu::getFadeIn, &Menu::setFadeIn)
			.addProperty("fadeout", &Menu::getFadeOut, &Menu::setFadeOut)
		.endClass()
		.beginClass<Font>("Font")
		.endClass()
		.beginClass<EventArgs>("EventArgs")
			.addProperty("name", &EventArgs::name, &EventArgs::name)
			.addProperty("handled", &EventArgs::handled, &EventArgs::handled)
		.endClass()
		.deriveClass<MouseEventArgs, EventArgs>("MouseEventArgs")
			.addProperty("mbutton", &MouseEventArgs::mbutton, &MouseEventArgs::mbutton)
			.addProperty("mstate", &MouseEventArgs::mstate, &MouseEventArgs::mstate)
			.addProperty("mouseX", &MouseEventArgs::mouseX, &MouseEventArgs::mouseX)
			.addProperty("mouseY", &MouseEventArgs::mouseY, &MouseEventArgs::mouseY)
			.addProperty("wheelDelta", &MouseEventArgs::wheelDelta, &MouseEventArgs::wheelDelta)
		.endClass()
		.deriveClass<MarkupEventArgs, MouseEventArgs>("MarkupEventArgs")
			.addProperty("id", &MarkupEventArgs::id, &MarkupEventArgs::id)
			.addProperty("type", &MarkupEventArgs::type, &MarkupEventArgs::type)
		.endClass()
		.deriveClass<MenuEventArgs, MouseEventArgs>("MenuEventArgs")
			.addProperty("id", &MenuEventArgs::id, &MenuEventArgs::id)
		.endClass()
		.deriveClass<KeyEventArgs, EventArgs>("KeyEventArgs")
			.addProperty("button", &KeyEventArgs::button, &KeyEventArgs::button)
			.addProperty("state", &KeyEventArgs::state, &KeyEventArgs::state)
		.endClass()
		.deriveClass<DragEventArgs, EventArgs>("DragEventArgs")
			.addProperty("offset", &DragEventArgs::offset, &DragEventArgs::offset)
			.addProperty("subj", &DragEventArgs::subj, &DragEventArgs::subj)
		.endClass()
		.deriveClass<TickEventArgs, EventArgs>("TickEventArgs")
			.addProperty("delta", &TickEventArgs::delta, &TickEventArgs::delta)
		.endClass()
		.deriveClass<AnimationEventArgs, EventArgs>("AnimationEventArgs")
			.addProperty("animation", &AnimationEventArgs::animation, &AnimationEventArgs::animation)
			.addProperty("finished", &AnimationEventArgs::finished, &AnimationEventArgs::finished)
		.endClass()
		.deriveClass<ItemEventArgs, EventArgs>("ItemEventArgs")
			.addProperty("index", &ItemEventArgs::index, &ItemEventArgs::index)
			.addProperty("item", &ItemEventArgs::item, &ItemEventArgs::item)
		.endClass()
		.deriveClass<BinderEventArgs, EventArgs>("BinderEventArgs")
			.addProperty("isMouse", &BinderEventArgs::isMouse, &BinderEventArgs::isMouse)
			.addProperty("isKbd", &BinderEventArgs::isKbd, &BinderEventArgs::isKbd)
			.addProperty("kbutton", &BinderEventArgs::kbutton, &BinderEventArgs::kbutton)
			.addProperty("mbutton", &BinderEventArgs::mbutton, &BinderEventArgs::mbutton)
			.addProperty("systemkey", &BinderEventArgs::systemkey, &BinderEventArgs::systemkey)
			.addProperty("isWheel", &BinderEventArgs::isWheel, &BinderEventArgs::isWheel)
			.addProperty("mwheel", &BinderEventArgs::mwheel, &BinderEventArgs::mwheel)
			.addProperty("doubleClick", &BinderEventArgs::doubleClick, &BinderEventArgs::doubleClick)
		.endClass()
		.addFunction("to_mouseargs", &event_caster<MouseEventArgs>::apply)
		.addFunction("to_keyargs", &event_caster<KeyEventArgs>::apply)
		.addFunction("to_dragargs", &event_caster<DragEventArgs>::apply)
		.addFunction("to_markupargs", &event_caster<MarkupEventArgs>::apply)
		.addFunction("to_menuargs", &event_caster<MenuEventArgs>::apply)
		.addFunction("to_tickargs", &event_caster<TickEventArgs>::apply)
		.addFunction("to_animationargs", &event_caster<AnimationEventArgs>::apply)
		.addFunction("to_itemargs", &event_caster<ItemEventArgs>::apply)
		.addFunction("to_bindargs", &event_caster<BinderEventArgs>::apply);
	// clang-format on

	luabridge::getGlobalNamespace(state)
		.beginClass<RenderHelper>("RenderHelper")
		.addFunction("setGlassSettings", &RenderHelper::setGlassSettings)
		.addFunction("setGlassReflection", &RenderHelper::setGlassReflection)
		.addFunction("drawImage", &RenderHelper::drawImage)
		.addFunction("drawText", &RenderHelper::drawText)
		.endClass();

	registerConstants(state);

	script::registerWindowType<Tooltip>();
	script::registerWindowType<DragContainer>();
	script::registerWindowType<Label>();
	script::registerWindowType<ImageBox>();
	script::registerWindowType<Panel>();
	script::registerWindowType<FrameWindow>();
	script::registerWindowType<Editbox>();
	script::registerWindowType<KeyBinder>();
	script::registerWindowType<Combobox>();
	script::registerWindowType<Checkbox>();
	script::registerWindowType<RadioButton>();
	script::registerWindowType<TabContainer>();
	script::registerWindowType<Progress>();
	script::registerWindowType<Thumb>();
	script::registerWindowType<ScrollThumb>();
	script::registerWindowType<Button>();
	script::registerWindowType<ImageButton>();
	script::registerWindowType<Slider>();
	script::registerWindowType<ScrollBar>();
	script::registerWindowType<ScrollPane>();
	script::registerWindowType<PropertyList>();
	script::registerWindowType<BaseList>();
	script::registerWindowType<ListBox>();
	script::registerWindowType<CategorizedList>();
	script::registerWindowType<VirtualList>();
	script::registerWindowType<MarkupBase>();
	script::registerWindowType<MarkupText>();
	script::registerWindowType<Menu>();

	script::registerEventType<MouseEventArgs>();
	script::registerEventType<MarkupEventArgs>();
	script::registerEventType<MenuEventArgs>();
	script::registerEventType<KeyEventArgs>();
	script::registerEventType<DragEventArgs>();
	script::registerEventType<TickEventArgs>();
	script::registerEventType<AnimationEventArgs>();
	script::registerEventType<ItemEventArgs>();
	script::registerEventType<BinderEventArgs>();

	luabridge::setGlobal(state, this, "gui");
	luabridge::setGlobal(state, m_renderHelper.get(), "render");
	luabridge::setGlobal(state, static_cast<log*>(&m_scriptLog), "log");

	// A state the GUI created is sandboxed once everything is registered; a
	// host's own state is left to the host.
	if (m_scriptSys.ownsState())
		m_scriptSys.sandbox();
}

}
