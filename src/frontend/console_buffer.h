#pragma once
#include <algorithm>
#include <cstddef>
#include <deque>
#include <string>
#include <string_view>
#include <vector>
#include <utility>
namespace m2::frontend {
// Completed and partial lines share one bound, including a single very long line.
class ConsoleBuffer {
public:
    explicit ConsoleBuffer(std::size_t capacity=2000, std::size_t max_line_length=16384)
        : capacity_(std::max<std::size_t>(1,capacity)), max_line_length_(std::max<std::size_t>(1,max_line_length)) {}
    void AppendChunk(std::string_view chunk) {
        for (char c:chunk) {
            if (c=='\n' && previous_cr_) { previous_cr_=false; continue; }
            previous_cr_=c=='\r';
            if (c=='\r' || c=='\n') { Complete(); continue; }
            if (lines_.empty() || complete_) { lines_.emplace_back(); complete_=false; Trim(); }
            if (lines_.back().size()==max_line_length_) { Complete(); lines_.emplace_back(); complete_=false; Trim(); }
            lines_.back().push_back(c);
        }
    }
    const std::deque<std::string>& Lines() const { return lines_; }
    void Clear() { lines_.clear(); complete_=false; previous_cr_=false; }
    std::string FullText() const {
        std::string result;
        for (std::size_t i=0;i<lines_.size();++i) {
            result+=lines_[i];
            if (i+1<lines_.size() || complete_) result+='\n';
        }
        return result;
    }
private:
    void Complete() { if (lines_.empty() || complete_) lines_.emplace_back(); complete_=true; Trim(); }
    void Trim() { while (lines_.size()>capacity_) lines_.pop_front(); }
    std::size_t capacity_, max_line_length_;
    std::deque<std::string> lines_;
    bool complete_=false, previous_cr_=false;
};
class CommandHistory {
public:
    explicit CommandHistory(std::size_t capacity=100):capacity_(std::max<std::size_t>(1,capacity)) {}
    void PushCommand(std::string command) {
        if (!command.empty() && (commands_.empty() || commands_.back()!=command)) {
            commands_.push_back(std::move(command));
            if (commands_.size()>capacity_) commands_.erase(commands_.begin());
        }
        cursor_=commands_.size(); draft_.clear();
    }
    std::string PrevCommand(std::string_view draft={}) {
        if (cursor_==commands_.size()) draft_=draft;
        if (cursor_>0) --cursor_;
        return cursor_<commands_.size()?commands_[cursor_]:draft_;
    }
    std::string NextCommand() {
        if (cursor_<commands_.size()) ++cursor_;
        return cursor_<commands_.size()?commands_[cursor_]:draft_;
    }
private:
    std::size_t capacity_, cursor_=0;
    std::vector<std::string> commands_;
    std::string draft_;
};
}
