// Keeps the mouse cursor visible while one of OUR popups is open (v0.3.6).
//
// The game hides the cursor while a level runs and shows it again in the pause menu. Analyze closes the pause menu (a paused game does not run), so its
// progress popup and the "Silent replay failed" question sat on a RUNNING level with a hidden cursor and could not be clicked. The panel opened with its
// hotkey had the same problem. A CursorLease shows the cursor for as long as the popup that holds it lives; when the last lease ends and the level is
// running, the cursor goes back to hidden, as the game has it.
#pragma once

namespace gdfwr::ui {

class CursorLease {
public:
    CursorLease();
    ~CursorLease();
    CursorLease(CursorLease const&) = delete;
    CursorLease& operator=(CursorLease const&) = delete;
    // Shows the cursor again while a lease exists. The analysis restarts the level over and over and the game may hide the cursor on a restart, so the
    // progress popup calls this a few times per second.
    static void keepVisible();
};

}  // namespace gdfwr::ui
