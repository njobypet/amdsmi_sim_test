// AMD SMI Hardware Simulator -- mock implementation
// Provides simulated GPU, CPU, and NIC/RDMA devices so the API surface
// can be exercised without real hardware.

#include "amdsmi_sim.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace {

// ---------------------------------------------------------------------------
// Internal simulated device model
// ---------------------------------------------------------------------------

struct SimProcessor {
    uint32_t         id;
    processor_type_t type;
    std::string      name;
    amdsmi_bdf_t     bdf;

    // NIC-specific fields (only meaningful when type == AMDSMI_PROCESSOR_TYPE_AMD_NIC)
    amdsmi_nic_rdma_dev_info_t  nic_info;
    amdsmi_nic_rdma_port_stats_t port_stats[AMDSMI_MAX_NIC_PORTS];
};

struct SimSocket {
    std::string                socket_id;   // e.g. "0000:03:00"
    std::vector<SimProcessor*> processors;
};

struct SimSystem {
    bool                      initialized = false;
    uint64_t                  init_flags  = 0;
    std::vector<SimSocket*>   sockets;
    std::vector<SimProcessor*> all_processors;  // ownership
    std::mutex                mtx;
};

static SimSystem g_sys;

// ---------------------------------------------------------------------------
// Helpers to build simulated topology
// ---------------------------------------------------------------------------

static amdsmi_bdf_t make_bdf(uint16_t domain, uint8_t bus,
                              uint8_t device, uint8_t func) {
    amdsmi_bdf_t b{};
    b.fields.domain_number   = domain;
    b.fields.bus_number      = bus;
    b.fields.device_number   = device;
    b.fields.function_number = func;
    return b;
}

static void populate_nic_info(SimProcessor* p, uint32_t nic_idx) {
    auto& info = p->nic_info;
    std::memset(&info, 0, sizeof(info));

    snprintf(info.dev_name, sizeof(info.dev_name), "amd_rdma%u", nic_idx);
    snprintf(info.fw_version, sizeof(info.fw_version), "24.41.1000");
    snprintf(info.node_guid, sizeof(info.node_guid),
             "0001:0002:0003:%04x", nic_idx);
    snprintf(info.sys_image_guid, sizeof(info.sys_image_guid),
             "0001:0002:0003:%04x", nic_idx);

    info.vendor_id  = 0x1002;  // AMD
    info.device_id  = 0x7400 + nic_idx;
    info.hw_rev     = 1;
    info.num_ports  = 2;
    info.bdf        = p->bdf;

    info.supported_protocols[0] = AMDSMI_NIC_RDMA_PROTO_ROCEV2;
    info.supported_protocols[1] = AMDSMI_NIC_RDMA_PROTO_ROCEV1;
    info.supported_protocols[2] = AMDSMI_NIC_RDMA_PROTO_IWARP;
    info.num_supported_protocols = 3;

    info.max_mr_size        = 0xFFFFFFFFFFFFFFFFULL;
    info.max_qp             = 65536;
    info.max_cq             = 65536;
    info.max_gid_table_len  = 256;
    info.max_pkeys          = 128;
    info.max_mtu            = 4096;
    info.active_mtu         = 4096;

    // Initialize port stats to idle state
    for (uint32_t port = 0; port < info.num_ports; ++port) {
        auto& ps = p->port_stats[port];
        std::memset(&ps, 0, sizeof(ps));
        ps.port_number    = port;
        ps.state          = AMDSMI_NIC_PORT_ACTIVE;
        ps.link_speed_gbps = 100;  // 100 Gb/s
    }
}

