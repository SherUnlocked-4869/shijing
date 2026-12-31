#pragma once

#include "shijing/types.h"

#include <optional>

namespace shijing {

// 串行呈现闸门：只有当前目标票据、且质量高于已显示质量的结果才可上屏。
class PresentGate {
public:
    void select(const Ticket& ticket);
    bool accept(const Ticket& ticket, DecodeQuality quality) const;
    bool commit(const Ticket& ticket, DecodeQuality quality);
    void close();

    const std::optional<Ticket>& wanted() const { return wanted_; }
    int shownQuality() const { return shownQuality_; }
    bool hasShown() const { return shownQuality_ >= 0; }
    bool isOpen() const { return wanted_.has_value(); }

private:
    std::optional<Ticket> wanted_;
    int shownQuality_ = -1; // preview=0, fit=1, detail=2
};

// 根据内容版本选择预期图像；文件被覆盖写时给出新代号。
class FileRevisionTracker {
public:
    FileRevision update(const FileRevision& observed);
    void reset();
    const FileRevision& current() const { return current_; }
    bool changed() const { return changed_; }
private:
    FileRevision current_;
    bool hasCurrent_ = false;
    bool changed_ = false;
};

} // namespace shijing
