#include "region_upload_test.h"
#include <guiplatform/renderer_software.h>

namespace
{
	using gui::software_platform::RenderDeviceSoftware;
	using region_test::Bytes;
	using region_test::Height;
	using region_test::Width;

	struct Host
	{
		RenderDeviceSoftware renderer{ nullptr };
		Bytes frame = Bytes(Width * Height * 4);
		RenderDeviceSoftware::Target target;

		Host()
		{
			renderer.setThreadCount(1);
			renderer.setViewport({ 0, 0, Width, Height });
			target.width = Width;
			target.height = Height;
			target.pixels = frame.data();
		}

		gui::RenderDevice& device() { return renderer; }
		void begin()
		{
			RenderDeviceSoftware::clear(target, 0, 0, 0, 255);
			renderer.beginFrame(target);
		}
		void end(Bytes* pixels)
		{
			renderer.endFrame();
			if (pixels)
				*pixels = frame;
		}
		void finish() {}
		void resetSubmissionStats() {}
		void reportSubmissions() {}
	};
}

int main(int argc, char** argv)
{
	Host host;
	return region_test::run(host, argc, argv);
}
