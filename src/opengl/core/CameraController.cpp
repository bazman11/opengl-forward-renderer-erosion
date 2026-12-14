#include "core/CameraController.h"
#include <GLFW/glfw3.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cmath>

CameraController::CameraController(Camera& camera)
    : m_camera(camera)
{
}

FreeFlyController::FreeFlyController(Camera& camera)
    : CameraController(camera)
{
}

void FreeFlyController::Update(float deltaTime, IInputProvider& input) {
    // Persistent toggle with TAB
    if (input.IsKeyPressed(GLFW_KEY_TAB)) {
        if (m_rmbHoldActive) {
            m_capturedBeforeRmbHold = !m_capturedBeforeRmbHold;
        } else {
            input.SetMouseCaptured(!input.IsMouseCaptured());
        }
    }

    // Temporary hold-to-look with RMB
    const bool rmbDown = input.IsMouseButtonDown(GLFW_MOUSE_BUTTON_RIGHT);
    if (rmbDown && !m_rmbHoldActive) {
        m_rmbHoldActive = true;
        m_capturedBeforeRmbHold = input.IsMouseCaptured();
        if (!input.IsMouseCaptured()) {
            input.SetMouseCaptured(true);
        }
    } else if (!rmbDown && m_rmbHoldActive) {
        m_rmbHoldActive = false;
        if (!m_capturedBeforeRmbHold) {
            input.SetMouseCaptured(false);
        }
    }

    if (input.IsMouseCaptured()) {
        m_camera.Rotate(input.GetMouseDeltaX() * m_mouseSensitivity,
                        -input.GetMouseDeltaY() * m_mouseSensitivity);
    }

    if (input.IsKeyDown(GLFW_KEY_W)) m_camera.Move(CameraDirection::Forward,  m_moveSpeed, deltaTime);
    if (input.IsKeyDown(GLFW_KEY_S)) m_camera.Move(CameraDirection::Backward, m_moveSpeed, deltaTime);
    if (input.IsKeyDown(GLFW_KEY_A)) m_camera.Move(CameraDirection::Left,     m_moveSpeed, deltaTime);
    if (input.IsKeyDown(GLFW_KEY_D)) m_camera.Move(CameraDirection::Right,    m_moveSpeed, deltaTime);
    if (input.IsKeyDown(GLFW_KEY_SPACE)) m_camera.Move(CameraDirection::Up,   m_moveSpeed, deltaTime);
    if (input.IsKeyDown(GLFW_KEY_LEFT_CONTROL)) m_camera.Move(CameraDirection::Down, m_moveSpeed, deltaTime);
}

FirstPersonController::FirstPersonController(Camera& camera)
    : CameraController(camera)
{
    m_camera.SetMode(CameraMode::FirstPerson);
}

void FirstPersonController::Update(float deltaTime, IInputProvider& input) {
    // Persistent toggle with TAB
    if (input.IsKeyPressed(GLFW_KEY_TAB)) {
        if (m_rmbHoldActive) {
            m_capturedBeforeRmbHold = !m_capturedBeforeRmbHold;
        } else {
            input.SetMouseCaptured(!input.IsMouseCaptured());
        }
    }

    // Temporary hold-to-look with RMB
    const bool rmbDown = input.IsMouseButtonDown(GLFW_MOUSE_BUTTON_RIGHT);
    if (rmbDown && !m_rmbHoldActive) {
        m_rmbHoldActive = true;
        m_capturedBeforeRmbHold = input.IsMouseCaptured();
        if (!input.IsMouseCaptured()) {
            input.SetMouseCaptured(true);
        }
    } else if (!rmbDown && m_rmbHoldActive) {
        m_rmbHoldActive = false;
        if (!m_capturedBeforeRmbHold) {
            input.SetMouseCaptured(false);
        }
    }

    if (input.IsMouseCaptured()) {
        m_camera.Rotate(input.GetMouseDeltaX() * m_mouseSensitivity,
                        -input.GetMouseDeltaY() * m_mouseSensitivity);
    }

    if (input.IsKeyDown(GLFW_KEY_W)) m_camera.Move(CameraDirection::Forward,  m_moveSpeed, deltaTime);
    if (input.IsKeyDown(GLFW_KEY_S)) m_camera.Move(CameraDirection::Backward, m_moveSpeed, deltaTime);
    if (input.IsKeyDown(GLFW_KEY_A)) m_camera.Move(CameraDirection::Left,     m_moveSpeed, deltaTime);
    if (input.IsKeyDown(GLFW_KEY_D)) m_camera.Move(CameraDirection::Right,    m_moveSpeed, deltaTime);
    if (input.IsKeyDown(GLFW_KEY_SPACE)) m_camera.Move(CameraDirection::Up,   m_moveSpeed, deltaTime);
    if (input.IsKeyDown(GLFW_KEY_LEFT_CONTROL)) m_camera.Move(CameraDirection::Down, m_moveSpeed, deltaTime);
}