static void build_default_topology() {
    // Socket 0: 2 GPUs + 1 CPU + 1 NIC
    auto* s0 = new SimSocket();
    s0->socket_id = "0000:03:00";

    auto* gpu0 = new SimProcessor{0, AMDSMI_PROCESSOR_TYPE_AMD_GPU,
                                   "Instinct MI300X (sim) #0",
                                   make_bdf(0, 3, 0, 0), {}, {}};
    auto* gpu1 = new SimProcessor{1, AMDSMI_PROCESSOR_TYPE_AMD_GPU,
                                   "Instinct MI300X (sim) #1",
                                   make_bdf(0, 3, 0, 1), {}, {}};
    auto* cpu0 = new SimProcessor{2, AMDSMI_PROCESSOR_TYPE_AMD_CPU,
                                   "EPYC 9654 (sim) Socket 0",
                                   make_bdf(0, 0, 0, 0), {}, {}};
    auto* nic0 = new SimProcessor{3, AMDSMI_PROCESSOR_TYPE_AMD_NIC,
                                   "AMD Pensando DSC2-200 (sim) #0",
                                   make_bdf(0, 4, 0, 0), {}, {}};
    populate_nic_info(nic0, 0);

    s0->processors = {gpu0, gpu1, cpu0, nic0};
    g_sys.sockets.push_back(s0);
    g_sys.all_processors.insert(g_sys.all_processors.end(),
                                 {gpu0, gpu1, cpu0, nic0});

    // Socket 1: 2 GPUs + 1 CPU + 1 NIC
    auto* s1 = new SimSocket();
    s1->socket_id = "0000:43:00";

    auto* gpu2 = new SimProcessor{4, AMDSMI_PROCESSOR_TYPE_AMD_GPU,
                                   "Instinct MI300X (sim) #2",
                                   make_bdf(0, 0x43, 0, 0), {}, {}};
    auto* gpu3 = new SimProcessor{5, AMDSMI_PROCESSOR_TYPE_AMD_GPU,
                                   "Instinct MI300X (sim) #3",
                                   make_bdf(0, 0x43, 0, 1), {}, {}};
    auto* cpu1 = new SimProcessor{6, AMDSMI_PROCESSOR_TYPE_AMD_CPU,
                                   "EPYC 9654 (sim) Socket 1",
                                   make_bdf(0, 0, 1, 0), {}, {}};
    auto* nic1 = new SimProcessor{7, AMDSMI_PROCESSOR_TYPE_AMD_NIC,
                                   "AMD Pensando DSC2-200 (sim) #1",
                                   make_bdf(0, 0x44, 0, 0), {}, {}};
    populate_nic_info(nic1, 1);

    s1->processors = {gpu2, gpu3, cpu1, nic1};
    g_sys.sockets.push_back(s1);
    g_sys.all_processors.insert(g_sys.all_processors.end(),
                                 {gpu2, gpu3, cpu1, nic1});
}

static SimProcessor* handle_to_proc(amdsmi_processor_handle h) {
    auto* p = static_cast<SimProcessor*>(h);
    auto it = std::find(g_sys.all_processors.begin(),
                        g_sys.all_processors.end(), p);
    return (it != g_sys.all_processors.end()) ? p : nullptr;
}

static SimSocket* handle_to_socket(amdsmi_socket_handle h) {
    auto* s = static_cast<SimSocket*>(h);
    auto it = std::find(g_sys.sockets.begin(), g_sys.sockets.end(), s);
    return (it != g_sys.sockets.end()) ? s : nullptr;
}

} // anonymous namespace


// ---------------------------------------------------------------------------
// Public API — matches the amdsmi calling convention
// ---------------------------------------------------------------------------

