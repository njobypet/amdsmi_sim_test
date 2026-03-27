// AMD SMI Hardware Simulator
// Simulates amdsmi_get_socket_handles, amdsmi_get_processor_handles_by_type,
// amdsmi_get_nic_rdma_dev_info, and amdsmi_get_nic_rdma_port_statistics
// without requiring actual AMD GPU/NIC hardware.

#ifndef AMDSMI_SIM_H
#define AMDSMI_SIM_H

#include <cstdint>
#include <cstddef>

// ---------------------------------------------------------------------------
// Type aliases matching real amdsmi types
// ---------------------------------------------------------------------------
typedef void* amdsmi_socket_handle;
typedef void* amdsmi_processor_handle;

// ---------------------------------------------------------------------------
// Status codes (subset matching real amdsmi)
// ---------------------------------------------------------------------------
typedef enum {
    AMDSMI_STATUS_SUCCESS = 0,
    AMDSMI_STATUS_INVAL,
    AMDSMI_STATUS_NOT_SUPPORTED,
    AMDSMI_STATUS_NOT_FOUND,
    AMDSMI_STATUS_NO_DATA,
    AMDSMI_STATUS_INIT_ERROR,
    AMDSMI_STATUS_DRIVER_NOT_LOADED,
    AMDSMI_STATUS_NOT_INIT,
    AMDSMI_STATUS_UNKNOWN_ERROR,
} amdsmi_status_t;

// ---------------------------------------------------------------------------
// Processor types (matching real amdsmi)
// ---------------------------------------------------------------------------
typedef enum {
    AMDSMI_PROCESSOR_TYPE_UNKNOWN = 0,
    AMDSMI_PROCESSOR_TYPE_AMD_GPU,
    AMDSMI_PROCESSOR_TYPE_AMD_CPU,
    AMDSMI_PROCESSOR_TYPE_NON_AMD_GPU,
    AMDSMI_PROCESSOR_TYPE_NON_AMD_CPU,
    AMDSMI_PROCESSOR_TYPE_AMD_CPU_CORE,
    AMDSMI_PROCESSOR_TYPE_AMD_APU,
    AMDSMI_PROCESSOR_TYPE_AMD_NIC,       // Simulated NIC processor type
} processor_type_t;

// ---------------------------------------------------------------------------
// Init flags
// ---------------------------------------------------------------------------
typedef enum {
    AMDSMI_INIT_AMD_GPUS  = 0x1,
    AMDSMI_INIT_AMD_CPUS  = 0x2,
    AMDSMI_INIT_AMD_NICS  = 0x4,        // Simulated NIC init flag
    AMDSMI_INIT_ALL_PROCESSORS = 0xFFFFFFFF,
} amdsmi_init_flags_t;

// ---------------------------------------------------------------------------
// BDF (Bus/Device/Function)
// ---------------------------------------------------------------------------
typedef union {
    struct {
        uint64_t function_number : 3;
        uint64_t device_number   : 5;
        uint64_t bus_number      : 8;
        uint64_t domain_number   : 48;
    } fields;
    uint64_t as_uint;
} amdsmi_bdf_t;

// ---------------------------------------------------------------------------
// NIC RDMA link protocol
// ---------------------------------------------------------------------------
typedef enum {
    AMDSMI_NIC_RDMA_PROTO_ROCEV1  = 0,
    AMDSMI_NIC_RDMA_PROTO_ROCEV2,
    AMDSMI_NIC_RDMA_PROTO_IWARP,
    AMDSMI_NIC_RDMA_PROTO_INFINIBAND,
    AMDSMI_NIC_RDMA_PROTO_COUNT,
} amdsmi_nic_rdma_proto_t;

// ---------------------------------------------------------------------------
// NIC port state
// ---------------------------------------------------------------------------
typedef enum {
    AMDSMI_NIC_PORT_DOWN = 0,
    AMDSMI_NIC_PORT_INIT,
    AMDSMI_NIC_PORT_ARMED,
    AMDSMI_NIC_PORT_ACTIVE,
} amdsmi_nic_port_state_t;

#define AMDSMI_MAX_STRING_LENGTH 256
#define AMDSMI_MAX_NIC_PORTS     4

