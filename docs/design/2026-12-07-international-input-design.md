# International text input

Goal: a player can type their own language into any edit box, see it, and edit it.

Before this work the library shaped text well (Skribidi) and took composed text from an input
method (`System::handleComposition`), but four things stopped a user in practice:

1. A font drew only its own glyphs. DejaVu has no CJK, Thai or Indic scripts, so that text was
   invisible.
2. An edit box placed its caret and selection by the width of the text before them, which is the
   wrong place in right-to-left text, and the arrow keys moved against the reading direction.
3. The web playground sent a physical keyboard's key presses to the canvas, so input methods and
   dead keys never started.
4. The `guitest` sample showed no composed text (GLFW reports none).

## Parts

| Part | Approach |
| --- | --- |
| Fallback fonts | `<Font Fallback="a.ttf, system">`. Skribidi picks the font per character. System fonts are mapped the first time a text needs a character no loaded font has |
| Right-to-left editing | Caret positions come from the shaped glyphs. A selection is one rectangle per visual stretch. Left and Right follow the line's direction |
| Web keyboard | While a text box has the focus, a hidden field takes the keyboard and forwards composition, text and keys |
| macOS sample | The sample wraps GLFW's `NSTextInputClient` methods and forwards the marked text and the caret rectangle |

Considered for fallback: merging fonts ahead of time (the game must ship one huge file), or asking
the platform for a font per script (three platform APIs). A list of files is the same on every
platform and lets a game ship its own.

## Not covered

- Chinese, Japanese, Korean, Thai or Indic text in the web playground: a page has no system fonts
  and the build ships none, so it takes that input and draws nothing for it.
- Right-aligning a right-to-left edit box.
- Input method support in a Windows or X11 host. `docs/host-input.md` says what a host passes on.
- Per-language choice of Han glyph shapes: the order of the `Fallback` list decides.
- Moving the caret in visual order through mixed-direction text. Arrows move through the text in
  reading order of the line.
