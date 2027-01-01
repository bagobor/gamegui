GlassSettings = {}

local function read(panel, name, maximum)
	local value = math.floor(to_slider(panel:find(name)).scroll * maximum + 0.5)
	to_label(panel:find(name .. "Value")).text = tostring(value) .. "%"
	return value
end

function GlassSettings.update(panel)
	if not GlassSettings.ready then return end
	local transparency = read(panel, "Transparency", 100)
	local blur = read(panel, "Blur", 300)
	local refraction = read(panel, "Refraction", 200)
	local reflection = read(panel, "Reflection", 100)
	-- The frame body in glass.imageset starts with a 51% tint.
	render:setGlassSettings((100 - transparency) / 51, blur / 100, refraction / 100)
	render:setGlassReflection(reflection / 100)
end

function GlassSettings.reset(panel)
	-- Setting a thumb also fires On_Tracked. Apply the values together.
	GlassSettings.ready = false
	to_slider(panel:find("Transparency")).scroll = 0.49
	to_slider(panel:find("Blur")).scroll = 1 / 3
	to_slider(panel:find("Refraction")).scroll = 0.5
	to_slider(panel:find("Reflection")).scroll = 0.55
	GlassSettings.ready = true
	GlassSettings.update(panel)
end
