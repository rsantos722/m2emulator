#include "imgui_panel.h"
#include "emulator_view.h"
#include "imgui.h"
#include "imgui_impl_opengl3.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QWheelEvent>
#include <algorithm>
#include <cfloat>

namespace m2::qt {
namespace {

class ImGuiContextScope {
public:
    explicit ImGuiContextScope(ImGuiContext* context) : previous_(ImGui::GetCurrentContext()) {
        ImGui::SetCurrentContext(context);
    }
    ~ImGuiContextScope() { ImGui::SetCurrentContext(previous_); }

private:
    ImGuiContext* previous_;
};

ImGuiKey ImGuiKeyFromQt(const QKeyEvent& event) {
    const int key = event.key();
    if (key >= Qt::Key_A && key <= Qt::Key_Z) return static_cast<ImGuiKey>(ImGuiKey_A + key - Qt::Key_A);
    if (key >= Qt::Key_0 && key <= Qt::Key_9) return static_cast<ImGuiKey>(ImGuiKey_0 + key - Qt::Key_0);
    switch (key) {
    case Qt::Key_Left: return ImGuiKey_LeftArrow;
    case Qt::Key_Right: return ImGuiKey_RightArrow;
    case Qt::Key_Up: return ImGuiKey_UpArrow;
    case Qt::Key_Down: return ImGuiKey_DownArrow;
    case Qt::Key_Return: return ImGuiKey_Enter;
    case Qt::Key_Enter: return ImGuiKey_KeypadEnter;
    case Qt::Key_Backspace: return ImGuiKey_Backspace;
    case Qt::Key_Escape: return ImGuiKey_Escape;
    case Qt::Key_Tab:
    case Qt::Key_Backtab: return ImGuiKey_Tab;
    case Qt::Key_Space: return ImGuiKey_Space;
    case Qt::Key_Delete: return ImGuiKey_Delete;
    case Qt::Key_Insert: return ImGuiKey_Insert;
    case Qt::Key_Home: return ImGuiKey_Home;
    case Qt::Key_End: return ImGuiKey_End;
    case Qt::Key_PageUp: return ImGuiKey_PageUp;
    case Qt::Key_PageDown: return ImGuiKey_PageDown;
    default: return ImGuiKey_None;
    }
}

}

ImGuiPanel::ImGuiPanel(QWidget* parent) : QOpenGLWidget(parent) {
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setAttribute(Qt::WA_InputMethodEnabled);
    IMGUI_CHECKVERSION();
    const auto previous = ImGui::GetCurrentContext();
    imgui_ = ImGui::CreateContext();
    ImGui::SetCurrentContext(imgui_);
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.BackendPlatformName = "Qt Widgets";
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    auto& platform = ImGui::GetPlatformIO();
    platform.Platform_ClipboardUserData = this;
    platform.Platform_GetClipboardTextFn = [](ImGuiContext*) {
        auto* panel = static_cast<ImGuiPanel*>(ImGui::GetPlatformIO().Platform_ClipboardUserData);
        panel->clipboard_ = QGuiApplication::clipboard()->text().toUtf8();
        return panel->clipboard_.constData();
    };
    platform.Platform_SetClipboardTextFn = [](ImGuiContext*, const char* text) {
        QGuiApplication::clipboard()->setText(QString::fromUtf8(text));
    };
    ImGui::SetCurrentContext(previous);
}

ImGuiPanel::~ImGuiPanel() {
    if (context()) disconnect(context(), nullptr, this, nullptr);
    ReleaseRenderer();
    ImGui::DestroyContext(imgui_);
}

void ImGuiPanel::ReleaseRenderer() {
    if (!renderer_ready_) return;
    makeCurrent();
    const ImGuiContextScope scope(imgui_);
    ImGui_ImplOpenGL3_Shutdown();
    renderer_ready_ = false;
    font_scale_ = 0.0f;
    doneCurrent();
}

void ImGuiPanel::initializeGL() {
    const ImGuiContextScope scope(imgui_);
    renderer_ready_ = ImGui_ImplOpenGL3_Init("#version 150");
    connect(context(), &QOpenGLContext::aboutToBeDestroyed, this, &ImGuiPanel::ReleaseRenderer);
    timer_.start();
}

void ImGuiPanel::paintGL() {
    if (!renderer_ready_) return;
    const ImGuiContextScope scope(imgui_);
    auto& io = ImGui::GetIO();
    const auto dpr = static_cast<float>(devicePixelRatioF());
    io.DisplaySize = ImVec2(static_cast<float>(width()), static_cast<float>(height()));
    io.DisplayFramebufferScale = ImVec2(dpr, dpr);
    io.DeltaTime = std::max(0.001f, static_cast<float>(timer_.restart()) / 1000.0f);
    const bool dark = palette().color(QPalette::Window).lightness() < 128;
    if (dark) ImGui::StyleColorsDark();
    else ImGui::StyleColorsLight();

    if (font_scale_ != dpr) {
        ImGui_ImplOpenGL3_DestroyFontsTexture();
        io.Fonts->Clear();
        ImFontConfig font;
        font.SizePixels = 13.0f * dpr;
        io.Fonts->AddFontDefault(&font);
        io.FontGlobalScale = 1.0f / dpr;
        font_scale_ = dpr;
    }

    auto* gl = context()->functions();
    const auto background = ImGui::GetStyle().Colors[ImGuiCol_WindowBg];
    gl->glClearColor(background.x, background.y, background.z, 1.0f);
    gl->glClear(GL_COLOR_BUFFER_BIT);
    ImGui_ImplOpenGL3_NewFrame();
    ImGui::NewFrame();
    if (draw) draw();
    ImGui::Render();
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
}

bool ImGuiPanel::event(QEvent* event) {
    if (!imgui_) return QOpenGLWidget::event(event);
    const ImGuiContextScope scope(imgui_);
    auto& io = ImGui::GetIO();
    switch (event->type()) {
    case QEvent::KeyPress:
    case QEvent::KeyRelease: {
        auto& key = *static_cast<QKeyEvent*>(event);
        const bool down = event->type() == QEvent::KeyPress;
        const auto mods = key.modifiers();
        auto control = Qt::ControlModifier;
        auto super = Qt::MetaModifier;
#ifdef Q_OS_MACOS
        std::swap(control, super);
#endif
        io.AddKeyEvent(ImGuiMod_Ctrl, mods.testFlag(control));
        io.AddKeyEvent(ImGuiMod_Super, mods.testFlag(super));
        io.AddKeyEvent(ImGuiMod_Shift, mods.testFlag(Qt::ShiftModifier));
        io.AddKeyEvent(ImGuiMod_Alt, mods.testFlag(Qt::AltModifier));
        const auto mapped = ImGuiKeyFromQt(key);
        if (mapped != ImGuiKey_None && !key.isAutoRepeat()) io.AddKeyEvent(mapped, down);
        if (down && !mods.testFlag(control) && !mods.testFlag(super) &&
            !key.text().isEmpty() && key.text().front().isPrint())
            io.AddInputCharactersUTF8(key.text().toUtf8().constData());
        return true;
    }
    case QEvent::InputMethod: {
        const auto& ime = *static_cast<QInputMethodEvent*>(event);
        io.AddInputCharactersUTF8(ime.commitString().toUtf8().constData());
        return true;
    }
    case QEvent::MouseMove:
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonRelease:
    case QEvent::MouseButtonDblClick: {
        auto& mouse = *static_cast<QMouseEvent*>(event);
        io.AddMousePosEvent(static_cast<float>(mouse.position().x()), static_cast<float>(mouse.position().y()));
        if (event->type() != QEvent::MouseMove) {
            const auto button = mouse.button();
            const int index = button == Qt::LeftButton ? 0 : button == Qt::RightButton ? 1 : button == Qt::MiddleButton ? 2 : -1;
            if (index >= 0) io.AddMouseButtonEvent(index, event->type() != QEvent::MouseButtonRelease);
        }
        return true;
    }
    case QEvent::Leave: io.AddMousePosEvent(-FLT_MAX, -FLT_MAX); break;
    case QEvent::Wheel: {
        const auto& wheel = *static_cast<QWheelEvent*>(event);
        io.AddMouseWheelEvent(static_cast<float>(wheel.angleDelta().x()) / 120.0f,
                              static_cast<float>(wheel.angleDelta().y()) / 120.0f);
        return true;
    }
    case QEvent::FocusIn: io.AddFocusEvent(true); break;
    case QEvent::FocusOut: io.AddFocusEvent(false); break;
    default: break;
    }
    return QOpenGLWidget::event(event);
}
}
