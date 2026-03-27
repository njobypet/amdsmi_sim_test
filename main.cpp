// AMD SMI Hardware Simulation Test Program
//
// Usage:
//   amdsmi_sim_test --protocol <proto> [options]
//
// Protocols: ping, icmp, download, tcp, rocev1, rocev2, iwarp,
//            infiniband/ib, rdma_write/write, rdma_read/read, rdma_send/send
//
// Run with --help for full option list.

#include "amdsmi_sim.h"
#include "net_sim_engine.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

// ---------------------------------------------------------------------------
// CLI helpers
// ---------------------------------------------------------------------------

static void print_usage(const char* prog) {
    printf(
        "AMD SMI Hardware Simulation Test\n"
        "================================\n\n"
        "Simulates AMD GPU, CPU, and NIC/RDMA hardware so the following APIs\n"
        "can be tested without real HW:\n"
        "  - amdsmi_get_socket_handles\n"
        "  - amdsmi_get_processor_handles_by_type\n"
        "  - amdsmi_get_nic_rdma_dev_info\n"
        "  - amdsmi_get_nic_rdma_port_statistics\n\n"
        "Usage:\n"
        "  %s --protocol <proto> [options]\n"
        "  %s --enumerate            (show simulated topology only)\n"
        "  %s --help\n\n"
        "Protocols:\n"
        "  ping / icmp        ICMP echo request/reply simulation\n"
        "  download / tcp     TCP file download simulation\n"
        "  rocev1             RDMA over Converged Ethernet v1\n"
        "  rocev2             RDMA over Converged Ethernet v2\n"
        "  iwarp              Internet Wide Area RDMA Protocol\n"
        "  infiniband / ib    InfiniBand RDMA\n"
        "  write / rdma_write RDMA Write operation\n"
        "  read  / rdma_read  RDMA Read operation\n"
        "  send  / rdma_send  RDMA Send operation\n\n"
        "Options:\n"
        "  --host <addr>      Target host IP (default: 10.0.0.1)\n"
        "  --count <n>        Packet / iteration count (default: 4)\n"
        "  --size <bytes>     Packet size for ping (default: 64)\n"
        "  --file-size <val>  File / transfer size, supports K/M/G suffix\n"
        "                     (default: 100M for download, 64M for RDMA)\n"
        "  --nic <idx>        NIC index: 0 or 1 (default: 0)\n"
        "  --port <idx>       NIC port index (default: 0)\n"
        "  --interval <ms>    Inter-packet/iteration interval ms (default: 1000)\n"
        "  --mtu <bytes>      MTU for RDMA transfers (default: 4096)\n"
        "  --verbose          Print extra detail\n"
        "  --enumerate        Show topology and exit\n"
        "  --help             Show this help\n\n"
        "Examples:\n"
        "  %s --protocol ping --host 192.168.1.1 --count 10 --size 1024\n"
        "  %s --protocol download --file-size 1G --host 10.0.0.2\n"
        "  %s --protocol rocev2 --file-size 256M --count 3\n"
        "  %s --protocol rdma_write --file-size 512M --mtu 4096\n"
        "  %s --enumerate\n",
        prog, prog, prog, prog, prog, prog, prog, prog);
}

static uint64_t parse_size(const char* s) {
    char* end = nullptr;
    double val = strtod(s, &end);
    if (end && *end) {
        switch (*end) {
            case 'k': case 'K': val *= 1024; break;
            case 'm': case 'M': val *= 1024 * 1024; break;
            case 'g': case 'G': val *= 1024 * 1024 * 1024; break;
        }
    }
    return static_cast<uint64_t>(val);
}

static const char* processor_type_str(processor_type_t t) {
    switch (t) {
        case AMDSMI_PROCESSOR_TYPE_AMD_GPU:      return "AMD GPU";
        case AMDSMI_PROCESSOR_TYPE_AMD_CPU:      return "AMD CPU";
        case AMDSMI_PROCESSOR_TYPE_AMD_CPU_CORE: return "AMD CPU Core";
        case AMDSMI_PROCESSOR_TYPE_AMD_APU:      return "AMD APU";
        case AMDSMI_PROCESSOR_TYPE_AMD_NIC:      return "AMD NIC (RDMA)";
        case AMDSMI_PROCESSOR_TYPE_NON_AMD_GPU:  return "Non-AMD GPU";
        case AMDSMI_PROCESSOR_TYPE_NON_AMD_CPU:  return "Non-AMD CPU";
        default:                                  return "Unknown";
    }
}

static const char* port_state_str(amdsmi_nic_port_state_t s) {
    switch (s) {
        case AMDSMI_NIC_PORT_DOWN:   return "DOWN";
        case AMDSMI_NIC_PORT_INIT:   return "INITIALIZING";
        case AMDSMI_NIC_PORT_ARMED:  return "ARMED";
        case AMDSMI_NIC_PORT_ACTIVE: return "ACTIVE";
    }
    return "UNKNOWN";
}

