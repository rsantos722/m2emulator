#include "emulator_view.h"
#include <QCursor>
#include <QKeyEvent>
#include <QPainter>
#include <algorithm>
#include <cmath>
#include <utility>

namespace m2::qt {

SDL_Scancode Scancode(const QKeyEvent& event) {
    const int key = event.key();
    if (key >= Qt::Key_A && key <= Qt::Key_Z)
        return static_cast<SDL_Scancode>(SDL_SCANCODE_A + key - Qt::Key_A);
    if (key >= Qt::Key_0 && key <= Qt::Key_9) {
        if (event.modifiers().testFlag(Qt::KeypadModifier))
            return key == Qt::Key_0 ? SDL_SCANCODE_KP_0
                                    : static_cast<SDL_Scancode>(SDL_SCANCODE_KP_1 + key - Qt::Key_1);
        return key == Qt::Key_0 ? SDL_SCANCODE_0
                                : static_cast<SDL_Scancode>(SDL_SCANCODE_1 + key - Qt::Key_1);
    }
    if (key >= Qt::Key_F1 && key <= Qt::Key_F12)
        return static_cast<SDL_Scancode>(SDL_SCANCODE_F1 + key - Qt::Key_F1);
    switch (key) {
    case Qt::Key_Left: return SDL_SCANCODE_LEFT;
    case Qt::Key_Right: return SDL_SCANCODE_RIGHT;
    case Qt::Key_Up: return SDL_SCANCODE_UP;
    case Qt::Key_Down: return SDL_SCANCODE_DOWN;
    case Qt::Key_Return: return SDL_SCANCODE_RETURN;
    case Qt::Key_Enter: return SDL_SCANCODE_KP_ENTER;
    case Qt::Key_Backspace: return SDL_SCANCODE_BACKSPACE;
    case Qt::Key_Escape: return SDL_SCANCODE_ESCAPE;
    case Qt::Key_Tab: return SDL_SCANCODE_TAB;
    case Qt::Key_Space: return SDL_SCANCODE_SPACE;
    case Qt::Key_Delete: return SDL_SCANCODE_DELETE;
    case Qt::Key_Insert: return SDL_SCANCODE_INSERT;
    case Qt::Key_Home: return SDL_SCANCODE_HOME;
    case Qt::Key_End: return SDL_SCANCODE_END;
    case Qt::Key_PageUp: return SDL_SCANCODE_PAGEUP;
    case Qt::Key_PageDown: return SDL_SCANCODE_PAGEDOWN;
    case Qt::Key_Shift: {
        const auto scan = event.nativeScanCode();
        const auto native = event.nativeVirtualKey();
        if (scan == 0x36 || scan == 62 || native == 0xffe2 || native == 60)
            return SDL_SCANCODE_RSHIFT;
        return SDL_SCANCODE_LSHIFT;
    }
    case Qt::Key_Control: return SDL_SCANCODE_LCTRL;
    case Qt::Key_Alt: return SDL_SCANCODE_LALT;
    case Qt::Key_AltGr: return SDL_SCANCODE_RALT;
    case Qt::Key_Meta: return SDL_SCANCODE_LGUI;
    case Qt::Key_CapsLock: return SDL_SCANCODE_CAPSLOCK;
    case Qt::Key_Minus: return SDL_SCANCODE_MINUS;
    case Qt::Key_Equal: return SDL_SCANCODE_EQUALS;
    case Qt::Key_BracketLeft: return SDL_SCANCODE_LEFTBRACKET;
    case Qt::Key_BracketRight: return SDL_SCANCODE_RIGHTBRACKET;
    case Qt::Key_Backslash: return SDL_SCANCODE_BACKSLASH;
    case Qt::Key_Semicolon: return SDL_SCANCODE_SEMICOLON;
    case Qt::Key_Apostrophe: return SDL_SCANCODE_APOSTROPHE;
    case Qt::Key_QuoteLeft: return SDL_SCANCODE_GRAVE;
    case Qt::Key_Comma: return SDL_SCANCODE_COMMA;
    case Qt::Key_Period: return SDL_SCANCODE_PERIOD;
    case Qt::Key_Slash: return SDL_SCANCODE_SLASH;
    default: return SDL_SCANCODE_UNKNOWN;
    }
}

EmulatorView::EmulatorView(QWidget* parent) : QWidget(parent) {
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setAttribute(Qt::WA_OpaquePaintEvent);
}

void EmulatorView::Present(const FramebufferView& frame, bool aspect, bool integerScale) {
    if (frame.rgba8888 && frame.width && frame.height) {
        const QImage source(reinterpret_cast<const uchar*>(frame.rgba8888),
                            static_cast<int>(frame.width), static_cast<int>(frame.height),
                            QImage::Format_RGB32);
        frame_ = source.copy();
    } else {
        frame_ = {};
    }
    preserve_aspect_ = aspect;
    integer_scale_ = integerScale;
    update();
}

QRectF EmulatorView::VideoRect() const {
    if (frame_.isNull()) return {};
    if (!preserve_aspect_ && !integer_scale_) return rect();
    const qreal scale = std::min(qreal(width()) / frame_.width(), qreal(height()) / frame_.height());
    const qreal dpr = devicePixelRatioF();
    const qreal factor = integer_scale_ && scale * dpr >= 1 ? std::floor(scale * dpr) / dpr : scale;
    const QSizeF size = frame_.size() * factor;
    return {{(width() - size.width()) / 2, (height() - size.height()) / 2}, size};
}

std::optional<QPointF> EmulatorView::Aim() const {
    if (!isVisible() || !isActiveWindow() || !underMouse()) return std::nullopt;
    const auto point = mapFromGlobal(QCursor::pos());
    const auto target = VideoRect();
    if (target.isEmpty() || point.x() < target.left() || point.x() >= target.right() ||
        point.y() < target.top() || point.y() >= target.bottom()) return std::nullopt;
    return QPointF((point.x() - target.left()) / target.width(),
                   (point.y() - target.top()) / target.height());
}

void EmulatorView::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.fillRect(rect(), Qt::black);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, !integer_scale_);
    const auto target = VideoRect();
    if (!frame_.isNull()) painter.drawImage(target, frame_);
    if (crosshair && !target.isEmpty()) {
        for (std::size_t gun = 0; gun < crosshair_positions.size(); ++gun)
            if (const auto& aim = crosshair_positions[gun])
                crosshair(painter, target.topLeft() + QPointF(aim->x() * target.width(), aim->y() * target.height()), gun);
    }
}

