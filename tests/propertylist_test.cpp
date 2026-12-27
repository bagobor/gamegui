// PropertyList: the text forms of the property types, the rows a window's
// properties make, edits through the rows and through setValue, a target
// that changes or goes away, and the Luau binding. Argument: the bin/data
// directory.

#include "guilib.h"
#include "src/checkbox.h"
#include "src/editbox.h"
#include "src/imageops.h"
#include "src/label.h"
#include "src/properties.h"
#include "src/propertylist.h"
#include "test_support.h"

#include <algorithm>
#include <cstdio>
#include <sstream>
#include <string>
#include <vector>

using namespace test_support;

namespace
{
	std::string g_root;

	struct Fixture
	{
		CollectingLog log;
		NullDevice device;
		gui::filesystem_ptr fs;
		gui::Renderer renderer;
		gui::System system;

		Fixture()
			: fs(std::make_shared<DiskFilesystem>(g_root))
			, renderer(device, fs)
			, system(renderer, "default", nullptr, log)
		{
		}

		~Fixture()
		{
			if (!log.errors.empty())
				CHECK(false, "no errors logged");
		}

		gui::PropertyList* list()
		{
			return dynamic_cast<gui::PropertyList*>(
				system.createWindow(&system.getRootWindow(), "List", "PropertyList"));
		}

		gui::Checkbox* checkbox()
		{
			gui::WindowBase* w = system.loadXml(system.getRootWindow(), "base\\checkbox.xml");
			if (w) w->setName("Box");
			return dynamic_cast<gui::Checkbox*>(w);
		}
	};

	template<class T>
	std::string write(const T& v)
	{
		std::ostringstream os;
		os << v;
		return os.str();
	}

	template<class T>
	bool read(const std::string& text, T& v)
	{
		return props::aux::from_text(text, v);
	}

	bool has(const std::vector<std::string>& names, const std::string& name)
	{
		return std::find(names.begin(), names.end(), name) != names.end();
	}

	gui::Editbox* editor(gui::PropertyList& list, const std::string& property)
	{
		gui::WindowBase* row = list.findChildWindow("_Row" + property);
		return row ? dynamic_cast<gui::Editbox*>(row->findChildWindow("_Value")) : nullptr;
	}

	void test_text_forms()
	{
		gui::point p;
		// props refuses space in front of a value; setPropertyText trims it
		CHECK(read("10  -2.5 ", p) && p.x == 10.f && p.y == -2.5f && write(p) == "10 -2.5", "point reads and writes");
		CHECK(!read("10", p) && !read("1 2 3", p) && !read("1 x", p) && !read("", p) && p.x == 10.f, "point rejects other text");

		gui::Size s;
		CHECK(read("120 30", s) && s.width == 120.f && write(s) == "120 30", "Size reads and writes");

		gui::Rect r;
		CHECK(read("1 2 3 4", r) && r.m_left == 1.f && r.m_bottom == 4.f && write(r) == "1 2 3 4", "Rect is left top right bottom");
		CHECK(!read("1 2 3", r) && !read("1 2 3 nan", r) && !read("-1", r), "Rect wants four finite numbers, or one");
		CHECK(read("8", r) && r.m_left == 8.f && r.m_top == 8.f && r.m_right == 8.f && r.m_bottom == 8.f, "one number is all four, as in XML");

		gui::Color c;
		CHECK(read("1 0 0", c) && c.getRed() == 1.f && c.getAlpha() == 1.f, "Color reads three numbers, alpha 1");
		CHECK(read("0 0.5 1 0.25", c) && write(c) == "0 0.5 1 0.25", "Color reads and writes four");
		CHECK(!read("red", c), "Color rejects a name");

		gui::SizeRule rule;
		CHECK(read("grow 10 200", rule) && rule.kind == gui::SizeRule::Grow && rule.max == 200.f, "SizeRule reads");
		CHECK(read(write(rule), rule) && rule.kind == gui::SizeRule::Grow && rule.min == 10.f, "SizeRule round-trips");
		CHECK(!read("wide", rule), "SizeRule rejects other text");

		gui::LayoutDirection d = gui::LayoutNone;
		CHECK(read("column", d) && d == gui::LayoutColumn && write(d) == "column", "LayoutDirection reads and writes");
		CHECK(!read("diagonal", d) && d == gui::LayoutColumn, "LayoutDirection rejects other text");

		gui::TextFormatting f = gui::LeftAligned;
		CHECK(read("WordWrapCentred", f) && f == gui::WordWrapCentred && write(f) == "WordWrapCentred", "TextFormatting reads and writes");
		CHECK(!read("centred", f), "TextFormatting is case sensitive, like XML");
	}

