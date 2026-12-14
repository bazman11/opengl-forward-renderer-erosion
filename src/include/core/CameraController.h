#pragma once

#include "Camera.h"
#include "IInputProvider.h"
#include <glm/glm.hpp>
#include <functional>

class IInputProvider;

/// Abstract camera controller base.
class CameraController {
public:
    explicit CameraController(Camera &camera);

    virtual ~CameraController() = default;

    void SetMoveSpeed(float speed) { m_moveSpeed = speed; }
    void SetMouseSensitivity(float sensitivity) { m_mouseSensitivity = sensitivity; }

    [[nodiscard]] float GetMoveSpeed() const { return m_moveSpeed; }
    [[nodiscard]] float GetMouseSensitivity() const { return m_mouseSensitivity; }

    virtual void Update(float deltaTime, IInputProvider &input) = 0;

protected:
    Camera &m_camera;
    float m_moveSpeed = 5.0f;
    float m_mouseSensitivity = 0.15f;

    bool m_rmbHoldActive = false;
    bool m_capturedBeforeRmbHold = false;
};

/// Free-fly camera controller (six degrees of freedom).
class FreeFlyController : public CameraController {
public:
    explicit FreeFlyController(Camera &camera);

    void Update(float deltaTime, IInputProvider &input) override;
};

/// First-person camera controller (grounded movement, pitch clamp).
class FirstPersonController : public CameraController {
public:
    explicit FirstPersonController(Camera &camera);

    void Update(float deltaTime, IInputProvider &input) override;
};

/// Shared scene-level camera/player controller used by Scene::UpdateStandardCameraAndPlayer.
///
/// Keeps input mapping and camera behavior in the controller layer while scenes provide
/// player state and speed/radius tuning parameters.
class StandardSceneCameraController {
public:
    explicit StandardSceneCameraController(Camera &camera);

    void SetFirstPersonEyeHeight(float height) { m_firstPersonEyeHeight = height; }
    [[nodiscard]] float GetFirstPersonEyeHeight() const { return m_firstPersonEyeHeight; }

    /// Ray picker: (origin, direction, outHit) -> true on hit. Used by middle-mouse orbit to find the pivot
    /// under the cursor. Without a picker (or on a miss) the pivot falls back to the y = 0 plane or to a
    /// point in front of the camera.
    using SurfacePicker = std::function<bool(const glm::vec3 &, const glm::vec3 &, glm::vec3 &)>;
    void SetSurfacePicker(SurfacePicker picker) { m_picker = std::move(picker); }

    /// Ground sampler: (x, z, outY) -> true when there is ground below (x, z). When set, FirstPerson movement
    /// walks on the ground (Street View style) instead of keeping a constant height.
    using GroundSampler = std::function<bool(float, float, float &)>;
    void SetGroundSampler(GroundSampler sampler) { m_ground = std::move(sampler); }

    void SetOrbitSensitivity(float degreesPerPixel) { m_orbitSensitivity = degreesPerPixel; }

    /// True while the middle mouse button is held and the camera orbits around the picked point.
    [[nodiscard]] bool IsCursorOrbitActive() const { return m_cursorOrbitActive; }
    [[nodiscard]] glm::vec3 GetCursorOrbitPivot() const { return m_cursorOrbitPivot; }

    /// Enables dragging with the left mouse button (off by default). FreeFly: the ground point under the cursor is
    /// grabbed and the camera slides horizontally with it, like a web map. FirstPerson: the view turns instead.
    void SetMapDragEnabled(bool enabled) { m_mapDragEnabled = enabled; }
    [[nodiscard]] bool IsMapDragActive() const { return m_mapDragActive; }

    /// Builds a world-space ray through the cursor. Returns false when the window size is unknown.
    static bool CursorRay(const Camera &camera, const IInputProvider &input, glm::vec3 &origin, glm::vec3 &dir);

    void Update(float deltaTime,
                IInputProvider &input,
                glm::vec3 &playerPos,
                glm::vec3 &outMoveDirXZ,
                float orbitTargetYOffset,
                float &cameraFreeFlySpeed,
                float &cameraFirstPersonSpeed,
                float &cameraThirdPersonSpeed,
                float &cameraOrbitRadius,
                float &outLastEffectiveSpeed);

private:
    Camera &m_camera;
    float m_mouseSensitivity = 0.1f;
    float m_sprintMultiplier = 3.0f;
    bool m_rmbHoldActive = false;
    bool m_capturedBeforeRmbHold = false;
    float m_firstPersonEyeHeight = 0.0f;

    // Middle-mouse orbit around the point under the cursor.
    void UpdateCursorOrbit(IInputProvider &input);
    SurfacePicker m_picker;

    // Left-button map drag.
    void UpdateMapDrag(IInputProvider &input);
    bool m_mapDragEnabled = false;
    bool m_mapDragActive = false;
    glm::vec3 m_mapDragAnchor{0.0f};   // grabbed ground point
    float m_mapDragDistance = 1.0f;    // eye to anchor when the drag started
    glm::vec2 m_mapDragCursor{0.0f};   // cursor position in the previous frame
    GroundSampler m_ground;
    float m_orbitSensitivity = 0.25f;
    bool m_cursorOrbitActive = false;
    bool m_capturedBeforeOrbit = false;
    glm::vec3 m_cursorOrbitPivot{0.0f};
};
