-- Script half of base/menu.xml, the context menu the system owns (gui.menu).
-- A menu has no items of its own: scripts fill it and show it at the cursor.
ContextMenu = {
}

-- Replaces the menu's items with 'items', a list of strings or of tables
-- { text = "...", icon = image or nil }, and shows the menu at the cursor.
function ContextMenu.show(items)
	local menu = gui.menu;
	menu:clear();
	for _, entry in ipairs(items) do
		local item = MenuItem();
		if type(entry) == "table" then
			item.text = entry.text;
			if entry.icon ~= nil then item.icon = entry.icon end
		else
			item.text = entry;
		end
		-- the scheme may name its skin's colours
		item.col = gui:schemeColor("menuText", Color(0, 0, 0, 1));
		item.selcol = gui:schemeColor("menuSelectedText", Color(1, 1, 1, 1));
		menu:addItem(item);
	end
	menu:show(Point(0, 0));
end

-- Default click handler: closes the menu when the button is released.
function ContextMenu.On_MenuClicked()
	local args = to_menuargs(eventArgs);
	if args.mstate == EventArgs.Up then
		gui.menu:hide();
	end
	args.handled = true;
end
