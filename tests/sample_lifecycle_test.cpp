// Drive the sample's real frame loop without a window or a listening socket.
#include "../app/guitest/ui_application.h"
#include "guidevtools/base64.h"
#include "guidevtools/png_encode.h"
#include "guilib/src/editbox.h"
#include "test_support.h"

#include <nlohmann/json.hpp>

#include <cstdio>
#include <thread>

namespace
{
	using json = nlohmann::json;

	class Sample final : public ApplicationGUI
	{
	public:
		explicit Sample(const char* data)
			: ApplicationGUI(800, 600, "Sample lifecycle", data, GraphicsAPI::Software, false, "default", true, 2.f)
		{
			setDevTools({});
			createGUISystem();
		}

		void checkReloads()
		{
			const auto before = m_system->getScriptSystem().generation();
			saveBurst();
			BaseApplicationGLFW::run(1);
			CHECK(m_reloads == 1 && m_system->getScriptSystem().generation() == before + 1, "reload: one reset for the first burst");
			BaseApplicationGLFW::run(1);
			CHECK(m_reloads == 2 && m_system->getScriptSystem().generation() == before + 2, "reload: saves during reset reach the next frame");
			BaseApplicationGLFW::run(1);
			CHECK(m_reloads == 2, "reload: no repeat once the pending saves have been consumed");
		}

		void checkDensity()
		{
			auto* edit = dynamic_cast<gui::Editbox*>(m_system->find("TestWindow.TestEdit"));
			if (!CHECK(edit, "density: gallery edit box loaded"))
				return;
			edit->setText("Keep this edit");
			const auto font = m_system->getWindowManager().loadFont(edit->getFontName());
			if (!CHECK(font && font->getTextExtent(edit->getText()) > 0.f, "density: edit box font loaded"))
				return;
			const int node = m_automation->nodeId(*edit);
			const int conn = m_devtools->openLoopback();
			// The headless framebuffer stays at 1600 x 1200 physical pixels.
			for (const int scale : { 2, 1, 2 })
			{
				onWindowSize(1600 / scale, 1200 / scale);
				const json shot = { { "id", 1 }, { "method", "GameGUI.screenshot" }, { "params", { { "nodeId", node } } } };
				m_devtools->sendLoopback(conn, shot.dump());
				m_expected.clear();
				m_scale = scale;
				BaseApplicationGLFW::run(1);
				CHECK(m_render->getPixelScale() == static_cast<float>(scale), "density: sample updates the renderer");
				if (!CHECK(m_automation->window(node) == edit, "density: the original edit box survives"))
					return;
				CHECK(edit->getText() == "Keep this edit" && m_system->getWindowManager().loadFont(edit->getFontName()) == font,
					"density: the loaded font and unsaved text survive");
				const auto messages = m_devtools->takeLoopback(conn);
				if (!CHECK(messages.size() == 1, "density: one reply in the requested frame"))
					return;
				const auto reply = json::parse(messages.front());
				if (!CHECK(reply.contains("result") && reply.at("id") == 1, "density: screenshot succeeded"))
					return;
				const auto& result = reply.at("result");
				CHECK(result.at("width") == 224 * scale && result.at("height") == 24 * scale, "density: crop dimensions follow scale");
				CHECK(!m_expected.empty() && result.at("data") == m_expected, "density: the crop contains the edit box pixels");
			}
			m_devtools->closeLoopback(conn);
		}

	private:
		void saveBurst()
		{
			std::thread watcher([this] {
				for (int i = 0; i < 3; ++i)
					onFileAction("guitest/", "test.xml", "", efsw::Actions::Modified);
			});
			watcher.join();
		}

		void resetGUISystem() override
		{
			// Deliver more events after update() consumes the first burst,
			// before this reload returns. No sleeps or file timestamp races.
			if (++m_reloads == 1)
				saveBurst();
			ApplicationGUI::resetGUISystem();
		}

		void onFramePixels(const std::vector<unsigned char>& pixels, int w, int h) override
		{
			// test.xml places TestEdit at (90,270) inside TestWindow at (10,10).
			if (CHECK(w == 1600 && h == 1200 && pixels.size() == 1600u * 1200u * 4u, "density: software readback"))
			{
				const size_t stride = 1600u * 4u;
				const auto* at = pixels.data() + (280 * stride + 100 * 4) * static_cast<size_t>(m_scale);
				m_expected = gui::devtools::base64Encode(gui::devtools::encodePng(at, 224 * m_scale, 24 * m_scale, stride));
			}
			ApplicationGUI::onFramePixels(pixels, w, h);
		}

		int m_reloads = 0;
		int m_scale = 1;
		std::string m_expected;
	};
}

int main(int argc, char** argv)
{
	if (argc != 2)
		return 2;
	Sample sample(argv[1]);
	sample.checkReloads();
	sample.checkDensity();
	printf("%d checks, %d failures\n", test_support::g_checks, test_support::g_failures);
	return test_support::g_failures ? 1 : 0;
}
