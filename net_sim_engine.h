// Network Simulation Engine
// Drives simulated network traffic (ping, ICMP, file download, RDMA write/read,
// RoCEv1, RoCEv2, iWARP, InfiniBand) and updates the mock amdsmi port stats
// in real-time so that amdsmi_get_nic_rdma_port_statistics reflects the activity.

#ifndef NET_SIM_ENGINE_H
#define NET_SIM_ENGINE_H

#include "amdsmi_sim.h"
#include <cstdint>
#include <string>

namespace net_sim {

enum class Protocol {
    ICMP_PING,
    TCP_DOWNLOAD,
    RDMA_ROCEV1,
    RDMA_ROCEV2,
    RDMA_IWARP,
    RDMA_INFINIBAND,
    RDMA_WRITE,
    RDMA_READ,
    RDMA_SEND,
};

struct SimConfig {
    Protocol    protocol        = Protocol::ICMP_PING;
    std::string target_host     = "10.0.0.1";
    uint32_t    count           = 4;        // packet/request count
    uint32_t    packet_size     = 64;       // bytes per packet (ping)
    uint64_t    file_size       = 0;        // for download simulation (bytes)
    uint32_t    nic_index       = 0;        // which NIC to drive (0 or 1)
    uint32_t    port_index      = 0;        // which port on that NIC
    uint32_t    interval_ms     = 1000;     // inter-packet interval
    uint32_t    mtu             = 4096;     // MTU for RDMA transfers
    bool        verbose         = false;
};

// Run the simulation synchronously; prints progress to stdout.
// `nic_handle` must point to a processor of type AMDSMI_PROCESSOR_TYPE_AMD_NIC.
void run_simulation(amdsmi_processor_handle nic_handle,
                    const SimConfig& cfg);

const char* protocol_to_string(Protocol p);
Protocol    string_to_protocol(const std::string& s);

} // namespace net_sim

#endif // NET_SIM_ENGINE_H
