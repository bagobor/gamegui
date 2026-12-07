// GLFW's view is a Cocoa text input client: the system hands it the composed
// ("marked") text, which GLFW keeps to itself. The methods are wrapped here
// to pass it on, and to answer where the caret is.

#include "ime.h"

#define GLFW_INCLUDE_NONE
#define GLFW_EXPOSE_NATIVE_COCOA
#include <GLFW/glfw3.h>
#include <GLFW/glfw3native.h>

#import <Cocoa/Cocoa.h>
#import <objc/runtime.h>

#include <utility>

namespace
{
	ImeHandler g_handler;

	typedef void (*SetMarkedText)(id, SEL, id, NSRange, NSRange);
	typedef void (*UnmarkText)(id, SEL);
	typedef void (*InsertText)(id, SEL, id, NSRange);

	SetMarkedText g_setMarkedText = nullptr;
	UnmarkText g_unmarkText = nullptr;
	InsertText g_insertText = nullptr;

	NSString* plain(id string)
	{
		return [string isKindOfClass:[NSAttributedString class]] ? [(NSAttributedString*)string string] : (NSString*)string;
	}

	void setMarkedText(id self, SEL command, id string, NSRange selected, NSRange replacement)
	{
		g_setMarkedText(self, command, string, selected, replacement);
		NSString* text = plain(string);
		if (!g_handler.compose)
			return;
		if (!text.length)
		{
			g_handler.end();
			return;
		}
		// the caret is given in UTF-16 units: count its characters
		const NSUInteger at = selected.location == NSNotFound ? text.length : MIN(selected.location, text.length);
		const NSUInteger characters = [[text substringToIndex:at] lengthOfBytesUsingEncoding:NSUTF32LittleEndianStringEncoding] / 4;
		g_handler.compose(text.UTF8String ? text.UTF8String : "", (int)characters);
	}

	void unmarkText(id self, SEL command)
	{
		g_unmarkText(self, command);
		if (g_handler.end)
			g_handler.end();
	}

	void insertText(id self, SEL command, id string, NSRange replacement)
	{
		const bool composing = [(id<NSTextInputClient>)self hasMarkedText];
		if (composing && g_handler.end)
			g_handler.end();
		// GLFW sends the characters, and leaves the marked text standing
		g_insertText(self, command, string, replacement);
		if (composing)
			g_unmarkText(self, @selector(unmarkText));
	}

	NSRect firstRect(id self, SEL, NSRange, NSRangePointer)
	{
		NSView* view = (NSView*)self;
		float x = 0.f, y = 0.f, height = 0.f;
		if (!g_handler.caret || !g_handler.caret(x, y, height))
			height = 0.f;
		// the view's coordinates run from the bottom
		const NSRect local = NSMakeRect(x, view.bounds.size.height - y - height, 1.0, height);
		return [view.window convertRectToScreen:[view convertRect:local toView:nil]];
	}

	template <class F>
	F wrap(Class view, SEL selector, F with)
	{
		Method method = class_getInstanceMethod(view, selector);
		return method ? (F)method_setImplementation(method, (IMP)with) : nullptr;
	}
}

void imeAttach(GLFWwindow* window, ImeHandler handler)
{
	g_handler = std::move(handler);
	if (!window || g_setMarkedText)
		return;
	Class view = [glfwGetCocoaView(window) class];
	if (![view conformsToProtocol:@protocol(NSTextInputClient)])
		return;
	g_setMarkedText = wrap(view, @selector(setMarkedText:selectedRange:replacementRange:), &setMarkedText);
	g_unmarkText = wrap(view, @selector(unmarkText), &unmarkText);
	g_insertText = wrap(view, @selector(insertText:replacementRange:), &insertText);
	wrap(view, @selector(firstRectForCharacterRange:actualRange:), &firstRect);
}

void imeCancel(GLFWwindow* window)
{
	NSView* view = window ? glfwGetCocoaView(window) : nil;
	if (!g_unmarkText || ![(id<NSTextInputClient>)view hasMarkedText])
		return;
	[view.inputContext discardMarkedText];
	unmarkText(view, @selector(unmarkText));
}
