-- Script half of guitest/test.xml, the control gallery.
-- Every handler writes what happened into a status label next to its control,
-- so a person can see the control work and guitest/controls.script can check it.

Gallery = {
	buttonClicks = 0,
	imageButtonClicks = 0,
	menuItems = { "First item", "Second item", "Third item" },
	-- the root window prints the type and name of the window under the cursor,
	-- outlined (Gallery.nameEffects, made in onLoad) so it reads over any control
	showWindowNames = true,
}

local function label(name)
	return gui:find(name)
end

local function percent(value)
	return tostring(math.floor(value * 100 + 0.5)) .. "%"
end

function Gallery.onLoad()
	local names = TextEffects()
	names.outlineColor = Color(0, 0, 0, 1)
	names.outlineWidth = 1
	Gallery.nameEffects = names
	gui.tooltipdelay = 0.5
	gui:loadWindow(gui.tooltip, "guitest/tooltip.xml")
	Gallery.loadStyles()
end

-- Button and image button ----------------------------------------------------

function Gallery.onButton()
	Gallery.buttonClicks = Gallery.buttonClicks + 1
	label("TestWindow.ButtonStatus").text = "clicked " .. Gallery.buttonClicks .. " time(s)"
end

function Gallery.onImageButton()
	Gallery.imageButtonClicks = Gallery.imageButtonClicks + 1
	label("TestWindow.ImageButtonStatus").text = "image: clicked " .. Gallery.imageButtonClicks .. " time(s)"
end

-- Check boxes -----------------------------------------------------------------

function Gallery.onCheck()
	local first = gui:find("TestWindow.TestCheck").checked
	local second = gui:find("TestWindow.TestCheck2").checked
	local text = "checked: none"
	if first and second then
		text = "checked: both"
	elseif first then
		text = "checked: first"
	elseif second then
		text = "checked: second"
	end
	label("TestWindow.CheckStatus").text = text
end

-- Key binder ------------------------------------------------------------------

function Gallery.onKeyBind()
	local args = to_bindargs(eventArgs)
	local text
	if args.isKbd then
		text = "bound to key " .. tostring(args.kbutton)
	elseif args.isWheel then
		text = "bound to wheel " .. tostring(args.mwheel)
	else
		text = "bound to mouse button " .. tostring(args.mbutton)
	end
	this.text = text
end

-- Text and states ---------------------------------------------------------------

function Gallery.toggleMore()
	local more = label("TestWindow5")
	more.visible = not more.visible
	if more.visible then
		more:moveToFront()
	end
end

function Gallery.fillNotes()
	this.text = "A text box keeps as many lines as you type.\n"
		.. "Return starts a line, Up and Down move between lines, and a long line wraps "
		.. "to the width of the box without a line break of its own.\n"
		.. "Typing goes back a word at a time with Z and the command key; Shift with them, "
		.. "or Control and Y, puts it back.\n"
		.. "The scroll bar follows the caret, and the wheel scrolls three lines.\n"
		.. "The last line."
end

function Gallery.onNotes()
	local box = to_editbox(this)
	label("TestWindow5.NotesStatus").text = box.lineCount .. " lines, "
		.. (box.canUndo and "undo ready" or "nothing to undo")
		.. (box.canRedo and ", redo ready" or "")
end

function Gallery.onEnableAll()
	local on = to_checkbox(this).checked
	for _, name in ipairs({ "DisabledButton", "DisabledCheck", "DisabledEdit", "DisabledSlider" }) do
		label("TestWindow5." .. name).enabled = on
	end
end

-- Tabs and radio buttons -------------------------------------------------------

function Gallery.toggleTabs()
	local tabs = label("TabsWindow")
	tabs.visible = not tabs.visible
	if tabs.visible then
		tabs:moveToFront()
	end
end

-- "tab: General, difficulty: Normal": the tab shown and the checked button of
-- the group on the General page
function Gallery.tabStatus()
	local tabs = to_tabcontainer(gui:find("TabsWindow.Tabs"))
	local checked = to_radiobutton(gui:find("TabsWindow.Tabs.General.Easy")):checkedInGroup()
	label("TabsWindow.TabStatus").text = "tab: " .. tabs.selectedPage.name
		.. ", difficulty: " .. (checked and checked.name or "none")
end

function Gallery.onTab()
	Gallery.tabStatus()
end

function Gallery.onRadio()
	Gallery.tabStatus()
end

-- Combo box -------------------------------------------------------------------

function Gallery.fillCombo()
	for _, colour in ipairs({ "Red", "Green", "Blue", "Yellow" }) do
		this:AddItem(colour)
	end
end

-- Slider, progress bars and scroll bar ---------------------------------------

