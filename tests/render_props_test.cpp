// Render-only properties (WindowBase::setModulate, setOpacity, setTranslate,
// setScale, setPivot, setTransformInput): they change the quads a window
// and everything in it hands the device, and nothing else. No layout solve,
// no On_Moved, no On_Sized; the area stays; input follows the layout
// rectangle unless TransformInput is set. Argument: the bin/data directory.

#include "guilib.h"
#include "test_support.h"

#include <cmath>
#include <cstdio>
#include <limits>
#include <string>
#include <vector>

using namespace test_support;

namespace
{
	std::string g_root;

	struct ProbeFilesystem : DiskFilesystem
	{
		using DiskFilesystem::DiskFilesystem;

		std::string load_text(const std::string& filename) override
		{
			// Stage fills the screen and draws nothing. Box is a framed
			// panel with a label in it. Clipper draws nothing and clips
			// Half, a framed panel as large as itself, and Far, one that
			// lies outside it.
			if (filename == "probe/stage.xml")
				return "<?xml version=\"1.0\" ?>\n"
					"<Panel name=\"Stage\">\n"
					"<Properties><Area>0 0 1024 768</Area></Properties>\n"
					"<Children>\n"
					"<Panel name=\"Box\" file=\"base\\panel.xml\">\n"
					"<Properties><Area>200 100 100 50</Area></Properties>\n"
					"<Children>\n"
					"<Label name=\"Tag\" file=\"base\\label.xml\"><Properties><Area>10 10 80 20</Area><Text>Tag</Text></Properties></Label>\n"
					"</Children>\n"
					"<Events><On_Moved>BoxMoved = (BoxMoved or 0) + 1</On_Moved><On_Sized>BoxSized = (BoxSized or 0) + 1</On_Sized></Events>\n"
					"</Panel>\n"
					"<Panel name=\"Clipper\">\n"
					"<Properties><Area>400 300 100 100</Area></Properties>\n"
					"<Children>\n"
					"<Panel name=\"Half\" file=\"base\\panel.xml\"><Properties><Area>0 0 100 100</Area></Properties></Panel>\n"
					"<Panel name=\"Far\" file=\"base\\panel.xml\"><Properties><Area>-150 0 100 100</Area></Properties></Panel>\n"
					"</Children>\n"
					"</Panel>\n"
					"</Children>\n"
					"</Panel>\n";
			if (filename.compare(0, 6, "probe/") == 0)
				return std::string();
			return DiskFilesystem::load_text(filename);
		}
	};

	typedef std::vector<gui::QuadInfo> Quads;

	gui::WindowBase* findAny(gui::WindowBase& w, const std::string& name)
	{
		if (w.getName() == name)
			return &w;
		for (const auto& child : w.getChildren())
			if (gui::WindowBase* found = findAny(*child, name))
				return found;
		return nullptr;
	}

	struct Fixture
	{
		CollectingLog log;
		NullDevice device;
		gui::filesystem_ptr fs;
		gui::Renderer renderer;
		gui::System system;
		gui::WindowBase* stage = nullptr;
		gui::WindowBase* box = nullptr;
		gui::WindowBase* tag = nullptr;
		gui::WindowBase* clipper = nullptr;
		gui::WindowBase* half = nullptr;
		gui::WindowBase* farPanel = nullptr;
		bool loaded = false;

		explicit Fixture(gui::System::DrawCacheMode mode = gui::System::DrawCacheOn)
			: fs(std::make_shared<ProbeFilesystem>(g_root))
			, renderer(device, fs)
			, system(renderer, "default", nullptr, log)
		{
			log.quiet = true;
			renderer.setOriginalSize(gui::Size(1024.f, 768.f));
			system.setDrawCacheMode(mode);
			system.setShowCursor(false);
			stage = system.loadXml(system.getRootWindow(), "probe/stage.xml");
			if (stage)
			{
				box = findAny(*stage, "Box");
				tag = findAny(*stage, "Tag");
				clipper = findAny(*stage, "Clipper");
				half = findAny(*stage, "Half");
				farPanel = findAny(*stage, "Far");
			}
			loaded = box && tag && clipper && half && farPanel;
		}

		// only the box and its label draw
		void showBox()
		{
			box->setVisible(true);
			clipper->setVisible(false);
		}

		// only what the clipper holds draws
		void showClipper(bool withHalf, bool withFar)
		{
			box->setVisible(false);
			clipper->setVisible(true);
			half->setVisible(withHalf);
			farPanel->setVisible(withFar);
		}