static const char* rdma_proto_str(amdsmi_nic_rdma_proto_t p) {
    switch (p) {
        case AMDSMI_NIC_RDMA_PROTO_ROCEV1:     return "RoCEv1";
        case AMDSMI_NIC_RDMA_PROTO_ROCEV2:     return "RoCEv2";
        case AMDSMI_NIC_RDMA_PROTO_IWARP:      return "iWARP";
        case AMDSMI_NIC_RDMA_PROTO_INFINIBAND: return "InfiniBand";
        default:                                return "Unknown";
    }
}

// ---------------------------------------------------------------------------
// Enumerate and display the full simulated topology
// ---------------------------------------------------------------------------

static void enumerate_topology() {
    printf("\n========================================================================\n");
    printf("  Simulated AMD SMI Topology\n");
    printf("========================================================================\n\n");

    // --- amdsmi_get_socket_handles ---
    uint32_t socket_count = 0;
    amdsmi_status_t status = amdsmi_get_socket_handles(&socket_count, nullptr);
    printf("[amdsmi_get_socket_handles] status=%d, socket_count=%u\n\n",
           status, socket_count);

    std::vector<amdsmi_socket_handle> sockets(socket_count);
    status = amdsmi_get_socket_handles(&socket_count, sockets.data());

    for (uint32_t si = 0; si < socket_count; ++si) {
        char name[256] = {};
        amdsmi_get_socket_info(sockets[si], sizeof(name), name);
        printf("Socket %u: \"%s\"\n", si, name);

        // --- amdsmi_get_processor_handles ---
        uint32_t proc_count = 0;
        amdsmi_get_processor_handles(sockets[si], &proc_count, nullptr);
        std::vector<amdsmi_processor_handle> procs(proc_count);
        amdsmi_get_processor_handles(sockets[si], &proc_count, procs.data());
        printf("  Total processors: %u\n", proc_count);

        // --- amdsmi_get_processor_handles_by_type for each type ---
        processor_type_t types[] = {
            AMDSMI_PROCESSOR_TYPE_AMD_GPU,
            AMDSMI_PROCESSOR_TYPE_AMD_CPU,
            AMDSMI_PROCESSOR_TYPE_AMD_NIC,
        };
        const char* type_names[] = {"AMD_GPU", "AMD_CPU", "AMD_NIC"};

        for (int ti = 0; ti < 3; ++ti) {
            uint32_t tc = 0;
            amdsmi_get_processor_handles_by_type(sockets[si], types[ti], nullptr, &tc);
            if (tc == 0) continue;

            std::vector<amdsmi_processor_handle> typed_procs(tc);
            amdsmi_get_processor_handles_by_type(sockets[si], types[ti],
                                                  typed_procs.data(), &tc);
            printf("\n  [amdsmi_get_processor_handles_by_type: %s] count=%u\n",
                   type_names[ti], tc);

            for (uint32_t pi = 0; pi < tc; ++pi) {
                processor_type_t pt;
                amdsmi_get_processor_type(typed_procs[pi], &pt);
                printf("    Processor: type=%s\n", processor_type_str(pt));

                // If NIC, show RDMA device info and port stats
                if (pt == AMDSMI_PROCESSOR_TYPE_AMD_NIC) {
                    amdsmi_nic_rdma_dev_info_t info{};
                    status = amdsmi_get_nic_rdma_dev_info(typed_procs[pi], &info);
                    if (status == AMDSMI_STATUS_SUCCESS) {
                        printf("      [amdsmi_get_nic_rdma_dev_info]\n");
                        printf("        Device:     %s\n", info.dev_name);
                        printf("        FW Version: %s\n", info.fw_version);
                        printf("        Node GUID:  %s\n", info.node_guid);
                        printf("        Vendor:     0x%04X\n", info.vendor_id);
                        printf("        Device ID:  0x%04X\n", info.device_id);
                        printf("        BDF:        %04llX:%02llX:%02llX.%llu\n",
                               (unsigned long long)info.bdf.fields.domain_number,
                               (unsigned long long)info.bdf.fields.bus_number,
                               (unsigned long long)info.bdf.fields.device_number,
                               (unsigned long long)info.bdf.fields.function_number);
                        printf("        Ports:      %u\n", info.num_ports);
                        printf("        Max MTU:    %u\n", info.max_mtu);
                        printf("        Active MTU: %u\n", info.active_mtu);
                        printf("        Max QP:     %llu\n",
                               (unsigned long long)info.max_qp);
                        printf("        Max CQ:     %llu\n",
                               (unsigned long long)info.max_cq);
                        printf("        Protocols:  ");
                        for (uint32_t k = 0; k < info.num_supported_protocols; ++k) {
                            printf("%s%s", rdma_proto_str(info.supported_protocols[k]),
                                   (k + 1 < info.num_supported_protocols) ? ", " : "");
                        }
                        printf("\n");

                        for (uint32_t port = 0; port < info.num_ports; ++port) {
                            amdsmi_nic_rdma_port_stats_t ps{};
                            status = amdsmi_get_nic_rdma_port_statistics(
                                typed_procs[pi], port, &ps);
                            if (status == AMDSMI_STATUS_SUCCESS) {
                                printf("      [amdsmi_get_nic_rdma_port_statistics port=%u]\n", port);
                                printf("        State:      %s\n", port_state_str(ps.state));
                                printf("        Link Speed: %u Gb/s\n", ps.link_speed_gbps);
                                printf("        TX bytes:   %llu\n", (unsigned long long)ps.tx_bytes);
                                printf("        RX bytes:   %llu\n", (unsigned long long)ps.rx_bytes);
                                printf("        TX pkts:    %llu\n", (unsigned long long)ps.tx_packets);
                                printf("        RX pkts:    %llu\n", (unsigned long long)ps.rx_packets);
                            }
                        }
                    }
                }
            }
        }
        printf("\n");
    }
}

