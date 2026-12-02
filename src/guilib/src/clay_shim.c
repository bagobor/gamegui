/* The only file that includes clay.h. See clay_shim.h. */
#define CLAY_IMPLEMENTATION
#include "clay.h"

#include "clay_shim.h"

#include <stdlib.h>
#include <string.h>

/* Clay's default (8192 elements) costs about 3.5 MB; start smaller and grow. */
#define GG_INITIAL_CAPACITY 1024

static Clay_Context*      s_ctx = NULL;
static void*              s_arena = NULL;
static int                s_capacity = 0;
static int                s_open = 0;     /* between begin and end */
static int                s_depth = 0;    /* open elements of ours */
static int                s_solved = 0;   /* the last end produced a layout */
static gg_layout_error_fn s_errorFn = NULL;
static void*              s_errorUser = NULL;

static void gg_forward_error(Clay_ErrorData error)
{
	if (s_errorFn)
		s_errorFn(error.errorText.chars, (int)error.errorText.length, s_errorUser);
}

void gg_layout_set_error_handler(gg_layout_error_fn fn, void* user)
{
	s_errorFn = fn;
	s_errorUser = user;
}

/* (Re)creates the context with room for `capacity` elements. The old context
   stays usable if this fails. */
static int gg_create(int capacity)
{
	Clay_Context* old = s_ctx;
	void* oldArena = s_arena;
	/* Clay_SetMaxElementCount without a current context writes Clay's
	   process-wide defaults; put them back afterwards. */
	int32_t savedDefaultElements = Clay__defaultMaxElementCount;
	int32_t savedDefaultWords = Clay__defaultMaxMeasureTextWordCacheCount;
	uint32_t size;
	void* memory;
	Clay_Arena arena;
	Clay_Dimensions dimensions = { 0.f, 0.f };
	Clay_ErrorHandler handler = { gg_forward_error, NULL };
	Clay_Context* ctx;

	Clay_SetCurrentContext(old);
	Clay_SetMaxElementCount(capacity);
	size = Clay_MinMemorySize();
	memory = malloc(size);
	ctx = NULL;
	if (memory)
	{
		arena = Clay_CreateArenaWithCapacityAndMemory(size, memory);
		ctx = Clay_Initialize(arena, dimensions, handler); /* reads the counts from `old` */
	}

	Clay__defaultMaxElementCount = savedDefaultElements;
	Clay__defaultMaxMeasureTextWordCacheCount = savedDefaultWords;

	if (!ctx)
	{
		free(memory);
		if (old)
		{
			Clay_SetCurrentContext(old);
			Clay_SetMaxElementCount(s_capacity);
		}
		return 0;
	}

	s_ctx = ctx;
	s_arena = memory;
	s_capacity = capacity;
	free(oldArena);
	return 1;
}

static float gg_size(float v)
{
	if (!(v > 0.f)) /* negative or NaN */
		return 0.f;
	return v > 1e9f ? 1e9f : v;
}

static uint16_t gg_u16(float v)
{
	if (!(v > 0.f))
		return 0;
	if (v >= 65535.f)
		return 65535;
	return (uint16_t)(v + 0.5f);
}

static Clay_SizingAxis gg_axis(const gg_layout_axis* a)
{
	Clay_SizingAxis s;
	memset(&s, 0, sizeof(s));
	switch (a->kind)
	{
	case GG_SIZE_FIXED:
	{
		float v = gg_size(a->value);
		s.type = CLAY__SIZING_TYPE_FIXED;
		s.size.minMax.min = v;
		/* Clay reads a max of 0 as "unbounded", which would make a FIXED 0
		   element grow to its content. */
		s.size.minMax.max = v > 0.f ? v : 1e-6f;
		break;
	}
	case GG_SIZE_PERCENT:
	{
		float p = gg_size(a->value);
		s.type = CLAY__SIZING_TYPE_PERCENT;
		s.size.percent = p > 1.f ? 1.f : p;
		break;
	}
	case GG_SIZE_GROW:
		s.type = CLAY__SIZING_TYPE_GROW;
		s.size.minMax.min = gg_size(a->min);
		s.size.minMax.max = gg_size(a->max); /* 0: Clay uses its maximum */
		break;
	default:
		s.type = CLAY__SIZING_TYPE_FIT;
		s.size.minMax.min = gg_size(a->min);
		s.size.minMax.max = gg_size(a->max);
		break;
	}
	return s;
}

static Clay_ElementId gg_id(int index)
{
	Clay_String key;
	key.isStaticallyAllocated = true;
	key.length = 2;
	key.chars = "gg";
	return Clay__HashString(key, (uint32_t)index, 0);
}