	void test_rows()
	{
		Fixture fx;
		gui::PropertyList* list = fx.list();
		gui::Checkbox* box = fx.checkbox();
		if (!CHECK(list && box, "rows: makes a list and a checkbox")) return;

		CHECK(list->getPropertyNames().empty() && list->getTarget() == nullptr, "an empty list has no rows");
		list->setTarget(box);
		const std::vector<std::string> names = list->getPropertyNames();
		CHECK(list->getTarget() == box, "the target is kept");
		CHECK(!names.empty() && names.front() == "AcceptDrop" && std::is_sorted(names.begin(), names.end()),
			"the rows are in alphabetical order, base classes' included");
		CHECK(has(names, "Text") && has(names, "Font") && has(names, "Pos") && has(names, "Visible") && has(names, "Width"),
			"the bases' properties follow");
		CHECK(!has(names, "Progress") && !has(names, "Title"), "no other class's properties");

		CHECK(list->getValue("Type") == "Checkbox", "Type shows the class");
		gui::WindowBase* typeRow = list->findChildWindow("_RowType");
		CHECK(typeRow && dynamic_cast<gui::Label*>(typeRow->findChildWindow("_Value"))
			&& !dynamic_cast<gui::Editbox*>(typeRow->findChildWindow("_Value")), "a read-only property is plain text");
		CHECK(!list->setValue("Type", "Label") && list->getValue("Type") == "Checkbox", "and cannot be set");
		CHECK(dynamic_cast<gui::Checkbox*>(list->findChildWindow("_RowVisible")->findChildWindow("_Value")) != nullptr,
			"a bool is a checkbox");
		CHECK(editor(*list, "Pos") != nullptr, "anything else is a text box");
		CHECK(list->getValue("Nothing").empty() && !list->setValue("Nothing", "1"), "no row, no value");

		list->setLabelWidth(80.f);
		CHECK(list->getLabelWidth() == 80.f, "LabelWidth is kept");
		list->setLabelWidth(-1.f);
		CHECK(list->getLabelWidth() == 80.f, "a negative LabelWidth is refused");

		// another target replaces the rows
		gui::WindowBase* plain = fx.system.createWindow(&fx.system.getRootWindow(), "Plain", "WindowBase");
		list->setTarget(plain);
		CHECK(list->getValue("Type") == "WindowBase" && !has(list->getPropertyNames(), "Checked"), "a new target, new rows");
		list->setTarget(nullptr);
		CHECK(list->getPropertyNames().empty(), "no target, no rows");
	}