StandardSceneCameraController::StandardSceneCameraController(Camera& camera)
    : m_camera(camera)
{
}

bool StandardSceneCameraController::CursorRay(const Camera& camera, const IInputProvider& input,
                                              glm::vec3& origin, glm::vec3& dir) {
    const glm::vec2 size = input.GetWindowSize();
    if (size.x <= 0.0f || size.y <= 0.0f) return false;
    const glm::vec2 cursor = input.GetCursorPosition();
    const glm::vec2 ndc(2.0f * cursor.x / size.x - 1.0f, 1.0f - 2.0f * cursor.y / size.y);
    camera.ScreenPointToRay(ndc, origin, dir);
    return true;
}

void StandardSceneCameraController::UpdateCursorOrbit(IInputProvider& input) {
    const bool mmbDown = input.IsMouseButtonDown(GLFW_MOUSE_BUTTON_MIDDLE);

    if (!m_cursorOrbitActive) {
        // Start only on a fresh press over the 3D view (InputManager blocks the press while ImGui owns the mouse).
        if (!input.IsMouseButtonPressed(GLFW_MOUSE_BUTTON_MIDDLE)) return;

        glm::vec3 origin, dir;
        if (!CursorRay(m_camera, input, origin, dir)) {
            origin = m_camera.GetPosition();
            dir = m_camera.GetForward();
        }

        glm::vec3 pivot;
        bool found = m_picker && m_picker(origin, dir, pivot);
        if (!found && dir.y < -1e-4f) {
            // Fallback: ground plane y = 0.
            const float t = -origin.y / dir.y;
            if (t > 0.0f) {
                pivot = origin + dir * t;
                found = true;
            }
        }
        if (!found) {
            const float distance = std::max(m_camera.GetOrbitRadius(), 10.0f);
            pivot = origin + dir * distance;
        }

        // Orbiting moves the eye freely; FirstPerson/ThirdPerson would snap it back to the player each frame.
        if (m_camera.GetMode() != CameraMode::FreeFly) {
            const glm::vec3 eye = m_camera.GetPosition();
            m_camera.SetMode(CameraMode::FreeFly);
            m_camera.SetPosition(eye);
        }

        m_cursorOrbitPivot = pivot;
        m_cursorOrbitActive = true;
        m_capturedBeforeOrbit = input.IsMouseCaptured();
        if (!m_capturedBeforeOrbit) input.SetMouseCaptured(true); // hide cursor, get raw deltas
        spdlog::debug("[Camera] orbit pivot=({:.2f}, {:.2f}, {:.2f}) {}", pivot.x, pivot.y, pivot.z,
                      found ? "" : "(no surface under cursor)");
        return;
    }

    if (!mmbDown) {
        m_cursorOrbitActive = false;
        if (!m_capturedBeforeOrbit) input.SetMouseCaptured(false); // GLFW puts the cursor back where it was
        return;
    }

    const float dx = input.GetMouseDeltaX();
    const float dy = input.GetMouseDeltaY();
    if (dx == 0.0f && dy == 0.0f) return;

    // Express the eye in the camera basis relative to the pivot, rotate the camera, rebuild the eye from the
    // new basis: the pivot keeps its place on screen and the camera turns around it (turntable orbit).
    const glm::vec3 offset = m_camera.GetPosition() - m_cursorOrbitPivot;
    const glm::vec3 f0 = m_camera.GetForward(), r0 = m_camera.GetRight(), u0 = m_camera.GetUp();
    const float cf = glm::dot(offset, f0), cr = glm::dot(offset, r0), cu = glm::dot(offset, u0);

    m_camera.Rotate(dx * m_orbitSensitivity, -dy * m_orbitSensitivity);

    const glm::vec3 f1 = m_camera.GetForward(), r1 = m_camera.GetRight(), u1 = m_camera.GetUp();
    m_camera.SetPosition(m_cursorOrbitPivot + f1 * cf + r1 * cr + u1 * cu);
}