		Quads frame()
		{
			system.tick(0.016f);
			system.draw();
			system.render();
			return device.drawn;
		}

		bool lua(const std::string& chunk)
		{
			return system.getScriptSystem().ExecuteString(chunk, "render_props_test");
		}
	};

	struct Box
	{
		float l = 0.f, t = 0.f, r = 0.f, b = 0.f;
		bool any = false;
	};

	Box boundsOf(const Quads& quads, size_t from = 0, size_t to = (size_t)-1)
	{
		Box out;
		for (size_t i = from; i < quads.size() && i < to; ++i)
			for (int k = 0; k < 4; ++k)
			{
				const float x = quads[i].positions[k].x, y = quads[i].positions[k].y;
				if (!out.any)
				{
					out.l = out.r = x;
					out.t = out.b = y;
					out.any = true;
				}
				out.l = std::min(out.l, x);
				out.r = std::max(out.r, x);
				out.t = std::min(out.t, y);
				out.b = std::max(out.b, y);
			}
		return out;
	}

	bool closeTo(float a, float b, float eps = 0.001f) { return std::fabs(a - b) <= eps; }

	// A framed panel's quads lie on the pixel grid and a hair inside the
	// pixel (1/64 of one: see Renderer::drawFieldLayer), which a Scale
	// stretches with the rest.
	bool sameBox(const Box& a, float l, float t, float r, float b)
	{
		const float hair = 0.05f;
		return a.any && closeTo(a.l, l, hair) && closeTo(a.t, t, hair) && closeTo(a.r, r, hair) && closeTo(a.b, b, hair);
	}

	// every point of `after` is the same point of `before`, scaled by s
	// about c and then moved by d; texture rectangles and colours are kept
	bool mapped(const Quads& before, const Quads& after, size_t from, size_t to, gui::point c, gui::point s, gui::point d)
	{
		if (before.size() != after.size())
			return false;
		for (size_t i = from; i < before.size() && i < to; ++i)
		{
			for (int k = 0; k < 4; ++k)
			{
				const float x = (before[i].positions[k].x - c.x) * s.x + c.x + d.x;
				const float y = (before[i].positions[k].y - c.y) * s.y + c.y + d.y;
				if (!closeTo(after[i].positions[k].x, x) || !closeTo(after[i].positions[k].y, y))
					return false;
			}
			if (!(before[i].texPosition == after[i].texPosition) || before[i].topLeftCol != after[i].topLeftCol
				|| before[i].bottomRightCol != after[i].bottomRightCol)
				return false;
		}
		return true;
	}

	unsigned alphaOf(unsigned long argb) { return (unsigned)((argb >> 24) & 0xFF); }
	unsigned long rgbOf(unsigned long argb) { return argb & 0x00FFFFFFul; }

