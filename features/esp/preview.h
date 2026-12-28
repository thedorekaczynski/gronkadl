// features/esp/preview.h - the Layout card: drag the ESP's elements around a
// hero on a stage, as they'll sit in a match.
#pragma once
#include "core/base.h"

namespace gk::esp {

// The card, on the page being drawn (UI thread).
void layout_card();
void model_preview(Color front, Color back);

// Where the last drawn card put the hero's box, and the centre of its
// picker's "next hero" arrow (for the harness to aim at). Empty before then.
Rect layout_box();
Point layout_next_arrow();
bool layout_fits();
// Whether the hero model is still being read (for the harness, before a shot).
bool model_loading();

} // namespace gk::esp