void StandardSceneCameraController::UpdateMapDrag(IInputProvider& input) {
    // Mouse look and middle-mouse orbit own the (captured) cursor.
    if (!m_mapDragEnabled || m_cursorOrbitActive || input.IsMouseCaptured() ||
        m_camera.GetMode() == CameraMode::ThirdPerson || !input.IsMouseButtonDown(GLFW_MOUSE_BUTTON_LEFT)) {
        m_mapDragActive = false;
        return;
    }
    const glm::vec2 cursor = input.GetCursorPosition();
    const float windowHeight = input.GetWindowSize().y;
    glm::vec3 origin, dir;
    if (!CursorRay(m_camera, input, origin, dir)) return;

    if (!m_mapDragActive) {
        if (!input.IsMouseButtonPressed(GLFW_MOUSE_BUTTON_LEFT)) return;
        if (m_camera.GetMode() == CameraMode::FreeFly && !(m_picker && m_picker(origin, dir, m_mapDragAnchor))) {
            if (dir.y > -0.02f || origin.y <= 0.0f) return; // sky
            m_mapDragAnchor = origin - dir * (origin.y / dir.y); // next to the terrain: plane y = 0
        }
        m_mapDragDistance = std::max(glm::length(m_mapDragAnchor - origin), 1e-3f);
        m_mapDragCursor = cursor;
        m_mapDragActive = true;
        return;
    }

    const glm::vec2 delta = cursor - m_mapDragCursor;
    m_mapDragCursor = cursor;
    if (delta.x == 0.0f && delta.y == 0.0f) return;

    if (m_camera.GetMode() == CameraMode::FirstPerson) {
        const float degreesPerPixel = m_camera.GetFOV() / windowHeight;
        m_camera.Rotate(-delta.x * degreesPerPixel, delta.y * degreesPerPixel);
        return;
    }

    // Keep the grabbed point under the cursor: intersect the cursor ray with the horizontal plane through it.
    const glm::vec3 eye = m_camera.GetPosition();
    glm::vec3 move;
    bool regrab = false;
    const float t = std::abs(dir.y) > 0.12f ? (m_mapDragAnchor.y - origin.y) / dir.y : -1.0f;
    if (t > 0.0f && t < 4.0f * m_mapDragDistance) {
        move = m_mapDragAnchor - (origin + dir * t);
    } else {
        // Near the horizon that plane runs away to infinity; move by the size of a pixel at the grabbed distance.
        const float perPixel = 2.0f * m_mapDragDistance * std::tan(glm::radians(m_camera.GetFOV()) * 0.5f) / windowHeight;
        const glm::vec3 right = m_camera.GetRight();
        const glm::vec3 forward = glm::normalize(glm::cross(glm::vec3(0.0f, 1.0f, 0.0f), right));
        move = (forward * delta.y * 4.0f - right * delta.x) * perPixel;
        regrab = true;
    }
    move.y = 0.0f;
    m_camera.SetPosition(eye + move);
    if (regrab && CursorRay(m_camera, input, origin, dir)) // the next exact step must not jump back to the old point
        m_mapDragAnchor = origin + dir * m_mapDragDistance;
}

