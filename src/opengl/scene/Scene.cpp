#include "scene/Scene.h"
#include "scene/FrameSubmission.h"
#include "scene/LightUtils.h"
#include "core/IInputProvider.h"
#include "scene/ReflectionProbe.h"
#include <GLFW/glfw3.h>
#include <imgui.h>
#include "ui/UIHitTest.h"
#include <spdlog/spdlog.h>

#include <algorithm>

Scene::Scene()
    : m_standardCameraController(m_camera) {
    m_standardCameraController.SetSurfacePicker(
        [this](const glm::vec3& origin, const glm::vec3& dir, glm::vec3& hit) { return RaycastSurface(origin, dir, hit); });
    // Ground following only in Street View, so FirstPerson in other scenes keeps its old behaviour.
    m_standardCameraController.SetGroundSampler(
        [this](float x, float z, float& y) { return m_streetView.active && SampleSurfaceHeight(x, z, y); });
}

void Scene::SetCamera(Camera camera) {
    m_camera = std::move(camera);
}

void Scene::SetClearColor(glm::vec4 color) {
    m_clearColor = color;
}

void Scene::SetSkybox(std::shared_ptr<Skybox> skybox) {
    m_skybox = std::move(skybox);
}

void Scene::SetReflectionProbe(std::shared_ptr<ReflectionProbe> probe) {
    m_reflectionProbe = std::move(probe);
}

void Scene::SetIblIntensity(float intensity) {
    if (m_reflectionProbe)
        m_reflectionProbe->intensity = intensity;
}

size_t Scene::AddObject(RenderItem item) {
    if (!item.material && !item.shader)
        spdlog::warn("[Scene] AddObject: RenderItem has no material or shader — will render with error shader");
    m_objects.push_back(std::move(item));
    return m_objects.size() - 1;
}

RenderItem& Scene::GetObject(size_t index) {
    return m_objects[index];
}

Camera& Scene::GetCamera() {
    return m_camera;
}

LightEnvironment& Scene::GetLights() {
    return m_lights;
}

const LightEnvironment& Scene::GetLights() const {
    return m_lights;
}

void Scene::SetAmbientLight(const glm::vec3& color, float intensity) {
    m_lights.ambientColor = color;
    m_lights.ambientIntensity = intensity;
}

float Scene::GetCurrentCameraSpeed() const {
    return m_lastEffectiveSpeed;
}

void Scene::InternalUpdate(float deltaTime, IInputProvider& input, int fbWidth, int fbHeight) {
    m_camera.OnResize(fbWidth, fbHeight);
    OnUpdate(deltaTime, input);
}

void Scene::BuildSubmission(FrameSubmission& out) const {
    out.camera                   = &m_camera;
    out.skybox                   = m_skyboxVisible ? m_skybox.get() : nullptr;
    out.activeReflectionProbe    = m_reflectionProbe.get();
    out.clearInfo.clearColor     = m_clearColor;
    out.clearInfo.clearFlags     = ClearFlags::ColorDepth;
    out.lights                   = m_lights;
    out.objects                  = m_objects;

    const bool lightsValid = LightUtils::Validate(out.lights);
    if (!lightsValid && !m_reportedInvalidLights) {
        spdlog::warn("[Scene] BuildSubmission: light setup has validation warnings");
        m_reportedInvalidLights = true;
    } else if (lightsValid && m_reportedInvalidLights) {
        m_reportedInvalidLights = false;
    }
}