	void test_edits()
	{
		Fixture fx;
		fx.log.quiet = true;
		gui::PropertyList* list = fx.list();
		gui::Checkbox* box = fx.checkbox();
		if (!CHECK(list && box, "edits: makes a list and a checkbox")) return;
		list->setTarget(box);

		CHECK(list->setValue("Pos", "10 20") && box->getPosition() == gui::point(10.f, 20.f), "setValue sets the property");
		CHECK(list->getValue("Pos") == "10 20", "and the row shows it");
		CHECK(!list->setValue("Pos", "10") && box->getPosition() == gui::point(10.f, 20.f), "text it cannot take is refused");
		CHECK(list->setValue("Backcolor", "1 0 0") && box->getBackColor().getRed() == 1.f && box->getBackColor().getGreen() == 0.f,
			"a colour");
		CHECK(list->setValue("Width", "grow") && box->getLayoutWidth().kind == gui::SizeRule::Grow, "a size rule");
		CHECK(list->setValue("Formatting", "Centred") && box->getTextFormatting() == gui::Centred, "a text formatting");
		CHECK(list->setValue("Spacing", "0.5") && list->getValue("Spacing") == "0.5", "a float shows short");
		CHECK(list->setValue("Checked", "1") && box->isChecked() && list->getValue("Checked") == "1", "a bool");

		// through the text box: Return commits
		gui::Editbox* text = editor(*list, "Text");
		if (!CHECK(text != nullptr, "finds the Text box")) return;
		text->setText("hello");
		text->onKeyboardButton(gui::EventArgs::K_RETURN, gui::EventArgs::Down);
		CHECK(box->getText() == "hello", "Return commits a text box");

		// text it cannot take comes back as the value, with a warning
		gui::Editbox* pos = editor(*list, "Pos");
		const size_t warnings = fx.log.warnings.size();
		pos->setText("abc");
		pos->onKeyboardButton(gui::EventArgs::K_RETURN, gui::EventArgs::Down);
		CHECK(box->getPosition() == gui::point(10.f, 20.f) && pos->getText() == "10 20", "bad text is replaced by the value");
		CHECK(fx.log.warnings.size() == warnings + 1, "and logs a warning");

		// space around typed text is not part of the value, except in a string
		pos->setText(" 12 30 ");
		pos->onKeyboardButton(gui::EventArgs::K_RETURN, gui::EventArgs::Down);
		CHECK(box->getPosition() == gui::point(12.f, 30.f) && pos->getText() == "12 30", "space around a typed point is dropped");
		CHECK(list->setValue("Spacing", " 0.25\t") && list->getValue("Spacing") == "0.25", "and around a number");
		CHECK(list->setValue("Checked", " 0 ") && !box->isChecked(), "and around a bool");
		CHECK(list->setValue("Text", " two ") && box->getText() == " two " && list->setValue("Text", "hello"), "a string keeps its spaces");
		CHECK(!list->setValue("Spacing", "nan") && !list->setValue("Spacing", "inf") && !list->setValue("Spacing", "-inf")
			&& list->getValue("Spacing") == "0.25", "a number must be finite");

		// losing the focus commits too
		gui::Editbox* name = editor(*list, "Name");
		fx.system.queryInputFocus(name);
		name->setText("Renamed");
		fx.system.queryInputFocus(nullptr);
		CHECK(box->getName() == "Renamed", "losing the focus commits a text box");

		// a checkbox row commits when toggled
		gui::Checkbox* visible = dynamic_cast<gui::Checkbox*>(list->findChildWindow("_RowVisible")->findChildWindow("_Value"));
		if (!CHECK(visible && visible->isChecked(), "Visible shows checked")) return;
		fx.system.queryInputFocus(visible);
		visible->onKeyboardButton(gui::EventArgs::K_SPACE, gui::EventArgs::Down);
		visible->onKeyboardButton(gui::EventArgs::K_SPACE, gui::EventArgs::Up);
		CHECK(!box->getVisible(), "toggling a checkbox row commits it");

		// the list follows the target
		box->setPosition(gui::point(5.f, 6.f));
		CHECK(list->getValue("Pos") == "5 6", "moving the target refreshes the list");
		box->setSize(gui::Size(70.f, 12.f));
		CHECK(list->getValue("Size") == "70 12", "resizing it too");
		box->setText("changed");
		CHECK(list->getValue("Text") == "hello", "other changes wait for refresh()");
		list->refresh();
		CHECK(list->getValue("Text") == "changed", "which reads them");

		// a text box being typed in keeps its text
		fx.system.queryInputFocus(pos);
		pos->setText("7");
		box->setPosition(gui::point(8.f, 9.f));
		CHECK(pos->getText() == "7", "a focused text box is not overwritten");
		fx.system.queryInputFocus(nullptr);
		CHECK(box->getPosition() == gui::point(8.f, 9.f) && pos->getText() == "8 9", "and its bad text is undone on leaving");
	}

