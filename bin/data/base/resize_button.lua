-- Script half of base/resize_button.xml: a grip in the bottom right corner
-- of a window. Dragging it resizes the parent window.
ResizeButton = {
	-- the parent never gets smaller than this
	MinWidth = 120,
	MinHeight = 60,
}

function ResizeButton.On_MouseButton()
	local args = to_mouseargs(eventArgs);
	if args.mbutton ~= EventArgs.Left then return end

	if args.mstate == EventArgs.Down then
		-- remember where the drag started and how large the parent was
		local pos = gui.cursor.position;
		local size = this.parent.area.size;
		this.resizeFrom = { x = pos.x, y = pos.y, width = size.width, height = size.height };
	else
		this.resizeFrom = nil;
	end
end

function ResizeButton.On_MouseMove()
	local from = this.resizeFrom;
	if from == nil or this:getState() ~= Button.Pushed then return end

	local pos = gui.cursor.position;
	local area = this.parent.area;
	local width = math.max(ResizeButton.MinWidth, from.width + pos.x - from.x);
	local height = math.max(ResizeButton.MinHeight, from.height + pos.y - from.y);
	this.parent.area = Rect(area.position, Size(width, height));
end
