-- layout.xml runs this file before any of its handlers fire.
-- In a handler, `this` is the window the event came from.

Hello = { clicks = 0 }

function Hello.onClick()
	Hello.clicks = Hello.clicks + 1
	gui:find("Hello.Status").text = "clicked " .. Hello.clicks .. " time(s)"
	this.text = "Again"
end
