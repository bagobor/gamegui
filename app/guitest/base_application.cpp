#include "base_application.h"

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <png.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace
{
	void onGlfwError(int code, const char* description)
	{
		fprintf(stderr, "[GLFW ERROR] %d: %s\n", code, description);
	}

	struct glfw_helper
	{
		glfw_helper() {
			glfwSetErrorCallback(onGlfwError);
			if (!glfwInit())
				exit(EXIT_FAILURE);
		}

		~glfw_helper() {
			glfwTerminate();
		}
	};

	// GLFW starts with the first window, after the graphics API has had its
	// say (Vulkan hands GLFW its loader first).
	void initGlfw()
	{
		static glfw_helper helper;
	}
}

BaseApplicationGLFW::BaseApplicationGLFW(size_t w, size_t h, const char* title, GraphicsAPI api, bool vsync)
: window(nullptr), m_width(w), m_height(h), m_fb_width(w), m_fb_height(h) {
	prev_time = time = dt = 0;

	m_graphics = Graphics::create(api);
	if (!m_graphics) {
		fprintf(stderr, "This build cannot draw with %s.\n", Graphics::name(api));
		exit(EXIT_FAILURE);
	}
	m_graphics->setVSync(vsync);
	m_graphics->beforeGlfwInit();
	initGlfw();
	m_graphics->windowHints();

	window = glfwCreateWindow((int)m_width, (int)m_height, title, nullptr, nullptr);
	if (!window)
	{
		exit(EXIT_FAILURE);
	}

	// The GUI draws its own cursor.
	glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_HIDDEN);

	glfwSetWindowUserPointer(window, this);

	if (!m_graphics->init(window)) {
		fprintf(stderr, "Could not set %s up.\n", Graphics::name(api));
		exit(EXIT_FAILURE);
	}

	int fb_w = 0, fb_h = 0;
	glfwGetFramebufferSize(window, &fb_w, &fb_h);
	m_fb_width = fb_w;
	m_fb_height = fb_h;

	glfwSetWindowSizeCallback(window, OnWindowsizefun);
	glfwSetKeyCallback(window, OnKeyfun);
	glfwSetCharCallback(window, OnCharfun);
	glfwSetMouseButtonCallback(window, OnMousebuttonfun);
	glfwSetCursorPosCallback(window, OnMouseposfun);
	glfwSetScrollCallback(window, OnScrollfun);
	glfwSetWindowFocusCallback(window, OnFocusfun);
	glfwSetWindowRefreshCallback(window, OnRefreshfun);
}

BaseApplicationGLFW::~BaseApplicationGLFW() {
	// The API goes before the window it draws on.
	m_graphics.reset();
	glfwDestroyWindow(window);
}

void BaseApplicationGLFW::onWindowSize(int w, int h) {
	m_width = w;
	m_height = h;
}

void BaseApplicationGLFW::requestScreenshot(const std::string& filename) {
	m_shots.push_back(filename);
}

int BaseApplicationGLFW::run(size_t max_frames) {
	prev_time = time = glfwGetTime();
	dt = 0;

	using clock = std::chrono::steady_clock;
	const auto ms = [](clock::time_point a, clock::time_point b) {
		return std::chrono::duration<double, std::milli>(b - a).count();
	};
	clock::time_point lastStart;
	bool timedLast = false;

	size_t frame = 0;
	std::vector<unsigned char> pixels;
	while (!glfwWindowShouldClose(window))
	{
		const clock::time_point t0 = clock::now();
		if (timedLast)
			m_times.frame.push_back(ms(lastStart, t0));
		const bool timed = m_benchmark && frame >= m_benchWarmup;
		if (m_benchmark && frame == m_benchWarmup && !timedLast) {
			m_graphics->restartGpuTimes();	// warm-up frames
			benchmarkStarted();
		}

		prev_time = time;
		time = glfwGetTime();
		dt = time - prev_time;

		int fb_w = 0, fb_h = 0;
		glfwGetFramebufferSize(window, &fb_w, &fb_h);
		m_fb_width = fb_w;
		m_fb_height = fb_h;

		// Nothing changed, at the same size: the window already shows it.
		const bool early = updateBeforeFrame();
		if (early) {
			update();
			if (frameUnchanged() && m_shots.empty() && !m_refresh && fb_w == m_shown_fb_w && fb_h == m_shown_fb_h) {
				++m_skipped;
				timedLast = false;
				// what may change next comes from input or the clock
				glfwWaitEventsTimeout(1.0 / 120.0);
				continue;
			}
		}

		const clock::time_point t1 = clock::now();
		if (!m_graphics->beginFrame(fb_w, fb_h)) {
			// nothing shown (minimised, say): the next frame draws
			m_shown_fb_w = m_shown_fb_h = 0;
			timedLast = false;
			glfwPollEvents();
			continue;
		}
		m_shown_fb_w = fb_w;
		m_shown_fb_h = fb_h;
		m_refresh = false;
		const clock::time_point t2 = clock::now();

		if (!early)
			update();
		const clock::time_point t3 = clock::now();
		render();
		const clock::time_point t4 = clock::now();

		const bool last = (max_frames && ++frame >= max_frames) || isFinished();
		const bool exitShot = last && !m_exitShot.empty();
		const bool lastFrame = last && wantsLastFrame();
		const bool capture = !m_shots.empty() || exitShot || lastFrame;

		// The last frame is not shown: the program is about to exit.
		const bool copied = m_graphics->endFrame(!last, capture ? &pixels : nullptr);
		if (timed && !last) {	// the last frame is not shown
			m_times.begin.push_back(ms(t1, t2));
			m_times.update.push_back(ms(t2, t3));
			m_times.render.push_back(ms(t3, t4));
			m_times.end.push_back(ms(t4, clock::now()));
		}
		lastStart = t0;
		timedLast = timed;

		std::vector<std::string> shots;
		shots.swap(m_shots);
		for (const std::string& file : shots)
			onScreenshot(file, copied && writeScreenshot(file, pixels));
		if (exitShot)
			m_exitShotSaved = copied && writeScreenshot(m_exitShot, pixels);
		if (lastFrame)
			onLastFrame(copied ? pixels : std::vector<unsigned char>(), m_graphics->frameWidth(), m_graphics->frameHeight());

		if (last)
			break;
		glfwPollEvents();
	}

	if (m_benchmark)
		m_times.gpu = m_graphics->takeGpuTimes();
	return 0;
}