	void test_defaults()
	{
		Fixture f;
		if (!CHECK(f.loaded, "defaults: loads the stage"))
			return;
		gui::WindowBase* w = f.system.createWindow(f.stage, "Fresh", "Panel");
		if (!CHECK(w != nullptr, "defaults: makes a panel"))
			return;

		CHECK(!w->hasRenderProps(), "a fresh window holds no render properties");
		CHECK(w->getModulate() == gui::Color(1.f, 1.f, 1.f, 1.f), "Modulate is white");
		CHECK(w->getOpacity() == 1.f, "Opacity is 1");
		CHECK(w->getTranslate() == gui::point(0.f, 0.f), "Translate is 0 0");
		CHECK(w->getScale() == gui::point(1.f, 1.f), "Scale is 1 1");
		CHECK(w->getPivot() == gui::point(0.5f, 0.5f), "Pivot is the centre");
		CHECK(!w->getTransformInput(), "TransformInput is off");

		w->setScale(gui::point(1.f, 1.f));
		w->setTranslate(gui::point(0.f, 0.f));
		w->setModulate(gui::Color(1.f, 1.f, 1.f, 1.f));
		w->setOpacity(1.f);
		w->setPivot(gui::point(0.5f, 0.5f));
		w->setTransformInput(false);
		CHECK(!w->hasRenderProps(), "setting the defaults stores nothing");

		w->setTranslate(gui::point(5.f, 0.f));
		CHECK(w->hasRenderProps(), "a value that is not the default is stored");
		CHECK(w->getTranslate() == gui::point(5.f, 0.f), "and read back");
		w->setTranslate(gui::point(0.f, 0.f));
		CHECK(!w->hasRenderProps(), "back at the defaults the storage is given up");

		w->setOpacity(0.25f);
		CHECK(w->getOpacity() == 0.25f, "Opacity reads back");
		CHECK(w->getModulate().getAlpha() == 0.25f, "Opacity is Modulate's alpha");
		w->setModulate(gui::Color(0.5f, 1.f, 1.f, 0.75f));
		CHECK(w->getOpacity() == 0.75f, "Modulate's alpha is Opacity");
		w->setOpacity(0.5f);
		CHECK(w->getModulate() == gui::Color(0.5f, 1.f, 1.f, 0.5f), "Opacity keeps Modulate's colour");
		w->setOpacity(7.f);
		CHECK(w->getOpacity() == 1.f, "Opacity above 1 is 1");
		w->setOpacity(-1.f);
		CHECK(w->getOpacity() == 0.f, "Opacity below 0 is 0");
		w->setOpacity(std::numeric_limits<float>::quiet_NaN());
		CHECK(w->getOpacity() == 0.f, "an Opacity that is no number is ignored");
		w->setModulate(gui::Color(1.f, 1.f, 1.f, 1.f));
		CHECK(!w->hasRenderProps(), "white Modulate is the default again");

		w->setScale(gui::point(-2.f, 3.f));
		CHECK(w->getScale() == gui::point(0.f, 3.f), "a Scale below 0 is 0");
		w->setScale(gui::point(std::numeric_limits<float>::infinity(), 1.f));
		CHECK(w->getScale() == gui::point(0.f, 3.f), "a Scale that is not finite is ignored");
		w->setTranslate(gui::point(std::numeric_limits<float>::quiet_NaN(), 1.f));
		CHECK(w->getTranslate() == gui::point(0.f, 0.f), "a Translate that is not finite is ignored");
		w->setScale(gui::point(1.f, 1.f));
		CHECK(!w->hasRenderProps(), "and the defaults free the storage once more");

		// the registered properties
		gui::PropertyTable& table = gui::PropertyTable::instance();
		const char* const names[] = { "Modulate", "Opacity", "Translate", "Scale", "Pivot", "TransformInput" };
		for (const char* name : names)
		{
			const gui::PropId id = table.find(*w, name);
			if (!CHECK(id != gui::InvalidProp, name))
				continue;
			CHECK((table.entry(id).flags & gui::PropRenderOnly) != 0, "it is marked render-only");
		}
		const gui::PropId scale = table.find(*w, "Scale"), opacity = table.find(*w, "Opacity"),
			input = table.find(*w, "TransformInput"), translate = table.find(*w, "Translate");
		if (scale == gui::InvalidProp || opacity == gui::InvalidProp || input == gui::InvalidProp || translate == gui::InvalidProp)
			return;
		CHECK((table.entry(scale).flags & gui::PropScalarBoth) != 0, "one number sets both axes of Scale");
		CHECK(table.entry(scale).hasMin && table.entry(scale).min == 0.f, "Scale has the minimum 0");
		CHECK(table.entry(opacity).hasMin && table.entry(opacity).hasMax && table.entry(opacity).max == 1.f, "Opacity lies in 0..1");
		CHECK((table.entry(input).flags & gui::PropAnimatable) == 0, "TransformInput takes no track");
		CHECK((table.entry(translate).flags & gui::PropAffectsLayout) == 0, "Translate queues no layout");

		gui::StyleValue v;
		CHECK(gui::parseStyleValue(gui::ValueKind::Point, "2", v, true) && table.set(table.bind(scale, *w), v)
			&& w->getScale() == gui::point(2.f, 2.f), "the property sets Scale");
		CHECK(table.get(table.bind(scale, *w), v) && v.asPoint() == gui::point(2.f, 2.f), "and reads it");
		w->setScale(gui::point(1.f, 1.f));

		// a track drives them like any property, and asks for no layout
		gui::Animator& animator = f.system.animator();
		const size_t solves = f.system.layoutSolveCount();
		gui::AnimHandle h = animator.animateTo(*w, translate, gui::StyleValue::of(gui::point(10.f, 0.f)), 1.f, gui::Easing());
		CHECK((bool)h, "a track on Translate starts");
		animator.step(0.5f);
		CHECK(closeTo(w->getTranslate().x, 5.f), "and moves it");
		CHECK(animator.stats().writes == 1 && animator.stats().layoutWrites == 0, "with a write that is no layout write");
		animator.step(0.5f);
		CHECK(w->getTranslate() == gui::point(10.f, 0.f), "to its end");
		f.frame();
		CHECK(f.system.layoutSolveCount() == solves, "no layout solve ran for it");
		CHECK(!(bool)animator.animateTo(*w, input, gui::StyleValue::of(true), 1.f), "a track on TransformInput is refused");
	}