function Gallery.onSlider()
	local value = this.scroll
	label("TestWindow2.SliderValue").text = percent(value)
	-- gui:find returns a plain window: cast it to reach the progress property
	to_progress(gui:find("TestWindow2.TestProgress")).progress = value
	to_progress(gui:find("TestWindow2.TestSigned")).progress = value * 2 - 1
	to_progress(gui:find("TestWindow2.TestImageBar")).progress = value
end

function Gallery.onScroll()
	label("TestWindow2.ScrollValue").text = "at " .. percent(this.scroll)
end

-- Lists -----------------------------------------------------------------------

function Gallery.fillList()
	for _, name in ipairs({ "Apple 😋", "Banana 😊", "Cherry 😍", "Damson 😐", "Elderberry 😮", "Fig 🐱" }) do
		this:addItem(name)
	end
end

function Gallery.onListClick()
	local args = to_mouseargs(eventArgs)
	if args.mstate ~= EventArgs.Up then return end
	local item = this:getSelectedItem()
	if item ~= nil then
		label("TestWindow3.ListStatus").text = "picked " .. item.text
	end
end

function Gallery.fillCategories()
	local groups = {
		{ "Fruit", { "Apple", "Banana" } },
		{ "Vegetables", { "Carrot", "Leek", "Onion" } },
	}
	for _, group in ipairs(groups) do
		local category = this:getCategoryByIndex(this:addCategory(group[1]))
		for _, name in ipairs(group[2]) do
			local item = gui:createWindow(this, group[1] .. "." .. name, "Label")
			item.font = "Default"
			item.formatting = Font.LeftAligned
			item.area = Rect(0, 0, 120, 16)
			item.text = name
			category:add(item)
		end
		category:expand()
	end
end

-- Markup text -----------------------------------------------------------------

function Gallery.fillMarkup()
	this.text = "Markup text mixes styles in one block: "
		.. "[color=FFC02020]red[/color], [color=FF207020]green[/color] and [color=FF2040C0]blue[/color] words, "
		.. "[b]bold[/b] and [i]italic[/i] spans, an image [img=skin,PlusNormal][/img] in the line, "
		.. "a [url=link,1][color=FF2040C0]first link[/color][/url] and a [url=link,2][color=FF2040C0]second link[/color][/url] to click, "
		.. "a [tt=1][color=FF806000]word with a tooltip[/color][/tt] "
		.. "and emoji in the flow: 😀 😂 😍 ❤ ★ ☀ ✈ ✌ 🐱."
		.. "[*]a list item"
		.. "[*]another list item"
end

function Gallery.onMarkupClick()
	local args = to_markupargs(eventArgs)
	-- take the press too: left unhandled it would start a drag of the frame
	-- window, and the release would never reach the link
	args.handled = true
	if args.mstate ~= EventArgs.Up then return end
	label("TestWindow3.MarkupStatus").text = "clicked " .. args.type .. " " .. tostring(args.id)
end

-- Tooltip ---------------------------------------------------------------------

-- The system tooltip is an empty window: guitest/tooltip.xml gives it a panel
-- and a label, which are sized to the text and put next to the cursor here.
function Gallery.showTooltip(text)
	local tooltip = gui.tooltip
	local panel = tooltip:find("TooltipPanel")
	if panel == nil then return end

	local caption = panel:find("TooltipText")
	local width = #text * 6 + 16
	local pos = gui.cursor.position

	-- the window is larger than the panel: room for the panel's shadow
	local margin = 12
	local left, top = pos.x + 14 - margin, pos.y + 18 - margin

	caption.text = text
	caption.forecolor = gui:schemeColor("tooltipText", Color(0, 0, 0, 1))
	caption.area = Rect(8, 4, width - 8, 20)
	panel.area = Rect(margin, margin, margin + width, margin + 24)
	tooltip.area = Rect(left, top, left + width + 2 * margin, top + 24 + 2 * margin)
	Gallery.tooltipText = text
end

function Gallery.hideTooltip()
	Gallery.tooltipText = nil
end

-- Context menu ----------------------------------------------------------------

function Gallery.onRootMouseButton()
	local args = to_mouseargs(eventArgs)
	if args.mbutton == EventArgs.Right and args.mstate == EventArgs.Up then
		ContextMenu.show(Gallery.menuItems)
		gui.menu:addScriptEventHandler("On_MenuClicked", "Gallery.onMenu()")
		args.handled = true
	end
end

function Gallery.onMenu()
	local args = to_menuargs(eventArgs)
	if args.mstate == EventArgs.Up then
		local item = gui.menu:getItem(args.id)
		local text = item ~= nil and item.text or tostring(args.id)
		label("Notes.MenuStatus").text = "Context menu: chose \"" .. text .. "\""
		gui.menu:hide()
	end
	args.handled = true
end

-- Animation -------------------------------------------------------------------

