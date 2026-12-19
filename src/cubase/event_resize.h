// Category event_resize (ER, cuantify's half): the shared GSizeManipulator::endManipulation hook. currentern hooks the
// same function for the Project window; both hooks are chained (no core dispatcher in this step). Shaped like the
// later cubays.exp.event_resize service (batch2-services.md 3.5 and section 4).
//
// Thread: UI thread. The Manip is borrowed for the handler call.
#pragma once

#include <cstdint>
#include "adapter.h"

namespace cuantify::cubase::er {

struct Handlers {
    uint8_t (*sizeEndManipulation)(Manip* m);        // GSizeManipulator::endManipulation (edge-drag resize commit)
};
void setHandlers(const Handlers& h);

namespace original {
uint8_t sizeEndManipulation(Manip* m);
} // namespace original

} // namespace cuantify::cubase::er
