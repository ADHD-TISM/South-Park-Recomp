#ifndef SP_OVERLAY_H
#define SP_OVERLAY_H

// Puts the settings menu (sp::menu::picture) over every picture RT64 shows, at the window's own size.
namespace sp {
    // Call before RT64::Application::setup.
    void overlay_attach();
}

#endif