	struct Custom : gui::WindowBase
	{
		explicit Custom(gui::System& sys) : gui::WindowBase(sys, "Custom") {}
		static const char* GetType() { return "Custom"; }
		const char* getType() const override { return GetType(); }
	};

	void test_targets()
	{
		Fixture fx;
		gui::PropertyList* list = fx.list();
		if (!CHECK(list != nullptr, "targets: makes a list")) return;

		// a class with no properties of its own shows WindowBase's
		auto custom = std::make_shared<Custom>(fx.system);
		fx.system.getRootWindow().add(custom);
		list->setTarget(custom.get());
		CHECK(list->getValue("Type") == "Custom" && list->getValue("Name") == "Custom", "an unregistered class shows WindowBase's");
		CHECK(list->setValue("Size", "40 50") && custom->getSize() == gui::Size(40.f, 50.f), "and edits them");

		// the list can show itself
		list->setTarget(list);
		CHECK(list->getValue("Type") == "PropertyList" && has(list->getPropertyNames(), "LabelWidth"), "a list shows its own properties");
		CHECK(list->setValue("LabelWidth", "90") && list->getLabelWidth() == 90.f, "and edits them");

		// a target that is destroyed empties the list at once
		list->setTarget(custom.get());
		fx.system.getRootWindow().remove(custom);
		custom.reset();
		CHECK(list->getTarget() == nullptr, "a destroyed target is gone");
		CHECK(list->getPropertyNames().empty() && list->getValue("Type").empty()
			&& list->findChildWindow("_RowType") == nullptr, "and so are its rows");
	}

	void test_checked_edits()
	{
		Fixture fx;
		fx.log.quiet = true;
		gui::PropertyList* list = fx.list();
		gui::Checkbox* box = fx.checkbox();
		if (!CHECK(list && box, "checked: makes a list and a checkbox")) return;
		list->setTarget(box);

		// a range the property declares is enforced
		CHECK(list->setValue("Transition", "0.25") && list->getValue("Transition") == "0.25", "Transition takes 0.25");
		CHECK(!list->setValue("Transition", "70") && !list->setValue("Transition", "-1")
			&& list->getValue("Transition") == "0.25", "but nothing outside 0..60");
		// Padding takes one number for all four sides, as in XML
		CHECK(list->setValue("Padding", "8") && list->getValue("Padding") == "8 8 8 8", "Padding takes one number");
		// a float that %g would round keeps its value
		CHECK(list->setValue("Pos", "1234567.5 0") && box->getPosition().x == 1234567.5f
			&& list->getValue("Pos") == "1234567.5 0", "a long float is shown in full");

		// a box nobody typed in sets nothing when it loses the focus
		gui::Editbox* pos = editor(*list, "Pos");
		if (!CHECK(pos != nullptr, "checked: finds the Pos box")) return;
		box->setPosition(gui::point(1.f, 2.f));
		fx.system.queryInputFocus(pos);
		box->setPosition(gui::point(3.f, 4.f));
		fx.system.queryInputFocus(nullptr);
		CHECK(box->getPosition() == gui::point(3.f, 4.f) && pos->getText() == "3 4",
			"an unchanged box does not move the window back");

		// clicking inside the focused box keeps it open
		fx.system.queryInputFocus(pos);
		pos->setText("9 9");
		fx.system.queryInputFocus(pos);
		CHECK(box->getPosition() == gui::point(3.f, 4.f) && pos->getText() == "9 9", "focusing the focused box commits nothing");
		fx.system.queryInputFocus(nullptr);
		CHECK(box->getPosition() == gui::point(9.f, 9.f), "leaving it does");

		// an edit whose handler changes the list's target: the rows go while
		// the editor is still sending
		box->addScriptEventHandler("On_Hide", "to_propertylist(gui:find(\"List\")):setTarget(nil)");
		gui::Checkbox* visible = dynamic_cast<gui::Checkbox*>(list->findChildWindow("_RowVisible")->findChildWindow("_Value"));
		if (!CHECK(visible != nullptr, "checked: finds the Visible box")) return;
		fx.system.queryInputFocus(visible);
		visible->onKeyboardButton(gui::EventArgs::K_SPACE, gui::EventArgs::Down);
		visible->onKeyboardButton(gui::EventArgs::K_SPACE, gui::EventArgs::Up);
		CHECK(!box->getVisible() && list->getTarget() == nullptr && list->getPropertyNames().empty(),
			"a handler may clear the list during an edit");
		list->setTarget(box);
		CHECK(list->getValue("Visible") == "0", "and the list works afterwards");
	}

