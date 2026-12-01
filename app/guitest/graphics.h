#pragma once

// The graphics API behind the sample's window: it makes the context or
// swapchain, creates the GUI's render device and frames each draw.

#include <guilib/guilib.h>

#include <memory>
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

	/// Runs before glfwInit().
	virtual void beforeGlfwInit() {}
	/// GLFW window hints, set before the window is created.
	virtual void windowHints() = 0;
	/// Sets the API up on the new window. False if it cannot.
	virtual bool init(GLFWwindow* window) = 0;

	virtual gui::RenderDevicePtr createRenderDevice(gui::filesystem_ptr fs) = 0;

	/// Starts a frame on a framebuffer of fb_w x fb_h pixels, cleared to the
	/// background colour, with the render device ready to draw. False if
	/// there is nothing to draw on this time (a minimised window, say).
	virtual bool beginFrame(int fb_w, int fb_h) = 0;

	/// Ends the frame begun by beginFrame(): shows it if present is true and,
	/// if pixels is not null, also copies it there as rows of RGBA8, top row
	/// first. Returns false if the copy failed.
	virtual bool endFrame(bool present, std::vector<unsigned char>* pixels) = 0;

	/// Size of the last frame, which endFrame() copied.
	int frameWidth() const { return m_fb_w; }
	int frameHeight() const { return m_fb_h; }

	/// Errors the API reported while the sample ran (Vulkan validation
	/// messages, say). The sample fails when this is not zero.
	virtual unsigned errors() const { return 0; }

protected:
	int m_fb_w = 0;
	int m_fb_h = 0;
};
