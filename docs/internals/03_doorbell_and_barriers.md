# Architectural Spec 03: Hardware Doorbells, Out-of-Order CPUs & Memory Barriers

## 1. Problem Statement
In a zero-copy shared-memory architecture (`mmap`), data payloads and ring indices (`head`, `tail`) are written to standard cacheable DRAM rather than passed through kernel copy routines (`copy_from_user()`). This introduces two fundamental systems challenges:
1. **Notification Problem:** How does the Consumer (Kernel Driver or PCIe Accelerator) know new descriptors arrived in RAM without burning 100% CPU in a spin-wait loop? -> **The Doorbell Mechanism**.
2. **Visibility & Reordering Problem:** Modern compilers and superscalar out-of-order CPU pipelines aggressively reorder memory loads and stores. Without explicit ordering constraints, the Consumer can observe `head` increment *before* the descriptor payload bytes actually land in DRAM. -> **Memory Barriers (`Acquire` / `Release`)**.

---

## 2. The Doorbell Mechanism (Control Path vs. Data Path)

A **Doorbell** decouples **bulk data movement** (high bandwidth, asynchronous) from **execution triggering** (tiny, synchronous notification):

| Implementation | How It Works | Used In |
| :--- | :--- | :--- |
| **Syscall Doorbell (`ioctl`)** | User Space writes bulk descriptors into `mmap`'d DRAM, then executes `ioctl(fd, ZC_IOC_RING_DOORBELL)`. The CPU traps from `Ring 3 (EL0)` into `Ring 0 (EL1)` so the kernel driver wakes up and drains the ring. | `zc-accel-stack` (`zc_accel_kmd.ko`), standard Linux character drivers. |
| **MMIO PCIe Doorbell** | User Space writes descriptors into pinned host DMA RAM, then writes a 32-bit `head` value directly to a `volatile` **BAR0 MMIO register** (`writel(head, db_reg)`). The PCIe root complex routes a posted Memory Write TLP straight to the device's DMA engine with **zero OS kernel involvement** ("Kernel Bypass"). | Tenstorrent Wormhole/Blackhole (`tt-umd`), NVMe submission queues, RDMA/DPDK. |
| **Hardware Mailbox / IRQ** | Cortex-A writes shared RAM on the NoC, then writes to an IPC Mailbox register to trigger an NVIC interrupt on Cortex-M. | Automotive Qualcomm NAD (Cortex-A Linux <-> Cortex-M RTOS). |

---

## 3. Why Out-of-Order Execution Breaks Lock-Free Rings

Consider a Producer writing a command descriptor and advancing `head`:

```cpp
ring[head].opcode = OP_GEMM_TILE;   // Store A (Data)
ring[head].length = 4096;           // Store B (Data)
hdr->head         = next_head;      // Store C (Publish Flag)
```

### What Can Go Wrong Without Barriers
1. **Compiler Reordering (`-O2` / `-O3`):** The compiler sees no data dependency between `ring[head]` and `hdr->head` and may emit assembly storing `hdr->head` *first*.
2. **CPU Store Buffer Reordering (Weak Memory Models):** On **ARM Cortex-A** and **RISC-V** (weakly ordered architectures), Store A and Store B may sit inside a CPU core's local **Store Buffer** waiting for cache-line ownership (MESI invalidation), while Store C (`hdr->head`) hits an already-owned cache line and becomes visible to other cores or PCIe DMA *first*.
3. **Result:** The Consumer reads `ring[head]` while `opcode` and `length` still contain stale garbage from a previous cycle.

---

## 4. Memory Barrier Semantics (`Release` -> `Acquire` Pairing)

To guarantee strict causality across cores and PCIe buses without mutex locks, we enforce a **Release-Acquire** synchronization pair:

* **Producer (`Store-Release` Barrier):**
  * Guarantees all prior memory writes (`Store A`, `Store B`) are globally visible in cache/DRAM **before** `hdr->head` (`Store C`) becomes visible.
  * *User Space (C++20):* `std::atomic_ref<uint32_t>(hdr->head).store(next_head, std::memory_order_release);`
  * *Kernel Space (C):* `smp_store_release(&hdr->head, next_head);`
* **Consumer (`Load-Acquire` Barrier):**
  * Guarantees that once the Consumer reads the updated `hdr->head`, all subsequent reads of `ring[tail]` observe the fresh payload data written before the Producer's `Release`.
  * *Kernel Space (C):* `uint32_t current_head = smp_load_acquire(&hdr->head);` (or full barrier `smp_mb()`).

### Cross-Architecture Hardware Barrier Instructions

| Barrier Type | x86_64 (TSO) | ARMv8 Cortex-A (NAD) | RISC-V (`rv64gc` / Tenstorrent) |
| :--- | :--- | :--- | :--- |
| **Compiler Barrier Only** | `asm volatile("" ::: "memory")` | `asm volatile("" ::: "memory")` | `asm volatile("" ::: "memory")` |
| **Store-Release** | Compiler barrier (`mov` has implicit release) | `stlr` (Store-Release Register) | `fence rw, w` + `sw` |
| **Load-Acquire** | Compiler barrier (`mov` has implicit acquire) | `ldar` (Load-Acquire Register) | `lw` + `fence r, rw` |
| **Full Hardware Fence** | `mfence` / `lock addl $0, (%rsp)` | `dmb ish` (Data Memory Barrier) | `fence rw, rw` |

---

## 5. UML Sequence Diagram: Barrier & Doorbell Handshake

```mermaid
sequenceDiagram
    autonumber
    participant Prod as User C++ Producer (Core 0 / EL0)
    participant SB as CPU Store Buffer & L1 Cache
    participant DRAM as Shared Pinned RAM (mmap)
    participant KMD as Kernel Driver (Core 1 / EL1)

    Note over Prod,DRAM: 1. Data Payload Phase
    Prod->>SB: Write payload + ring[head] fields
    Note right of Prod: Store-Release Barrier (fence rw, w)
    SB->>DRAM: Flush all pending descriptor writes to coherency domain

    Note over Prod,DRAM: 2. Publication Phase
    Prod->>DRAM: Atomic Store-Release: hdr->head = next_head

    Note over Prod,KMD: 3. Notification Phase (Doorbell)
    Prod->>KMD: ioctl(fd, ZC_IOC_RING_DOORBELL) [syscall / ecall]
    Note right of KMD: Load-Acquire / smp_mb() Barrier
    KMD->>DRAM: Read hdr->head (guaranteed to see fresh payload)
    loop While tail != head
        KMD->>DRAM: Read ring[tail] & dispatch compute/DMA
        KMD->>DRAM: Advance tail = (tail + 1) & 255
    end
    KMD-->>Prod: Return 0 (Doorbell acknowledged)
```

---

## 6. UML State Machine: Descriptor Lifecycle

```mermaid
stateDiagram-v2
    [*] --> FREE : Ring initialized (head == tail)
    FREE --> WRITING : Producer claims slot[head]
    WRITING --> COMMITTED : Store-Release updates head
    COMMITTED --> IN_FLIGHT : Doorbell ioctl rings KMD
    IN_FLIGHT --> COMPLETED : KMD/GPU processes & updates status
    COMPLETED --> FREE : Consumer advances tail (slot reclaimed)
```
