-- Script half of base/menu.xml.
-- The layout's inline handlers only log; these are the functions its
-- commented-out calls refer to.
ContextMenu = {
	State = {
	}
}

function ContextMenu.On_Load()
	print("ContextMenu.On_Load");
end

function ContextMenu.On_MenuClicked()
	print("ContextMenu.On_MenuClicked");
end
