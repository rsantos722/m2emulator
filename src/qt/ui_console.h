#pragma once
#include "../frontend/console_buffer.h"
#include <functional>
#include <string_view>
struct ImGuiInputTextCallbackData;
namespace m2::qt {
class ConsoleDrawer {
public:
    void Draw(bool& open, frontend::ConsoleBuffer&, const std::function<void(std::string_view)>& submit);
private:
    static int HistoryCallback(ImGuiInputTextCallbackData*);
    frontend::CommandHistory history_;
    char command_[1024]{};
    bool auto_scroll_=true;
    std::string previous_text_;
};
}
