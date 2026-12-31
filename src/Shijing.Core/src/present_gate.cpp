#include "shijing/present_gate.h"

#include "shijing/navigation.h"

namespace shijing {

void PresentGate::select(const Ticket& ticket) {
    wanted_ = ticket;
    shownQuality_ = -1;
}

bool PresentGate::accept(const Ticket& ticket, DecodeQuality quality) const {
    return wanted_.has_value() && *wanted_ == ticket && static_cast<int>(quality) > shownQuality_;
}

bool PresentGate::commit(const Ticket& ticket, DecodeQuality quality) {
    if (!accept(ticket, quality)) {
        return false;
    }
    shownQuality_ = static_cast<int>(quality);
    return true;
}

void PresentGate::close() {
    wanted_.reset();
    shownQuality_ = -1;
}

FileRevision FileRevisionTracker::update(const FileRevision& observed) {
    if (!hasCurrent_) {
        // 首次观察只建立基线，不增加代号。
        current_ = observed;
        hasCurrent_ = true;
        changed_ = false;
        return current_;
    }
    const std::uint64_t nextGen = nextChangeGen(current_.changeGen, current_, observed);
    changed_ = nextGen != current_.changeGen;
    current_ = observed;
    current_.changeGen = nextGen;
    return current_;
}

void FileRevisionTracker::reset() {
    current_ = FileRevision{};
    hasCurrent_ = false;
    changed_ = false;
}

} // namespace shijing