// ---------------------------------------------------------------------------
// NIC RDMA device info (simulated structure)
// ---------------------------------------------------------------------------
typedef struct {
    char      dev_name[AMDSMI_MAX_STRING_LENGTH];     // e.g. "mlx5_0", "bnxt_re0"
    char      fw_version[AMDSMI_MAX_STRING_LENGTH];   // firmware version string
    char      node_guid[AMDSMI_MAX_STRING_LENGTH];    // node GUID
    char      sys_image_guid[AMDSMI_MAX_STRING_LENGTH];
    uint32_t  vendor_id;
    uint32_t  device_id;
    uint32_t  hw_rev;
    uint32_t  num_ports;
    amdsmi_nic_rdma_proto_t  supported_protocols[AMDSMI_NIC_RDMA_PROTO_COUNT];
    uint32_t  num_supported_protocols;
    uint64_t  max_mr_size;            // max memory region size
    uint64_t  max_qp;                 // max queue pairs
    uint64_t  max_cq;                 // max completion queues
    uint32_t  max_gid_table_len;
    uint32_t  max_pkeys;
    uint32_t  max_mtu;                // bytes
    uint32_t  active_mtu;             // bytes
    amdsmi_bdf_t bdf;
    uint64_t  reserved[8];
} amdsmi_nic_rdma_dev_info_t;

// ---------------------------------------------------------------------------
// NIC RDMA per-port statistics (simulated structure)
// ---------------------------------------------------------------------------
typedef struct {
    uint32_t  port_number;
    amdsmi_nic_port_state_t state;
    uint32_t  link_speed_gbps;        // link speed in Gb/s

    // Traffic counters
    uint64_t  tx_bytes;
    uint64_t  rx_bytes;
    uint64_t  tx_packets;
    uint64_t  rx_packets;

    // RDMA-specific counters
    uint64_t  rdma_tx_bytes;
    uint64_t  rdma_rx_bytes;
    uint64_t  rdma_tx_packets;
    uint64_t  rdma_rx_packets;

    // Error counters
    uint64_t  tx_errors;
    uint64_t  rx_errors;
    uint64_t  tx_dropped;
    uint64_t  rx_dropped;

    // Protocol-level
    uint64_t  icmp_in_msgs;
    uint64_t  icmp_out_msgs;
    uint64_t  icmp_in_errors;
    uint64_t  icmp_out_errors;

    // Latency (microseconds)
    uint64_t  avg_latency_us;
    uint64_t  max_latency_us;

    // Throughput snapshot (bytes/sec, updated by simulation)
    uint64_t  current_tx_bps;
    uint64_t  current_rx_bps;

    uint64_t  reserved[8];
} amdsmi_nic_rdma_port_stats_t;

// ---------------------------------------------------------------------------
// Simulated API functions (matching amdsmi calling convention)
// ---------------------------------------------------------------------------
#ifdef __cplusplus
extern "C" {
#endif

amdsmi_status_t amdsmi_init(uint64_t init_flags);
amdsmi_status_t amdsmi_shut_down(void);

amdsmi_status_t amdsmi_get_socket_handles(uint32_t *socket_count,
                                          amdsmi_socket_handle *socket_handles);

amdsmi_status_t amdsmi_get_socket_info(amdsmi_socket_handle socket_handle,
                                       size_t len, char *name);

amdsmi_status_t amdsmi_get_processor_handles(amdsmi_socket_handle socket_handle,
                                             uint32_t *processor_count,
                                             amdsmi_processor_handle *processor_handles);

amdsmi_status_t amdsmi_get_processor_handles_by_type(
    amdsmi_socket_handle socket_handle,
    processor_type_t processor_type,
    amdsmi_processor_handle *processor_handles,
    uint32_t *processor_count);

amdsmi_status_t amdsmi_get_processor_type(amdsmi_processor_handle processor_handle,
                                          processor_type_t *processor_type);

amdsmi_status_t amdsmi_get_nic_rdma_dev_info(
    amdsmi_processor_handle processor_handle,
    amdsmi_nic_rdma_dev_info_t *info);

amdsmi_status_t amdsmi_get_nic_rdma_port_statistics(
    amdsmi_processor_handle processor_handle,
    uint32_t port_number,
    amdsmi_nic_rdma_port_stats_t *stats);

#ifdef __cplusplus
}
#endif

#endif // AMDSMI_SIM_H
