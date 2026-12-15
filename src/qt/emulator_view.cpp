#include "emulator_view.h"
#include <QCursor>
#include <QKeyEvent>
#include <QOpenGLContext>
#include <QOpenGLShaderProgram>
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

EmulatorView::EmulatorView(QWidget* parent) : QOpenGLWidget(parent) {
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
}

EmulatorView::~EmulatorView() {
    makeCurrent();
    ReleaseGL();
    doneCurrent();
}

void EmulatorView::Present(EmuThread& emulator, bool aspect, bool integerScale) {
    const bool scaling_changed = aspect != preserve_aspect_ || integerScale != integer_scale_;
    preserve_aspect_ = aspect;
    integer_scale_ = integerScale;
    if (emulator.TakeFrame(frame_)) frame_dirty_ = true;
    if (frame_dirty_ || scaling_changed) update();
}

void EmulatorView::ReleaseGL() {
    if (texture_) glDeleteTextures(1, &texture_);
    if (vertex_array_) glDeleteVertexArrays(1, &vertex_array_);
    texture_ = vertex_array_ = 0;
    texture_width_ = texture_height_ = 0;
    delete program_;
    program_ = nullptr;
    // A new context needs the current picture uploaded again.
    frame_dirty_ = frame_.width != 0;
}

void EmulatorView::initializeGL() {
    initializeOpenGLFunctions();
    connect(context(), &QOpenGLContext::aboutToBeDestroyed, this, [this] {
        makeCurrent();
        ReleaseGL();
        doneCurrent();
    });
    const bool es = context()->isOpenGLES();
    const QByteArray header = es ? "#version 300 es\nprecision mediump float;\n" : "#version 150\n";
    // One triangle covers the viewport; the texture is flipped so row 0 is the top.
    const QByteArray vertex = header + R"(
out vec2 uv;
void main() {
    vec2 corner = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    uv = vec2(corner.x, 1.0 - corner.y);
    gl_Position = vec4(corner * 2.0 - 1.0, 0.0, 1.0);
}
)";
    // Frames are 0xAARRGGBB words, so the bytes arrive as B, G, R, A.
    const QByteArray fragment = header + R"(
in vec2 uv;
out vec4 color;
uniform sampler2D picture;
void main() { color = vec4(texture(picture, uv).bgr, 1.0); }
)";
    program_ = new QOpenGLShaderProgram;
    program_->addShaderFromSourceCode(QOpenGLShader::Vertex, vertex);
    program_->addShaderFromSourceCode(QOpenGLShader::Fragment, fragment);
    if (!program_->link()) qWarning("EmulatorView shader: %s", qPrintable(program_->log()));
    glGenVertexArrays(1, &vertex_array_);
    glGenTextures(1, &texture_);
    glBindTexture(GL_TEXTURE_2D, texture_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);
    frame_dirty_ = frame_.width != 0;
}

void EmulatorView::paintGL() {
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    if (!program_ || !program_->isLinked() || !frame_.width || !frame_.height) return;

    glBindTexture(GL_TEXTURE_2D, texture_);
    if (frame_dirty_) {
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        const auto width = static_cast<GLsizei>(frame_.width);
        const auto height = static_cast<GLsizei>(frame_.height);
        if (frame_.width != texture_width_ || frame_.height != texture_height_) {
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, frame_.pixels.data());
            texture_width_ = frame_.width;
            texture_height_ = frame_.height;
        } else {
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, frame_.pixels.data());
        }
        frame_dirty_ = false;
    }
    const GLint filter = integer_scale_ ? GL_NEAREST : GL_LINEAR;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);

    // Qt sizes the viewport to the widget's framebuffer before paintGL. Scaling
    // from it, rather than from devicePixelRatioF(), stays right when the two disagree.
    GLint surface[4] = {};
    glGetIntegerv(GL_VIEWPORT, surface);
    const auto target = VideoRect();
    const qreal sx = width() > 0 ? qreal(surface[2]) / width() : 1;
    const qreal sy = height() > 0 ? qreal(surface[3]) / height() : 1;
    const int x = static_cast<int>(std::lround(target.left() * sx));
    const int top = static_cast<int>(std::lround(target.top() * sy));
    const int w = static_cast<int>(std::lround(target.width() * sx));
    const int h = static_cast<int>(std::lround(target.height() * sy));
    glViewport(surface[0] + x, surface[1] + surface[3] - top - h, w, h);
    program_->bind();
    program_->setUniformValue("picture", 0);
    glActiveTexture(GL_TEXTURE0);
    glBindVertexArray(vertex_array_);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    program_->release();
    glBindTexture(GL_TEXTURE_2D, 0);
    glViewport(surface[0], surface[1], surface[2], surface[3]);

    if (crosshair) {
        QPainter painter(this);
        for (std::size_t gun = 0; gun < crosshair_positions.size(); ++gun)
            if (const auto& aim = crosshair_positions[gun])
                crosshair(painter, target.topLeft() + QPointF(aim->x() * target.width(), aim->y() * target.height()), gun);
    }
}

QRectF EmulatorView::VideoRect() const {
    if (!frame_.width || !frame_.height) return {};
    if (!preserve_aspect_ && !integer_scale_) return rect();
    const QSizeF frame(frame_.width, frame_.height);
    const qreal scale = std::min(qreal(width()) / frame.width(), qreal(height()) / frame.height());
    const qreal dpr = devicePixelRatioF();
    const qreal factor = integer_scale_ && scale * dpr >= 1 ? std::floor(scale * dpr) / dpr : scale;
    const QSizeF size = frame * factor;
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
    return QOpenGLWidget::event(event);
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
    QOpenGLWidget::leaveEvent(event);
}

QPointF EmulatorView::TakeMouseDelta() {
    return std::exchange(mouse_delta_, {});
}

void EmulatorView::focusOutEvent(QFocusEvent* event) {
    keys.fill(false);
    QOpenGLWidget::focusOutEvent(event);
}
}