	void test_translate()
	{
		Fixture f;
		if (!CHECK(f.loaded, "translate: loads the stage"))
			return;
		f.showBox();
		f.frame();
		const Quads before = f.frame();
		if (!CHECK(before.size() > 1, "translate: the box and its label draw"))
			return;
		CHECK(sameBox(boundsOf(before), 200.f, 100.f, 300.f, 150.f), "the box draws in its area");
		if (!CHECK(f.lua("BoxMoved = 0 BoxSized = 0"), "translate: the script runs"))
			return;
		const gui::Rect area = f.box->getArea();
		const size_t solves = f.system.layoutSolveCount();

		f.box->setTranslate(gui::point(5.f, -3.f));
		const Quads after = f.frame();
		CHECK(mapped(before, after, 0, before.size(), gui::point(0.f, 0.f), gui::point(1.f, 1.f), gui::point(5.f, -3.f)),
			"every quad of the box and of its label moved by 5 -3");
		CHECK(sameBox(boundsOf(after), 205.f, 97.f, 305.f, 147.f), "the box draws 5 right and 3 up");
		CHECK(f.box->getArea() == area, "its area stays");
		CHECK(f.lua("assert(BoxMoved == 0 and BoxSized == 0)"), "no On_Moved and no On_Sized ran");
		CHECK(f.system.layoutSolveCount() == solves, "no layout solve ran");

		f.box->setTranslate(gui::point(0.f, 0.f));
		const Quads back = f.frame();
		CHECK(mapped(before, back, 0, before.size(), gui::point(0.f, 0.f), gui::point(1.f, 1.f), gui::point(0.f, 0.f)),
			"Translate 0 0 draws it where it was");
		CHECK(f.log.errors.empty(), "translate: no errors");
	}

	void test_scale()
	{
		Fixture f;
		if (!CHECK(f.loaded, "scale: loads the stage"))
			return;
		f.showBox();
		f.frame();
		const Quads before = f.frame();
		f.tag->setVisible(false);
		const size_t own = f.frame().size();
		f.tag->setVisible(true);
		if (!CHECK(own > 0 && own < before.size(), "scale: the label draws after the box"))
			return;
		const size_t solves = f.system.layoutSolveCount();

		// about the centre of 200 100 300 150
		f.box->setScale(gui::point(2.f, 2.f));
		Quads after = f.frame();
		CHECK(mapped(before, after, 0, before.size(), gui::point(250.f, 125.f), gui::point(2.f, 2.f), gui::point(0.f, 0.f)),
			"every quad doubles its distance from the centre");
		CHECK(sameBox(boundsOf(after), 150.f, 75.f, 350.f, 175.f), "the box draws twice as large about its centre");
		const Box label = boundsOf(after, own);
		CHECK(label.any && label.l >= 150.f && label.r <= 350.f && label.t >= 75.f && label.b <= 175.f, "its label lies inside it");

		// about the top left corner
		f.box->setPivot(gui::point(0.f, 0.f));
		after = f.frame();
		CHECK(sameBox(boundsOf(after), 200.f, 100.f, 400.f, 200.f), "Pivot 0 0 scales from the top left corner");
		f.box->setPivot(gui::point(1.f, 1.f));
		after = f.frame();
		CHECK(sameBox(boundsOf(after), 100.f, 50.f, 300.f, 150.f), "Pivot 1 1 scales from the bottom right corner");
		f.box->setPivot(gui::point(0.5f, 0.5f));

		// each axis by itself
		f.box->setScale(gui::point(0.5f, 1.f));
		after = f.frame();
		CHECK(sameBox(boundsOf(after), 225.f, 100.f, 275.f, 150.f), "Scale 0.5 1 halves the width alone");

		// with a translation: scaled first, then moved
		f.box->setScale(gui::point(2.f, 2.f));
		f.box->setTranslate(gui::point(10.f, 20.f));
		after = f.frame();
		CHECK(mapped(before, after, 0, before.size(), gui::point(250.f, 125.f), gui::point(2.f, 2.f), gui::point(10.f, 20.f)),
			"Translate moves the scaled box by its own length, unscaled");
		f.box->setTranslate(gui::point(0.f, 0.f));

		// nothing of a window scaled to nothing
		f.box->setScale(gui::point(0.f, 1.f));
		CHECK(f.frame().empty(), "Scale 0 draws nothing");
		f.box->setScale(gui::point(1.f, 1.f));
		after = f.frame();
		CHECK(mapped(before, after, 0, before.size(), gui::point(0.f, 0.f), gui::point(1.f, 1.f), gui::point(0.f, 0.f)),
			"Scale 1 1 draws it as it was");
		CHECK(f.system.layoutSolveCount() == solves, "scale: no layout solve ran");
		CHECK(f.box->getArea() == gui::Rect(200.f, 100.f, 300.f, 150.f), "scale: the area stays");
		CHECK(f.log.errors.empty(), "scale: no errors");
	}

