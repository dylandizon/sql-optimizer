#pragma once

#include <cstdint>

namespace opt {

struct OptimizerTelemetry {
    uint64_t groups_created{0};
    uint64_t expressions_created{0};
    uint64_t tasks_executed{0};
    uint64_t rules_fired{0};
    uint64_t optimize_inputs_calls{0};
    uint64_t branches_pruned{0};
    double elapsed_ms{0.0};
};

}  // namespace opt
