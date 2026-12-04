// CEGUI 0.8.7 (OpenGL 3.2 core renderer, TaharezLook) rebuild of the guitest gallery scene that
// lvgl_bench.c draws, for the same render benchmark.
//
//   cegui_bench [--mode full|static|slider] [--frames N] [--shot out.ppm] [--no-surfaces] [--null]
//
// --null uses CEGUI's Null renderer: no window or GL, so the times are CEGUI's own work.
//
// full:   every window's geometry is regenerated every frame (root->invalidate(true)), as gamegui
//         rebuilds its quads every frame;
// static: nothing changes, CEGUI redraws its cached geometry and render-to-texture surfaces;
// slider: the slider, the progress bar that follows it and its label change every frame.
//
// Prints: CEBENCH mode w h update_ms render_ms swap_ms gpu_ms wall_ms thread_cpu_ms (medians;
// wall = update + render; thread_cpu = the main thread's CPU time over the same span)

#include <CEGUI/CEGUI.h>
#include <CEGUI/RendererModules/OpenGL/GL3Renderer.h>
#include <CEGUI/RendererModules/Null/Renderer.h>

#define GLFW_INCLUDE_GLCOREARB
#include <GLFW/glfw3.h>

#include <time.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace CEGUI;

static const float S = 2.f; // logical 1024x768 drawn at 2048x1536

static Window* add(Window* parent, const char* type, float x, float y, float w, float h, const String& text = "")
{
    Window* win = WindowManager::getSingleton().createWindow(type);
    win->setPosition(UVector2(cegui_absdim(x * S), cegui_absdim(y * S)));
    win->setSize(USize(cegui_absdim(w * S), cegui_absdim(h * S)));
    if (!text.empty()) win->setText(text);
    parent->addChild(win);
    return win;
}

static Window* label(Window* parent, float x, float y, float w, const String& text, const char* font = 0)
{
    Window* l = add(parent, "TaharezLook/Label", x, y, w, 20, text);
    l->setProperty("HorzFormatting", "LeftAligned");
    if (font) l->setFont(font);
    return l;
}

static double ms(std::chrono::steady_clock::time_point a, std::chrono::steady_clock::time_point b)
{
    return std::chrono::duration<double, std::milli>(b - a).count();
}

static double threadMs()
{
    timespec ts;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}

static double median(std::vector<double> v)
{
    if (v.empty()) return -1;
    std::sort(v.begin(), v.end());
    return v[v.size() / 2];
}

