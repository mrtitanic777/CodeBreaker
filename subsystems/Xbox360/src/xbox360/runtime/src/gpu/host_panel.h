#pragma once

#include <cstdint>
#include <vector>

// The PC window's own settings panel and frame rate bar: not the console's (a real one has neither), drawn over the
// picture by the presenter.
//
// F2, or BACK + START held for half a second on a controller, opens the panel: vsync, the upscaler, frame
// generation, the frame rate bar and full screen, each saved to console_settings.ini as it is changed. The title's controllers read as idle while it is open
// (input::HoldForHostPanel). F3 switches the frame rate bar.
namespace gpu::host_panel
{
    // Window thread, once: the settings the window starts with. `hosted`: inside a dashboard's window, which decides
    // about full screen itself.
    void Start(bool vsync, bool upscaler, bool frameGeneration, bool frameRateBar, bool fullscreen, bool hosted);

    void Toggle();
    void ToggleFrameRateBar();
    // Controller buttons newly pressed (XINPUT_GAMEPAD bits) while the panel is open.
    void Press(uint16_t buttons);
    // F11 changed it from outside.
    void SetFullscreenShown(bool fullscreen);

    bool Open();
    bool Vsync();
    bool Upscaler();
    bool FrameGeneration();
    bool FrameRateBar();
    // True once after the panel's full screen row was used: the window thread switches.
    bool TakeFullscreenRequest(bool& fullscreen);

    // The prompt for the commands of the title's mods (mods.h), at the lower left: opened and closed by the key left of 1
    // when there are any. The title has no input while it is open.
    void TogglePrompt();
    bool PromptOpen();
    // A typed character (Enter runs the line, Backspace, Escape), and the arrow up: the line before again.
    void PromptCharacter(char16_t character);
    void PromptPrevious();

    // A frame of the title was handed to the window (any thread).
    void CountFrame();

    // The picture they are drawn from, B8G8R8X8, kWidth x kHeight: the bar's strip on top, the panel under it, then the prompt.
    constexpr uint32_t kWidth = 420, kBarHeight = 26, kPanelHeight = 242, kPromptHeight = 150,
                       kHeight = kBarHeight + kPanelHeight + kPromptHeight;
    // Draws it again when something in it changed; false when `pixels` is as it was. Window thread.
    bool Render(std::vector<uint32_t>& pixels);
}
