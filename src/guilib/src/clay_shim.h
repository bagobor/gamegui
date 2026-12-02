/* Layout solving through Clay (https://github.com/nicbarker/clay), behind a
   plain C interface. clay.h is included only by clay_shim.c: it does not
   compile as C++ below C++20, and no Clay type appears here.

   One solve is gg_layout_begin, a tree of gg_layout_open/gg_layout_close
   pairs (the first opened node is the root), gg_layout_end; the rectangles
   are then read with gg_layout_rect until the next begin. Single-threaded;
   one context is shared by every caller. */
#ifndef GAMEGUI_CLAY_SHIM_H
#define GAMEGUI_CLAY_SHIM_H

#ifdef __cplusplus
extern "C" {
#endif

enum { GG_SIZE_FIT = 0, GG_SIZE_GROW = 1, GG_SIZE_PERCENT = 2, GG_SIZE_FIXED = 3 };
enum { GG_DIR_ROW = 0, GG_DIR_COLUMN = 1 };
enum { GG_ALIGN_START = 0, GG_ALIGN_END = 1, GG_ALIGN_CENTER = 2 };

typedef struct gg_layout_axis {
	int   kind;      /* GG_SIZE_* */
	float value;     /* FIXED: pixels; PERCENT: 0..1 */
	float min, max;  /* FIT/GROW clamps; 0 = unset */
} gg_layout_axis;

typedef struct gg_layout_node {
	gg_layout_axis width, height;
	float padLeft, padTop, padRight, padBottom;
	float gap;
	int   direction;      /* GG_DIR_* */
	int   alignX, alignY; /* GG_ALIGN_* */
} gg_layout_node;

typedef void (*gg_layout_error_fn)(const char* text, int length, void* user);

void gg_layout_set_error_handler(gg_layout_error_fn fn, void* user);
/* nodeCount = number of gg_layout_open calls that will follow. Grows the
   context first if needed. Returns 0 on allocation failure. */
int  gg_layout_begin(float width, float height, int nodeCount);
void gg_layout_open(int index, const gg_layout_node* node); /* index unique per solve, >= 0 */
void gg_layout_close(void);
void gg_layout_end(void);
/* out = x, y, w, h relative to the layout origin. Returns 0 if not found. */
int  gg_layout_rect(int index, float out[4]);
int  gg_layout_capacity(void);   /* current max element count, for tests */
int  gg_layout_context_generation(void); /* contexts created so far, for tests */
void gg_layout_shutdown(void);   /* frees the context; next begin re-creates it */

#ifdef __cplusplus
}
#endif

#endif
