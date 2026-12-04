#include "opensampl/midi_grid.h"
#include <cassert>
int main() {
    midi_grid::Editor editor;
    int a = editor.add(0, 60, 0, 16, 100, 0);
    int b = editor.add(0, 64, 16, 16, 110, 1);
    assert(editor.notes.size() == 2);
    assert(editor.notes[0].id == a && editor.notes[0].pattern == 0);
    assert(editor.notes[1].id == b && editor.notes[1].pattern == 1);
    editor.selectOne(b); editor.copy(); editor.paste(64);
    assert(editor.notes.back().pattern == 1);
    editor.undo(); assert(editor.notes.size() == 2);
    assert(editor.snap(9) == 16);
    editor.quantizeTicks = 4; assert(editor.snap(9) == 8);
}
