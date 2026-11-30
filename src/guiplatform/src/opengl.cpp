#include "stdafx.h"
#include "opengl.h"

#ifdef GAMEGUI_GL_LOADS_FUNCTIONS

#define GAMEGUI_GL_DEFINE(type, name) type name = nullptr;
GAMEGUI_GL_FUNCTIONS(GAMEGUI_GL_DEFINE)
#undef GAMEGUI_GL_DEFINE

namespace
{
	void* wgl_get_proc(const char* name)
	{
		return (void*)wglGetProcAddress(name);
	}
}

bool init_gl(gl_get_proc_t get_proc)
{
	if (!get_proc)
		get_proc = &wgl_get_proc;

	bool complete = true;
#define GAMEGUI_GL_LOAD(type, name) \
	name = (type)get_proc(#name); \
	if (!name) { \
		printf("[GL ERROR] OpenGL function %s is not available\n", #name); \
		complete = false; \
	}
	GAMEGUI_GL_FUNCTIONS(GAMEGUI_GL_LOAD)
#undef GAMEGUI_GL_LOAD
	return complete;
}

#else

bool init_gl(gl_get_proc_t)
{
	return true;
}

#endif

const char* gl_error_string(GLenum error)
{
	switch (error)
	{
	case GL_NO_ERROR: return "GL_NO_ERROR";
	case GL_INVALID_ENUM: return "GL_INVALID_ENUM";
	case GL_INVALID_VALUE: return "GL_INVALID_VALUE";
	case GL_INVALID_OPERATION: return "GL_INVALID_OPERATION";
	case GL_INVALID_FRAMEBUFFER_OPERATION: return "GL_INVALID_FRAMEBUFFER_OPERATION";
	case GL_OUT_OF_MEMORY: return "GL_OUT_OF_MEMORY";
	}
	return "unknown OpenGL error";
}

void CheckOpenGLError(const char* stmt, const char* fname, int line)
{
	GLenum err = glGetError();
	if (err != GL_NO_ERROR)
	{
		printf("[GL ERROR]  %s [%08x]\n%s\nat %s:%i\n", gl_error_string(err), err, stmt, fname, line);
		abort();
	}
}
