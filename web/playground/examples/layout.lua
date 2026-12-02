-- layout.xml runs this file before any of its handlers fire.
-- Hiding a window or changing a layout property re-solves the layout before
-- the next frame is drawn; updateLayout() solves at once.

Demo = {}

function Demo.toggle()
	local grow = gui:find("Layout.Panels.Grow")
	grow.visible = not grow.visible		-- a hidden child is skipped
	this.text = grow.visible and "Hide grow" or "Show grow"
end

function Demo.gap()
	local panels = gui:find("Layout.Panels")
	panels.gap = panels.gap == 4 and 16 or 4
	panels:updateLayout()
	gui:find("Layout.Heading").text = "Gap " .. panels.gap .. ", grow panel "
		.. gui:find("Layout.Panels.Grow").area.width .. " wide"
end