-- Each button starts one animation on the sample panel; nothing moves before a
-- click. The status label names the animation that ended last.
local function sample()
	return gui:find("Animation.Sample")
end

local function animationDone(name)
	return function(finished)
		label("Animation.Status").text = name .. (finished and ": done" or ": stopped")
	end
end

-- A press: down fast, then a spring back that passes the size and settles.
function Gallery.onPop()
	sample():animate{ Scale = 0.96, duration = 0.08, easing = "quad-out",
		onDone = function(finished)
			if not finished then return end
			sample():animate{ Scale = 1, duration = 0.25, easing = "back-out", onDone = animationDone("pop") }
		end }
end

-- The other three go to their far value on one click and back on the next.
function Gallery.onFade()
	Gallery.faded = not Gallery.faded
	sample():animate{ Opacity = Gallery.faded and 0.25 or 1, duration = 0.3, onDone = animationDone("fade") }
end

function Gallery.onSlide()
	Gallery.slid = not Gallery.slid
	sample():animate{ Translate = Point(Gallery.slid and 24 or 0, 0), duration = 0.3, easing = "ease-out",
		onDone = animationDone("slide") }
end

function Gallery.onColour()
	Gallery.tinted = not Gallery.tinted
	sample():animate{ Backcolor = Gallery.tinted and Color(0.5, 0.75, 1, 1) or Color(1, 1, 1, 1), duration = 0.3,
		onDone = animationDone("colour") }
end

-- Styles ----------------------------------------------------------------------

-- The two values Theme swaps $accent between: the first button's colour.
Gallery.accents = { "0.5 0.75 1 1", "0.5 1 0.5 1" }
Gallery.accent = 1

-- The row's sheet, loaded once into the app layer with its variable set. The
-- buttons pick their colours up at the next frame.
function Gallery.loadStyles()
	gui:setVar("accent", Gallery.accents[Gallery.accent])
	assert(gui:loadStyles("guitest/styles/gallery.styles", "app"), "gallery.styles did not load")
end

-- A theme switch: one variable changes, and the windows whose rules use it are
-- styled again.
function Gallery.onTheme()
	Gallery.accent = 3 - Gallery.accent
	gui:setVar("accent", Gallery.accents[Gallery.accent])
end

-- Property inspector ---------------------------------------------------------

-- Shows the properties of the named window in the Inspector window.
function Gallery.inspect(name)
	local target = gui:find(name)
	assert(target ~= nil, "no window named " .. name)
	local inspector = gui:find("Inspector")
	to_propertylist(gui:find("Inspector.Pane.Properties")).target = target
	to_framewindow(inspector).caption = "Inspector: " .. name
	inspector.visible = true
end

-- Scrolls the Inspector so that the row of the named property shows: at the
-- top of the pane, or as near to it as the scroll bar goes.
function Gallery.showProperty(name)
	local row = gui:find("Inspector.Pane.Properties._Row" .. name)
	assert(row ~= nil, "no row for " .. name)
	local hidden = gui:find("Inspector.Pane.Properties").area.size.height - gui:find("Inspector.Pane").area.size.height
	local scroll = 0
	if hidden > 0 then scroll = math.min(1, row.area.position.y / hidden) end
	to_scrollbar(gui:find("Inspector.Pane.scrollbar")).scroll = scroll
end

-- Checks for guitest/controls.script ------------------------------------------

-- Fails (and so fails the script line) unless the label reads 'text'.
function Gallery.expect(name, text)
	local wnd = gui:find(name)
	assert(wnd ~= nil, "no window named " .. name)
	assert(wnd.text == text, name .. " reads \"" .. tostring(wnd.text) .. "\", expected \"" .. text .. "\"")
end

-- Fails unless the property of the named window reads 'text', as the
-- Inspector would show it. The Inspector's list does the reading (scripts have
-- no call that reads a property by name) and gets its own target back.
function Gallery.expectProperty(name, property, text)
	local wnd = gui:find(name)
	assert(wnd ~= nil, "no window named " .. name)
	local list = to_propertylist(gui:find("Inspector.Pane.Properties"))
	local before = list.target
	list.target = wnd
	local value = list:getValue(property)
	list.target = before
	assert(value == text, name .. " has " .. property .. " \"" .. tostring(value) .. "\", expected \"" .. text .. "\"")
end

-- Fails unless the first number in the label lies in lo..hi. For values set
-- by dragging, where the exact figure is not the point.
function Gallery.expectBetween(name, lo, hi)
	local wnd = gui:find(name)
	assert(wnd ~= nil, "no window named " .. name)
	local value = tonumber(string.match(wnd.text, "%-?%d+"))
	assert(value ~= nil and value >= lo and value <= hi,
		name .. " reads \"" .. tostring(wnd.text) .. "\", expected " .. lo .. " to " .. hi)
end