	void test_modulate()
	{
		Fixture f;
		if (!CHECK(f.loaded, "modulate: loads the stage"))
			return;
		f.showBox();
		f.frame();
		const Quads before = f.frame();
		if (!CHECK(before.size() > 1, "modulate: the box and its label draw"))
			return;

		f.box->setModulate(gui::Color(1.f, 1.f, 1.f, 0.5f));
		Quads after = f.frame();
		bool same = after.size() == before.size(), halved = same, coloursKept = same;
		for (size_t i = 0; same && i < before.size(); ++i)
		{
			const unsigned long b4[4] = { before[i].topLeftCol, before[i].topRightCol, before[i].bottomLeftCol, before[i].bottomRightCol };
			const unsigned long af[4] = { after[i].topLeftCol, after[i].topRightCol, after[i].bottomLeftCol, after[i].bottomRightCol };
			for (int k = 0; k < 4; ++k)
			{
				if (std::abs((int)alphaOf(af[k]) - (int)std::lround(alphaOf(b4[k]) * 0.5)) > 1)
					halved = false;
				if (rgbOf(af[k]) != rgbOf(b4[k]))
					coloursKept = false;
			}
			for (int k = 0; k < 4; ++k)
				if (after[i].positions[k].x != before[i].positions[k].x || after[i].positions[k].y != before[i].positions[k].y)
					same = false;
		}
		CHECK(same, "Modulate moves no quad");
		CHECK(halved, "alpha 0.5 halves the alpha of every quad of the box and of its label");
		CHECK(coloursKept, "and keeps their colours");

		// a colour multiplies channel by channel
		f.box->setModulate(gui::Color(0.5f, 1.f, 0.f, 1.f));
		after = f.frame();
		bool tinted = after.size() == before.size();
		for (size_t i = 0; tinted && i < before.size(); ++i)
		{
			const unsigned long b = before[i].topLeftCol, a = after[i].topLeftCol;
			if (alphaOf(a) != alphaOf(b)
				|| std::abs((int)((a >> 16) & 0xFF) - (int)std::lround(((b >> 16) & 0xFF) * 0.5)) > 1
				|| ((a >> 8) & 0xFF) != ((b >> 8) & 0xFF) || (a & 0xFF) != 0)
				tinted = false;
		}
		CHECK(tinted, "a colour multiplies red, green and blue");

		// a child's own Modulate multiplies its parent's
		f.box->setModulate(gui::Color(1.f, 1.f, 1.f, 0.5f));
		f.tag->setVisible(false);
		const size_t own = f.frame().size();
		f.tag->setVisible(true);
		f.tag->setOpacity(0.5f);
		after = f.frame();
		bool quartered = after.size() == before.size() && own < before.size();
		for (size_t i = own; quartered && i < before.size(); ++i)
			if (std::abs((int)alphaOf(after[i].topLeftCol) - (int)std::lround(alphaOf(before[i].topLeftCol) * 0.25)) > 1)
				quartered = false;
		CHECK(quartered, "a child's Opacity multiplies its parent's");
		bool parentHalf = after.size() == before.size();
		for (size_t i = 0; parentHalf && i < own; ++i)
			if (std::abs((int)alphaOf(after[i].topLeftCol) - (int)std::lround(alphaOf(before[i].topLeftCol) * 0.5)) > 1)
				parentHalf = false;
		CHECK(parentHalf, "and leaves the parent's own quads at the parent's");
		CHECK(f.log.errors.empty(), "modulate: no errors");
	}

