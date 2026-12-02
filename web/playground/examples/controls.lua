Mixer = {}

function Mixer.onLevel()
	local value = this.scroll
	gui:find("Mixer.Value").text = tostring(math.floor(value * 100 + 0.5)) .. "%"
	-- gui:find returns a plain window: cast it to reach the progress property
	to_progress(gui:find("Mixer.Bar")).progress = value
	to_progress(gui:find("Mixer.Inverse")).progress = 1 - value
end

function Mixer.onCheck()
	local on = {}
	if gui:find("Mixer.Sound").checked then on[#on + 1] = "sound" end
	if gui:find("Mixer.Music").checked then on[#on + 1] = "music" end
	gui:find("Mixer.Checks").text = #on > 0 and ("on: " .. table.concat(on, ", ")) or "all off"
end
