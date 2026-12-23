# Architectural Spec 02: Atomic Data Structures & Systems Algorithms

## 1. Purpose
This specification defines the foundational ("atomic") data structures and algorithms used across `zc-accel-stack`—from Ring-0 Linux Kernel device tracking (`C`) to User-Space C++20 runtime scheduling and KV-Cache memory management. Each component maps directly to a canonical systems & interview pattern.

---

## 2. Atomic Unit A: Hardware Stack & RAII Scope Guards (LIFO)

### Hardware & Memory Mechanics
* **Structure:** Contiguous virtual memory region governed by a single CPU register (`rsp` on x86_64, `sp` on ARM64/RISC-V).
* **Operations ($O(1)$):** `push` decrements `sp` (`sp -= sizeof(T)`); `pop` increments `sp` (`sp += sizeof(T)`). Zero fragmentation, 100% L1 cache hot.
* **System Role:** Manages function call frames, local descriptors, and deterministic **RAII** cleanup (`DeviceHandle` automatically closes `/dev/zc_accel0` and unmaps `mmap` pages when popped off the stack).
* **Interview Pattern:** *LeetCode 20 (Valid Parentheses)*, *LeetCode 155 (Min Stack)*.

---

## 3. Atomic Unit B: Intrusive Doubly-Linked List (`struct list_head`)

### Why Standard Linked Lists Fail in Kernel Space
* Standard `std::list<T>` allocates a separate heap wrapper node (`new Node{T, prev, next}`) for every element—causing heap fragmentation and non-deterministic `kmalloc` latency.
* **Intrusive Solution (Linux Kernel Standard):** Embed `prev` and `next` pointers **inside** the payload struct itself. Insertion and removal take **$O(1)$** pointer swaps with **zero dynamic memory allocation**.

### UML Class Diagram: Kernel Client Tracking (`zc_accel_kmd.c`)

```mermaid
classDiagram
    class list_head {
        +list_head* next
        +list_head* prev
    }

    class zc_client_ctx {
        +pid_t pid
        +uint64_t mapped_bytes
        +uint64_t submitted_cmds
        +list_head list_node
    }

    class ZcDriverState {
        +list_head active_clients_head
        +spinlock_t clients_lock
        +void on_open(pid_t pid)
        +void on_release(zc_client_ctx* ctx)
    }

    ZcDriverState "1" *-- "0..*" zc_client_ctx : links via container_of()
    zc_client_ctx *-- list_head : embeds
```

* **Key C Macro (`container_of`):** Given a pointer to `list_node`, Linux computes the base address of `struct zc_client_ctx` at compile time using `offsetof()`:
  $$\text{base\_ptr} = (\text{char} *)\text{member\_ptr} - \text{offsetof}(\text{struct zc\_client\_ctx}, \text{list\_node})$$
* **Interview Pattern:** *LeetCode 206 (Reverse Linked List)*, *LeetCode 146 (LRU Cache — combining Hash Map + Doubly-Linked List)*.

---

## 4. Atomic Unit C: Hash Map (`O(1)` Lookup Table)

### Memory Mechanics & Bitmask Bucketing
* **Structure:** Fixed power-of-2 bucket array (`2^k` slots) indexed via `hash(key) & (num_buckets - 1)` with intrusive chaining (`hlist_head` in Linux Kernel) or open addressing (flat array in User Space for cache locality).
* **Complexity:** $O(1)$ average lookup, insertion, and deletion; $O(n)$ worst-case collision chain.
* **System Role:** Maps `token_id -> kv_cache_slot` in User Space and `PID -> zc_client_ctx` in Kernel Space.
* **Interview Pattern:** *LeetCode 1 (Two Sum)*, *LeetCode 146 (LRU Cache)*.

---

## 5. Atomic Unit D: Binary Min-Heap / Priority Queue (`KV-Cache Eviction`)