	void test_nested()
	{
		Fixture f;
		if (!CHECK(f.loaded, "nested: loads the stage"))
			return;
		f.showBox();
		f.frame();
		const Quads before = f.frame();
		f.tag->setVisible(false);
		const size_t own = f.frame().size();
		f.tag->setVisible(true);
		if (!CHECK(own > 0 && own < before.size(), "nested: the label draws after the box"))
			return;

		// the label moves by 10 5 inside a box drawn twice as large: its
		// quads land where the box's scale puts the moved label
		f.box->setScale(gui::point(2.f, 2.f));
		f.tag->setTranslate(gui::point(10.f, 5.f));
		const Quads after = f.frame();
		bool boxScaled = after.size() == before.size(), labelNested = boxScaled;
		for (size_t i = 0; boxScaled && i < before.size(); ++i)
			for (int k = 0; k < 4; ++k)
			{
				const float moveX = i < own ? 0.f : 10.f, moveY = i < own ? 0.f : 5.f;
				const float x = (before[i].positions[k].x + moveX - 250.f) * 2.f + 250.f;
				const float y = (before[i].positions[k].y + moveY - 125.f) * 2.f + 125.f;
				const bool at = closeTo(after[i].positions[k].x, x) && closeTo(after[i].positions[k].y, y);
				if (i < own && !at) boxScaled = false;
				if (i >= own && !at) labelNested = false;
			}
		CHECK(boxScaled, "the box's own quads scale");
		CHECK(labelNested, "a translated child of a scaled parent lands at parent(child + translate)");

		// the child's own scale, about its own centre, inside the parent's
		f.tag->setTranslate(gui::point(0.f, 0.f));
		f.tag->setScale(gui::point(0.5f, 0.5f));
		const Quads both = f.frame();
		// the label's centre on screen: 200 + 10 + 40, 100 + 10 + 10
		bool composed = both.size() == before.size();
		for (size_t i = own; composed && i < before.size(); ++i)
			for (int k = 0; k < 4; ++k)
			{
				const float lx = (before[i].positions[k].x - 250.f) * 0.5f + 250.f;
				const float ly = (before[i].positions[k].y - 120.f) * 0.5f + 120.f;
				const float x = (lx - 250.f) * 2.f + 250.f, y = (ly - 125.f) * 2.f + 125.f;
				if (!closeTo(both[i].positions[k].x, x) || !closeTo(both[i].positions[k].y, y))
					composed = false;
			}
		CHECK(composed, "a scaled child of a scaled parent composes both scales");
		CHECK(f.log.errors.empty(), "nested: no errors");
	}

	bool inside(const Quads& quads, float l, float t, float r, float b)
	{
		for (const gui::QuadInfo& q : quads)
			for (int k = 0; k < 4; ++k)
				if (q.positions[k].x < l || q.positions[k].x > r || q.positions[k].y < t || q.positions[k].y > b)
					return false;
		return true;
	}

	void test_clip()
	{
		Fixture f;
		if (!CHECK(f.loaded, "clip: loads the stage"))
			return;
		f.showClipper(true, false);
		f.frame();
		const Quads whole = f.frame();
		if (!CHECK(!whole.empty() && sameBox(boundsOf(whole), 400.f, 300.f, 500.f, 400.f), "clip: the panel fills its parent"))
			return;

		// half out of the parent, to the right
		f.half->setTranslate(gui::point(50.f, 0.f));
		Quads cut = f.frame();
		CHECK(!cut.empty() && inside(cut, 400.f, 300.f, 500.f, 400.f), "a panel translated half out leaves no quad point outside its parent");
		CHECK(sameBox(boundsOf(cut), 450.f, 300.f, 500.f, 400.f), "what is left of it is the half inside");
		// the cut quads keep their texture in proportion: no quad is
		// squeezed into the part that is left
		bool proportional = true;
		for (const gui::QuadInfo& q : cut)
		{
			const float w = q.positions[1].x - q.positions[0].x;
			if (w < 0.f || q.texPosition.getWidth() < 0.f)
				proportional = false;
		}
		CHECK(proportional, "the cut quads keep a texture rectangle the right way round");

		// scaled past the parent on every side
		f.half->setTranslate(gui::point(0.f, 0.f));
		f.half->setScale(gui::point(2.f, 2.f));
		cut = f.frame();
		CHECK(!cut.empty() && inside(cut, 400.f, 300.f, 500.f, 400.f), "a panel scaled past its parent is cut to it");

		// out of the parent altogether
		f.half->setScale(gui::point(1.f, 1.f));
		f.half->setTranslate(gui::point(500.f, 0.f));
		CHECK(f.frame().empty(), "a panel translated out of its parent draws nothing");
		f.half->setTranslate(gui::point(0.f, 0.f));
		CHECK(f.frame().size() == whole.size(), "and all of it again at 0 0");

		// a panel whose area lies outside its parent, translated into it:
		// it draws, where the same panel without Translate would not
		f.showClipper(false, true);
		CHECK(f.frame().empty(), "a panel outside its parent draws nothing");
		f.farPanel->setTranslate(gui::point(150.f, 0.f));
		Quads in = f.frame();
		CHECK(in.size() == whole.size() && sameBox(boundsOf(in), 400.f, 300.f, 500.f, 400.f), "translated into its parent it draws whole");
		f.farPanel->setTranslate(gui::point(200.f, 0.f));
		in = f.frame();
		CHECK(!in.empty() && sameBox(boundsOf(in), 450.f, 300.f, 500.f, 400.f), "and half of it when half has come in");
		CHECK(f.log.errors.empty(), "clip: no errors");
	}

