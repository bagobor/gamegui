#pragma once

#include "graphics.h"

#include <chrono>
#include <cstddef>
#include <memory>
#include <string>
#include <vector>

struct GLFWwindow;

/// A GLFW window drawn with OpenGL, Metal or Vulkan, and a frame loop.
///
/// Headless, there is no window and GLFW is never started: the software
/// API draws into memory, on a framebuffer of w x h units times pixelScale
/// pixels, and takes no input from a window. Frames then come at 60 a
/// second, as a display's refresh paces them, or as fast as they are drawn
/// with vsync off.
class BaseApplicationGLFW {
public:
	/// Exits the program if the window or the graphics API cannot be set up.
	/// pixelScale counts headless only: with a window, the display decides.
	BaseApplicationGLFW(size_t w, size_t h, const char* title, GraphicsAPI api, bool vsync = true,
		bool headless = false, float pixelScale = 1.f);
	virtual ~BaseApplicationGLFW();

	/// Runs until the window is closed (headless, never), until isFinished()
	/// or, when max_frames is not zero, until that many frames have been
	/// drawn.
	int run(size_t max_frames = 0);

	bool isHeadless() const { return m_headless; }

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
	/// Reads the frame being drawn back once it is complete and hands its
	/// pixels to onFramePixels(). Call it from update() or render().
	/// The request waits while beginFrame keeps failing (a minimised
	/// window, for one): no frame is drawn, so none is read back.
	void requestFramePixels() { m_framePixels = true; }

	/// Saves the last frame run() draws to a PNG file.
	void setExitScreenshot(const std::string& filename) { m_exitShot = filename; }
	bool exitScreenshotSaved() const { return m_exitShotSaved; }

	Graphics& graphics() { return *m_graphics; }
	const Graphics& graphics() const { return *m_graphics; }

	/// Per-frame timings in milliseconds, one entry per frame timed.
	struct FrameTimes
	{
		std::vector<double> frame;	//!< start of one frame to the start of the next
		std::vector<double> begin;	//!< Graphics::beginFrame: clear, waits for a free image
		std::vector<double> update;	//!< update(): the GUI's tick and draw (builds its quads)
		std::vector<double> render;	//!< render(): the render device draws the quads
		std::vector<double> end;	//!< Graphics::endFrame: submit and present
		std::vector<double> gpu;	//!< GPU work, where the API can time it
	};

	/// Times every frame after the first `warmup` ones.
	void setBenchmark(size_t warmup)
	{
		m_benchmark = true;
		m_benchWarmup = warmup;
		m_graphics->setGpuTiming(true);
	}
	const FrameTimes& frameTimes() const { return m_times; }

	/// Frames run() skipped because they would have shown what the window
	/// already shows (see frameUnchanged()).
	size_t skippedFrames() const { return m_skipped; }

protected:
	virtual void render() {}
	/// The frame loop ends after a frame for which this returns true.
	virtual bool isFinished() { return false; }
	virtual void update() {}
	/// When true, run() calls update() before Graphics::beginFrame() rather
	/// than after it, and skips the frame (no beginFrame, render() or
	/// endFrame(), nothing presented) when frameUnchanged() then says so,
	/// no frame is asked for and isFinished() is false.
	virtual bool updateBeforeFrame() const { return false; }
	virtual bool frameUnchanged() const { return false; }
	/// The benchmark's warm-up frames are over: counters start again.
	virtual void benchmarkStarted() {}
	/// A screenshot requestScreenshot() asked for was written, or not.
	virtual void onScreenshot(const std::string& /*filename*/, bool /*ok*/) {}
	/// The frame requestFramePixels() asked for: RGBA pixels, top row
	/// first, or none if they could not be read.
	virtual void onFramePixels(const std::vector<unsigned char>& /*pixels*/, int /*width*/, int /*height*/) {}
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
	static void OnRefreshfun(GLFWwindow*);

	bool writeScreenshot(const std::string& filename, const std::vector<unsigned char>& pixels);

	// The window system's calls, or what stands for them headless.
	double now() const;
	bool shouldClose() const;
	void readFramebufferSize();
	// after a frame: input, and headless the wait for the next frame's time
	void pollEvents(std::chrono::steady_clock::time_point frameStart);
	// after a frame skipped: wait a little for input or the clock
	void waitEvents();

	std::unique_ptr<Graphics> m_graphics;
protected:
	/// The application reads and sets the system clipboard through it; null
	/// headless.
	GLFWwindow* window;
private:
	const bool m_headless;
	const std::chrono::steady_clock::time_point m_started;
	std::vector<std::string> m_shots;
	bool m_framePixels = false;
	std::string m_exitShot;
	bool m_exitShotSaved = false;
	bool m_benchmark = false;
	size_t m_benchWarmup = 0;
	size_t m_skipped = 0;
	int m_shown_fb_w = 0, m_shown_fb_h = 0;
	// the window system asked for the window to be drawn again
	bool m_refresh = false;
	FrameTimes m_times;
	size_t m_width, m_height;
	size_t m_fb_width, m_fb_height;

	double time;		/// current frame time
	double prev_time;	/// prev. frame time
	double dt;			/// frame delta time
};