bool BaseApplicationGLFW::writeScreenshot(const std::string& filename, const std::vector<unsigned char>& pixels) {
	const int w = m_graphics->frameWidth(), h = m_graphics->frameHeight();
	if (w <= 0 || h <= 0 || pixels.size() < (size_t)w * h * 4) return false;

	png_image image;
	memset(&image, 0, sizeof(image));
	image.version = PNG_IMAGE_VERSION;
	image.width = (png_uint_32)w;
	image.height = (png_uint_32)h;
	image.format = PNG_FORMAT_RGBA;

	// The window is opaque whatever the framebuffer's alpha holds.
	std::vector<unsigned char> opaque(pixels.begin(), pixels.begin() + (size_t)w * h * 4);
	for (size_t i = 3; i < opaque.size(); i += 4)
		opaque[i] = 255;

	return png_image_write_to_file(&image, filename.c_str(), 0, &opaque[0], (png_int_32)(w * 4), nullptr) != 0;
}

void BaseApplicationGLFW::OnRefreshfun(GLFWwindow* window) {
	// the window system lost what the window showed: draw it again
	if (BaseApplicationGLFW* app = static_cast<BaseApplicationGLFW*>(glfwGetWindowUserPointer(window)))
		app->m_refresh = true;
}

void BaseApplicationGLFW::OnWindowsizefun(GLFWwindow* window, int w, int h) {
	BaseApplicationGLFW* app = static_cast<BaseApplicationGLFW*>(glfwGetWindowUserPointer(window));
	app->onWindowSize(w, h);
}

void BaseApplicationGLFW::OnMousebuttonfun(GLFWwindow* window, int button, int action, int /*mods*/) {
	BaseApplicationGLFW* app = static_cast<BaseApplicationGLFW*>(glfwGetWindowUserPointer(window));
	app->onMousebutton(button, action);
}

void BaseApplicationGLFW::OnMouseposfun(GLFWwindow* window, double x, double y) {
	BaseApplicationGLFW* app = static_cast<BaseApplicationGLFW*>(glfwGetWindowUserPointer(window));
	app->onMousepos((int)x, (int)y);
}

void BaseApplicationGLFW::OnScrollfun(GLFWwindow* window, double /*dx*/, double dy) {
	BaseApplicationGLFW* app = static_cast<BaseApplicationGLFW*>(glfwGetWindowUserPointer(window));
	if (dy != 0)
		app->onMousewheel(dy > 0 ? 1 : -1);
}

void BaseApplicationGLFW::OnKeyfun(GLFWwindow* window, int key, int /*scancode*/, int action, int /*mods*/) {
	BaseApplicationGLFW* app = static_cast<BaseApplicationGLFW*>(glfwGetWindowUserPointer(window));
	app->onKey(key, action);
}

void BaseApplicationGLFW::OnCharfun(GLFWwindow* window, unsigned int codepoint) {
	BaseApplicationGLFW* app = static_cast<BaseApplicationGLFW*>(glfwGetWindowUserPointer(window));
	app->onChar(codepoint);
}

void BaseApplicationGLFW::OnFocusfun(GLFWwindow* window, int focused) {
	BaseApplicationGLFW* app = static_cast<BaseApplicationGLFW*>(glfwGetWindowUserPointer(window));
	app->onFocus(focused != 0);
}
