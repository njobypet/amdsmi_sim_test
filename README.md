# AMD SMI Hardware Simulation Test

A self-contained C++ program that simulates AMD GPU, CPU, and NIC/RDMA hardware
so the following [AMD SMI](https://github.com/ROCm/amdsmi) APIs can be tested
**without requiring actual AMD hardware**:

| API | Purpose |
|-----|---------|
| `amdsmi_get_socket_handles` | Discover physical sockets in the system |
| `amdsmi_get_processor_handles_by_type` | Filter processors by type (GPU, CPU, NIC) |
| `amdsmi_get_nic_rdma_dev_info` | Query NIC/RDMA device capabilities |
| `amdsmi_get_nic_rdma_port_statistics` | Read live per-port traffic counters |

The simulator creates a realistic two-socket topology with GPUs, CPUs, and
RDMA-capable NICs, then drives simulated network traffic through the NICs so
the statistics APIs return meaningful, changing data.

## Simulated Topology

```
Socket 0 ("0000:03:00")
  ├── Instinct MI300X (sim) #0   [AMD GPU]   BDF 0000:03:00.0
  ├── Instinct MI300X (sim) #1   [AMD GPU]   BDF 0000:03:00.1
  ├── EPYC 9654 (sim) Socket 0   [AMD CPU]   BDF 0000:00:00.0
  └── AMD Pensando DSC2-200 #0   [AMD NIC]   BDF 0000:04:00.0
       ├── Port 0: ACTIVE, 100 Gb/s
       └── Port 1: ACTIVE, 100 Gb/s

Socket 1 ("0000:43:00")
  ├── Instinct MI300X (sim) #2   [AMD GPU]   BDF 0000:43:00.0
  ├── Instinct MI300X (sim) #3   [AMD GPU]   BDF 0000:43:00.1
  ├── EPYC 9654 (sim) Socket 1   [AMD CPU]   BDF 0000:00:01.0
  └── AMD Pensando DSC2-200 #1   [AMD NIC]   BDF 0000:44:00.0
       ├── Port 0: ACTIVE, 100 Gb/s
       └── Port 1: ACTIVE, 100 Gb/s
```

Each NIC supports RoCEv1, RoCEv2, and iWARP protocols with 2 ports at 100 Gb/s.

## Supported Simulation Protocols

| Protocol | CLI flag | Description |
|----------|----------|-------------|
| ICMP Ping | `ping` or `icmp` | Simulated echo request/reply with RTT jitter and ~0.5% packet loss |
| TCP Download | `download` or `tcp` | Full TCP handshake + bulk data transfer + teardown |
| RoCEv1 | `rocev1` | RDMA over Converged Ethernet v1 transfer |
| RoCEv2 | `rocev2` | RDMA over Converged Ethernet v2 transfer |
| iWARP | `iwarp` | Internet Wide Area RDMA Protocol transfer |
| InfiniBand | `infiniband` or `ib` | InfiniBand RDMA transfer |
| RDMA Write | `rdma_write` or `write` | One-sided RDMA Write operation |
| RDMA Read | `rdma_read` or `read` | One-sided RDMA Read operation |
| RDMA Send | `rdma_send` or `send` | Two-sided RDMA Send operation |

All simulations update the NIC port statistics in real time, so calling
`amdsmi_get_nic_rdma_port_statistics` during or after a simulation returns
counters that reflect the simulated traffic.

## Prerequisites

- **OS**: Linux (tested on Ubuntu 22.04+, RHEL 9+)
- **Compiler**: GCC 9+ or Clang 12+ with C++17 support
- **CMake**: 3.16 or later

No AMD drivers, ROCm, or hardware are required.

## Building

```bash
git clone https://github.com/njobypet/amdsmi_sim_test.git
cd amdsmi_sim_test
mkdir build && cd build
cmake ..
make -j$(nproc)
```

The binary `amdsmi_sim_test` is produced in the `build/` directory.

## Usage

```
./amdsmi_sim_test --protocol <proto> [options]
./amdsmi_sim_test --enumerate
./amdsmi_sim_test --help
```

### Command-Line Options

| Option | Short | Description | Default |
|--------|-------|-------------|---------|
| `--protocol <proto>` | `-p` | Simulation protocol (see table above) | *(required)* |
| `--host <addr>` | | Target host IP for simulation | `10.0.0.1` |
| `--count <n>` | `-c` | Packet count (ping) or iteration count (RDMA) | `4` |
| `--size <bytes>` | `-s` | Packet size in bytes (ping only) | `64` |
| `--file-size <val>` | `-f` | Transfer size with optional K/M/G suffix | `100M` (download) / `64M` (RDMA) |
| `--nic <idx>` | | NIC index (0 or 1) | `0` |
| `--port <idx>` | | NIC port index (0 or 1) | `0` |
| `--interval <ms>` | | Delay between packets/iterations in ms | `1000` |
| `--mtu <bytes>` | | MTU for RDMA transfers | `4096` |
| `--verbose` | `-v` | Print extra detail | off |
| `--enumerate` | `-e` | Show simulated topology and exit | |
| `--help` | `-h` | Show help message | |

## Examples

### 1. Enumerate the simulated topology

Shows all sockets, processors, NIC device info, and port statistics by
exercising `amdsmi_get_socket_handles`, `amdsmi_get_processor_handles_by_type`,
`amdsmi_get_nic_rdma_dev_info`, and `amdsmi_get_nic_rdma_port_statistics`:

```bash
./amdsmi_sim_test --enumerate
```

Expected output (abbreviated):

```
========================================================================
  Simulated AMD SMI Topology
========================================================================

[amdsmi_get_socket_handles] status=0, socket_count=2

Socket 0: "0000:03:00"
  Total processors: 4

  [amdsmi_get_processor_handles_by_type: AMD_GPU] count=2
    Processor: type=AMD GPU
    Processor: type=AMD GPU

  [amdsmi_get_processor_handles_by_type: AMD_CPU] count=1
    Processor: type=AMD CPU

  [amdsmi_get_processor_handles_by_type: AMD_NIC] count=1
    Processor: type=AMD NIC (RDMA)
      [amdsmi_get_nic_rdma_dev_info]
        Device:     amd_rdma0
        FW Version: 24.41.1000
        Vendor:     0x1002
        Ports:      2
        Max MTU:    4096
        Protocols:  RoCEv2, RoCEv1, iWARP
      [amdsmi_get_nic_rdma_port_statistics port=0]
        State:      ACTIVE
        Link Speed: 100 Gb/s
        TX bytes:   0
        RX bytes:   0
...
```

### 2. Simulate ICMP ping

Sends 10 simulated ping packets of 1024 bytes to 192.168.1.1 with 500ms
interval, then displays updated NIC port statistics:

```bash
./amdsmi_sim_test --protocol ping --host 192.168.1.1 --count 10 --size 1024 --interval 500
```

Expected output:

```
========================================================================
  Using NIC: amd_rdma0 (BDF 0000:04:00.0)
  FW: 24.41.1000 | Ports: 2 | Link: 100 Gb/s | Protocols: RoCEv2, RoCEv1, iWARP
========================================================================

PING 192.168.1.1 (1024 bytes of data), 10 packets, interval 500 ms
------------------------------------------------------------------------
  1024 bytes from 192.168.1.1: icmp_seq=1 ttl=64 time=0.743 ms
  1024 bytes from 192.168.1.1: icmp_seq=2 ttl=64 time=0.891 ms
  ...
------------------------------------------------------------------------
--- 192.168.1.1 ping statistics ---
10 packets transmitted, 10 received, 0.0% packet loss
rtt min/avg/max = 0.612/0.802/1.034 ms

========================================================================
  Post-Simulation NIC Statistics (via amdsmi_get_nic_rdma_port_statistics)
========================================================================

  Port 0 (ACTIVE, 100 Gb/s):
    TX bytes:                 10520
    RX bytes:                 10520
    TX packets:               10
    RX packets:               10
    ICMP in msgs:             10
    ICMP out msgs:            10
    Avg latency:              802 us
    Max latency:              1034 us
```

### 3. Simulate a 1 GB TCP file download

```bash
./amdsmi_sim_test --protocol download --file-size 1G --host 10.0.0.2
```

Expected output:

```
========================================================================
  Using NIC: amd_rdma0 (BDF 0000:04:00.0)
========================================================================

TCP Download: 1.00 GB from 10.0.0.2 (simulated)
------------------------------------------------------------------------
  [SYN]  -> 10.0.0.2
  [SYN-ACK] <- 10.0.0.2
  [ACK]  -> 10.0.0.2   (connection established)
  [ 10%] 102.40 MB / 1.00 GB  (7144.58 MB/s)
  [ 20%] 204.80 MB / 1.00 GB  (7148.23 MB/s)
  ...
  [100%] 1.00 GB / 1.00 GB  (7150.12 MB/s)
  [FIN]  -> 10.0.0.2
  [FIN-ACK] <- 10.0.0.2   (connection closed)
------------------------------------------------------------------------
Download complete: 1.00 GB in 0.14 s (7150.12 MB/s avg)
```

### 4. Simulate RoCEv2 RDMA Write (256 MB, 3 iterations)

```bash
./amdsmi_sim_test --protocol rocev2 --file-size 256M --count 3
```

Expected output:

```
========================================================================
  Using NIC: amd_rdma0 (BDF 0000:04:00.0)
========================================================================

RDMA WRITE (RoCEv2) to 10.0.0.1
  Transfer size: 268435456 bytes, MTU: 4096, Count: 3
------------------------------------------------------------------------
  Creating QP (Queue Pair)... OK
  Registering Memory Region (268435456 bytes)... OK
  Connecting to remote QP at 10.0.0.1... OK

  --- Iteration 1/3 ---
    [ 25%] 67108864 / 268435456 bytes  (88.42 Gb/s)
    [ 50%] 134217728 / 268435456 bytes  (89.11 Gb/s)
    [ 75%] 201326592 / 268435456 bytes  (89.34 Gb/s)
    [100%] 268435456 / 268435456 bytes  (89.47 Gb/s)
    Completed: 0.02 s, 89.47 Gb/s, avg latency: 2 us
  ...

  Destroying QP... OK
  Deregistering Memory Region... OK
------------------------------------------------------------------------
RDMA WRITE (RoCEv2) complete. Total RDMA TX: 805306368 bytes, RX: 192 bytes
```

### 5. Simulate RDMA Read over iWARP (512 MB)

```bash
./amdsmi_sim_test --protocol iwarp --file-size 512M --count 1
```

### 6. Simulate InfiniBand RDMA Send on the second NIC

```bash
./amdsmi_sim_test --protocol ib --file-size 128M --nic 1 --port 0
```

### 7. Large RDMA Write with custom MTU

```bash
./amdsmi_sim_test --protocol rdma_write --file-size 1G --mtu 4096 --count 2
```

## Project Structure

```
amdsmi_sim_test/
├── CMakeLists.txt           # Build configuration
├── README.md                # This file
├── amdsmi_sim.h             # Simulated AMD SMI API header (types + function declarations)
├── amdsmi_sim.cpp           # Mock implementation of all simulated APIs
├── amdsmi_sim_internal.h    # Internal helpers for the simulation engine to mutate stats
├── net_sim_engine.h         # Network simulation engine header
├── net_sim_engine.cpp       # Simulation logic for all protocols
└── main.cpp                 # CLI entry point, topology enumeration, stats display
```

### Architecture

```
┌─────────────────────────────────────────────────────────┐
│  main.cpp (CLI + topology display)                      │
│  Parses args, calls amdsmi_* APIs, runs simulation      │
├──────────────────────┬──────────────────────────────────┤
│  net_sim_engine      │  amdsmi_sim (mock layer)         │
│  Drives traffic      │  Simulates socket/processor/NIC  │
│  simulation for all  │  topology and returns data via   │
│  protocols; updates  │  the standard amdsmi_* API       │
│  NIC port stats via  │  calling convention              │
│  internal helpers    │                                  │
├──────────────────────┴──────────────────────────────────┤
│  amdsmi_sim_internal.h                                  │
│  Provides mutable access to port stats so the           │
│  simulation engine can inject traffic counters           │
└─────────────────────────────────────────────────────────┘
```

### How the Simulation Works

1. **Initialization**: `amdsmi_init()` builds a simulated topology with 2
   sockets, each containing 2 GPUs, 1 CPU, and 1 NIC (2 ports per NIC).

2. **Discovery**: The program uses `amdsmi_get_socket_handles` and
   `amdsmi_get_processor_handles_by_type` to discover NICs, exactly as real
   code would.

3. **Pre-simulation query**: `amdsmi_get_nic_rdma_dev_info` retrieves the NIC
   capabilities (firmware, protocols, MTU, queue limits, BDF).

4. **Traffic simulation**: The selected protocol simulation runs, updating the
   NIC's internal port statistics in real time:
   - **Ping/ICMP**: Generates request/reply pairs with jittered RTT and
     simulated ~0.5% packet loss. Updates ICMP counters, TX/RX bytes/packets.
   - **TCP Download**: Simulates a full TCP handshake, bulk data transfer at
     ~60 Gb/s effective throughput, and teardown. Updates RX bytes/packets with
     delayed ACK modeling.
   - **RDMA (all variants)**: Simulates QP creation, memory registration,
     connection, and bulk RDMA transfer at ~90 Gb/s. Updates RDMA-specific
     TX/RX counters with ~2 us latency.

5. **Post-simulation query**: `amdsmi_get_nic_rdma_port_statistics` is called
   to display the final counters, proving that the simulation updated the
   stats visible through the API.

## Simulated API Details

### `amdsmi_get_socket_handles`

```c
amdsmi_status_t amdsmi_get_socket_handles(
    uint32_t *socket_count,
    amdsmi_socket_handle *socket_handles);
```

Pass `socket_handles = NULL` to query the count, then allocate and call again:

```c
uint32_t count = 0;
amdsmi_get_socket_handles(&count, NULL);          // count = 2

amdsmi_socket_handle sockets[count];
amdsmi_get_socket_handles(&count, sockets);       // fills sockets[]
```

### `amdsmi_get_processor_handles_by_type`

```c
amdsmi_status_t amdsmi_get_processor_handles_by_type(
    amdsmi_socket_handle socket_handle,
    processor_type_t processor_type,
    amdsmi_processor_handle *processor_handles,
    uint32_t *processor_count);
```

Filter processors by type within a socket:

```c
uint32_t gpu_count = 0;
amdsmi_get_processor_handles_by_type(socket, AMDSMI_PROCESSOR_TYPE_AMD_GPU,
                                     NULL, &gpu_count);   // gpu_count = 2

amdsmi_processor_handle gpus[gpu_count];
amdsmi_get_processor_handles_by_type(socket, AMDSMI_PROCESSOR_TYPE_AMD_GPU,
                                     gpus, &gpu_count);
```

### `amdsmi_get_nic_rdma_dev_info`

```c
amdsmi_status_t amdsmi_get_nic_rdma_dev_info(
    amdsmi_processor_handle processor_handle,
    amdsmi_nic_rdma_dev_info_t *info);
```

Returns `AMDSMI_STATUS_NOT_SUPPORTED` if the processor is not a NIC.

### `amdsmi_get_nic_rdma_port_statistics`

```c
amdsmi_status_t amdsmi_get_nic_rdma_port_statistics(
    amdsmi_processor_handle processor_handle,
    uint32_t port_number,
    amdsmi_nic_rdma_port_stats_t *stats);
```

Returns counters that are updated in real time during simulation. The
`amdsmi_nic_rdma_port_stats_t` structure includes:

- TX/RX bytes and packets (total and RDMA-specific)
- Error and drop counters
- ICMP message counters
- Average and maximum latency in microseconds
- Current throughput in bytes/sec

## License

This is a test/simulation tool. No AMD proprietary code is included.
