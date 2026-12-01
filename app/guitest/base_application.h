#pragma once

#include "graphics.h"

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

struct GLFWwindow;

/// A GLFW window drawn with OpenGL, Metal or Vulkan, and a frame loop.
class BaseApplicationGLFW {
public:
	/// Exits the program if the window or the graphics API cannot be set up.
	BaseApplicationGLFW(size_t w, size_t h, const char* title, GraphicsAPI api);
	virtual ~BaseApplicationGLFW();

	/// Runs until the window is closed or, when max_frames is not zero,
	/// until that many frames have been drawn.
	int run(size_t max_frames = 0);

	/// Window size in screen coordinates: the space the mouse and the GUI use.
	size_t width() const { return m_width; }
	size_t height() const { return m_height; }

	/// Size of the drawable area in pixels; larger than the window size on
	/// high-density displays.
	size_t framebufferWidth() const { return m_fb_width; }
	size_t framebufferHeight() const { return m_fb_height; }

	inline double frameDt() const { return dt; }
	inline double frameTime() const { return time; }
	inline double prevFrameTime() const { return prev_time; }

	/// Saves the frame being drawn to a PNG file once it is complete, then
	/// calls onScreenshot(). Call it from update() or render().
	void requestScreenshot(const std::string& filename);

	/// Saves the last frame run() draws to a PNG file.
	void setExitScreenshot(const std::string& filename) { m_exitShot = filename; }
	bool exitScreenshotSaved() const { return m_exitShotSaved; }

	Graphics& graphics() { return *m_graphics; }

protected:
	virtual void render() {}
	/// The frame loop ends after a frame for which this returns true.
	virtual bool isFinished() { return false; }
	virtual void update() {}
	/// A screenshot requestScreenshot() asked for was written, or not.
	virtual void onScreenshot(const std::string& /*filename*/, bool /*ok*/) {}
	/// When true, run() reads back the last frame and hands its RGBA pixels,
	/// top row first, to onLastFrame(); empty if they could not be read.
	virtual bool wantsLastFrame() const { return false; }
	virtual void onLastFrame(const std::vector<unsigned char>& /*pixels*/, int /*width*/, int /*height*/) {}

	virtual void onWindowSize(int w, int h);
	virtual void onMousebutton(int /*button*/, int /*action*/) {}
	virtual void onMousepos(int /*x*/, int /*y*/) {}
	virtual void onMousewheel(int /*delta*/) {}
	virtual void onKey(int /*key*/, int /*action*/ ) {}
	virtual void onChar(unsigned int /*codepoint*/) {}
	virtual void onFocus(bool /*focused*/) {}

private:
	static void OnWindowsizefun(GLFWwindow*, int w, int h);
	static void OnMousebuttonfun(GLFWwindow*, int button, int action, int mods);
	static void OnMouseposfun(GLFWwindow*, double x, double y);
	static void OnScrollfun(GLFWwindow*, double dx, double dy);
	static void OnKeyfun(GLFWwindow*, int key, int scancode, int action, int mods);
	static void OnCharfun(GLFWwindow*, unsigned int codepoint);
	static void OnFocusfun(GLFWwindow*, int focused);

	bool writeScreenshot(const std::string& filename, const std::vector<unsigned char>& pixels);

	std::unique_ptr<Graphics> m_graphics;
	GLFWwindow* window;
	std::vector<std::string> m_shots;
	std::string m_exitShot;
	bool m_exitShotSaved = false;
	size_t m_width, m_height;
	size_t m_fb_width, m_fb_height;

	double time;		/// current frame time
	double prev_time;	/// prev. frame time
	double dt;			/// frame delta time
};
