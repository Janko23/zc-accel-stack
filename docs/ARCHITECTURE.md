# System Architecture: `zc-accel-stack`

## 1. Design Goal
`zc-accel-stack` is a full-stack Linux Kernel Mode Driver (`C`), Zero-Copy User-Space Runtime (`C++20`), and Heterogeneous Compute Engie (`CUDA` / `TT-Sim` / `RISC-V`) designed to eliminate `copy_from_user()`

## 2. Privilege Boundaries & Zero-Copy Memory Model
* **User Space (`Ring 3` / `EL0`):** Runs the C++20 runtime, lock-free ring-buffer producer, inference scheduler.
* **Kernel Space (`Ring 0` / `EL1`):** Runs `zc_accel_kmd.ko` (`/dev/zc_accel0`), allocating 16 physically contiguous 4 KB pages (64 KB) via `__get_free_pages()`.
* **MMU Page Mapping (`mmap`):** `remap_pfn_range()` maps the pinned physical Page Frame Numbers (PFNs) directly into the user process's Virtual Memory Area (`VMA`), allowing both worlds to read and write identical physical DRAM with zero copies.

## 3. 64 KB Shared Memory Layout (`zc_accel_uapi.h`)

| Byte Offset | Size | Structure | Purpose |
| :--- | :--- | :--- | :--- |
| `0x0000 – 0x003F` | 64 B | `struct zc_shm_header` | Control block (`magic`, `head`, `tail`, `doorbel_count`). Padded to 1 cache line. |
| `0x0040 – 0x403F` | 16,384 B | `struct zc_cmd_desc[256]` | Lock-free SPSC ring buffer (256 slots x 64 B cache line each). |
| `0x4040 – 0xFFFF `| 49,088 B | Raw Payload Region | Zero-copy tensor tiles and data frames referenced by `src_offset` / `dst_offset`. |

## 4. Producer-Consumer Execution Flow
1. **Payload & Descriptor Write:** User Space writes tensor data into the payload region and populates slot `head & 255`
2. **Store Barrier:** User Space executes `std::atomic_thread_fence(std::memory_order_release)` so all payload bytes reach DRAM before updating `head`.
3. **Doorbell:** User Space invokes `ioctl(fd, ZC_IOC_DOORBELL)`.
4. **Kernel Dispatch:** `zc_accel_kmd.ko` executes `smp_mb()`, consumes descriptors up to `hea(d`, dispatches work, and updates `tail`.

## 5. Pluggable Compute Backends
* **`cude_t2000` (`sm_75`):** 32x32 Shared-Memory (SRAM) tiled GEMM + 2_stream async PCIe DMA pipelining (`cudaMallocHost` + `cudaMemcpyAsync`).
* **`tt_sim` (`tt-meatal`):** Tenstorrent Tensix core data-movement + compute kernel simulation.
* **`cpu_riscv`:** Portable multi-threaded CPU / RISC-V fallback beckend.