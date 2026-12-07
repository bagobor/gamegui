#pragma once

// Input methods in the sample. GLFW 3.4 reports the finished characters and
// no composed text, so where it can the sample asks the platform itself: on
// macOS (ime_cocoa.mm). Elsewhere these do nothing.

#include <functional>
#include <string>

struct GLFWwindow;

struct ImeHandler
{
	/// The unfinished text changed (UTF-8; caret counts its characters).
	std::function<void(const std::string& text, int caret)> compose;
	/// The composing ended; the final text, if any, arrives as characters.
	std::function<void()> end;
	/// Where the caret is, in window coordinates from the top left, for the
	/// input method's candidate window. False with no caret.
	std::function<bool(float& x, float& y, float& height)> caret;
};

#if defined(__APPLE__)
/// One window at a time. Call with an empty handler to stop.
void imeAttach(GLFWwindow* window, ImeHandler handler);
/// Drops what is being composed: a click moved the caret.
void imeCancel(GLFWwindow* window);
#else
inline void imeAttach(GLFWwindow*, ImeHandler) {}
inline void imeCancel(GLFWwindow*) {}
#endif