	void test_input()
	{
		Fixture f;
		if (!CHECK(f.loaded, "input: loads the stage"))
			return;
		f.showBox();
		f.frame();
		// the label takes the pointer as the box does
		f.tag->setIgnoreInputEvents(false);
		CHECK(f.system.getTargetWindow(gui::point(205.f, 145.f)) == f.box, "the pointer finds the box in its area");
		CHECK(f.system.getTargetWindow(gui::point(215.f, 115.f)) == f.tag, "and the label in its own");

		f.box->setTranslate(gui::point(200.f, 0.f));
		f.frame();
		CHECK(f.system.getTargetWindow(gui::point(205.f, 145.f)) == f.box, "a translated box still takes input in its area");
		CHECK(f.system.getTargetWindow(gui::point(405.f, 145.f)) != f.box, "and not where it draws");
		CHECK(f.box->hitTest(gui::point(205.f, 145.f)) && !f.box->hitTest(gui::point(405.f, 145.f)), "hitTest agrees");

		f.box->setTransformInput(true);
		CHECK(f.box->getTransformInput(), "TransformInput reads back");
		CHECK(f.system.getTargetWindow(gui::point(405.f, 145.f)) == f.box, "with TransformInput the box takes input where it draws");
		CHECK(f.system.getTargetWindow(gui::point(205.f, 145.f)) != f.box, "and not in its area");
		CHECK(f.system.getTargetWindow(gui::point(415.f, 115.f)) == f.tag, "its label follows it");
		CHECK(f.system.getTargetWindow(gui::point(215.f, 115.f)) != f.tag, "and has left its place");
		// the box itself gets the pointer in its own coordinates: a control
		// with the flag on places its caret or its thumb by them
		const gui::point inBox = f.box->transformToWndCoord(gui::point(410.f, 110.f)) - f.box->getArea().getPosition();
		CHECK(closeTo(inBox.x, 10.f) && closeTo(inBox.y, 10.f), "transformToWndCoord of the window with the flag maps through its own transform");
		const gui::point boxOnScreen = f.box->transformToRootCoord(f.box->getArea().getPosition());
		CHECK(closeTo(boxOnScreen.x, 400.f) && closeTo(boxOnScreen.y, 100.f), "and transformToRootCoord gives where it draws");

		// scaled about the centre 250 125: the box covers 150 75 350 175,
		// the label 170 95 330 135
		f.box->setTranslate(gui::point(0.f, 0.f));
		f.box->setScale(gui::point(2.f, 2.f));
		CHECK(f.system.getTargetWindow(gui::point(155.f, 80.f)) == f.box, "a scaled box takes input over all it draws");
		CHECK(f.system.getTargetWindow(gui::point(175.f, 100.f)) == f.tag, "a scaled label too");
		CHECK(f.system.getTargetWindow(gui::point(325.f, 130.f)) == f.tag, "to its other corner");
		CHECK(f.system.getTargetWindow(gui::point(335.f, 140.f)) == f.box, "and no further");
		CHECK(f.system.getTargetWindow(gui::point(145.f, 80.f)) != f.box, "nothing outside the scaled box");
		// a point of the window in its own coordinates, and back
		const gui::point local = f.tag->transformToWndCoord(gui::point(170.f, 95.f));
		CHECK(closeTo(local.x, 10.f) && closeTo(local.y, 10.f), "transformToWndCoord maps a drawn point into the parent");
		const gui::point root = f.tag->transformToRootCoord(gui::point(10.f, 10.f));
		CHECK(closeTo(root.x, 170.f) && closeTo(root.y, 95.f), "transformToRootCoord maps it back");

		// scaled to nothing, the box is nowhere
		f.box->setScale(gui::point(0.f, 0.f));
		CHECK(f.system.getTargetWindow(gui::point(250.f, 125.f)) != f.box && f.system.getTargetWindow(gui::point(250.f, 125.f)) != f.tag,
			"a box scaled to nothing takes no input");

		f.box->setScale(gui::point(1.f, 1.f));
		f.box->setTransformInput(false);
		CHECK(!f.box->hasRenderProps(), "input: the defaults free the storage");
		CHECK(f.system.getTargetWindow(gui::point(205.f, 145.f)) == f.box, "and the box is back in its area");

		// a window destroyed with TransformInput on leaves the others as they were
		gui::WindowBase* extra = f.system.createWindow(f.stage, "Extra", "Panel");
		if (!CHECK(extra != nullptr, "input: makes another panel"))
			return;
		extra->setArea(gui::Rect(600.f, 600.f, 700.f, 700.f));
		extra->setTransformInput(true);
		extra->setTranslate(gui::point(50.f, 0.f));
		CHECK(f.system.getTargetWindow(gui::point(740.f, 650.f)) == extra, "another window with TransformInput takes input where it draws");
		{
			gui::window_ptr keep = extra->ptr();
			extra->getParentConst()->remove(keep);
		}
		CHECK(f.system.getTargetWindow(gui::point(215.f, 115.f)) == f.tag, "after it is destroyed the others take input as before");
		CHECK(f.log.errors.empty(), "input: no errors");
	}