	void test_window_fixes()
	{
		Fixture fx;
		// every image format reads and writes under its own name
		const gui::ImageOps all[] = { gui::ImageOps::Stretch, gui::ImageOps::Tile, gui::ImageOps::None,
			gui::ImageOps::Zoom, gui::ImageOps::Center };
		bool round = true;
		for (gui::ImageOps op : all)
		{
			gui::ImageOps back = gui::ImageOps::Tile;
			round = round && gui::StringToImageOps(gui::ImageOpsToString(op), back) && back == op;
		}
		CHECK(round, "ImageOps round-trip");
		gui::ImageOps kept = gui::ImageOps::Zoom;
		CHECK(!gui::StringToImageOps("Sideways", kept) && kept == gui::ImageOps::Zoom, "an unknown format is refused");

		// Numeric keeps text that is a number
		gui::Editbox* edit = dynamic_cast<gui::Editbox*>(fx.system.loadXml(fx.system.getRootWindow(), "base\\editbox.xml"));
		if (!CHECK(edit != nullptr, "window fixes: makes an editbox")) return;
		edit->setText("12");
		edit->setNumeric(true);
		CHECK(edit->getText() == "12", "Numeric keeps a number");
		edit->setNumeric(true);
		edit->setNumeric(false);
		edit->setText("ab");
		edit->setNumeric(true);
		CHECK(edit->getText().empty(), "and clears other text");

		// Spacing is the label's own, not its shared font's
		gui::Checkbox* a = fx.checkbox();
		gui::Label* b = dynamic_cast<gui::Label*>(fx.system.loadXml(fx.system.getRootWindow(), "base\\label.xml"));
		if (!CHECK(a && b, "window fixes: makes two labels")) return;
		b->setText("Wide text");
		const gui::Size before = b->getPreferredSize();
		a->setSpacing(3.f);
		CHECK(a->getSpacing() == 3.f && b->getPreferredSize() == before, "Spacing on one label leaves the others alone");
	}

	void test_script()
	{
		Fixture fx;
		gui::PropertyList* list = fx.list();
		gui::Checkbox* box = fx.checkbox();
		if (!CHECK(list && box, "script: makes a list and a checkbox")) return;
		const char* chunk = R"(
			local list = to_propertylist(gui:find("List"))
			assert(list ~= nil, "to_propertylist")
			local box = gui:find("Box")
			list.target = box
			assert(list.target.name == "Box", "target")
			local names = list:getPropertyNames()
			assert(names[1] == "AcceptDrop", "names")
			assert(list:getValue("Type") == "Checkbox", "getValue")
			assert(list:setValue("Pos", "3 4"), "setValue")
			assert(not list:setValue("Pos", "x"), "setValue refuses")
			box.text = "from script"
			list:refresh()
			assert(list:getValue("Text") == "from script", "refresh")
			list.labelwidth = 64
			assert(list.labelwidth == 64, "labelwidth")
			list:setTarget(nil)
			assert(list:getTarget() == nil and #list:getPropertyNames() == 0, "cleared")
		)";
		CHECK(fx.system.getScriptSystem().ExecuteString(chunk, "propertylist_script"), "the Luau binding works");
		CHECK(box->getPosition() == gui::point(3.f, 4.f), "a script edit reaches the window");
	}

