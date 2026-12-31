#include "stdafx.h"
#include "windowmanager.h"

#include "imagesetmanager.h"
#include "font.h"
#include "renderer.h"
#include "factory.h"
#include "window.h"
#include "system.h"
#include "memorystats.h"
#include "propertytable.h"
#include "states.h"
#include "styleengine.h"

#include <cstring>
#include <cmath>
#include <unordered_set>

#include "panel.h"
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
#include "properties.h"
#include "utils.h"


namespace gui
{

WindowManager::WindowManager(System& sys, const std::string& scheme) :
	m_scheme(scheme),
	m_system(sys)
{
	sys.logEvent(log::system, "The WindowManager was created");
	m_factory.reset(new WindowFactory(sys));

	sys.logEvent(log::system, "Registering window factory creators");

	m_factory->registerCreator("root", CreatorPtr(new RootCreator(sys, "root")));
	m_factory->registerCreator<WindowBase>();
	m_factory->registerCreator<Label>();
	m_factory->registerCreator<ImageBox>();
	m_factory->registerCreator<Button>();
	m_factory->registerCreator<ImageButton>();
	m_factory->registerCreator<Thumb>();
	m_factory->registerCreator<ScrollThumb>();
	m_factory->registerCreator<Slider>();
	m_factory->registerCreator<ScrollBar>();
	m_factory->registerCreator<Checkbox>();
	m_factory->registerCreator<RadioButton>();
	m_factory->registerCreator<TabContainer>();
	m_factory->registerCreator<Editbox>();
	m_factory->registerCreator<KeyBinder>();
	m_factory->registerCreator<FrameWindow>();
	m_factory->registerCreator<Panel>();
	m_factory->registerCreator<Progress>();
	m_factory->registerCreator<ProgressBar>();
	m_factory->registerCreator<ImageBar>();
	m_factory->registerCreator<ScrollPane>();
	m_factory->registerCreator<BaseList>();
	m_factory->registerCreator<ListBox>();
	m_factory->registerCreator<CategorizedList>();
	m_factory->registerCreator<VirtualList>();
	m_factory->registerCreator<Combobox>();
	m_factory->registerCreator<MarkupBase>();
	m_factory->registerCreator<MarkupText>();
	m_factory->registerCreator<PropertyList>();
	registerWindowProperties();
	m_registeredTypes = m_factory->getTypesList();
}

WindowManager::~WindowManager(void)
{
}

void WindowManager::reset(bool complete)
{
	if(complete){
		m_defaultImageset.reset();
		m_defaultFont.reset();
		m_imagesetRegistry.clear();
		m_fontRegistry.clear();
		m_fontSources.clear();
		m_imagesetsManager.reset();
	}
	m_docCache.clear();
	m_loadedLuaFiles.clear();


	m_system.logEvent(log::system, "Loading system defaults");
	loadScheme(m_scheme);
}

void WindowManager::collectMemoryStats(MemoryStats& stats) const
{
	// the defaults are registered under two names: count each object once
	std::unordered_set<const void*> seen;
	for (const auto& entry : m_fontRegistry)
	{
		const Font* font = entry.second.get();
		if (font && seen.insert(font).second)
		{
			++stats.fonts.count;
			stats.fonts.bytes += font->memoryUsage();
		}
	}
	for (const auto& entry : m_imagesetRegistry)
	{
		const Imageset* imageset = entry.second.get();
		if (imageset && seen.insert(imageset).second)
		{
			++stats.imagesets.count;
			stats.imagesets.bytes += imageset->memoryUsage();
		}
	}
}

void WindowManager::loadScheme(const std::string& scheme)
{
	if(scheme.empty())
		return;

	std::string filename = "scheme\\" + scheme + ".scheme";

	XmlDocumentPtr pdoc = loadCachedXml(filename);
	// a file that is missing is an empty document
	xml::node schemenode = pdoc ? pdoc->child("Scheme") : xml::node();
	if(schemenode.empty())
	{
		m_system.logEvent(log::warning, std::string("The scheme ") + scheme + " cannot be loaded: " + filename
			+ " is missing or has no Scheme node. No skin, font or colours are set.");
		return;
	}


	// A reset that keeps the resources keeps the defaults too.
	std::string file = schemenode("DefaultImageset")["file"].value();
	if(!file.empty() && !m_defaultImageset)
	{
		m_defaultImageset = loadImageset(file);
		if (m_defaultImageset)
			m_imagesetRegistry[m_defaultImageset->GetName()] = m_defaultImageset;
	}

	file = schemenode("DefaultFont")["file"].value();
	if(!file.empty() && !m_defaultFont)
	{
		// createFont has logged why, if there is no font
		m_defaultFont = createFont(file);
		if (m_defaultFont)
			m_fontRegistry[m_defaultFont->getName()] = m_defaultFont;
	}

	// the colours of what the skin does not draw: text; each is a style
	// variable of its name too
	StyleEngine& styles = m_system.styles();
	m_schemeColors.clear();
	xml::node colors = schemenode("Colors");
	if (!colors.empty())
	{
		for (xml::node color = colors.first_child(); !color.empty(); color = color.next_sibling())
		{
			const std::string name = color["name"].value();
			if (!name.empty())
			{
				m_schemeColors[name] = StringToColor(color["value"].value());
				styles.setVar(name, color["value"].value());
			}
		}
	}
	xml::node vars = schemenode("Vars");
	for (xml::node var = vars.first_child(); !var.empty(); var = var.next_sibling())
	{
		const std::string name = var["name"].value();
		if (var.type() == xml::node_element && !name.empty())
			styles.setVar(name, var["value"].value());
	}
	// the scheme's sheets: those of a scheme loaded before go first
	for (const std::shared_ptr<StyleSheet>& sheet : m_schemeSheets)
		styles.removeSheet(sheet);
	m_schemeSheets.clear();
	for (xml::node node = schemenode.first_child(); !node.empty(); node = node.next_sibling())
	{
		if (node.type() != xml::node_element || std::string(node.name()) != "Styles")
			continue;
		const std::string sheetFile = node["file"].value();
		std::shared_ptr<StyleSheet> sheet = sheetFile.empty() ? std::shared_ptr<StyleSheet>() : StyleSheet::load(m_system, sheetFile);
		if (sheetFile.empty())
			m_system.logEvent(log::warning, "The scheme " + scheme + " has a <Styles> with no file.");
		if (sheet)
		{
			styles.addSheet(sheet, "scheme");
			m_schemeSheets.push_back(sheet);
		}
	}

	// how faint a disabled window is drawn
	m_disabledOpacity = 0.38f;
	xml::node disabled = schemenode("Disabled");
	if (!disabled.empty())
	{
		const std::string opacity = disabled["opacity"].value();
		char* end = nullptr;
		const float value = opacity.empty() ? -1.f : strtof(opacity.c_str(), &end);
		if (opacity.empty() || !end || *end || value < 0.f || value > 1.f)
			m_system.logEvent(log::warning, "The scheme " + scheme + " has a disabled opacity it cannot read: \"" + opacity
				+ "\". Disabled windows are drawn at 0.38.");
		else
			m_disabledOpacity = value;
	}

	// which colour text takes, where a centred label puts it, its shadow
	m_textInBackColor = false;
	m_textOffset = 0.f;
	m_textShadow = 0.f;
	xml::node text = schemenode("Text");
	if (!text.empty())
	{
		const std::string color = text["color"].value();
		m_textInBackColor = color == "backcolor";
		if (!color.empty() && color != "backcolor" && color != "forecolor")
			m_system.logEvent(log::warning, "The scheme " + scheme + " has a text colour it cannot read: \"" + color + "\". It is backcolor or forecolor; text is drawn in the forecolor.");

		const auto units = [&](const char* attribute, const char* otherwise) {
			const std::string written = text[attribute].value();
			if (written.empty())
				return 0.f;
			char* end = nullptr;
			const float value = strtof(written.c_str(), &end);
			if (!*end && std::isfinite(value))
				return value;
			m_system.logEvent(log::warning, "The scheme " + scheme + " has a text " + attribute + " it cannot read: \"" + written + "\". " + otherwise);
			return 0.f;
		};
		m_textOffset = units("offset", "Centred labels are not moved.");
		m_textShadow = units("shadow", "Text has no shadow.");
	}
	// the fonts there are; createFont does it for later ones
	if (m_defaultFont)
		m_defaultFont->setShadow(m_textShadow);
	for (const auto& font : m_fontRegistry)
		if (font.second)
			font.second->setShadow(m_textShadow);

	// the mark of the keyboard focus
	m_focusMark = FocusMark();
	xml::node focus = schemenode("FocusMark");
	if (!focus.empty())
	{
		const std::string image = focus["Image"].value();
		m_focusMark.imageset = loadImageset(focus["imageset"].value());
		if (m_focusMark.imageset)
			m_focusMark.image = (*m_focusMark.imageset)[image];
		if (!m_focusMark.image)
			m_system.logEvent(log::warning, "The scheme " + scheme + " names a focus mark its imageset does not have: \""
				+ image + "\". The focused window gets no mark.");
		m_focusMark.outset = (float)atof(focus["outset"].value());
		m_focusMark.spacing = (float)atof(focus["spacing"].value());
	}

	// how controls animate a change of state
	m_transitionDuration = 0.f;
	m_transitionEasing = Easing::standard();
	xml::node transitions = schemenode("Transitions");
	if (!transitions.empty())
	{
		const std::string duration = transitions["duration"].value();
		if (!duration.empty() && !StateTransition::parseDuration(duration.c_str(), m_transitionDuration))
			m_system.logEvent(log::warning, "The scheme " + scheme + " has a transition time it cannot read: \"" + duration
				+ "\". Controls switch at once.");
		const std::string easing = transitions["easing"].value();
		if (!easing.empty() && !Easing::parse(easing, m_transitionEasing))
			m_system.logEvent(log::warning, "The scheme " + scheme + " has an easing it cannot read: \"" + easing
				+ "\". Transitions use the standard curve.");
	}
}

Color WindowManager::getSchemeColor(const std::string& name, const Color& fallback) const
{
	std::map<std::string, Color>::const_iterator it = m_schemeColors.find(name);
	return it != m_schemeColors.end() ? it->second : fallback;
}

ImagesetPtr WindowManager::loadImageset(const std::string& name)
{
	if(name.empty())
		return m_defaultImageset;

	ImagesetIt it = m_imagesetRegistry.find(name);
	if(it != m_imagesetRegistry.end())
		return it->second;

	ImagesetPtr imgset = createImageset(name + ".imageset");
	if(imgset)
	{
		m_system.logEvent(log::system, std::string("The imageset ") + name + " successfully loaded.");
		m_imagesetRegistry[name] = imgset;
		return imgset;
	}
	m_system.logEvent(log::warning, std::string("The imageset ") + name + " cannot be loaded.");
	return ImagesetPtr();
}

ImagesetPtr WindowManager::createImageset(const std::string& filename)
{
	ImagesetPtr retval;

	std::string file = "imageset/" + filename;

	XmlDocumentPtr pdoc = loadCachedXml(file);
	if(!pdoc)
		return retval;
	xml::node imgsetnode = pdoc->child("Imageset");
	if(!imgsetnode.empty())
	{
		retval = m_imagesetsManager.create(m_system, imgsetnode);
	}

	return retval;
}

Imageset* WindowManager::getImageset(std::string name)
{
	return loadImageset(name).get();
}

void WindowManager::setPixelScale(float scale)
{
	Renderer& renderer = m_system.getRenderer();
	if (!(scale > 0.f) || !std::isfinite(scale) || renderer.getPixelScale() == scale)
		return;

	renderer.clearRenderList();
	renderer.setPixelScale(scale);
	// A font can be registered under its file name, face name and style aliases.
	std::unordered_set<Font*> refreshed;
	for (const auto& entry : m_fontRegistry)
		if (entry.second && refreshed.insert(entry.second.get()).second)
			entry.second->updateFont();
}

FontPtr WindowManager::loadFont(const std::string& name)
{
	if(name.empty())
		return m_defaultFont;

	FontIt it = m_fontRegistry.find(name);
	if(it != m_fontRegistry.end())
		return it->second;

	FontPtr font = createFont(name + ".font");
	if(font)
	{
		m_system.logEvent(log::system, std::string("The font ") + name + " successfully loaded.");
		m_fontRegistry[name] = font;
		// and by the name it gives itself, which Label::getFontName shows:
		// loading that name again finds this font
		m_fontRegistry.emplace(font->getName(), font);
		return font;
	}
	m_system.logEvent(log::error, std::string("The font ") + name + " cannot be loaded.");
	return FontPtr();
}

FontPtr WindowManager::loadFontStyle(const FontPtr& font, bool bold, bool italic)
{
	if (!font || (!bold && !italic))
		return font;

	const std::string name = font->getName() + (bold ? "#bold" : "") + (italic ? "#italic" : "");
	FontIt it = m_fontRegistry.find(name);
	if (it != m_fontRegistry.end())
		return it->second;

	std::map<const Font*, std::string>::const_iterator source = m_fontSources.find(font.get());
	FontPtr styled = source != m_fontSources.end() ? createFont(source->second, bold, italic) : FontPtr();
	// a font that cannot be made (logged by createFont) draws as the plain
	// one from now on, without another try
	m_fontRegistry[name] = styled ? styled : font;
	return styled ? styled : font;
}

FontPtr WindowManager::createFont(const std::string& filename)
{
	return createFont(filename, false, false);
}

FontPtr WindowManager::createFont(const std::string& filename, bool bold, bool italic)
{
	FontPtr retval;

	std::string file = "font/"+ filename;

	XmlDocumentPtr pdoc = loadCachedXml(file);
	if(!pdoc)
		return retval;

	xml::node fontnode = pdoc->child("Font");
	if(!fontnode.empty())
	{
		std::string fontname = fontnode["Name"].value();
		std::string fontfile = fontnode["Filename"].value();
		std::string fonttype = fontnode["Type"].value();
		int fontsize = fontnode["Size"].as_int();
		// the colour font that draws emoji: a file beside this one, or
		// "system" for the system's emoji font
		std::string emoji = fontnode["Emoji"].value();
		if (!emoji.empty() && emoji != "system")
			emoji = "font\\" + emoji;

		// fonts for the characters this one lacks, see FreeTypeFont
		const std::string fallback = fontnode["Fallback"].value();

		// A bold or italic face: the file the font names for it, or the
		// nearest one it names with the rest made by the font (a Bold
		// file slanted, an Italic file thickened, the plain file both).
		unsigned int style = FontPlain;
		std::string named;
		if (bold || italic)
		{
			fontname += std::string(bold ? "#bold" : "") + (italic ? "#italic" : "");
			const std::string boldFile = fontnode["Bold"].value();
			const std::string italicFile = fontnode["Italic"].value();
			const std::string bothFile = fontnode["BoldItalic"].value();
			if (bold && italic && !bothFile.empty())
				named = bothFile;
			else if (bold && !boldFile.empty())
			{
				named = boldFile;
				style = italic ? FontSynthItalic : FontPlain;
			}
			else if (italic && !italicFile.empty())
			{
				named = italicFile;
				style = bold ? FontSynthBold : FontPlain;
			}
			else
				style = (bold ? FontSynthBold : 0) | (italic ? FontSynthItalic : 0);
		}

		for (int attempt = 0; attempt < 2 && !retval; ++attempt)
		{
			try
			{
				retval = m_system.getRenderer().createFont(fontname, "font\\" + (named.empty() ? fontfile : named), fontsize, emoji, style, fallback);
				// "system" may find no font and say nothing: a file that was
				// named and cannot be read is a mistake in the data
				if (retval && !emoji.empty() && emoji != "system" && !retval->hasEmojiFont())
					m_system.logEvent(log::warning, "The font " + fontname + " draws its emoji itself: the emoji font "
						+ emoji + " could not be read.");
				if (retval)
					for (const std::string& unread : retval->unreadFallbacks())
						m_system.logEvent(log::warning, "The font " + fontname + " cannot read the fallback font " + unread + ".");
			}
			catch(std::exception& e)
			{
				retval.reset();
				if (named.empty())
				{
					m_system.logEvent(log::error, e.what());
					break;
				}
				// the face's own file cannot be read: make it from the plain one
				m_system.logEvent(log::warning, "The font " + fontname + " is made from " + fontfile + ": its file "
					+ named + " cannot be read (" + e.what() + ").");
				named.clear();
				style = (bold ? FontSynthBold : 0) | (italic ? FontSynthItalic : 0);
			}
		}
	}

	if (retval)
	{
		retval->setShadow(m_textShadow);
		m_fontSources[retval.get()] = filename;
	}
	return retval;
}

Font* WindowManager::getFont(std::string name)
{
	return loadFont(name).get();
}

window_ptr WindowManager::createWindow(const std::string& type, const std::string& name)
{
	return m_factory->Create(type, name);
}

window_ptr WindowManager::loadXml(const std::string& filename)
{
	WindowVector newWindows;
	window_ptr w = createFromFile(filename, newWindows);

	using namespace std::placeholders;

	if(!newWindows.empty())
	{
		std::for_each(newWindows.rbegin(), newWindows.rend(), std::bind(&WindowBase::onLoad, _1));
	}

	// the root window is not new, so it is not in the list; the top window
	// of any other file is, and has had its onLoad()
	if (w && std::find(newWindows.begin(), newWindows.end(), w) == newWindows.end())
		w->onLoad();

	return w;
}

void WindowManager::loadLeafWindow(window_ptr wnd, const std::string& xml)
{
	std::string file = xml;

	XmlDocumentPtr pdoc = loadCachedXml(file);
	if(pdoc)
	{
		if (m_scriptsBeforeWindows)
			loadLuaFile(xml);
		xml::node n = pdoc->first_child();
		loadWindowProperties(wnd, n);
		loadWindowEvents(wnd, n);
		if (!m_scriptsBeforeWindows)
			loadLuaFile(xml, wnd);
	}
}

window_ptr WindowManager::createFromFile(const std::string& filename, WindowVector& newWindows)
{
	return createFromFile(filename, newWindows, false);
}

window_ptr WindowManager::createFromFile(const std::string& filename, WindowVector& newWindows, bool asTemplate)
{
	//std::string file = m_system.getRenderer().getResourcePath();
	//file += filename;
	XmlDocumentPtr pdoc = loadCachedXml(filename);
	if (!pdoc)
	{
		m_system.logEvent(log::warning, std::string("The file ") + filename + " wasn't found or corrupted");
		return window_ptr();
	}
	xml::node window = pdoc->first_child(); //find root

	if(window.empty() || !isWindowNode(window))
		return window_ptr();

	// the script may switch it: this load goes by what it was
	const bool scriptFirst = m_scriptsBeforeWindows;
	if (scriptFirst)
		loadLuaFile(filename);

	window_ptr root;
	{
		// a template's nodes set defaults, not the window's own values; its
		// script, run below, may load a layout that sets own values
		struct Depth
		{
			int& depth;
			const bool on;
			Depth(int& d, bool o) : depth(d), on(o) { if (on) ++depth; }
			~Depth() { if (on) --depth; }
		} depth(m_templateDepth, asTemplate);
		root = createWindow(window_ptr(), window, newWindows);
	}
	if (!scriptFirst)
		loadLuaFile(filename, root);
	return root;
}

window_ptr WindowManager::createWindow(window_ptr parent, xml::node& n, WindowVector& newWindows)
{
	window_ptr wnd;
	std::string type(n.name());
	std::string name(n["name"].value());
	std::string link(n["file"].value());

	if(parent)
	{
		wnd = parent->child(name);
		if(!wnd)
		{
			if(!link.empty())
			{
				wnd = createFromTemplate(link, newWindows);
			}
			else
			{
				wnd = createWindow(type, name);
				if(wnd)
					newWindows.push_back(wnd);
			}
			if(wnd)
			{
				std::string t(wnd->getType());
				if(type != t)
				{
					m_system.logEvent(log::error, std::string("The specified child type is mismatch existing one. Skipping child ") + name);
					return window_ptr();
				}
			}
			parent->add(wnd);
		}
		else
		{
			if(!link.empty())
			{
				m_system.logEvent(log::error, std::string("An overriding the child type information is unacceptable. Skipping child ") + name);
				return window_ptr();
			}
			std::string t(wnd->getType());
			if(type != t)
			{
				m_system.logEvent(log::error, std::string("The specified child type is mismatch existing one. Skipping child ") + name);
				return window_ptr();
			}
		}
	}
	else
	{
		if(type != "root")
		{
			if(!link.empty())
			{
				wnd = createFromTemplate(link, newWindows);
			}
			else
			{
				wnd = createWindow(type, name);
				if(wnd)
					newWindows.push_back(wnd);
			}
		}
		else
		{
			wnd = createWindow(type, name);
		}
	}
	if(wnd)
	{
		if(type != "root")
		{
			wnd->setName(name);
			loadWindowProperties(wnd, n);
			loadWindowStyles(wnd, n);
		}
		loadWindowEvents(wnd, n);

		xml::node children = n("Children");
		if(wnd->canHaveChildren() && !children.empty())
		{
			xml::node child = children.first_child();
			while(!child.empty())
			{
				if(isWindowNode(child))
				{
					createWindow(wnd, child, newWindows);
				}
				child = child.next_sibling();
			}
		}
	}

	return wnd;
}
void WindowManager::loadWindowProperties(window_ptr wnd, xml::node& n)
{
	xml::node properties = n("Properties");
	if (properties.empty()) return;
	wnd->init(properties);
	// whatever the properties changed, the window renders afresh
	wnd->invalidate();
}
window_ptr WindowManager::createFromTemplate(const std::string& file, WindowVector& newWindows)
{
	return createFromFile(file, newWindows, true);
}

void WindowManager::loadWindowStyles(window_ptr wnd, xml::node& n)
{
	StyleEngine& styles = m_system.styles();
	// Every node of every layout comes here, styled or not: one pass over
	// its attributes and one over its children, each name tested on its
	// first letter before strcmp (most nodes hold name and file, and
	// <Properties>, <Children> and <Events>).
	for (xml::attribute a = n.first_attribute(); !a.empty(); a = a.next_attribute())
	{
		const char* name = a.name();
		if (name[0] != 'c' || std::strcmp(name, "class") != 0)
			continue;
		const char* classes = a.value();
		if (classes && *classes)
		{
			// added to those of the template's root, in one change
			std::vector<std::string> list = StyleEngine::classes(*wnd);
			const std::size_t before = list.size();
			std::istringstream words(classes);
			std::string word;
			while (words >> word)
				list.push_back(word);
			if (list.size() != before)
				styles.setClasses(*wnd, std::move(list));
		}
		break;
	}

	// own values matter once a sheet is loaded, or the window has styles
	const bool marks = m_templateDepth == 0 && (styles.generation() != 0 || wnd->hasStyleData());
	xml::node properties;
	bool localStyles = false;
	for (xml::node c = n.first_child(); !c.empty(); c = c.next_sibling())
	{
		if (c.type() != xml::node_element)
			continue;
		const char* name = c.name();
		if (name[0] == 'S' && std::strcmp(name, "Style") == 0)
			localStyles = true;
		else if (marks && properties.empty() && name[0] == 'P' && std::strcmp(name, "Properties") == 0)
			properties = c;
	}
	if (!properties.empty())
	{
		const char* names[16];
		std::size_t count = 0;
		for (xml::node p = properties.first_child(); !p.empty(); p = p.next_sibling())
		{
			if (p.type() != xml::node_element)
				continue;
			// an element init() reads into other properties marks those
			const char* set[3] = { p.name(), nullptr, nullptr };
			const char* name = p.name();
			if (std::strcmp(name, "Area") == 0)
			{
				set[0] = "Pos";
				set[1] = "Size";
			}
			else if (std::strcmp(name, "TextOutline") == 0)
			{
				set[0] = "TextOutlineColor";
				if (p["width"]) set[1] = "TextOutlineWidth";
			}
			else if (std::strcmp(name, "TextGlow") == 0)
			{
				set[0] = "TextGlowColor";
				if (p["size"]) set[1] = "TextGlowSize";
			}
			else if (std::strcmp(name, "TextShadow") == 0)
			{
				set[0] = "TextShadowColor";
				if (p["offset"]) set[1] = "TextShadowOffset";
				if (p["softness"]) set[set[1] ? 2 : 1] = "TextShadowSoftness";
			}
			for (const char* one : set)
			{
				if (!one)
					break;
				names[count++] = one;
				if (count == 16)
				{
					styles.markOwn(*wnd, names, count);
					count = 0;
				}
			}
		}
		styles.markOwn(*wnd, names, count);
	}

	for (xml::node style = localStyles ? n.first_child() : xml::node(); !style.empty(); style = style.next_sibling())
	{
		if (style.type() != xml::node_element || std::strcmp(style.name(), "Style") != 0)
			continue;
		unsigned short states = 0;
		std::istringstream names(style["state"].value());
		std::string word;
		bool ok = true;
		while (names >> word)
		{
			unsigned short bit = 0;
			if (!parseStateName(word, bit))
			{
				m_system.logEvent(log::warning, "The window " + wnd->getName() + " has a <Style> for a state there is no such thing as: \""
					+ word + "\". The states are checked, focused, hovered, pressed, open, disabled and user1 to user4.");
				ok = false;
				break;
			}
			states = (unsigned short)(states | bit);
		}
		if (!ok) continue;
		for (xml::node d = style.first_child(); !d.empty(); d = d.next_sibling())
			if (d.type() == xml::node_element)
				styles.setLocalStyle(*wnd, states, d.name(), d.child_value());
	}
	styles.windowReady(*wnd);
}

void WindowManager::loadWindowEvents(window_ptr wnd, xml::node& n)
{
	xml::node events = n("Events");
	if (events.empty()) return;
	wnd->parseEventHandlers(events);
}

XmlDocumentPtr WindowManager::loadCachedXml(const std::string& file)
{
	XmlDocumentPtr retval;

	DocumentCacheIt cache = m_docCache.find(file);
	if(cache != m_docCache.end())
	{
		retval = cache->second;
	}
	else
	{
		retval.reset(new xml::document());

		std::string data = m_system.filesystem()->load_text(file);

		if(!retval->load(data.c_str()))
			retval.reset();
		else
			m_docCache[file] = retval;
	}
	return retval;
}

bool WindowManager::isWindowNode(xml::node& node) const
{
	std::string type(node.name());
	if(!type.empty())
	{
		TypesList::const_iterator it = std::find(m_registeredTypes.begin(), m_registeredTypes.end(), type);
		if(it != m_registeredTypes.end())
			return true;
	}
	return false;
}

void WindowManager::loadLuaFile(const std::string& xmlfile, window_ptr wnd) {
	if (xmlfile.empty()) return;

	size_t delim = xmlfile.find_last_of(".");
	std::string filename = delim != std::string::npos ? xmlfile.substr(0, delim) : xmlfile;

	if (filename.empty()) return;

	filename += ".lua";
	//std::string file = m_system.getRenderer().getResourcePath();
	//file += name;
	m_system.executeScript(filename, wnd.get());
}

void WindowManager::loadLuaFile(const std::string& xmlfile)
{
	if (xmlfile.empty()) return;

	size_t delim = xmlfile.find_last_of(".");
	std::string filename = delim != std::string::npos ? xmlfile.substr(0, delim) : xmlfile;

	if (filename.empty()) return;

	filename += ".lua";
	// layouts write a path with either slash: both name one script
	std::string key = filename;
	std::replace(key.begin(), key.end(), '\\', '/');
	LuaFilesVector::iterator it = std::find(m_loadedLuaFiles.begin(), m_loadedLuaFiles.end(), key);
	if (it != m_loadedLuaFiles.end()) return;

	m_loadedLuaFiles.push_back(key);
	//std::string file = m_system.getRenderer().getResourcePath();
	//file += name;
	m_system.executeScript(filename);
}

void WindowManager::onLoaded(window_ptr wnd)
{
	if(wnd)
	{
		wnd->onLoad();

		WindowBase::children_t& children = wnd->getChildren();
		WindowBase::child_iter i = children.begin();
		WindowBase::child_iter end = children.end();
		while(i != end)
		{
			onLoaded((*i));
			++i;
		}
	}
}

}