### Flat-Array Tree Mapping (Zero Pointers!)
* **Problem:** On a 4 GB VRAM GPU (Quadro T2000), long LLM sequences exhaust VRAM. We must evict tokens with the **lowest cumulative attention score** in $O(\log n)$ time while preserving initial "Attention Sink" tokens and a recent sliding window.
* **Memory Layout:** Stored inside a contiguous `std::vector<TokenEntry>` (cache-friendly, zero pointer overhead):
  * $\text{parent}(i) = \lfloor (i - 1) / 2 \rfloor$
  * $\text{left}(i) = 2i + 1$
  * $\text{right}(i) = 2i + 2$
* **Invariant:** `heap[parent(i)].attention_score <= heap[i].attention_score` (minimum score is always at `heap[0]`).

### UML Class & State Diagram: Hybrid KV-Cache Eviction Engine

```mermaid
classDiagram
    class TokenEntry {
        +uint32_t token_id
        +uint32_t buffer_slot
        +float attention_score
        +bool is_attention_sink
    }

    class KvCacheManager {
        -size_t capacity_
        -size_t sink_tokens_
        -vector~TokenEntry~ min_heap_
        -unordered_map~uint32_t, size_t~ index_map_
        +void insert_or_update(uint32_t token_id, float score)
        +uint32_t evict_lowest_score()
        -void sift_up(size_t idx)
        -void sift_down(size_t idx)
    }

    KvCacheManager "1" *-- "*" TokenEntry : manages in flat vector
```

* **Complexity:** Peek minimum = $O(1)$; Evict minimum (`pop`) = $O(\log n)$; Insert / Update score = $O(\log n)$.
* **Interview Pattern:** *LeetCode 215 (Kth Largest Element)*, *LeetCode 347 (Top K Frequent Elements)*, *LeetCode 146 (LRU Cache)*.

---

## 6. Atomic Unit E: In-Place Stream Compaction & Scatter-Gather Merging

### 1. Dual-Cursor Stream Compaction (*LeetCode 283: Move Zeroes*)
* **System Role:** Before ringing the `ioctl` doorbell, the runtime strips `NOP` (`opcode == 0`) descriptors in-place inside the ring buffer using `read_ptr` and `write_ptr` in a single $O(n)$ pass ($O(1)$ extra space).

### 2. DMA Scatter-Gather Interval Merging (*LeetCode 56: Merge Intervals*)
* **System Role:** When user tensors span multiple physical memory ranges `[start_phys, end_phys]`, the runtime sorts descriptors by physical address ($O(n \log n)$) and merges contiguous ranges (`curr.start <= prev.end`) into a single large PCIe DMA transfer to maximize bus burst efficiency.

---

## 7. Master Summary Matrix

| Data Structure / Algorithm | Time Complexity (Avg) | Space Complexity | Kernel / Runtime File | LeetCode Equivalent |
| :--- | :--- | :--- | :--- | :--- |
| **Stack + RAII** | $O(1)$ push/pop | $O(1)$ | `runtime/device_handle.hpp` | LC 20, LC 155 |
| **SPSC Ring Buffer** | $O(1)$ push/pop | $O(N)$ fixed | `include/zc_accel_uapi.h` | LC 622 |
| **Intrusive Linked List** | $O(1)$ insert/del | $O(1)$ overhead | `kmd/zc_accel_kmd.c` | LC 206, LC 146 |
| **Hash Map** | $O(1)$ lookup | $O(N)$ | `runtime/kv_cache.hpp` | LC 1, LC 146 |
| **Binary Min-Heap** | $O(\log N)$ push/pop | $O(N)$ flat array | `runtime/kv_cache.hpp` | LC 215, LC 347 |
| **Dual-Pointer Compaction** | $O(N)$ scan | $O(1)$ in-place | `runtime/ring_buffer.hpp` | LC 283 |
| **Interval Merging** | $O(N \log N)$ | $O(1)$ in-place | `runtime/dma_planner.hpp` | LC 56 |