extern "C" {

amdsmi_status_t amdsmi_init(uint64_t init_flags) {
    std::lock_guard<std::mutex> lock(g_sys.mtx);
    if (g_sys.initialized) return AMDSMI_STATUS_SUCCESS;
    g_sys.init_flags = init_flags;
    build_default_topology();
    g_sys.initialized = true;
    return AMDSMI_STATUS_SUCCESS;
}

amdsmi_status_t amdsmi_shut_down(void) {
    std::lock_guard<std::mutex> lock(g_sys.mtx);
    if (!g_sys.initialized) return AMDSMI_STATUS_NOT_INIT;
    for (auto* p : g_sys.all_processors) delete p;
    for (auto* s : g_sys.sockets)        delete s;
    g_sys.all_processors.clear();
    g_sys.sockets.clear();
    g_sys.initialized = false;
    return AMDSMI_STATUS_SUCCESS;
}

amdsmi_status_t amdsmi_get_socket_handles(uint32_t *socket_count,
                                          amdsmi_socket_handle *socket_handles) {
    if (!g_sys.initialized) return AMDSMI_STATUS_NOT_INIT;
    if (!socket_count) return AMDSMI_STATUS_INVAL;

    auto sz = static_cast<uint32_t>(g_sys.sockets.size());
    if (!socket_handles) {
        *socket_count = sz;
        return AMDSMI_STATUS_SUCCESS;
    }
    *socket_count = std::min(*socket_count, sz);
    for (uint32_t i = 0; i < *socket_count; ++i)
        socket_handles[i] = static_cast<amdsmi_socket_handle>(g_sys.sockets[i]);
    return AMDSMI_STATUS_SUCCESS;
}

amdsmi_status_t amdsmi_get_socket_info(amdsmi_socket_handle socket_handle,
                                       size_t len, char *name) {
    if (!g_sys.initialized) return AMDSMI_STATUS_NOT_INIT;
    if (!socket_handle || !name) return AMDSMI_STATUS_INVAL;
    auto* s = handle_to_socket(socket_handle);
    if (!s) return AMDSMI_STATUS_INVAL;
    strncpy(name, s->socket_id.c_str(), len);
    if (len > 0) name[len - 1] = '\0';
    return AMDSMI_STATUS_SUCCESS;
}

amdsmi_status_t amdsmi_get_processor_handles(amdsmi_socket_handle socket_handle,
                                             uint32_t *processor_count,
                                             amdsmi_processor_handle *processor_handles) {
    if (!g_sys.initialized) return AMDSMI_STATUS_NOT_INIT;
    if (!socket_handle || !processor_count) return AMDSMI_STATUS_INVAL;
    auto* s = handle_to_socket(socket_handle);
    if (!s) return AMDSMI_STATUS_INVAL;

    auto sz = static_cast<uint32_t>(s->processors.size());
    if (!processor_handles) {
        *processor_count = sz;
        return AMDSMI_STATUS_SUCCESS;
    }
    *processor_count = std::min(*processor_count, sz);
    for (uint32_t i = 0; i < *processor_count; ++i)
        processor_handles[i] = static_cast<amdsmi_processor_handle>(s->processors[i]);
    return AMDSMI_STATUS_SUCCESS;
}

amdsmi_status_t amdsmi_get_processor_handles_by_type(
    amdsmi_socket_handle socket_handle,
    processor_type_t processor_type,
    amdsmi_processor_handle *processor_handles,
    uint32_t *processor_count) {

    if (!g_sys.initialized) return AMDSMI_STATUS_NOT_INIT;
    if (!socket_handle || !processor_count) return AMDSMI_STATUS_INVAL;
    auto* s = handle_to_socket(socket_handle);
    if (!s) return AMDSMI_STATUS_INVAL;

    std::vector<SimProcessor*> matches;
    for (auto* p : s->processors) {
        if (p->type == processor_type) matches.push_back(p);
    }

    auto sz = static_cast<uint32_t>(matches.size());
    if (!processor_handles) {
        *processor_count = sz;
        return AMDSMI_STATUS_SUCCESS;
    }
    *processor_count = std::min(*processor_count, sz);
    for (uint32_t i = 0; i < *processor_count; ++i)
        processor_handles[i] = static_cast<amdsmi_processor_handle>(matches[i]);
    return AMDSMI_STATUS_SUCCESS;
}

amdsmi_status_t amdsmi_get_processor_type(amdsmi_processor_handle processor_handle,
                                          processor_type_t *processor_type) {
    if (!g_sys.initialized) return AMDSMI_STATUS_NOT_INIT;
    if (!processor_handle || !processor_type) return AMDSMI_STATUS_INVAL;
    auto* p = handle_to_proc(processor_handle);
    if (!p) return AMDSMI_STATUS_INVAL;
    *processor_type = p->type;
    return AMDSMI_STATUS_SUCCESS;
}

amdsmi_status_t amdsmi_get_nic_rdma_dev_info(
    amdsmi_processor_handle processor_handle,
    amdsmi_nic_rdma_dev_info_t *info) {

    if (!g_sys.initialized) return AMDSMI_STATUS_NOT_INIT;
    if (!processor_handle || !info) return AMDSMI_STATUS_INVAL;
    auto* p = handle_to_proc(processor_handle);
    if (!p) return AMDSMI_STATUS_INVAL;
    if (p->type != AMDSMI_PROCESSOR_TYPE_AMD_NIC) return AMDSMI_STATUS_NOT_SUPPORTED;
    *info = p->nic_info;
    return AMDSMI_STATUS_SUCCESS;
}

amdsmi_status_t amdsmi_get_nic_rdma_port_statistics(
    amdsmi_processor_handle processor_handle,
    uint32_t port_number,
    amdsmi_nic_rdma_port_stats_t *stats) {

    if (!g_sys.initialized) return AMDSMI_STATUS_NOT_INIT;
    if (!processor_handle || !stats) return AMDSMI_STATUS_INVAL;
    auto* p = handle_to_proc(processor_handle);
    if (!p) return AMDSMI_STATUS_INVAL;
    if (p->type != AMDSMI_PROCESSOR_TYPE_AMD_NIC) return AMDSMI_STATUS_NOT_SUPPORTED;
    if (port_number >= p->nic_info.num_ports) return AMDSMI_STATUS_INVAL;
    *stats = p->port_stats[port_number];
    return AMDSMI_STATUS_SUCCESS;
}

} // extern "C"


// ---------------------------------------------------------------------------
// Internal access for the simulation engine to inject traffic stats
// ---------------------------------------------------------------------------
namespace amdsmi_sim {

amdsmi_nic_rdma_port_stats_t* get_mutable_port_stats(
    amdsmi_processor_handle handle, uint32_t port) {
    auto* p = static_cast<SimProcessor*>(handle);
    if (!p || p->type != AMDSMI_PROCESSOR_TYPE_AMD_NIC) return nullptr;
    if (port >= p->nic_info.num_ports) return nullptr;
    return &p->port_stats[port];
}

amdsmi_nic_rdma_dev_info_t* get_mutable_dev_info(
    amdsmi_processor_handle handle) {
    auto* p = static_cast<SimProcessor*>(handle);
    if (!p || p->type != AMDSMI_PROCESSOR_TYPE_AMD_NIC) return nullptr;
    return &p->nic_info;
}

} // namespace amdsmi_sim