void Scene::UpdateStandardCameraAndPlayer(float deltaTime, IInputProvider& input, 
                                          glm::vec3& playerPos, glm::vec3& outMoveDirXZ, 
                                          float orbitTargetYOffset) 
{
    // Street View "click on the terrain" mode: the next left click on the 3D view places the camera.
    if (m_streetView.placing) {
        if (input.IsKeyPressed(GLFW_KEY_ESCAPE)) {
            m_streetView.placing = false;
        } else if (input.IsMouseButtonPressed(GLFW_MOUSE_BUTTON_LEFT)) {
            glm::vec3 origin, dir, hit;
            if (StandardSceneCameraController::CursorRay(m_camera, input, origin, dir) && RaycastSurface(origin, dir, hit)) {
                m_streetView.placing = false;
                EnterStreetView(hit, playerPos);
            }
        }
    }

    m_standardCameraController.Update(deltaTime,
                                      input,
                                      playerPos,
                                      outMoveDirXZ,
                                      orbitTargetYOffset,
                                      m_cameraFreeFlySpeed,
                                      m_cameraFirstPersonSpeed,
                                      m_cameraThirdPersonSpeed,
                                      m_cameraOrbitRadius,
                                      m_lastEffectiveSpeed);

    // Dragging keeps the camera at its height; lift it over mountains instead of sliding into them.
    if (m_standardCameraController.IsMapDragActive() && m_camera.GetMode() == CameraMode::FreeFly) {
        glm::vec3 pos = m_camera.GetPosition();
        float ground = 0.0f;
        const float clearance = std::max(m_standardCameraController.GetFirstPersonEyeHeight(), 2.0f * m_camera.GetNear());
        if (SampleSurfaceHeight(pos.x, pos.z, ground) && pos.y < ground + clearance) {
            pos.y = ground + clearance;
            m_camera.SetPosition(pos);
        }
    }

    // Leaving FirstPerson (F1/F3 or middle-mouse orbit) ends Street View.
    if (m_streetView.active && m_camera.GetMode() != CameraMode::FirstPerson) {
        m_streetView.active = false;
        m_camera.SetClipPlanes(m_streetView.savedNear, m_camera.GetFar());
    }
}

bool Scene::MouseRay(glm::vec3& origin, glm::vec3& dir) const {
    const ImGuiIO& io = ImGui::GetIO();
    if (io.DisplaySize.x <= 0.0f || io.DisplaySize.y <= 0.0f) return false;
    const glm::vec2 ndc(2.0f * io.MousePos.x / io.DisplaySize.x - 1.0f, 1.0f - 2.0f * io.MousePos.y / io.DisplaySize.y);
    m_camera.ScreenPointToRay(ndc, origin, dir);
    return true;
}

void Scene::EnterStreetView(const glm::vec3& groundPoint, glm::vec3& playerPos) {
    if (!m_streetView.active) {
        m_streetView.savedMode = m_camera.GetMode();
        m_streetView.savedPosition = m_camera.GetPosition();
        m_streetView.savedYaw = m_camera.GetYaw();
        m_streetView.savedPitch = m_camera.GetPitch();
        m_streetView.savedNear = m_camera.GetNear();
        m_streetView.playerPosBackup = playerPos;
    }
    const float eye = m_standardCameraController.GetFirstPersonEyeHeight();
    playerPos = groundPoint;
    m_camera.SetMode(CameraMode::FirstPerson);
    m_camera.SetOrientation(m_camera.GetYaw(), 0.0f); // keep the heading, look at the horizon
    m_camera.SetPosition(groundPoint + glm::vec3(0.0f, eye, 0.0f));
    // A person-sized eye height is tiny compared to a terrain several km wide: pull the near plane in so the
    // ground right in front of the camera is not clipped.
    if (eye > 0.0f)
        m_camera.SetClipPlanes(std::min(m_streetView.savedNear, eye * 0.1f), m_camera.GetFar());
    m_streetView.active = true;
    spdlog::info("[Scene] Street View at ({:.2f}, {:.2f}, {:.2f})", groundPoint.x, groundPoint.y, groundPoint.z);
}

void Scene::ExitStreetView() {
    if (!m_streetView.active) return;
    m_streetView.active = false;
    m_camera.SetClipPlanes(m_streetView.savedNear, m_camera.GetFar());
    m_camera.SetMode(m_streetView.savedMode == CameraMode::FirstPerson ? CameraMode::FreeFly : m_streetView.savedMode);
    m_camera.SetPosition(m_streetView.savedPosition);
    m_camera.SetOrientation(m_streetView.savedYaw, m_streetView.savedPitch);
    if (m_streetView.playerPos) *m_streetView.playerPos = m_streetView.playerPosBackup;
}

