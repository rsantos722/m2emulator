#pragma once

#include "m2/machine/machine.h"
#include <QImage>
#include <QWidget>
#include <SDL3/SDL.h>
#include <array>
#include <functional>
#include <optional>

class QKeyEvent;

namespace m2::qt {

SDL_Scancode Scancode(const QKeyEvent& event);

class EmulatorView : public QWidget {
public:
    explicit EmulatorView(QWidget* parent);
    void Present(const FramebufferView& frame, bool aspect, bool integerScale);
    std::optional<QPointF> Aim() const;
    QPointF TakeMouseDelta();
    void SetRelativeMouse(bool enabled);

    std::array<bool, SDL_SCANCODE_COUNT> keys{};
    std::function<bool(QKeyEvent&)> shortcut;
    std::function<void(QPainter&, QPointF, std::size_t gun)> crosshair;
    std::array<std::optional<QPointF>, 2> crosshair_positions;

protected:
    bool event(QEvent*) override;
    void paintEvent(QPaintEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void focusOutEvent(QFocusEvent*) override;
    void leaveEvent(QEvent*) override;

private:
    QRectF VideoRect() const;

    QImage frame_;
    QPointF mouse_delta_;
    std::optional<QPointF> last_position_;
    bool preserve_aspect_ = true;
    bool integer_scale_ = false;
    bool relative_mouse_ = false;
};
}
