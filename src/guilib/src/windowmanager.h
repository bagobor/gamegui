#pragma once

#include "imagesetmanager.h"
#include "transition.h"

#include <list>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace xml
{
	class node;
	class document;
}

typedef std::shared_ptr<xml::document> XmlDocumentPtr;

namespace gui
{
	class StyleSheet;

	class Font;
	typedef std::shared_ptr<Font> FontPtr;

	class System;
	class WindowBase;
	typedef std::shared_ptr<WindowBase> window_ptr;

	class WindowFactory;
	struct MemoryStats;

	class  WindowManager
	{
	public:
		WindowManager(System& sys, const std::string& scheme);
		~WindowManager(void);

		window_ptr createWindow(const std::string& type, const std::string& name);
		window_ptr loadXml(const std::string& filename);

		// public resource creators:
		ImagesetPtr loadImageset(const std::string& name);
		FontPtr loadFont(const std::string& name);
		/// The face that draws a font's bold or italic text. The font file
		/// names them (Bold, Italic and BoldItalic beside Filename); a face
		/// it does not name is made from the nearest one it has, thickened
		/// or slanted. Returns the font itself for neither, and when no
		/// face can be made.
		FontPtr loadFontStyle(const FontPtr& font, bool bold, bool italic);

		/// Call between frames when the display density changes. Updates the
		/// renderer and refreshes loaded fonts in place, preserving UI state.
		void setPixelScale(float scale);

		Imageset*	getImageset(std::string name);
		Font*		getFont(std::string name);

		void loadLeafWindow(window_ptr wnd, const std::string& xml);

		void reset(bool complete);

		/// When the script file beside a layout (name.lua for name.xml) runs.
		/// Off, the default: after the file's windows are made, each time the
		/// file is loaded, with `this` set to its root window. On: before they
		/// are made and only the first time, until reset(), so without a `this`
		/// of its own; the scripts of the templates it links to run after it.
		/// That is the order scripts written for older versions expect. Holds
		/// across reset(). The system menu is loaded with the System, before a
		/// host can set this.
		void setScriptsBeforeWindows(bool on) { m_scriptsBeforeWindows = on; }
		bool getScriptsBeforeWindows() const { return m_scriptsBeforeWindows; }

		// A colour the scheme names for its skin (<Colors> in the .scheme
		// file), such as "text": the fallback where it names none.
		Color getSchemeColor(const std::string& name, const Color& fallback) const;

		// How controls animate a change of state, unless they say otherwise
		// (<Transitions duration="..." easing="..."> in the .scheme file):
		// seconds, 0 for none, and the curve.
		/// How opaque a disabled window is drawn, 0 to 1
		/// (<Disabled opacity="..."> in the .scheme file; 0.38 without it).
		float getDisabledOpacity() const { return m_disabledOpacity; }

		/// How the scheme has windows draw their text (<Text color="..."
		/// offset="..." shadow="..."> in the .scheme file): in the backcolor
		/// instead of the forecolor, centred labels moved down by so many
		/// units, and a black shadow so far down and to the right.
		bool getTextInBackColor() const { return m_textInBackColor; }
		float getTextOffset() const { return m_textOffset; }
		float getTextShadow() const { return m_textShadow; }

		/// The scheme's mark of the keyboard focus: an image drawn round the
		/// focused window. With a spacing it is repeated along the rectangle
		/// that far apart (a dotted line); without, stretched over it once.
		struct FocusMark
		{
			ImagesetPtr imageset;
			const Image* image = nullptr;
			float outset = 0.f;		//!< how far outside the window, in GUI units
			float spacing = 0.f;
		};
		const FocusMark& getFocusMark() const { return m_focusMark; }
		float getTransitionDuration() const { return m_transitionDuration; }
		const Easing& getTransitionEasing() const { return m_transitionEasing; }

		// Adds the loaded fonts and imagesets to the stats.
		void collectMemoryStats(MemoryStats& stats) const;

	protected:
		typedef std::vector<window_ptr> WindowVector;
		void loadScheme(const std::string& scheme);

		window_ptr createFromFile(const std::string& file, WindowVector& newWindows);
		/// createFromFile for a window node's file= link: its nodes mark no
		/// own values. The template's script runs outside that rule.
		window_ptr createFromTemplate(const std::string& file, WindowVector& newWindows);
		window_ptr createFromFile(const std::string& file, WindowVector& newWindows, bool asTemplate);
		/// The node's class attribute, own values and <Style> children.
		void loadWindowStyles(window_ptr wnd, xml::node& n);
		window_ptr createWindow(window_ptr parent, xml::node& n, WindowVector& newWindows);

		void loadWindowProperties(window_ptr wnd, xml::node& n);
		void loadWindowEvents(window_ptr wnd, xml::node& n);
		void onLoaded(window_ptr wnd);

		ImagesetPtr createImageset(const std::string& filename);
		FontPtr createFont(const std::string& filename);
		FontPtr createFont(const std::string& filename, bool bold, bool italic);

		XmlDocumentPtr loadCachedXml(const std::string& name);
		bool isWindowNode(xml::node& node) const;
		void loadLuaFile(const std::string& xmlfile);
		void loadLuaFile(const std::string& xmlfile, window_ptr wnd);

	protected:
		WindowManager& operator=(const WindowManager&) { return *this; }
		std::unique_ptr<WindowFactory> m_factory;
		std::string m_scheme;
		System&		m_system;

		ImagesetPtr m_defaultImageset;
		FontPtr		m_defaultFont;
		std::map<std::string, Color> m_schemeColors;
		float m_transitionDuration = 0.f;
		float m_disabledOpacity = 0.38f;
		bool m_textInBackColor = false;
		float m_textOffset = 0.f;
		float m_textShadow = 0.f;
		std::map<const Font*, std::string> m_fontSources;	// the .font file each font came from
		FocusMark m_focusMark;
		Easing m_transitionEasing = Easing::standard();
		int m_templateDepth = 0;	// inside a file= link
		std::vector<std::shared_ptr<StyleSheet> > m_schemeSheets;	// in the engine's scheme layer
		typedef std::list<std::string> TypesList;
		TypesList m_registeredTypes;

		typedef std::map<std::string, ImagesetPtr> ImagesetMap;
		typedef ImagesetMap::iterator ImagesetIt;
		ImagesetMap m_imagesetRegistry;

		typedef std::map<std::string, FontPtr> FontMap;
		typedef FontMap::iterator FontIt;
		FontMap m_fontRegistry;

		typedef std::map<std::string, XmlDocumentPtr> DocumentCacheMap;
		typedef DocumentCacheMap::iterator DocumentCacheIt;
		DocumentCacheMap m_docCache;

		typedef std::vector<std::string> LuaFilesVector;
		LuaFilesVector m_loadedLuaFiles;
		bool m_scriptsBeforeWindows = false;

		ImagesetManager m_imagesetsManager;
	};

}