// ---------------------------------------------------------------------------
// Print port statistics after simulation
// ---------------------------------------------------------------------------

static void print_post_sim_stats(amdsmi_processor_handle nic,
                                 uint32_t num_ports) {
    printf("\n========================================================================\n");
    printf("  Post-Simulation NIC Statistics (via amdsmi_get_nic_rdma_port_statistics)\n");
    printf("========================================================================\n");

    for (uint32_t port = 0; port < num_ports; ++port) {
        amdsmi_nic_rdma_port_stats_t ps{};
        amdsmi_status_t st = amdsmi_get_nic_rdma_port_statistics(nic, port, &ps);
        if (st != AMDSMI_STATUS_SUCCESS) continue;

        printf("\n  Port %u (%s, %u Gb/s):\n",
               port, port_state_str(ps.state), ps.link_speed_gbps);
        printf("    %-25s %llu\n", "TX bytes:",        (unsigned long long)ps.tx_bytes);
        printf("    %-25s %llu\n", "RX bytes:",        (unsigned long long)ps.rx_bytes);
        printf("    %-25s %llu\n", "TX packets:",      (unsigned long long)ps.tx_packets);
        printf("    %-25s %llu\n", "RX packets:",      (unsigned long long)ps.rx_packets);
        printf("    %-25s %llu\n", "RDMA TX bytes:",   (unsigned long long)ps.rdma_tx_bytes);
        printf("    %-25s %llu\n", "RDMA RX bytes:",   (unsigned long long)ps.rdma_rx_bytes);
        printf("    %-25s %llu\n", "RDMA TX packets:", (unsigned long long)ps.rdma_tx_packets);
        printf("    %-25s %llu\n", "RDMA RX packets:", (unsigned long long)ps.rdma_rx_packets);
        printf("    %-25s %llu\n", "TX errors:",       (unsigned long long)ps.tx_errors);
        printf("    %-25s %llu\n", "RX errors:",       (unsigned long long)ps.rx_errors);
        printf("    %-25s %llu\n", "TX dropped:",      (unsigned long long)ps.tx_dropped);
        printf("    %-25s %llu\n", "RX dropped:",      (unsigned long long)ps.rx_dropped);
        printf("    %-25s %llu\n", "ICMP in msgs:",    (unsigned long long)ps.icmp_in_msgs);
        printf("    %-25s %llu\n", "ICMP out msgs:",   (unsigned long long)ps.icmp_out_msgs);
        printf("    %-25s %llu\n", "ICMP in errors:",  (unsigned long long)ps.icmp_in_errors);
        printf("    %-25s %llu\n", "ICMP out errors:", (unsigned long long)ps.icmp_out_errors);
        printf("    %-25s %llu us\n", "Avg latency:",  (unsigned long long)ps.avg_latency_us);
        printf("    %-25s %llu us\n", "Max latency:",  (unsigned long long)ps.max_latency_us);
        printf("    %-25s %llu B/s\n", "Current TX BPS:", (unsigned long long)ps.current_tx_bps);
        printf("    %-25s %llu B/s\n", "Current RX BPS:", (unsigned long long)ps.current_rx_bps);
    }
}

// ---------------------------------------------------------------------------
// Main
// ---------------------------------------------------------------------------

