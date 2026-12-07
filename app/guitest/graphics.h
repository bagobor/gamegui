#pragma once

// The graphics API behind the sample's window: it makes the context or
// swapchain, creates the GUI's render device and frames each draw.

#include <guilib/guilib.h>

#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

struct GLFWwindow;

enum class GraphicsAPI { OpenGL, Metal, Vulkan, Software };

class Graphics {
public:
	virtual ~Graphics() = default;

	/// Null if this build lacks the API.
	static std::unique_ptr<Graphics> create(GraphicsAPI api);
	/// The APIs this build can draw with, for --help.
	static std::vector<GraphicsAPI> available();
	static const char* name(GraphicsAPI api);
	static bool parse(const std::string& text, GraphicsAPI& out);

	/// Whether frames wait for the display's refresh (the default). Set it
	/// before init(); --bench turns it off to time frames as fast as they go.
	void setVSync(bool on) { m_vsync = on; }
	bool vsync() const { return m_vsync; }

	/// Runs before glfwInit().
	virtual void beforeGlfwInit() {}
	/// GLFW window hints, set before the window is created.
	virtual void windowHints() = 0;
	/// Sets the API up on the new window. False if it cannot. The software
	/// API also takes no window (null): it then draws into memory only,
	/// with GLFW never started (guitest --headless).
	virtual bool init(GLFWwindow* window) = 0;

	virtual gui::RenderDevicePtr createRenderDevice(gui::filesystem_ptr fs) = 0;

	/// Starts a frame on a framebuffer of fb_w x fb_h pixels, cleared to the
	/// background colour, with the render device ready to draw. False if
	/// there is nothing to draw on this time (a minimised window, say).
	virtual bool beginFrame(int fb_w, int fb_h) = 0;

	/// Ends the frame begun by beginFrame(): shows it if present is true and
	/// there is a window to show it in, and, if pixels is not null, also
	/// copies it there as rows of RGBA8, top row first. Returns false if
	/// the copy failed.
	virtual bool endFrame(bool present, std::vector<unsigned char>* pixels) = 0;

	/// Size of the last frame, which endFrame() copied.
	int frameWidth() const { return m_fb_w; }
	int frameHeight() const { return m_fb_h; }

	/// Errors the API reported while the sample ran (Vulkan validation
	/// messages, say). The sample fails when this is not zero.
	virtual unsigned errors() const { return 0; }

	/// The mean share of the frame's pixels the device painted since
	/// restartRepaintCount(), where it paints less than all of them (the
	/// software device keeping its frame); -1 elsewhere.
	virtual double repaintedShare() const { return -1.0; }
	virtual void restartRepaintCount() {}

	/// Measures how long the GPU works on each frame, where the API has
	/// timers (GL timer queries, Metal command buffer times, Vulkan
	/// timestamps). The results arrive a few frames late.
	void setGpuTiming(bool on) { m_gpuTiming = on; }

	/// Drops the GPU times so far, and those of frames begun before this
	/// call that are still to arrive (the warm-up frames).
	void restartGpuTimes()
	{
		std::lock_guard<std::mutex> lock(m_gpuLog->mutex);
		++m_gpuLog->epoch;
		m_gpuLog->times.clear();
	}

	/// GPU milliseconds of the frames timed since the last restart, waiting
	/// for the results of frames still on the GPU. Call between frames.
	std::vector<double> takeGpuTimes()
	{
		finishGpuTiming();
		std::unique_lock<std::mutex> lock(m_gpuLog->mutex);
		m_gpuLog->idle.wait_for(lock, std::chrono::seconds(2), [this] { return m_gpuLog->pending == 0; });
		std::vector<double> out;
		out.swap(m_gpuLog->times);
		return out;
	}

protected:
	/// Collects the results of timed frames the API still holds; runs
	/// between frames.
	virtual void finishGpuTiming() {}

	/// Where GPU times land; shared so that a completion handler on another
	/// thread can still write after the Graphics is gone.
	struct GpuTimeLog
	{
		std::mutex mutex;
		std::condition_variable idle;
		std::vector<double> times;
		unsigned epoch = 0;	// a sample counts only if its frame began in this one
		int pending = 0;		// samples a completion handler still owes

		unsigned current()
		{
			std::lock_guard<std::mutex> lock(mutex);
			return epoch;
		}
		void add(unsigned from, double ms)
		{
			std::lock_guard<std::mutex> lock(mutex);
			if (from == epoch)
				times.push_back(ms);
		}
		// For a sample that arrives on another thread: expect() before the
		// work is submitted, arrived() from its handler.
		void expect()
		{
			std::lock_guard<std::mutex> lock(mutex);
			++pending;
		}
		void arrived(unsigned from, bool ok, double ms)
		{
			{
				std::lock_guard<std::mutex> lock(mutex);
				if (ok && from == epoch)
					times.push_back(ms);
				--pending;
			}
			idle.notify_all();
		}
	};

	bool m_vsync = true;
	bool m_gpuTiming = false;
	std::shared_ptr<GpuTimeLog> m_gpuLog = std::make_shared<GpuTimeLog>();
	int m_fb_w = 0;
	int m_fb_h = 0;
};

// One per render device that is built; Graphics::create picks among them.
std::unique_ptr<Graphics> createGraphicsGL();
#ifdef GAMEGUI_HAS_METAL
std::unique_ptr<Graphics> createGraphicsMetal();
#endif
#ifdef GAMEGUI_HAS_VULKAN
std::unique_ptr<Graphics> createGraphicsVulkan();
#endif
#ifdef GAMEGUI_HAS_SOFTWARE
std::unique_ptr<Graphics> createGraphicsSoftware();
#endif
