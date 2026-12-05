#include "ui_console.h"
#include "imgui.h"
namespace m2::qt {
int ConsoleDrawer::HistoryCallback(ImGuiInputTextCallbackData* data) {
    auto& self=*static_cast<ConsoleDrawer*>(data->UserData);
    const auto command=data->EventKey==ImGuiKey_UpArrow?self.history_.PrevCommand(data->Buf):self.history_.NextCommand();
    data->DeleteChars(0,data->BufTextLen);data->InsertChars(0,command.c_str());return 0;
}
void ConsoleDrawer::Draw(bool& open, frontend::ConsoleBuffer& buffer, const std::function<void(std::string_view)>& submit) {
    if (!open) return;
    const auto size=ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(0,0));
    ImGui::SetNextWindowSize(size);
    bool refocus=false;
    if (ImGui::Begin("Console",nullptr,ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::Checkbox("Auto-Scroll",&auto_scroll_);ImGui::SameLine();
        if (ImGui::Button("Clear")) buffer.Clear();
        ImGui::SameLine();
        if (ImGui::Button("Copy All")) ImGui::SetClipboardText(buffer.FullText().c_str());
        const auto text=buffer.FullText();
        if (ImGui::BeginChild("log",ImVec2(0,-ImGui::GetFrameHeightWithSpacing()),ImGuiChildFlags_Borders,ImGuiWindowFlags_HorizontalScrollbar)) {
            ImGuiListClipper clipper;clipper.Begin(static_cast<int>(buffer.Lines().size()));
            while (clipper.Step()) for (int i=clipper.DisplayStart;i<clipper.DisplayEnd;++i) ImGui::TextUnformatted(buffer.Lines()[static_cast<std::size_t>(i)].c_str());
            if (auto_scroll_ && text!=previous_text_) ImGui::SetScrollHereY(1.0f);
        }
        ImGui::EndChild();previous_text_=text;
        ImGui::SetNextItemWidth(-1);
        if (ImGui::InputText("##command",command_,sizeof(command_),ImGuiInputTextFlags_EnterReturnsTrue|ImGuiInputTextFlags_CallbackHistory,HistoryCallback,this)) {
            if (command_[0]) {
                if (!text.empty() && text.back()!='\n') buffer.AppendChunk("\n");
                buffer.AppendChunk("> ");buffer.AppendChunk(command_);buffer.AppendChunk("\n");
                history_.PushCommand(command_);submit(command_);command_[0]=0;
            }
            refocus=true;
        }
        ImGui::SetItemDefaultFocus();
        if (refocus) ImGui::SetKeyboardFocusHere(-1);
    }
    ImGui::End();
}
}
