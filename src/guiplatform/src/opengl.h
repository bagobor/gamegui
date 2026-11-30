#pragma once

// OpenGL 3.3 core profile entry points for the renderer.
//
// macOS and Linux declare and export every core function, so the system
// header is all that is needed. Windows exports only OpenGL 1.1 from
// opengl32; everything newer is reached through function pointers that
// init_gl() fills in once a context is current.

#if defined(__APPLE__)
#	ifndef GL_SILENCE_DEPRECATION
#		define GL_SILENCE_DEPRECATION
#	endif
#	include <OpenGL/gl3.h>
#elif defined(_WIN32)
#	ifndef WIN32_LEAN_AND_MEAN
#		define WIN32_LEAN_AND_MEAN
#	endif
#	include <windows.h>
#	include <GL/gl.h>
#	include <GL/glcorearb.h>
#	define GAMEGUI_GL_LOADS_FUNCTIONS 1
#else
#	ifndef GL_GLEXT_PROTOTYPES
#		define GL_GLEXT_PROTOTYPES
#	endif
#	include <GL/glcorearb.h>
#endif

#ifdef GAMEGUI_GL_LOADS_FUNCTIONS
// Every function the renderer calls that is newer than OpenGL 1.1.
#define GAMEGUI_GL_FUNCTIONS(X) \
	X(PFNGLCREATESHADERPROC, glCreateShader) \
	X(PFNGLDELETESHADERPROC, glDeleteShader) \
	X(PFNGLSHADERSOURCEPROC, glShaderSource) \
	X(PFNGLCOMPILESHADERPROC, glCompileShader) \
	X(PFNGLGETSHADERIVPROC, glGetShaderiv) \
	X(PFNGLGETSHADERINFOLOGPROC, glGetShaderInfoLog) \
	X(PFNGLCREATEPROGRAMPROC, glCreateProgram) \
	X(PFNGLDELETEPROGRAMPROC, glDeleteProgram) \
	X(PFNGLATTACHSHADERPROC, glAttachShader) \
	X(PFNGLLINKPROGRAMPROC, glLinkProgram) \
	X(PFNGLUSEPROGRAMPROC, glUseProgram) \
	X(PFNGLGETPROGRAMIVPROC, glGetProgramiv) \
	X(PFNGLGETPROGRAMINFOLOGPROC, glGetProgramInfoLog) \
	X(PFNGLGETACTIVEATTRIBPROC, glGetActiveAttrib) \
	X(PFNGLGETACTIVEUNIFORMPROC, glGetActiveUniform) \
	X(PFNGLGETATTRIBLOCATIONPROC, glGetAttribLocation) \
	X(PFNGLGETUNIFORMLOCATIONPROC, glGetUniformLocation) \
	X(PFNGLUNIFORM1IPROC, glUniform1i) \
	X(PFNGLUNIFORM1FPROC, glUniform1f) \
	X(PFNGLUNIFORM1FVPROC, glUniform1fv) \
	X(PFNGLUNIFORM2FVPROC, glUniform2fv) \
	X(PFNGLUNIFORM4FVPROC, glUniform4fv) \
	X(PFNGLUNIFORMMATRIX4FVPROC, glUniformMatrix4fv) \
	X(PFNGLGENBUFFERSPROC, glGenBuffers) \
	X(PFNGLDELETEBUFFERSPROC, glDeleteBuffers) \
	X(PFNGLBINDBUFFERPROC, glBindBuffer) \
	X(PFNGLBUFFERDATAPROC, glBufferData) \
	X(PFNGLVERTEXATTRIBPOINTERPROC, glVertexAttribPointer) \
	X(PFNGLENABLEVERTEXATTRIBARRAYPROC, glEnableVertexAttribArray) \
	X(PFNGLGENVERTEXARRAYSPROC, glGenVertexArrays) \
	X(PFNGLDELETEVERTEXARRAYSPROC, glDeleteVertexArrays) \
	X(PFNGLBINDVERTEXARRAYPROC, glBindVertexArray) \
	X(PFNGLACTIVETEXTUREPROC, glActiveTexture)

#define GAMEGUI_GL_DECLARE(type, name) extern type name;
GAMEGUI_GL_FUNCTIONS(GAMEGUI_GL_DECLARE)
#undef GAMEGUI_GL_DECLARE
#endif

/// Looks an OpenGL function up by name in the current context, the way
/// glfwGetProcAddress or SDL_GL_GetProcAddress do.
typedef void* (*gl_get_proc_t)(const char* name);

/// Call once with the context current, before any other renderer call.
/// get_proc may be null: it is only used on Windows, where it then falls
/// back to wglGetProcAddress. Returns false if a function is missing.
bool init_gl(gl_get_proc_t get_proc = nullptr);

const char* gl_error_string(GLenum error);
void CheckOpenGLError(const char* stmt, const char* fname, int line);

#if defined(_DEBUG) || !defined(NDEBUG)
#define GL_CHECK(stmt) do { \
	stmt; \
	CheckOpenGLError(#stmt, __FILE__, __LINE__); \
} while (0)
#else
#define GL_CHECK(stmt) stmt
#endif
