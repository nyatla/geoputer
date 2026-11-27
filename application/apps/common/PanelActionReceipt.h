#pragma once
#include "../../utils/MessageTypes.h"
#include <cstdint>

namespace geoputer {

// A pending UI action may be read again when its acknowledgement fails.
// Keep its result so that a retry never repeats the underlying operation.
class PanelActionReceipt {
public:
    template<class Result, class Read, class Execute, class Acknowledge>
    bool process(bool& changed, Read&& read, Execute&& execute, Acknowledge&& acknowledge) {
        if (!changed) return false;
        changed = false;
        Result reply{};
        if (!read(reply)) {
            changed = true;
            return false;
        }
        const auto id = reply.action.id;
        if (!id) return false;
        if (id != last_id_) {
            result_ = execute(reply);
            last_id_ = id;
        }
        if (!acknowledge(id, result_)) changed = true;
        return true;
    }

private:
    uint32_t last_id_ = 0;
    ActionResult result_ = ActionResult::None;
};

} // namespace geoputer
