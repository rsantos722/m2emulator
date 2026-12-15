#pragma once

#include "emu_thread.h"
#include <QOpenGLExtraFunctions>
#include <QOpenGLWidget>
#include <SDL3/SDL.h>
#include <array>
#include <functional>
#include <optional>

class QKeyEvent;
class QOpenGLShaderProgram;

namespace m2::qt {

SDL_Scancode Scancode(const QKeyEvent& event);

/// Shows the emulated picture as a GPU texture; scaling and filtering happen on the GPU.
class EmulatorView : public QOpenGLWidget, protected QOpenGLExtraFunctions {
public:
    explicit EmulatorView(QWidget* parent);
    ~EmulatorView() override;
    /// Pulls the newest frame from the emulator, if there is one, and repaints.
    void Present(EmuThread& emulator, bool aspect, bool integerScale);
    [[nodiscard]] u32 FrameWidth() const { return frame_.width; }
    [[nodiscard]] u32 FrameHeight() const { return frame_.height; }
    std::optional<QPointF> Aim() const;
    QPointF TakeMouseDelta();
    void SetRelativeMouse(bool enabled);

    std::array<bool, SDL_SCANCODE_COUNT> keys{};
    std::function<bool(QKeyEvent&)> shortcut;
    std::function<void(QPainter&, QPointF, std::size_t gun)> crosshair;
    std::array<std::optional<QPointF>, 2> crosshair_positions;

protected:
    bool event(QEvent*) override;
    void initializeGL() override;
    void paintGL() override;
    void mouseMoveEvent(QMouseEvent*) override;
    void focusOutEvent(QFocusEvent*) override;
    void leaveEvent(QEvent*) override;

private:
    QRectF VideoRect() const;
    void ReleaseGL();

    VideoFrame frame_;
    bool frame_dirty_ = false;
    QOpenGLShaderProgram* program_ = nullptr;
    unsigned texture_ = 0, vertex_array_ = 0;
    u32 texture_width_ = 0, texture_height_ = 0;
    QPointF mouse_delta_;
    std::optional<QPointF> last_position_;
    bool preserve_aspect_ = true;
    bool integer_scale_ = false;
    bool relative_mouse_ = false;
};
}
