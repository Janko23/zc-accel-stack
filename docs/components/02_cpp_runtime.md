# Component Spec 02: C++20 User-Space Host Runtime (`runtime/`)

## 1. Component Role & Design Principles
The User-Space Runtime (`libzc_accel`) provides a zero-overhead, type-safe C++20 abstraction over `/dev/zc_accel0`.
* **RAII Resource Ownership:** File descriptors (`open`) and virtual memory mappings (`mmap`) are strictly tied to C++ object lifetimes (destructors automatically call `munmap` and `close`). Move-only semantics (`= delete` copy constructor) prevent double-free or dangling pointer bugs.
* **Zero-Allocation Hot Path:** After initialization, pushing commands and writing payloads to the 64 KB shared buffer executes zero heap allocations (`new`/`malloc`) and zero data copies.
* **Explicit C++20 Memory Ordering:** Uses `std::atomic_ref` with `std::memory_order_acquire` and `std::memory_order_release` to enforce hardware store/load ordering across cores without mutex locks.

---

## 2. UML Class Diagram (`DeviceHandle` & `SpscRingBuffer`)

```mermaid
classDiagram
    class DeviceHandle {
        -int fd_
        -void* mapped_ptr_
        -size_t mapped_size_
        +DeviceHandle(const std::string& dev_path)
        +~DeviceHandle()
        +DeviceHandle(const DeviceHandle&) = delete
        +DeviceHandle& operator=(const DeviceHandle&) = delete
        +DeviceHandle(DeviceHandle&& other) noexcept
        +void ring_doorbell()
        +uint64_t get_doorbell_stats() const
        +void reset_ring()
        +void* raw_shm_ptr() const noexcept
    }

    class SpscRingBuffer {
        -zc_shm_header* hdr_
        -zc_cmd_desc* ring_
        -uint8_t* payload_base_
        -size_t payload_capacity_
        +SpscRingBuffer(void* shm_base, size_t total_size)
        +bool try_push(const zc_cmd_desc& desc) noexcept
        +uint32_t compact_nops_inplace() noexcept
        +uint8_t* payload_ptr(uint32_t offset) noexcept
        +uint32_t pending_count() const noexcept
    }

    class AccelRuntime {
        -DeviceHandle device_
        -SpscRingBuffer ring_
        +AccelRuntime(const std::string& dev_path)
        +bool submit_command(uint32_t opcode, std::span~const uint8_t~ data)
        +void flush_doorbell()
    }

    AccelRuntime *-- DeviceHandle : owns (RAII)
    AccelRuntime *-- SpscRingBuffer : manages view over mmap
    DeviceHandle ..> SpscRingBuffer : provides mapped_ptr_
```

---

## 3. UML Sequence Diagram: RAII Lifecycle & Zero-Copy Submission

```mermaid
sequenceDiagram
    autonumber
    actor Main as C++ Application
    participant RT as AccelRuntime
    participant Dev as DeviceHandle (RAII)
    participant Ring as SpscRingBuffer
    participant KMD as /dev/zc_accel0 (Ring 0)

    Note over Main,KMD: Construction Phase (RAII Acquisition)
    Main->>RT: AccelRuntime("/dev/zc_accel0")
    RT->>Dev: DeviceHandle("/dev/zc_accel0")
    Dev->>KMD: open() -> returns fd_
    Dev->>KMD: mmap(64KB, PROT_READ|PROT_WRITE, MAP_SHARED)
    KMD-->>Dev: Returns mapped_ptr_ (User VMA -> Kernel PFN)
    RT->>Ring: SpscRingBuffer(mapped_ptr_, 64KB)
    Ring->>Ring: Validate hdr_->magic == 0x5A434143 ("ZCAC")

    Note over Main,KMD: Execution Phase (Zero-Copy Hot Path)
    Main->>RT: submit_command(OP_GEMM_TILE, payload_span)
    RT->>Ring: std::memcpy(payload_ptr(offset), data)
    RT->>Ring: try_push(desc) [atomic store-release on head]
    Main->>RT: flush_doorbell()
    RT->>Dev: ring_doorbell() -> ioctl(ZC_IOC_RING_DOORBELL)
    Dev->>KMD: Kernel drains ring & advances tail

    Note over Main,KMD: Destruction Phase (Deterministic Cleanup)
    Main->>RT: ~AccelRuntime() (Scope exit)
    RT->>Dev: ~DeviceHandle() -> munmap() + close(fd_)
```

---

## 4. Key Algorithms & C++20 Mechanics Inside `runtime/`

1. **Dual-Cursor In-Place Stream Compaction (`compact_nops_inplace` — LeetCode 283):**
   * Before ringing the doorbell on a batch of queued descriptors, scans uncommitted entries `[tail, head)` with `read_idx` and `write_idx`, compacting active commands (`opcode != 0`) forward in $O(n)$ time and $O(1)$ space so the hardware consumer never wastes cycles decoding `NOP` descriptors.
2. **Safe Memory Slices (`std::span<const uint8_t>`):**
   * Replaces raw `(const void* ptr, size_t len)` C-style pairs with C++20 `std::span` to eliminate out-of-bounds buffer overflows at compile/runtime.
3. **Cache-Line Pointer Arithmetic:**
   * `hdr_ = reinterpret_cast<zc_shm_header*>(shm_base)` (`Offset 0x0000`)
   * `ring_ = reinterpret_cast<zc_cmd_desc*>(static_cast<uint8_t*>(shm_base) + sizeof(zc_shm_header))` (`Offset 0x0040`)
   * `payload_base_ = static_cast<uint8_t*>(shm_base) + sizeof(zc_shm_header) + (256 * sizeof(zc_cmd_desc))` (`Offset 0x4040`)