	/// The text of a row's name cell.
	std::string nameCell(gui::PropertyList& list, const std::string& property)
	{
		gui::WindowBase* row = list.findChildWindow("_Row" + property);
		gui::Label* name = row ? dynamic_cast<gui::Label*>(row->findChildWindow("_Name")) : nullptr;
		return name ? name->getText() : std::string("(no row)");
	}

	void test_style_marks()
	{
		{
			Fixture fx;
			gui::PropertyList* list = fx.list();
			gui::Checkbox* box = fx.checkbox();
			if (!CHECK(list && box, "marks: makes a list and a checkbox")) return;
			fx.system.styles().addSheet(gui::StyleSheet::parseText(fx.system,
				"<Styles><Style select=\"Checkbox\"><Backcolor>1 0 0 1</Backcolor></Style></Styles>", "marks.styles"));
			fx.system.styles().setLocalStyle(*box, 0, "Forecolor", "0 1 0 1");
			fx.system.updateStyles();
			list->setTarget(box);
			CHECK(nameCell(*list, "Backcolor") == "Backcolor (styled)", "marks: a styled property");
			CHECK(nameCell(*list, "Forecolor") == "Forecolor (own)", "marks: an own value");
			CHECK(nameCell(*list, "Pos") == "Pos", "marks: a property no style touches");
			CHECK(list->getValue("Backcolor") == "1 0 0 1", "marks: the value cell is unchanged");
		}
		{
			Fixture fx;
			if (!CHECK(fx.system.loadXml("guitest/test.xml") != nullptr, "marks: the gallery loads")) return;
			fx.system.getScriptSystem().ExecuteString("Gallery.inspect('Layouts')", "marks");
			fx.system.draw();
			gui::PropertyList* list = dynamic_cast<gui::PropertyList*>(fx.system.find("Inspector.Pane.Properties"));
			if (!CHECK(list && list->getTarget(), "marks: the gallery's inspector has a target")) return;
			bool plain = !list->getPropertyNames().empty();
			for (const std::string& name : list->getPropertyNames())
				plain = plain && nameCell(*list, name) == name;
			CHECK(plain, "marks: with no style data the gallery's rows read as before");
		}
	}

	void test_xml()
	{
		Fixture fx;
		if (!CHECK(fx.system.loadXml("guitest/layout/propertylist.xml") != nullptr, "xml: loads")) return;
		gui::PropertyList* list = dynamic_cast<gui::PropertyList*>(fx.system.find("Inspector"));
		if (!CHECK(list != nullptr, "xml: makes a PropertyList")) return;
		CHECK(list->getLabelWidth() == 70.f, "xml: LabelWidth");
		list->setTarget(fx.system.find("Subject"));
		fx.system.draw();
		const size_t rows = list->getPropertyNames().size();
		CHECK(rows > 10 && list->getSize().height >= rows * 22.f, "xml: the list is as high as its rows");
		gui::WindowBase* first = list->findChildWindow("_RowText");
		CHECK(first && first->getSize().width > 150.f, "xml: rows fill the width");
		CHECK(fx.log.warnings.empty(), "xml: no warnings");
	}
}

int main(int argc, char** argv)
{
	if (argc < 2)
	{
		printf("usage: propertylist_test <bin/data directory>\n");
		return 1;
	}
	setvbuf(stdout, nullptr, _IONBF, 0);
	g_root = argv[1];
	if (g_root.empty() || g_root[g_root.size() - 1] != '/')
		g_root += '/';

	test_text_forms();
	test_rows();
	test_edits();
	test_targets();
	test_checked_edits();
	test_window_fixes();
	test_script();
	test_xml();
	test_style_marks();

	printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures ? 1 : 0;
}
