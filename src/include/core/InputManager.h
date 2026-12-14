#pragma once
#include "core/IInputProvider.h"
#include <memory>

class KeyboardInput;
class MouseInput;
struct GLFWwindow;

/**
 * Centralized Input Manager that implements IInputProvider.
 * It coordinates KeyboardInput, MouseInput and UI-based input blocking.
 */
class InputManager : public IInputProvider {
public:
    InputManager(GLFWwindow* window);
    ~InputManager() override;

    void Update();

    // IInputProvider implementation
    bool IsKeyDown(int keyCode) const override;
    bool IsKeyPressed(int keyCode) const override;

    bool IsMouseButtonDown(int button) const override;
    bool IsMouseButtonPressed(int button) const override;
    float GetMouseDeltaX() const override;
    float GetMouseDeltaY() const override;
    float GetMouseScrollDeltaY() const override;
    bool IsMouseCaptured() const override;
    void SetMouseCaptured(bool captured) override;
    glm::vec2 GetCursorPosition() const override;
    glm::vec2 GetWindowSize() const override;

    bool ShouldBlockKeyboard() const override;
    bool ShouldBlockMouse() const override;

    // Direct access if needed for low-level or legacy code
    KeyboardInput& GetKeyboard() { return *m_keyboard; }
    MouseInput& GetMouse() { return *m_mouse; }

private:
    std::unique_ptr<KeyboardInput> m_keyboard;
    std::unique_ptr<MouseInput> m_mouse;

    /// Buttons pressed over the 3D view. They stay "down" for the scene until released, so a drag that starts on
    /// the terrain is not cut off when the cursor passes over a panel.
    static constexpr int kButtonCount = 8;
    bool m_buttonOwnedByScene[kButtonCount] = {};
};
