Pantry = {
	fruit = { "Apple", "Banana", "Cherry", "Damson", "Elderberry", "Fig", "Grape", "Hazelnut" },
}

function Pantry.fill()
	for _, name in ipairs(Pantry.fruit) do
		this:addItem(name)
	end
end

function Pantry.onClick()
	local args = to_mouseargs(eventArgs)
	if args.mstate ~= EventArgs.Up then return end
	local item = this:getSelectedItem()
	if item ~= nil then
		gui:find("Pantry.Picked").text = "picked " .. item.text
	end
end
