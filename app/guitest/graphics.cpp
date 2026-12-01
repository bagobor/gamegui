#include "graphics.h"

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

std::unique_ptr<Graphics> Graphics::create(GraphicsAPI api)
{
	switch (api) {
	case GraphicsAPI::OpenGL: return createGraphicsGL();
#ifdef GAMEGUI_HAS_METAL
	case GraphicsAPI::Metal: return createGraphicsMetal();
#endif
#ifdef GAMEGUI_HAS_VULKAN
	case GraphicsAPI::Vulkan: return createGraphicsVulkan();
#endif
#ifdef GAMEGUI_HAS_SOFTWARE
	case GraphicsAPI::Software: return createGraphicsSoftware();
#endif
	default: return std::unique_ptr<Graphics>();
	}
}

std::vector<GraphicsAPI> Graphics::available()
{
	std::vector<GraphicsAPI> apis;
	apis.push_back(GraphicsAPI::OpenGL);
#ifdef GAMEGUI_HAS_METAL
	apis.push_back(GraphicsAPI::Metal);
#endif
#ifdef GAMEGUI_HAS_VULKAN
	apis.push_back(GraphicsAPI::Vulkan);
#endif
#ifdef GAMEGUI_HAS_SOFTWARE
	apis.push_back(GraphicsAPI::Software);
#endif
	return apis;
}

const char* Graphics::name(GraphicsAPI api)
{
	switch (api) {
	case GraphicsAPI::OpenGL: return "gl";
	case GraphicsAPI::Metal: return "metal";
	case GraphicsAPI::Vulkan: return "vulkan";
	case GraphicsAPI::Software: return "software";
	}
	return "?";
}

bool Graphics::parse(const std::string& text, GraphicsAPI& out)
{
	if (text == "gl" || text == "opengl") { out = GraphicsAPI::OpenGL; return true; }
	if (text == "metal") { out = GraphicsAPI::Metal; return true; }
	if (text == "vulkan" || text == "vk") { out = GraphicsAPI::Vulkan; return true; }
	if (text == "software" || text == "sw" || text == "cpu") { out = GraphicsAPI::Software; return true; }
	return false;
}
