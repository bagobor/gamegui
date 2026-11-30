#include "base_application.h"

// The renderer's header picks the right OpenGL header for the platform.
#include <guiplatform/src/opengl.h>

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <png.h>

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
	} _glfw_helper;
}

BaseApplicationGLFW::BaseApplicationGLFW(size_t w, size_t h, const char* title)
: window(nullptr), m_width(w), m_height(h), m_fb_width(w), m_fb_height(h) {
	prev_time = time = dt = 0;

	glfwWindowHint(GLFW_RED_BITS, 8);
	glfwWindowHint(GLFW_GREEN_BITS, 8);
	glfwWindowHint(GLFW_BLUE_BITS, 8);
	glfwWindowHint(GLFW_DEPTH_BITS, 16);

	// OpenGL 3.3 core profile. macOS only creates a core context when it is
	// also forward compatible.
	glfwWindowHint(GLFW_CLIENT_API, GLFW_OPENGL_API);
	glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
	glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
	glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
	glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);

	window = glfwCreateWindow((int)m_width, (int)m_height, title, NULL, NULL);
	if (!window)
	{
		exit(EXIT_FAILURE);
	}

	// The GUI draws its own cursor.
	glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_HIDDEN);

	glfwSetWindowUserPointer(window, this);

	glfwMakeContextCurrent(window);
	glfwSwapInterval(1);

	int fb_w = 0, fb_h = 0;
	glfwGetFramebufferSize(window, &fb_w, &fb_h);
	m_fb_width = fb_w;
	m_fb_height = fb_h;

	printf("OpenGL %s, GLSL %s\n%s\n",
		(const char*)glGetString(GL_VERSION),
		(const char*)glGetString(GL_SHADING_LANGUAGE_VERSION),
		(const char*)glGetString(GL_RENDERER));

	glfwSetWindowSizeCallback(window, OnWindowsizefun);
	glfwSetKeyCallback(window, OnKeyfun);
	glfwSetCharCallback(window, OnCharfun);
	glfwSetMouseButtonCallback(window, OnMousebuttonfun);
	glfwSetCursorPosCallback(window, OnMouseposfun);
	glfwSetScrollCallback(window, OnScrollfun);
	glfwSetWindowFocusCallback(window, OnFocusfun);
}

BaseApplicationGLFW::~BaseApplicationGLFW() {
	glfwDestroyWindow(window);
}

void* BaseApplicationGLFW::getGLProc(const char* name) {
	return (void*)glfwGetProcAddress(name);
}

void BaseApplicationGLFW::onWindowSize(int w, int h) {
	m_width = w;
	m_height = h;
}

int BaseApplicationGLFW::run(size_t max_frames) {
	prev_time = time = glfwGetTime();
	dt = 0;
	glfwMakeContextCurrent(window);

	size_t frame = 0;
	while (!glfwWindowShouldClose(window))
	{
		prev_time = time;
		time = glfwGetTime();
		dt = time - prev_time;

		int fb_w = 0, fb_h = 0;
		glfwGetFramebufferSize(window, &fb_w, &fb_h);
		m_fb_width = fb_w;
		m_fb_height = fb_h;

		glDisable(GL_BLEND);
		glDisable(GL_CULL_FACE);
		glDisable(GL_DEPTH_TEST);

		glViewport(0, 0, fb_w, fb_h);

		glClearColor(0.32f, 0.33f, 0.35f, 1.0f);
		glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

		update();
		render();

		// Stop before the swap, so the back buffer still holds this frame
		// for saveScreenshot().
		if ((max_frames && ++frame >= max_frames) || isFinished())
			break;

		glfwSwapBuffers(window);
		glfwPollEvents();
	}

	return 0;
}

bool BaseApplicationGLFW::saveScreenshot(const char* filename) {
	const size_t w = m_fb_width, h = m_fb_height;
	if (!w || !h) return false;

	std::vector<unsigned char> pixels(w * h * 4);
	glPixelStorei(GL_PACK_ALIGNMENT, 1);
	glReadBuffer(GL_BACK);
	glReadPixels(0, 0, (GLsizei)w, (GLsizei)h, GL_RGBA, GL_UNSIGNED_BYTE, &pixels[0]);
	if (glGetError() != GL_NO_ERROR) return false;

	// The window is opaque whatever the framebuffer's alpha holds.
	for (size_t i = 3; i < pixels.size(); i += 4)
		pixels[i] = 255;

	png_image image;
	memset(&image, 0, sizeof(image));
	image.version = PNG_IMAGE_VERSION;
	image.width = (png_uint_32)w;
	image.height = (png_uint_32)h;
	image.format = PNG_FORMAT_RGBA;

	// OpenGL rows run bottom to top: a negative stride flips them.
	return png_image_write_to_file(&image, filename, 0, &pixels[0], -(png_int_32)(w * 4), NULL) != 0;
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