int main(int argc, char** argv)
{
    std::string mode = "full", shot;
    bool surfaces = true, null = false;
    int frames = 1000, warm = 60;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--mode") && i + 1 < argc) mode = argv[++i];
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc) frames = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--shot") && i + 1 < argc) shot = argv[++i];
        else if (!strcmp(argv[i], "--no-surfaces")) surfaces = false;
        else if (!strcmp(argv[i], "--null")) null = true;
    }

    GLFWwindow* window = 0;
    int fbw = 2048, fbh = 1536;
    if (null) {
        // CEGUI's own work alone: geometry is built into memory and never drawn.
        NullRenderer::bootstrapSystem();
        System::getSingleton().notifyDisplaySizeChanged(Sizef((float)fbw, (float)fbh));
    } else {
    if (!glfwInit()) return 1;
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 2);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE);
    window = glfwCreateWindow(1024, 768, "cegui_bench", 0, 0);
    if (!window) return 1;
    glfwMakeContextCurrent(window);
    glfwSwapInterval(0);
    glfwGetFramebufferSize(window, &fbw, &fbh);
    glViewport(0, 0, fbw, fbh);

    OpenGL3Renderer::bootstrapSystem(Sizef((float)fbw, (float)fbh));
    }
    DefaultResourceProvider* rp = static_cast<DefaultResourceProvider*>(System::getSingleton().getResourceProvider());
    const std::string data = CEGUI_BENCH_DATA;
    rp->setResourceGroupDirectory("schemes", data + "/schemes/");
    rp->setResourceGroupDirectory("imagesets", data + "/imagesets/");
    rp->setResourceGroupDirectory("fonts", data + "/fonts/");
    rp->setResourceGroupDirectory("looknfeels", data + "/looknfeel/");
    Scheme::setDefaultResourceGroup("schemes");
    ImageManager::setImagesetDefaultResourceGroup("imagesets");
    Font::setDefaultResourceGroup("fonts");
    WidgetLookManager::setDefaultResourceGroup("looknfeels");
    Logger::getSingleton().setLoggingLevel(Errors);

    SchemeManager::getSingleton().createFromFile("TaharezLook.scheme");
    FontManager& fm = FontManager::getSingleton();
    // Sizes in logical pixels at 768 lines, scaled with the display like the scheme's font.
    fm.createFreeTypeFont("Body", 13.f, true, "DejaVuSans.ttf", "", ASM_Vertical, Sizef(1024, 768));
    fm.createFreeTypeFont("Small", 11.f, true, "DejaVuSans.ttf", "", ASM_Vertical, Sizef(1024, 768));
    fm.createFreeTypeFont("Big", 15.f, true, "DejaVuSans.ttf", "", ASM_Vertical, Sizef(1024, 768));
    fm.createFreeTypeFont("Huge", 24.f, true, "DejaVuSans.ttf", "", ASM_Vertical, Sizef(1024, 768));

    GUIContext& ctx = System::getSingleton().getDefaultGUIContext();
    ctx.setDefaultFont("Body");
    Window* root = WindowManager::getSingleton().createWindow("DefaultWindow", "root");
    ctx.setRootWindow(root);

    // Basic controls
    Window* w1 = add(root, "TaharezLook/FrameWindow", 10, 10, 330, 430, "Basic controls");
    label(w1, 16, 10, 300, "Label, left aligned");
    Window* l = label(w1, 16, 26, 300, "Label, centred and coloured");
    l->setProperty("HorzFormatting", "CentreAligned");
    l->setProperty("NormalTextColour", "FF2050C0");
    l = label(w1, 16, 42, 300, "Label, right aligned, small font", "Small");
    l->setProperty("HorzFormatting", "RightAligned");
    Window* button = add(w1, "TaharezLook/Button", 16, 64, 110, 32, "Button");
    label(w1, 148, 70, 170, "not clicked yet");
    Window* ib = add(w1, "TaharezLook/StaticImage", 40, 102, 24, 24);
    ib->setProperty("Image", "TaharezLook/MouseTarget");
    ib->setProperty("FrameEnabled", "false");
    ib->setProperty("BackgroundEnabled", "false");
    label(w1, 148, 100, 170, "image: not clicked yet");
    add(w1, "TaharezLook/Checkbox", 16, 126, 140, 20, "Checkbox");
    Window* cb = add(w1, "TaharezLook/Checkbox", 16, 148, 140, 20, "Checked at start");
    static_cast<ToggleButton*>(cb)->setSelected(true);
    label(w1, 148, 136, 170, "checked: second");
    Window* group = add(w1, "TaharezLook/GroupBox", 16, 172, 298, 58, "Panel with a password edit box");
    Window* pw = add(group, "TaharezLook/Editbox", 4, 4, 280, 24, "secret");
    static_cast<Editbox*>(pw)->setTextMasked(true);
    label(w1, 16, 244, 80, "Edit box");
    add(w1, "TaharezLook/Editbox", 90, 240, 224, 24, "Edit me");
    label(w1, 16, 274, 80, "Numeric");
    // An edit box: CEGUI's Spinner needs a PCRE build for its validator.
    add(w1, "TaharezLook/Editbox", 90, 270, 224, 24, "42");
    label(w1, 16, 304, 80, "Key binder");
    add(w1, "TaharezLook/Editbox", 90, 300, 224, 24, "click, then press a key");
    label(w1, 16, 334, 80, "Combo box");
    Combobox* combo = static_cast<Combobox*>(add(w1, "TaharezLook/Combobox", 90, 330, 224, 120));
    const char* colours[] = { "red", "green", "blue" };
    for (int i = 0; i < 3; ++i) combo->addItem(new ListboxTextItem(colours[i]));
    combo->setText("pick a colour");

    // Values and scrolling
    Window* w2 = add(root, "TaharezLook/FrameWindow", 350, 10, 330, 430, "Values and scrolling");
    label(w2, 16, 10, 300, "Slider (drag it, or use the wheel)");
    Slider* slider = static_cast<Slider*>(add(w2, "TaharezLook/Slider", 16, 34, 218, 16));
    slider->setMaxValue(1.f);
    slider->setCurrentValue(0.5f);
    Window* pct = label(w2, 270, 32, 50, "50%");
    label(w2, 16, 56, 300, "Progress bar (follows the slider)");
    ProgressBar* progress = static_cast<ProgressBar*>(add(w2, "TaharezLook/ProgressBar", 16, 78, 298, 14));
    progress->setProgress(0.5f);
    label(w2, 16, 98, 300, "Signed progress bar (grows from the middle)");
    add(w2, "TaharezLook/ProgressBar", 16, 120, 298, 10);
    label(w2, 16, 140, 300, "Image bar");
    static_cast<ProgressBar*>(add(w2, "TaharezLook/AlternateProgressBar", 16, 162, 298, 14))->setProgress(0.5f);
    label(w2, 16, 182, 100, "Scroll bar");
    add(w2, "TaharezLook/VerticalScrollbar", 16, 204, 16, 180);
    label(w2, 40, 208, 70, "at 0%");
    label(w2, 40, 236, 100, "Image boxes");
    const char* cursors[] = { "MouseArrow", "MouseMoveCursor", "MouseEsWeCursor", "MouseNoSoCursor", "MouseNwSeCursor" };
    for (int i = 0; i < 5; ++i) {
        Window* img = add(w2, "TaharezLook/StaticImage", 40 + (i % 3) * 26, 262 + (i / 3) * 34, 24, 30);
        img->setProperty("Image", String("TaharezLook/") + cursors[i]);
        img->setProperty("FrameEnabled", "false");
        img->setProperty("BackgroundEnabled", "false");
    }
    label(w2, 130, 182, 100, "Scroll pane");
    ScrollablePane* pane = static_cast<ScrollablePane*>(add(w2, "TaharezLook/ScrollablePane", 130, 204, 184, 182));
    Window* paneText = add(pane, "TaharezLook/StaticText", 0, 0, 164, 420,
        "A scroll pane shows a window that is taller than itself and moves it with its scroll bar. This label "
        "is 420 units tall inside a pane of 180. Use the arrows, drag the thumb, click the track or turn the "
        "wheel. Line after line of text follows so that there is something to scroll through: one, two, three, "
        "four, five, six, seven, eight, nine, ten, eleven, twelve.");
    paneText->setProperty("HorzFormatting", "WordWrapLeftAligned");
    paneText->setProperty("VertFormatting", "TopAligned");
    paneText->setProperty("FrameEnabled", "false");
    paneText->setProperty("BackgroundEnabled", "false");

    // Lists and text
    Window* w3 = add(root, "TaharezLook/FrameWindow", 690, 10, 324, 430, "Lists and text");
    label(w3, 16, 10, 140, "List box");
    Listbox* list = static_cast<Listbox*>(add(w3, "TaharezLook/Listbox", 16, 30, 140, 96));
    const char* fruit[] = { "Apple", "Banana", "Cherry", "Damson", "Elderberry", "Fig" };
    for (int i = 0; i < 6; ++i) list->addItem(new ListboxTextItem(fruit[i]));
    label(w3, 168, 10, 150, "Categorized list");
    Tree* tree = static_cast<Tree*>(add(w3, "TaharezLook/Tree", 168, 30, 140, 116));
    const char* groups[2] = { "Fruit", "Vegetables" };
    const char* items[2][3] = { { "Apple", "Banana", 0 }, { "Carrot", "Leek", "Onion" } };
    for (int g = 0; g < 2; ++g) {
        TreeItem* gi = new TreeItem(groups[g]);
        tree->addItem(gi);
        for (int i = 0; i < 3 && items[g][i]; ++i) gi->addItem(new TreeItem(items[g][i]));
        gi->toggleIsOpen();
    }
    label(w3, 16, 154, 300, "nothing picked");
    label(w3, 16, 180, 300, "Markup text");
    Window* markup = add(w3, "TaharezLook/StaticText", 16, 200, 292, 164,
        "Markup text mixes styles in one block: [colour='FFC02020']red[colour='FFFFFFFF'], "
        "[colour='FF208020']green[colour='FFFFFFFF'] and [colour='FF2040C0']blue[colour='FFFFFFFF'] words, "
        "bold and italic spans, an image [image='TaharezLook/MouseTarget'] in the line, a "
        "[colour='FF2040C0']first link[colour='FFFFFFFF'] and a [colour='FF2040C0']second link"
        "[colour='FFFFFFFF'] to click, and a [colour='FF806000']word with a tooltip[colour='FFFFFFFF'].\n\n"
        "    a list item\n\n    another list item");
    markup->setProperty("HorzFormatting", "WordWrapLeftAligned");
    markup->setProperty("VertFormatting", "TopAligned");
    label(w3, 16, 372, 300, "no link clicked");

    // Text below the windows
    Window* hint = label(root, 10, 450, 1000, "Right-click the background for a menu, hover the button for a tooltip, "
        "drag a window by its title, resize it by its corner grip.");
    hint->setProperty("NormalTextColour", "FFE0E0E0");
    Window* ctxl = label(root, 10, 474, 600, "Context menu: nothing chosen", "Big");
    ctxl->setProperty("NormalTextColour", "FFF0D040");
    const char* fx[] = { "Outline", "Glow", "Soft shadow", "All three" };
    const char* fxc[] = { "FFFFFFFF", "FF40E0FF", "FFF0D040", "FFF06020" };
    for (int i = 0; i < 4; ++i) {
        Window* t = add(root, "TaharezLook/Label", 10 + i * 248, 520, 240, 40, fx[i]);
        t->setFont("Huge");
        t->setProperty("HorzFormatting", "LeftAligned");
        t->setProperty("NormalTextColour", fxc[i]);
    }
    label(root, 10, 570, 1000, "Small text keeps its outline and shadow: the effects scale with the font, the glyphs stay pixel sharp.")
        ->setProperty("NormalTextColour", "FFFFFFFF");
    label(root, 10, 592, 1000, "Drawn from script: render:drawText(font, text, area, clip, format, colour, this.textEffects)")
        ->setProperty("NormalTextColour", "FF40F0C0");
    (void)button;
    // TaharezLook draws each frame window through a texture (AutoRenderingSurface); without it
    // every window's geometry goes straight to the screen.
    if (!surfaces)
        for (Window* w : { w1, w2, w3 }) w->setUsingAutoRenderingSurface(false);

    GLuint queries[4];
    if (!null) glGenQueries(4, queries);
    std::vector<double> up, rend, swp, gpu, thread;
    auto last = std::chrono::steady_clock::now();
    for (int i = 0; i < warm + frames; ++i) {
        auto t0 = std::chrono::steady_clock::now();
        const double c0 = threadMs();
        System::getSingleton().injectTimePulse((float)ms(last, t0) / 1000.f);
        ctx.injectTimePulse((float)ms(last, t0) / 1000.f);
        last = t0;
        if (mode == "full") {
            root->invalidate(true);
        } else if (mode == "slider") {
            float v = (i % 2) ? 0.25f : 0.75f;
            slider->setCurrentValue(v);
            progress->setProgress(v);
            pct->setText(PropertyHelper<int>::toString((int)(v * 100)) + "%");
        }
        auto t1 = std::chrono::steady_clock::now();
        if (!null) {
            glBeginQuery(GL_TIME_ELAPSED, queries[i % 4]);
            glClearColor(0.31f, 0.32f, 0.35f, 1.f);
            glClear(GL_COLOR_BUFFER_BIT);
        }
        System::getSingleton().renderAllGUIContexts();
        if (!null) glEndQuery(GL_TIME_ELAPSED);
        auto t2 = std::chrono::steady_clock::now();
        const double c2 = threadMs();
        if (!null && i == warm + frames - 1 && !shot.empty()) {
            std::vector<unsigned char> px((size_t)fbw * fbh * 3);
            glPixelStorei(GL_PACK_ALIGNMENT, 1);
            glReadPixels(0, 0, fbw, fbh, GL_RGB, GL_UNSIGNED_BYTE, px.data());
            FILE* f = fopen(shot.c_str(), "wb");
            fprintf(f, "P6 %d %d 255\n", fbw, fbh);
            for (int y = fbh - 1; y >= 0; --y) fwrite(&px[(size_t)y * fbw * 3], 1, (size_t)fbw * 3, f);
            fclose(f);
        }
        if (!null) {
            glfwSwapBuffers(window);
            glfwPollEvents();
        }
        auto t3 = std::chrono::steady_clock::now();
        if (i >= warm) {
            up.push_back(ms(t0, t1));
            rend.push_back(ms(t1, t2));
            thread.push_back(c2 - c0);
            swp.push_back(ms(t2, t3));
            if (!null && i >= warm + 3) {
                GLuint64 ns = 0;
                glGetQueryObjectui64v(queries[(i - 3) % 4], GL_QUERY_RESULT, &ns);
                gpu.push_back(ns / 1e6);
            }
        }
    }
    std::vector<double> cpu(up.size());
    for (size_t i = 0; i < up.size(); ++i) cpu[i] = up[i] + rend[i];
    printf("CEBENCH %s %d %d %.3f %.3f %.3f %.3f %.3f %.3f\n", mode.c_str(), fbw, fbh,
        median(up), median(rend), median(swp), median(gpu), median(cpu), median(thread));
    if (null) {
        NullRenderer::destroySystem();
    } else {
        OpenGL3Renderer::destroySystem();
        glfwTerminate();
    }
    return 0;
}
