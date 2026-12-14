#include "ui/UIHitTest.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <cstring>

namespace UIHitTest
{
    namespace
    {
        bool IsOverlay(const ImGuiWindow *window)
        {
            const ImGuiWindow *root = window ? window->RootWindow : nullptr;
            return root && root->Name && std::strcmp(root->Name, kViewportOverlayName) == 0;
        }
    }

    bool IsPointerOverUI(bool includeActiveItem)
    {
        const ImGuiContext *ctx = ImGui::GetCurrentContext();
        if (!ctx)
            return false;
        const ImGuiContext &g = *ctx;

        // A widget being dragged or edited keeps the mouse (e.g. a slider dragged past its panel). A click on the
        // empty overlay also makes its window "active" (ImGui starts a window move); that is not a widget.
        if (includeActiveItem && g.ActiveId != 0 && !IsOverlay(g.ActiveIdWindow))
            return true;

        const ImGuiWindow *hovered = g.HoveredWindow;
        if (!hovered)
            return false;
        if (IsOverlay(hovered))
            return g.HoveredId != 0; // a HUD pill/button inside the overlay
        return true;
    }
}