bool EmulatorView::event(QEvent* event) {
    if (event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease) {
        auto& key = *static_cast<QKeyEvent*>(event);
        if (key.isAutoRepeat()) return true;
        const bool down = event->type() == QEvent::KeyPress;
        if (down && shortcut && shortcut(key)) return true;
        const auto code = Scancode(key);
        if (code != SDL_SCANCODE_UNKNOWN) {
            keys[code] = down;
            return true;
        }
    }
    return QWidget::event(event);
}

void EmulatorView::SetRelativeMouse(bool enabled) {
    if (enabled == relative_mouse_) return;
    relative_mouse_ = enabled;
    mouse_delta_ = {};
    last_position_.reset();
    // The cursor is never captured or warped. It only hides while it is over the
    // view, so dragging it in and out of the window hands it back and forth.
    if (enabled) setCursor(Qt::BlankCursor);
    else unsetCursor();
}

void EmulatorView::mouseMoveEvent(QMouseEvent* event) {
    if (!relative_mouse_) return;
    const auto position = event->globalPosition();
    if (last_position_) mouse_delta_ += position - *last_position_;
    last_position_ = position;
}

void EmulatorView::leaveEvent(QEvent* event) {
    // Re-entering starts a fresh motion, so the jump across the border is not a delta.
    last_position_.reset();
    QWidget::leaveEvent(event);
}

QPointF EmulatorView::TakeMouseDelta() {
    return std::exchange(mouse_delta_, {});
}

void EmulatorView::focusOutEvent(QFocusEvent* event) {
    keys.fill(false);
    QWidget::focusOutEvent(event);
}
}
