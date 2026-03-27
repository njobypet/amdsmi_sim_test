// Internal helpers for the simulation engine to mutate device stats.
// Not part of the public amdsmi API surface.

#ifndef AMDSMI_SIM_INTERNAL_H
#define AMDSMI_SIM_INTERNAL_H

#include "amdsmi_sim.h"

namespace amdsmi_sim {

amdsmi_nic_rdma_port_stats_t* get_mutable_port_stats(
    amdsmi_processor_handle handle, uint32_t port);

amdsmi_nic_rdma_dev_info_t* get_mutable_dev_info(
    amdsmi_processor_handle handle);

} // namespace amdsmi_sim

#endif // AMDSMI_SIM_INTERNAL_H
