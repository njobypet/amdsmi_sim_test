// Network Simulation Engine implementation
// Generates realistic-looking traffic patterns and updates amdsmi port stats.

#include "net_sim_engine.h"
#include "amdsmi_sim_internal.h"

#include <algorithm>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <random>
#include <thread>

namespace net_sim {

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

static std::mt19937& rng() {
    static std::mt19937 gen(
        static_cast<uint32_t>(
            std::chrono::steady_clock::now().time_since_epoch().count()));
    return gen;
}

static uint64_t jitter_us(uint64_t base_us, double pct = 0.15) {
    std::uniform_real_distribution<double> dist(1.0 - pct, 1.0 + pct);
    return static_cast<uint64_t>(base_us * dist(rng()));
}

static double loss_probability() {
    // ~0.5% simulated packet loss
    std::uniform_real_distribution<double> dist(0.0, 1.0);
    return dist(rng());
}

static void sleep_ms(uint32_t ms) {
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

static void print_separator() {
    printf("------------------------------------------------------------------------\n");
}

// ---------------------------------------------------------------------------
// ICMP Ping simulation
// ---------------------------------------------------------------------------

static void sim_icmp_ping(amdsmi_processor_handle nic,
                          const SimConfig& cfg) {
    auto* stats = amdsmi_sim::get_mutable_port_stats(nic, cfg.port_index);
    if (!stats) { printf("ERROR: invalid port\n"); return; }

    printf("PING %s (%u bytes of data), %u packets, interval %u ms\n",
           cfg.target_host.c_str(), cfg.packet_size, cfg.count, cfg.interval_ms);
    print_separator();

    uint32_t sent = 0, received = 0;
    uint64_t total_rtt = 0, min_rtt = UINT64_MAX, max_rtt = 0;

    for (uint32_t i = 0; i < cfg.count; ++i) {
        uint64_t rtt = jitter_us(800, 0.4);   // ~0.8 ms base RTT
        bool lost = loss_probability() < 0.005;

        stats->icmp_out_msgs++;
        stats->tx_packets++;
        stats->tx_bytes += cfg.packet_size + 28; // IP + ICMP header overhead

        sent++;

        if (!lost) {
            stats->icmp_in_msgs++;
            stats->rx_packets++;
            stats->rx_bytes += cfg.packet_size + 28;
            received++;
            total_rtt += rtt;
            min_rtt = std::min(min_rtt, rtt);
            max_rtt = std::max(max_rtt, rtt);

            printf("  %u bytes from %s: icmp_seq=%u ttl=64 time=%.3f ms\n",
                   cfg.packet_size, cfg.target_host.c_str(), i + 1,
                   rtt / 1000.0);
        } else {
            stats->icmp_out_errors++;
            stats->tx_dropped++;
            printf("  Request timeout for icmp_seq=%u\n", i + 1);
        }

        stats->avg_latency_us = (received > 0) ? (total_rtt / received) : 0;
        stats->max_latency_us = max_rtt;

        if (i + 1 < cfg.count) sleep_ms(cfg.interval_ms);
    }

    print_separator();
    printf("--- %s ping statistics ---\n", cfg.target_host.c_str());
    printf("%u packets transmitted, %u received, %.1f%% packet loss\n",
           sent, received,
           sent > 0 ? 100.0 * (sent - received) / sent : 0.0);
    if (received > 0) {
        printf("rtt min/avg/max = %.3f/%.3f/%.3f ms\n",
               min_rtt / 1000.0,
               (total_rtt / received) / 1000.0,
               max_rtt / 1000.0);
    }
}

// ---------------------------------------------------------------------------
// TCP File Download simulation
// ---------------------------------------------------------------------------

static void sim_tcp_download(amdsmi_processor_handle nic,
                             const SimConfig& cfg) {
    auto* stats = amdsmi_sim::get_mutable_port_stats(nic, cfg.port_index);
    if (!stats) { printf("ERROR: invalid port\n"); return; }

    uint64_t file_size = cfg.file_size;
    if (file_size == 0) file_size = 100ULL * 1024 * 1024; // default 100 MB

    // Simulate 100 Gb/s NIC but TCP throughput ~60 Gb/s effective
    const uint64_t effective_bps = 60ULL * 1000 * 1000 * 1000 / 8; // bytes/sec
    const uint32_t chunk_size = 1448;  // typical TCP MSS
    const uint32_t chunks_per_tick = 4096;
    const uint32_t bytes_per_tick = chunk_size * chunks_per_tick;
    const uint32_t tick_ms = static_cast<uint32_t>(
        (static_cast<uint64_t>(bytes_per_tick) * 1000) / effective_bps);

    auto fmt_size = [](uint64_t bytes) -> std::string {
        char buf[64];
        if (bytes >= 1ULL << 30)
            snprintf(buf, sizeof(buf), "%.2f GB", bytes / (double)(1ULL << 30));
        else if (bytes >= 1ULL << 20)
            snprintf(buf, sizeof(buf), "%.2f MB", bytes / (double)(1ULL << 20));
        else if (bytes >= 1ULL << 10)
            snprintf(buf, sizeof(buf), "%.2f KB", bytes / (double)(1ULL << 10));
        else
            snprintf(buf, sizeof(buf), "%llu B", (unsigned long long)bytes);
        return buf;
    };

    printf("TCP Download: %s from %s (simulated)\n",
           fmt_size(file_size).c_str(), cfg.target_host.c_str());
    print_separator();

    // TCP handshake
    printf("  [SYN]  -> %s\n", cfg.target_host.c_str());
    stats->tx_packets++; stats->tx_bytes += 60;
    sleep_ms(1);
    printf("  [SYN-ACK] <- %s\n", cfg.target_host.c_str());
    stats->rx_packets++; stats->rx_bytes += 60;
    sleep_ms(1);
    printf("  [ACK]  -> %s   (connection established)\n", cfg.target_host.c_str());
    stats->tx_packets++; stats->tx_bytes += 54;

    uint64_t downloaded = 0;
    auto start = std::chrono::steady_clock::now();
    int last_pct = -1;

    while (downloaded < file_size) {
        uint64_t remaining = file_size - downloaded;
        uint64_t this_chunk = std::min(static_cast<uint64_t>(bytes_per_tick), remaining);

        uint32_t pkts = static_cast<uint32_t>((this_chunk + chunk_size - 1) / chunk_size);
        stats->rx_packets += pkts;
        stats->rx_bytes   += this_chunk;
        stats->tx_packets += (pkts + 3) / 4;  // ACKs (delayed ACK every ~4 segments)
        stats->tx_bytes   += ((pkts + 3) / 4) * 54;
        downloaded += this_chunk;

        auto now = std::chrono::steady_clock::now();
        double elapsed_s = std::chrono::duration<double>(now - start).count();
        if (elapsed_s > 0) {
            stats->current_rx_bps = static_cast<uint64_t>(downloaded / elapsed_s);
            stats->current_tx_bps = stats->tx_bytes /
                std::max(static_cast<uint64_t>(1), static_cast<uint64_t>(elapsed_s));
        }
        stats->avg_latency_us = jitter_us(200, 0.2);

        int pct = static_cast<int>(100.0 * downloaded / file_size);
        if (pct != last_pct && (pct % 10 == 0 || pct == 100)) {
            printf("  [%3d%%] %s / %s  (%.2f MB/s)\n",
                   pct, fmt_size(downloaded).c_str(), fmt_size(file_size).c_str(),
                   stats->current_rx_bps / (1024.0 * 1024.0));
            last_pct = pct;
        }

        uint32_t sleep_time = std::max(1U, tick_ms);
        sleep_ms(sleep_time);
    }

    // TCP teardown
    printf("  [FIN]  -> %s\n", cfg.target_host.c_str());
    stats->tx_packets++; stats->tx_bytes += 54;
    sleep_ms(1);
    printf("  [FIN-ACK] <- %s   (connection closed)\n", cfg.target_host.c_str());
    stats->rx_packets++; stats->rx_bytes += 54;

    auto end = std::chrono::steady_clock::now();
    double total_s = std::chrono::duration<double>(end - start).count();

    print_separator();
    printf("Download complete: %s in %.2f s (%.2f MB/s avg)\n",
           fmt_size(file_size).c_str(), total_s,
           (file_size / total_s) / (1024.0 * 1024.0));
}

// ---------------------------------------------------------------------------
// RDMA simulation (RoCEv1, RoCEv2, iWARP, InfiniBand, Write/Read/Send)
// ---------------------------------------------------------------------------

static void sim_rdma_transfer(amdsmi_processor_handle nic,
                              const SimConfig& cfg) {
    auto* stats = amdsmi_sim::get_mutable_port_stats(nic, cfg.port_index);
    if (!stats) { printf("ERROR: invalid port\n"); return; }

    const char* proto_str = protocol_to_string(cfg.protocol);
    uint64_t transfer_size = cfg.file_size;
    if (transfer_size == 0) transfer_size = 64ULL * 1024 * 1024; // 64 MB default

    bool is_read = (cfg.protocol == Protocol::RDMA_READ);
    const char* op_str = "WRITE";
    if (cfg.protocol == Protocol::RDMA_READ) op_str = "READ";
    else if (cfg.protocol == Protocol::RDMA_SEND) op_str = "SEND";

    // RDMA achieves near line-rate; simulate ~90 Gb/s effective on 100G link
    uint64_t effective_bps = 90ULL * 1000 * 1000 * 1000 / 8;
    uint32_t mtu = cfg.mtu;

    printf("RDMA %s (%s) to %s\n", op_str, proto_str, cfg.target_host.c_str());
    printf("  Transfer size: %llu bytes, MTU: %u, Count: %u\n",
           (unsigned long long)transfer_size, mtu, cfg.count);
    print_separator();

    // QP setup
    printf("  Creating QP (Queue Pair)... OK\n");
    printf("  Registering Memory Region (%llu bytes)... OK\n",
           (unsigned long long)transfer_size);
    printf("  Connecting to remote QP at %s... OK\n", cfg.target_host.c_str());
    sleep_ms(5);

    for (uint32_t iter = 0; iter < cfg.count; ++iter) {
        printf("\n  --- Iteration %u/%u ---\n", iter + 1, cfg.count);

        uint64_t transferred = 0;
        auto start = std::chrono::steady_clock::now();
        int last_pct = -1;

        while (transferred < transfer_size) {
            uint64_t remaining = transfer_size - transferred;
            uint64_t chunk = std::min(static_cast<uint64_t>(mtu), remaining);
            uint32_t chunks_batch = 256;
            uint64_t batch_bytes = std::min(
                static_cast<uint64_t>(chunk * chunks_batch), remaining);
            uint32_t batch_pkts = static_cast<uint32_t>(
                (batch_bytes + mtu - 1) / mtu);

            if (is_read) {
                stats->rdma_rx_bytes   += batch_bytes;
                stats->rdma_rx_packets += batch_pkts;
                stats->rx_bytes        += batch_bytes;
                stats->rx_packets      += batch_pkts;
                stats->rdma_tx_packets += 1;  // read request
                stats->tx_packets      += 1;
                stats->tx_bytes        += 64;
            } else {
                stats->rdma_tx_bytes   += batch_bytes;
                stats->rdma_tx_packets += batch_pkts;
                stats->tx_bytes        += batch_bytes;
                stats->tx_packets      += batch_pkts;
                stats->rdma_rx_packets += 1;  // completion
                stats->rx_packets      += 1;
                stats->rx_bytes        += 64;
            }
            transferred += batch_bytes;

            auto now = std::chrono::steady_clock::now();
            double elapsed_s = std::chrono::duration<double>(now - start).count();
            if (elapsed_s > 0) {
                if (is_read) {
                    stats->current_rx_bps = static_cast<uint64_t>(transferred / elapsed_s);
                } else {
                    stats->current_tx_bps = static_cast<uint64_t>(transferred / elapsed_s);
                }
            }
            stats->avg_latency_us = jitter_us(2, 0.3); // RDMA ~2 us
            stats->max_latency_us = std::max(stats->max_latency_us,
                                             stats->avg_latency_us);

            int pct = static_cast<int>(100.0 * transferred / transfer_size);
            if (pct != last_pct && (pct % 25 == 0 || pct >= 99)) {
                double bw_gbps = (elapsed_s > 0)
                    ? (transferred * 8.0) / (elapsed_s * 1e9) : 0;
                printf("    [%3d%%] %llu / %llu bytes  (%.2f Gb/s)\n",
                       std::min(pct, 100),
                       (unsigned long long)transferred,
                       (unsigned long long)transfer_size,
                       bw_gbps);
                last_pct = pct;
            }

            // Pace so the simulation doesn't finish instantly
            uint64_t target_ns = (batch_bytes * 1000000000ULL) / effective_bps;
            auto target_dur = std::chrono::nanoseconds(target_ns);
            auto actual = std::chrono::steady_clock::now() - now;
            if (actual < target_dur) {
                std::this_thread::sleep_for(target_dur - actual);
            }
        }

        auto end = std::chrono::steady_clock::now();
        double total_s = std::chrono::duration<double>(end - start).count();
        double bw_gbps = (transfer_size * 8.0) / (total_s * 1e9);

        printf("    Completed: %.2f s, %.2f Gb/s, avg latency: %llu us\n",
               total_s, bw_gbps,
               (unsigned long long)stats->avg_latency_us);

        if (iter + 1 < cfg.count) sleep_ms(cfg.interval_ms);
    }

    printf("\n  Destroying QP... OK\n");
    printf("  Deregistering Memory Region... OK\n");
    print_separator();

    printf("RDMA %s (%s) complete. Total RDMA TX: %llu bytes, RX: %llu bytes\n",
           op_str, proto_str,
           (unsigned long long)stats->rdma_tx_bytes,
           (unsigned long long)stats->rdma_rx_bytes);
}

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------

const char* protocol_to_string(Protocol p) {
    switch (p) {
        case Protocol::ICMP_PING:       return "ICMP Ping";
        case Protocol::TCP_DOWNLOAD:    return "TCP Download";
        case Protocol::RDMA_ROCEV1:     return "RoCEv1";
        case Protocol::RDMA_ROCEV2:     return "RoCEv2";
        case Protocol::RDMA_IWARP:      return "iWARP";
        case Protocol::RDMA_INFINIBAND: return "InfiniBand";
        case Protocol::RDMA_WRITE:      return "RDMA Write";
        case Protocol::RDMA_READ:       return "RDMA Read";
        case Protocol::RDMA_SEND:       return "RDMA Send";
    }
    return "Unknown";
}

Protocol string_to_protocol(const std::string& s) {
    if (s == "ping"  || s == "icmp")       return Protocol::ICMP_PING;
    if (s == "download" || s == "tcp")     return Protocol::TCP_DOWNLOAD;
    if (s == "rocev1")                     return Protocol::RDMA_ROCEV1;
    if (s == "rocev2")                     return Protocol::RDMA_ROCEV2;
    if (s == "iwarp")                      return Protocol::RDMA_IWARP;
    if (s == "ib" || s == "infiniband")    return Protocol::RDMA_INFINIBAND;
    if (s == "rdma_write" || s == "write") return Protocol::RDMA_WRITE;
    if (s == "rdma_read"  || s == "read")  return Protocol::RDMA_READ;
    if (s == "rdma_send"  || s == "send")  return Protocol::RDMA_SEND;
    return Protocol::ICMP_PING;
}

void run_simulation(amdsmi_processor_handle nic_handle,
                    const SimConfig& cfg) {
    switch (cfg.protocol) {
        case Protocol::ICMP_PING:
            sim_icmp_ping(nic_handle, cfg);
            break;
        case Protocol::TCP_DOWNLOAD:
            sim_tcp_download(nic_handle, cfg);
            break;
        case Protocol::RDMA_ROCEV1:
        case Protocol::RDMA_ROCEV2:
        case Protocol::RDMA_IWARP:
        case Protocol::RDMA_INFINIBAND:
        case Protocol::RDMA_WRITE:
        case Protocol::RDMA_READ:
        case Protocol::RDMA_SEND:
            sim_rdma_transfer(nic_handle, cfg);
            break;
    }
}

} // namespace net_sim
