#include <guilib/guilib.h>
#include <guiplatform/renderer_software.h>

int main()
{
	gui::software_platform::RenderDeviceSoftware device(nullptr);
	return device.currentTarget().pixels == nullptr ? 0 : 1;
}