namespace {
    /// Small Street View style figure (head, body, arms, legs) centred at `c`, `h` pixels tall.
    void DrawPegman(ImDrawList* dl, ImVec2 c, float h, ImU32 fill, ImU32 outline) {
        const float u = h / 12.0f;
        const ImVec2 head(c.x, c.y - 3.6f * u);
        dl->AddCircleFilled(head, 1.7f * u, fill, 16);
        dl->AddCircle(head, 1.7f * u, outline, 16, 1.0f);
        const ImVec2 b0(c.x - 1.9f * u, c.y - 1.6f * u), b1(c.x + 1.9f * u, c.y + 2.2f * u);
        dl->AddRectFilled(b0, b1, fill, 1.2f * u);
        dl->AddRect(b0, b1, outline, 1.2f * u, 0, 1.0f);
        // arms
        dl->AddRectFilled(ImVec2(b0.x - 1.0f * u, b0.y + 0.4f * u), ImVec2(b0.x - 0.1f * u, b0.y + 3.4f * u), fill, 0.5f * u);
        dl->AddRectFilled(ImVec2(b1.x + 0.1f * u, b0.y + 0.4f * u), ImVec2(b1.x + 1.0f * u, b0.y + 3.4f * u), fill, 0.5f * u);
        // legs
        dl->AddRectFilled(ImVec2(c.x - 1.7f * u, b1.y - 0.2f * u), ImVec2(c.x - 0.25f * u, c.y + 5.6f * u), fill, 0.5f * u);
        dl->AddRectFilled(ImVec2(c.x + 0.25f * u, b1.y - 0.2f * u), ImVec2(c.x + 1.7f * u, c.y + 5.6f * u), fill, 0.5f * u);
    }
}

void Scene::DrawStreetViewControls(glm::vec3& playerPos) {
    m_streetView.playerPos = &playerPos;
    const ImU32 kYellow = IM_COL32(255, 196, 40, 255);
    const ImU32 kOutline = IM_COL32(120, 80, 0, 255);

    // The figure: drag it onto the terrain, or click it and then click the terrain.
    const ImVec2 size(34.0f, 50.0f);
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##streetview_pegman", size);
    const bool hovered = ImGui::IsItemHovered();
    const bool active = ImGui::IsItemActive();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 bg = (m_streetView.placing || active) ? IM_COL32(255, 196, 40, 70)
                    : hovered ? IM_COL32(255, 255, 255, 30) : IM_COL32(255, 255, 255, 12);
    dl->AddRectFilled(p0, ImVec2(p0.x + size.x, p0.y + size.y), bg, 6.0f);
    if (!(active && m_streetView.dragging))
        DrawPegman(dl, ImVec2(p0.x + size.x * 0.5f, p0.y + size.y * 0.45f), size.y * 0.8f, kYellow, kOutline);
    if (hovered && !active)
        ImGui::SetTooltip("Prevucite figuru na teren (ili kliknite figuru pa teren)");

    if (active && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 4.0f)) {
        m_streetView.dragging = true;
        m_streetView.placing = false;
    }

    if (m_streetView.dragging) {
        // Follow the cursor; green over terrain, red elsewhere.
        glm::vec3 origin, dir, hit;
        const bool overPanel = UIHitTest::IsPointerOverUI(false); // ignore the figure itself (active item)
        const bool onTerrain = !overPanel && MouseRay(origin, dir) && RaycastSurface(origin, dir, hit);
        const ImVec2 m = ImGui::GetIO().MousePos;
        ImDrawList* fg = ImGui::GetForegroundDrawList();
        fg->AddEllipseFilled(ImVec2(m.x, m.y + 2.0f), ImVec2(10.0f, 4.0f), onTerrain ? IM_COL32(40, 200, 80, 170) : IM_COL32(220, 50, 50, 170));
        DrawPegman(fg, ImVec2(m.x, m.y - 28.0f), 44.0f, kYellow, kOutline);

        if (!active) { // released this frame
            m_streetView.dragging = false;
            if (onTerrain) EnterStreetView(hit, playerPos);
        }
    } else if (ImGui::IsItemDeactivated() && hovered) {
        m_streetView.placing = !m_streetView.placing; // plain click: toggle "click on the terrain" mode
    }

    ImGui::SameLine();
    ImGui::BeginGroup();
    if (m_streetView.placing) {
        ImGui::TextWrapped("Kliknite tacku na terenu (Esc odustaje).");
    } else if (m_streetView.active) {
        ImGui::TextWrapped("Stojite na terenu: WASD hoda, mis (TAB / desni klik) gleda okolo.");
        if (ImGui::Button("Nazad u pogled iz zraka")) ExitStreetView();
    } else {
        ImGui::TextWrapped("Street View: prevucite figuru na teren da stanete na to mjesto.");
    }
    ImGui::EndGroup();
}
