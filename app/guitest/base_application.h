#pragma once

#include <cstddef>

struct GLFWwindow;

/// A GLFW window with an OpenGL 3.3 core profile context and a frame loop.
class BaseApplicationGLFW {
public:
	BaseApplicationGLFW(size_t w, size_t h, const char* title);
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

	/// Writes the last drawn frame to a PNG file.
	bool saveScreenshot(const char* filename);

	/// Looks an OpenGL function up in the window's context.
	static void* getGLProc(const char* name);

protected:
	virtual void render() {}
	/// The frame loop ends after a frame for which this returns true.
	virtual bool isFinished() { return false; }
	virtual void update() {}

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

	GLFWwindow* window;
	size_t m_width, m_height;
	size_t m_fb_width, m_fb_height;

	double time;		/// current frame time
	double prev_time;	/// prev. frame time
	double dt;			/// frame delta time
};
