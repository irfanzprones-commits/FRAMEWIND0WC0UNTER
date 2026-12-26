#include "Cursor.hpp"

#include <Geode/Geode.hpp>

using namespace geode::prelude;

namespace gdfwr::ui {
namespace {

int s_leases = 0;

// Both calls are OPTIONAL bindings: inside a template the requires-expression is false where the function does not exist (another SDK, another
// platform), and the call compiles to nothing. A missing binding can never break the build; the cursor then simply stays as the game has it.
template <class T> void showWith() { if constexpr (requires { T::showCursor(); }) T::showCursor(); }
template <class T> void hideWith() { if constexpr (requires { T::hideCursor(); }) T::hideCursor(); }

void showCursor() {
#ifdef GEODE_IS_WINDOWS   // the mouse cursor of the desktop game; PlatformToolbox::showCursor is what the game's own pause menu calls
    showWith<PlatformToolbox>();
#endif
}
void hideCursor() {
#ifdef GEODE_IS_WINDOWS
    hideWith<PlatformToolbox>();
#endif
}

}  // namespace

CursorLease::CursorLease() {
    s_leases++;
    showCursor();
}

CursorLease::~CursorLease() {
    if (--s_leases > 0) return;
    s_leases = 0;
    // The last popup is gone. A level that runs has no cursor (what the game does); the pause menu, the editor and the menus keep theirs.
    auto* pl = PlayLayer::get();
    if (pl && !pl->m_isPaused) hideCursor();
}

void CursorLease::keepVisible() {
    if (s_leases > 0) showCursor();
}

}  // namespace gdfwr::ui
