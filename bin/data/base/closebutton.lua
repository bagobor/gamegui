-- Script half of base/closebutton.xml.
-- The layout's inline On_Clicked handler hides the parent window; the same
-- behaviour is available here for layouts that prefer to call a function.
CloseButton = {
	State = {
	}
}

function CloseButton.On_Clicked()
	local parent = this.parent;
	if parent then
		parent.visible = false;
	end
end
