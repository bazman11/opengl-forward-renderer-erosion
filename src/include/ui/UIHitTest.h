#pragma once

/// Hit testing between the ImGui UI and the 3D view.
///
/// RendererUI draws a transparent full-viewport window ("##VP_Overlay") for the HUD pills. ImGui reports
/// io.WantCaptureMouse whenever the cursor is over it, i.e. over the whole 3D view, so WantCaptureMouse alone
/// cannot tell "cursor over a panel" from "cursor over the scene".
namespace UIHitTest
{
    /// Name of the transparent viewport overlay window drawn by RendererUI.
    inline constexpr const char *kViewportOverlayName = "##VP_Overlay";

    /// True when the cursor is over a real UI element: any panel/window other than the viewport overlay, a widget
    /// inside the overlay, or (with includeActiveItem) while a widget is being dragged/edited.
    /// Uses the hover state of the last ImGui frame. Returns false when there is no ImGui context.
    bool IsPointerOverUI(bool includeActiveItem = true);
}