void StandardSceneCameraController::Update(float deltaTime,
                                           IInputProvider& input,
                                           glm::vec3& playerPos,
                                           glm::vec3& outMoveDirXZ,
                                           float orbitTargetYOffset,
                                           float& cameraFreeFlySpeed,
                                           float& cameraFirstPersonSpeed,
                                           float& cameraThirdPersonSpeed,
                                           float& cameraOrbitRadius,
                                           float& outLastEffectiveSpeed) {
    // Middle mouse: orbit around the point under the cursor (takes over mouse look while held).
    UpdateCursorOrbit(input);
    // Left mouse: drag the map (FreeFly) or turn the view (FirstPerson).
    UpdateMapDrag(input);

    // TAB is a persistent toggle; RMB is temporary hold-to-look.
    const bool rmbDown = input.IsMouseButtonDown(GLFW_MOUSE_BUTTON_RIGHT);

    if (input.IsKeyPressed(GLFW_KEY_TAB)) {
        if (m_rmbHoldActive) {
            // While RMB-holding, toggle the baseline state restored on release.
            m_capturedBeforeRmbHold = !m_capturedBeforeRmbHold;
        } else {
            input.SetMouseCaptured(!input.IsMouseCaptured());
        }
    }

    if (m_cursorOrbitActive) {
        // RMB hold-to-look is ignored while orbiting (both would fight over cursor capture).
    } else if (rmbDown && !m_rmbHoldActive) {
        m_rmbHoldActive = true;
        m_capturedBeforeRmbHold = input.IsMouseCaptured();
        if (!input.IsMouseCaptured()) {
            input.SetMouseCaptured(true);
        }
    } else if (!rmbDown && m_rmbHoldActive) {
        m_rmbHoldActive = false;
        if (!m_capturedBeforeRmbHold) {
            input.SetMouseCaptured(false);
        }
    }

    // Camera mode switching.
    if (input.IsKeyPressed(GLFW_KEY_F1)) {
        m_camera.SetMode(CameraMode::FreeFly);
        spdlog::debug("[Camera] mode: FreeFly");
    }
    if (input.IsKeyPressed(GLFW_KEY_F2)) {
        m_camera.SetMode(CameraMode::FirstPerson);
        spdlog::debug("[Camera] mode: FirstPerson");
    }
    if (input.IsKeyPressed(GLFW_KEY_F3)) {
        m_camera.SetMode(CameraMode::ThirdPerson);
        m_camera.SetOrbitTarget(playerPos);
        m_camera.SetOrbitRadius(cameraOrbitRadius);
        spdlog::debug("[Camera] mode: ThirdPerson");
    }

    if (input.IsMouseCaptured() && !m_cursorOrbitActive)
        m_camera.Rotate(input.GetMouseDeltaX() * m_mouseSensitivity, -input.GetMouseDeltaY() * m_mouseSensitivity);

    float currentFreeFly = cameraFreeFlySpeed;
    float currentFirstPerson = cameraFirstPersonSpeed;
    float currentThirdPerson = cameraThirdPersonSpeed;

    const float scrollDelta = input.GetMouseScrollDeltaY();
    if (scrollDelta != 0.0f) {
        if (m_camera.GetMode() == CameraMode::ThirdPerson) {
            constexpr float kOrbitZoomStep = 0.75f;
            constexpr float kOrbitZoomMin = 1.0f;
            constexpr float kOrbitZoomMax = 30.0f;

            cameraOrbitRadius -= scrollDelta * kOrbitZoomStep;
            if (cameraOrbitRadius < kOrbitZoomMin) cameraOrbitRadius = kOrbitZoomMin;
            if (cameraOrbitRadius > kOrbitZoomMax) cameraOrbitRadius = kOrbitZoomMax;

            m_camera.SetOrbitRadius(cameraOrbitRadius);
            spdlog::debug("[Camera] ThirdPerson zoom radius: {:.2f}", cameraOrbitRadius);
        } else if (m_camera.GetMode() == CameraMode::FreeFly || m_camera.GetMode() == CameraMode::FirstPerson) {
            constexpr float kFovZoomStep = 2.0f;
            const float newFov = m_camera.GetFOV() - scrollDelta * kFovZoomStep;
            m_camera.SetFOV(newFov);
            spdlog::debug("[Camera] {} zoom FOV: {:.1f}",
                         m_camera.GetMode() == CameraMode::FirstPerson ? "FirstPerson" : "FreeFly",
                         m_camera.GetFOV());
        }
    }

    const float sprintMultiplier =
        (input.IsKeyDown(GLFW_KEY_LEFT_SHIFT) || input.IsKeyDown(GLFW_KEY_RIGHT_SHIFT)) ? m_sprintMultiplier : 1.0f;
    currentFreeFly *= sprintMultiplier;
    currentFirstPerson *= sprintMultiplier;
    currentThirdPerson *= sprintMultiplier;

    float fwd = 0.0f, right = 0.0f, up = 0.0f;
    if (input.IsKeyDown(GLFW_KEY_W))            fwd   += 1.0f;
    if (input.IsKeyDown(GLFW_KEY_S))            fwd   -= 1.0f;
    if (input.IsKeyDown(GLFW_KEY_D))            right += 1.0f;
    if (input.IsKeyDown(GLFW_KEY_A))            right -= 1.0f;
    if (input.IsKeyDown(GLFW_KEY_SPACE))        up    += 1.0f;
    if (input.IsKeyDown(GLFW_KEY_LEFT_CONTROL)) up    -= 1.0f;

    outMoveDirXZ = glm::vec3(0.0f);

    if (m_camera.GetMode() == CameraMode::FreeFly) {
        outLastEffectiveSpeed = currentFreeFly;
        if (fwd   > 0.0f) m_camera.Move(CameraDirection::Forward,  currentFreeFly, deltaTime);
        if (fwd   < 0.0f) m_camera.Move(CameraDirection::Backward, currentFreeFly, deltaTime);
        if (right > 0.0f) m_camera.Move(CameraDirection::Right,    currentFreeFly, deltaTime);
        if (right < 0.0f) m_camera.Move(CameraDirection::Left,     currentFreeFly, deltaTime);
        if (up    > 0.0f) m_camera.Move(CameraDirection::Up,       currentFreeFly, deltaTime);
        if (up    < 0.0f) m_camera.Move(CameraDirection::Down,     currentFreeFly, deltaTime);
    } else {
        const glm::vec3 fwdXZ   = glm::normalize(glm::vec3(m_camera.GetForward().x, 0.0f, m_camera.GetForward().z));
        const glm::vec3 rightXZ = glm::normalize(glm::vec3(m_camera.GetRight().x,   0.0f, m_camera.GetRight().z));
        outMoveDirXZ = fwdXZ * fwd + rightXZ * right;

        if (m_camera.GetMode() == CameraMode::FirstPerson) {
            outLastEffectiveSpeed = currentFirstPerson;
            playerPos += outMoveDirXZ * (currentFirstPerson * deltaTime);
            float groundY = 0.0f;
            if (m_ground && m_ground(playerPos.x, playerPos.z, groundY)) {
                playerPos.y = groundY; // walk on the terrain (Street View style)
            } else {
                playerPos.y += up * currentFirstPerson * deltaTime;
            }
            m_camera.SetPosition(playerPos + glm::vec3(0.0f, m_firstPersonEyeHeight, 0.0f)); // ← add offset
        } else if (m_camera.GetMode() == CameraMode::ThirdPerson) {
            outLastEffectiveSpeed = currentThirdPerson;
            playerPos += outMoveDirXZ * (currentThirdPerson * deltaTime);
            playerPos.y += up * currentThirdPerson * deltaTime;
            m_camera.SetOrbitTarget(playerPos + glm::vec3(0.0f, orbitTargetYOffset, 0.0f));
        }
    }

    const bool moving   = fwd != 0.0f || right != 0.0f || up != 0.0f;
    const bool rotating = input.IsMouseCaptured() && !m_cursorOrbitActive && (input.GetMouseDeltaX() != 0.0f || input.GetMouseDeltaY() != 0.0f);
    if (moving || rotating) {
        const glm::vec3 pos = m_camera.GetPosition();
        spdlog::debug("[Camera] pos=({:.2f}, {:.2f}, {:.2f})  yaw={:.1f}deg  pitch={:.1f}deg",
                     pos.x, pos.y, pos.z, m_camera.GetYaw(), m_camera.GetPitch());
    }
}
