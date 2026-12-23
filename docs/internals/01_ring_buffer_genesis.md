# Architectural Spec 01: Queue Genesis & Lock-Free SPSC Ring Buffer

## 1. Problem Statement
In `zc-accel-stack`, **User Space (Producer)** generates command descriptors (`struct zc_cmd_desc`) asynchronously while **Kernel Space / Hardware (Consumer)** drains them.
* **Constraint 1:** Zero dynamic heap allocation (`new`/`malloc`) on the hot path.
* **Constraint 2:** Zero mutex locks (`pthread_mutex_t` / `spinlock`) to prevent priority inversion and kernel context-switch overhead.
* **Constraint 3:** $O(1)$ deterministic enqueue and dequeue time.

---

## 2. Data Structure Evolution (Genesis)

### Stage 1: Naive Linear Array (Why It Fails)
* Removing an item from index `0` requires shifting all remaining elements left (`memmove`), costing $O(n)$ CPU cycles and thrashing the L1 data cache.

### Stage 2: Two-Pointer Linear Queue (Why It Fails)
* Introducing `head` (write index) and `tail` (read index) achieves $O(1)$ insertion and removal, but indices grow monotonically (`0,1,2...`), exhausting bounded physical RAM.

### Stage 3: Modulo Circular Buffer (`% N`)
* Wrapping indices back to `0` at capacity `N` reuses fixed physical memory:
  $$\text{next\_idx} = (\text{idx} + 1) \bmod N$$
* **Hardware Bottleneck:** On x86, ARM Cortex-A, and RISC-V, integer modulo compiles to a hardware division instruciotn (`div` / `rem`), taking **10-40 CPU clock cycles**.

### Stage 4: Power-of-2 Bitmask Ring Buffer (`& (N - 1)`)
* By constraining capacity $N$ to a power of two ($N = 2^8 = 256$), $N - 1 = 255 = \text{0xFF} = \text{0b1111\_1111}$.
* Wrapping reduces to a **1-cycle bitwise AND** instruction:
  $$\text{next\_idx} = (\text{idx} + 1) \ \& \ (N - 1)$$

---

## 3. Lock-Free SPSC Ownership & Invariants
Because there is strictly **Single-Producer (User Space)** and **Single-Consumer (Kernel/Device)**:
* **Exclusive Write Ownership:** Only the Producer mutates `head`. Only the Consumer mutates `tail`. Neither side ever writes to the other's index.
* **Empty Invariant:** `head == tail`
* **Full Invariant:** `((head + 1) & (N - 1)) == tail` (1 slot kept open to distinguish Full from Empty without a shared counter variable).

---

## 4. UML Class & Memory Ownership Diagram

```mermaid
classDiagram
    class zc_shm_header {
        +uint32_t magic
        +uint32_t version
        +uint32_t ring_capacity
        +uint32_t doorbell_count
        +volatile uint32_t head
        +volatile uint32_t tail
        -uint8_t reserved[40]
    }

    class zc_cmd_desc {
        +uint32_t opcode
        +uint32_t flags
        +uint32_t src_offset
        +uint32_t dst_offset
        +uint32_t length
        +uint32_t status
        +uint64_t timestamp_ns
        -uint8_t reserved[32]
    }

    class UserSpaceProducer {
        -zc_shm_header* hdr_
        -zc_cmd_desc* ring_
        +bool try_push(const zc_cmd_desc& cmd)
        +void ring_doorbell()
    }

    class KernelConsumer {
        -zc_shm_header* hdr
        -zc_cmd_desc* ring
        +void on_doorbell_ioctl()
        -void process_descriptor(zc_cmd_desc* desc)
    }

    zc_shm_header "1" *-- "256" zc_cmd_desc : governs indices of
    UserSpaceProducer --> zc_shm_header : writes head (Release)
    UserSpaceProducer --> zc_cmd_desc : writes slot[head]
    KernelConsumer --> zc_shm_header : writes tail (Acquire/Release)
    KernelConsumer --> zc_cmd_desc : reads slot[tail]
```

---

## 5. UML Sequence Diagram: Zero-Copy Submission & Doorbell Flow

```mermaid
sequenceDiagram
    autonumber
    actor App as User C++ App (Ring 3 / EL0)
    participant SHM as 64KB Pinned DRAM (mmap)
    participant KMD as zc_accel_kmd.ko (Ring 0 / EL1)

    Note over App,KMD: Initialization Phase
    App->>KMD: open("/dev/zc_accel0")
    App->>KMD: mmap(64KB) -> remap_pfn_range()
    KMD-->>App: Returns User Virtual Pointer (0-copy)

    Note over App,KMD: Hot Path (Producer -> Consumer)
    App->>SHM: Check full: ((head + 1) & 255) != tail
    App->>SHM: Write payload bytes + descriptor at ring[head]
    Note right of App: std::atomic_thread_fence(release)
    App->>SHM: Update head = (head + 1) & 255
    App->>KMD: ioctl(ZC_IOC_RING_DOORBELL)
    Note right of KMD: smp_mb() full memory barrier
    KMD->>SHM: Read descriptors from tail to head
    KMD->>SHM: Advance tail = head
    KMD-->>App: Return 0 from ioctl
```