	// Cache modes hand the device the same quads: a transform set, changed
	// and taken away, with the cache off, on and in verify mode.
	void test_cache_modes()
	{
		std::vector<Quads> reference;
		auto drive = [](Fixture& f, std::vector<Quads>& out) {
			f.box->setVisible(true);
			f.clipper->setVisible(true);
			f.farPanel->setVisible(true);
			out.push_back(f.frame());
			f.box->setTranslate(gui::point(7.f, 3.f));
			out.push_back(f.frame());
			out.push_back(f.frame());
			f.box->setScale(gui::point(1.5f, 0.75f));
			f.tag->setOpacity(0.5f);
			out.push_back(f.frame());
			f.half->setTranslate(gui::point(30.f, -20.f));
			f.farPanel->setTranslate(gui::point(170.f, 10.f));
			out.push_back(f.frame());
			out.push_back(f.frame());
			f.box->setModulate(gui::Color(0.5f, 0.5f, 1.f, 0.5f));
			f.clipper->setTranslate(gui::point(-40.f, 0.f));
			out.push_back(f.frame());
			f.box->setTranslate(gui::point(0.f, 0.f));
			f.box->setScale(gui::point(1.f, 1.f));
			f.box->setModulate(gui::Color(1.f, 1.f, 1.f, 1.f));
			f.tag->setOpacity(1.f);
			out.push_back(f.frame());
			out.push_back(f.frame());
		};
		{
			Fixture off(gui::System::DrawCacheOff);
			if (!CHECK(off.loaded, "cache modes: loads the stage"))
				return;
			drive(off, reference);
		}
		Fixture on(gui::System::DrawCacheOn);
		std::vector<Quads> cached;
		drive(on, cached);
		bool same = cached.size() == reference.size();
		for (size_t n = 0; same && n < reference.size(); ++n)
		{
			same = cached[n].size() == reference[n].size();
			for (size_t i = 0; same && i < reference[n].size(); ++i)
				for (int k = 0; k < 4; ++k)
					if (cached[n][i].positions[k].x != reference[n][i].positions[k].x
						|| cached[n][i].positions[k].y != reference[n][i].positions[k].y
						|| cached[n][i].topLeftCol != reference[n][i].topLeftCol
						|| !(cached[n][i].texPosition == reference[n][i].texPosition))
						same = false;
		}
		CHECK(same, "the cache on hands the device the quads the cache off does");

		Fixture verify(gui::System::DrawCacheVerify);
		std::vector<Quads> verified;
		drive(verify, verified);
		CHECK(verify.system.getDrawCacheMismatchTotal() == 0, "verify mode finds no stale cache");
		CHECK(on.log.errors.empty() && verify.log.errors.empty(), "cache modes: no errors");
	}
}

int main(int argc, char** argv)
{
	if (argc < 2)
	{
		printf("usage: render_props_test <bin/data directory>\n");
		return 2;
	}
	g_root = argv[1];
	if (!g_root.empty() && g_root.back() != '/')
		g_root += '/';

	test_defaults();
	test_translate();
	test_scale();
	test_modulate();
	test_nested();
	test_clip();
	test_input();
	test_cache_modes();
	printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures ? 1 : 0;
}
