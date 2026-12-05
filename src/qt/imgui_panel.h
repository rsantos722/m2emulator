#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QOpenGLWidget>
#include <functional>

struct ImGuiContext;
class QKeyEvent;

namespace m2::qt {

class ImGuiPanel : public QOpenGLWidget {
public:
    explicit ImGuiPanel(QWidget* parent);
    ~ImGuiPanel() override;

    std::function<void()> draw;

protected:
    void initializeGL() override;
    void paintGL() override;
    bool event(QEvent*) override;

private:
    void ReleaseRenderer();

    ImGuiContext* imgui_ = nullptr;
    QByteArray clipboard_;
    QElapsedTimer timer_;
    float font_scale_ = 0.0f;
    bool renderer_ready_ = false;
};
}