int gg_layout_begin(float width, float height, int nodeCount)
{
	int need;
	int capacity;
	Clay_Dimensions dimensions;

	s_open = 0;
	s_depth = 0;
	s_solved = 0;

	if (nodeCount < 0)
		nodeCount = 0;
	need = nodeCount + 2; /* Clay's root container, and Clay stops one short */

	capacity = s_ctx ? s_capacity : GG_INITIAL_CAPACITY;
	while (capacity < need && capacity < (1 << 29))
		capacity *= 2;
	if (capacity < need)
		return 0;

	if (!s_ctx || capacity != s_capacity)
	{
		if (!gg_create(capacity))
			return 0;
	}
	else if (s_ctx->layoutElementsHashMapInternal.length + need >= s_ctx->layoutElementsHashMapInternal.capacity)
	{
		/* Clay never forgets an element id; start over before its id table fills. */
		if (!gg_create(capacity))
			return 0;
	}

	Clay_SetCurrentContext(s_ctx);
	dimensions.width = gg_size(width);
	dimensions.height = gg_size(height);
	Clay_SetLayoutDimensions(dimensions);
	Clay_BeginLayout();
	s_open = 1;
	return 1;
}

void gg_layout_open(int index, const gg_layout_node* node)
{
	Clay_ElementDeclaration decl;
	if (!s_open || !node || index < 0)
		return;

	memset(&decl, 0, sizeof(decl));
	decl.id = gg_id(index);
	decl.layout.sizing.width = gg_axis(&node->width);
	decl.layout.sizing.height = gg_axis(&node->height);
	decl.layout.padding.left = gg_u16(node->padLeft);
	decl.layout.padding.top = gg_u16(node->padTop);
	decl.layout.padding.right = gg_u16(node->padRight);
	decl.layout.padding.bottom = gg_u16(node->padBottom);
	decl.layout.childGap = gg_u16(node->gap);
	decl.layout.layoutDirection = node->direction == GG_DIR_COLUMN ? CLAY_TOP_TO_BOTTOM : CLAY_LEFT_TO_RIGHT;
	decl.layout.childAlignment.x = node->alignX == GG_ALIGN_END ? CLAY_ALIGN_X_RIGHT
		: node->alignX == GG_ALIGN_CENTER ? CLAY_ALIGN_X_CENTER : CLAY_ALIGN_X_LEFT;
	decl.layout.childAlignment.y = node->alignY == GG_ALIGN_END ? CLAY_ALIGN_Y_BOTTOM
		: node->alignY == GG_ALIGN_CENTER ? CLAY_ALIGN_Y_CENTER : CLAY_ALIGN_Y_TOP;

	Clay__OpenElement();
	Clay__ConfigureOpenElement(decl);
	++s_depth;
}

void gg_layout_close(void)
{
	if (!s_open || s_depth <= 0)
		return;
	Clay__CloseElement();
	--s_depth;
}

void gg_layout_end(void)
{
	if (!s_open)
		return;
	while (s_depth > 0)
		gg_layout_close();
	Clay_EndLayout(); /* v0.14 takes no arguments */
	s_solved = !s_ctx->booleanWarnings.maxElementsExceeded;
	s_open = 0;
}

int gg_layout_rect(int index, float out[4])
{
	Clay_ElementId id;
	Clay_LayoutElementHashMapItem* item;
	Clay_ElementData data;

	if (!s_ctx || !s_solved || index < 0 || !out)
		return 0;
	Clay_SetCurrentContext(s_ctx);
	id = gg_id(index);
	/* Clay keeps ids from earlier solves; only one declared in the last
	   solve counts (BeginLayout bumps the generation, declaring an element
	   stamps it with generation + 1). */
	item = Clay__GetHashMapItem(id.id);
	if (item == &Clay_LayoutElementHashMapItem_DEFAULT || item->generation != s_ctx->generation + 1)
		return 0;
	data = Clay_GetElementData(id);
	if (!data.found)
		return 0;
	out[0] = data.boundingBox.x;
	out[1] = data.boundingBox.y;
	out[2] = data.boundingBox.width;
	out[3] = data.boundingBox.height;
	return 1;
}

int gg_layout_capacity(void)
{
	return s_capacity;
}

void gg_layout_shutdown(void)
{
	if (s_ctx && Clay_GetCurrentContext() == s_ctx)
		Clay_SetCurrentContext(NULL);
	free(s_arena);
	s_arena = NULL;
	s_ctx = NULL;
	s_capacity = 0;
	s_open = 0;
	s_depth = 0;
	s_solved = 0;
}