int main(int argc, char* argv[]) {
    net_sim::SimConfig cfg;
    bool enumerate_only = false;
    bool help = false;
    std::string protocol_str;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        auto next = [&]() -> const char* {
            return (i + 1 < argc) ? argv[++i] : "";
        };

        if (arg == "--help" || arg == "-h")         { help = true; }
        else if (arg == "--enumerate" || arg == "-e") { enumerate_only = true; }
        else if (arg == "--protocol" || arg == "-p") { protocol_str = next(); }
        else if (arg == "--host")                    { cfg.target_host = next(); }
        else if (arg == "--count" || arg == "-c")    { cfg.count = atoi(next()); }
        else if (arg == "--size" || arg == "-s")     { cfg.packet_size = atoi(next()); }
        else if (arg == "--file-size" || arg == "-f") { cfg.file_size = parse_size(next()); }
        else if (arg == "--nic")                     { cfg.nic_index = atoi(next()); }
        else if (arg == "--port")                    { cfg.port_index = atoi(next()); }
        else if (arg == "--interval")                { cfg.interval_ms = atoi(next()); }
        else if (arg == "--mtu")                     { cfg.mtu = atoi(next()); }
        else if (arg == "--verbose" || arg == "-v")  { cfg.verbose = true; }
        else {
            printf("Unknown option: %s\n", arg.c_str());
            print_usage(argv[0]);
            return 1;
        }
    }

    if (help) {
        print_usage(argv[0]);
        return 0;
    }

    // Initialize the simulated AMD SMI
    amdsmi_status_t status = amdsmi_init(AMDSMI_INIT_ALL_PROCESSORS);
    if (status != AMDSMI_STATUS_SUCCESS) {
        printf("amdsmi_init failed: %d\n", status);
        return 1;
    }

    if (enumerate_only) {
        enumerate_topology();
        amdsmi_shut_down();
        return 0;
    }

    if (protocol_str.empty()) {
        printf("Error: --protocol is required (or use --enumerate)\n\n");
        print_usage(argv[0]);
        amdsmi_shut_down();
        return 1;
    }

    cfg.protocol = net_sim::string_to_protocol(protocol_str);

    // --- Find the target NIC via amdsmi APIs ---
    uint32_t socket_count = 0;
    amdsmi_get_socket_handles(&socket_count, nullptr);
    std::vector<amdsmi_socket_handle> sockets(socket_count);
    amdsmi_get_socket_handles(&socket_count, sockets.data());

    // Collect all NICs across all sockets
    std::vector<amdsmi_processor_handle> nics;
    for (uint32_t si = 0; si < socket_count; ++si) {
        uint32_t nic_count = 0;
        amdsmi_get_processor_handles_by_type(sockets[si],
            AMDSMI_PROCESSOR_TYPE_AMD_NIC, nullptr, &nic_count);
        if (nic_count == 0) continue;
        std::vector<amdsmi_processor_handle> socket_nics(nic_count);
        amdsmi_get_processor_handles_by_type(sockets[si],
            AMDSMI_PROCESSOR_TYPE_AMD_NIC, socket_nics.data(), &nic_count);
        nics.insert(nics.end(), socket_nics.begin(), socket_nics.end());
    }

    if (nics.empty()) {
        printf("No simulated NICs found.\n");
        amdsmi_shut_down();
        return 1;
    }

    if (cfg.nic_index >= nics.size()) {
        printf("NIC index %u out of range (have %zu NICs)\n",
               cfg.nic_index, nics.size());
        amdsmi_shut_down();
        return 1;
    }

    amdsmi_processor_handle target_nic = nics[cfg.nic_index];

    // Show NIC info before simulation
    amdsmi_nic_rdma_dev_info_t dev_info{};
    status = amdsmi_get_nic_rdma_dev_info(target_nic, &dev_info);
    if (status == AMDSMI_STATUS_SUCCESS) {
        printf("\n========================================================================\n");
        printf("  Using NIC: %s (BDF %04llX:%02llX:%02llX.%llu)\n",
               dev_info.dev_name,
               (unsigned long long)dev_info.bdf.fields.domain_number,
               (unsigned long long)dev_info.bdf.fields.bus_number,
               (unsigned long long)dev_info.bdf.fields.device_number,
               (unsigned long long)dev_info.bdf.fields.function_number);
        printf("  FW: %s | Ports: %u | Link: %u Gb/s | Protocols: ",
               dev_info.fw_version, dev_info.num_ports,
               dev_info.num_ports > 0 ? 100 : 0);
        for (uint32_t k = 0; k < dev_info.num_supported_protocols; ++k) {
            printf("%s%s", rdma_proto_str(dev_info.supported_protocols[k]),
                   k + 1 < dev_info.num_supported_protocols ? ", " : "");
        }
        printf("\n========================================================================\n\n");
    }

    // Run the simulation
    net_sim::run_simulation(target_nic, cfg);

    // Show updated stats via the API
    print_post_sim_stats(target_nic, dev_info.num_ports);

    amdsmi_shut_down();
    return 0;
}
