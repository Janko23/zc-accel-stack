# Systems, Kernel & Hardware Glossary (`zc-accel-stack`)

A quick-reference dictionary of every acronym used across this repository, bridging **Embedded RTOS / MCU**, **Linux Kernel Internals**, and **AI Accelerator / GPU** architectures.

## 1. CPU Privilege Levels & Execution Modes

| Acronym | Full Name | Meaning & Cross-Architecture Equivalent |
| :--- | :--- | :--- |
| **Ring 0 / Ring 3** | x86 Protection Rings | **Ring 0** - Privileged OS Kernel Mode (`EL1` on ARM, `S-MODE` on RISc-V). **Ring 3** - Unprivileged User Space (`EL0` on ARM, `U-Mode` on `RISC-V).|
| **EL0-EL3** | Exception Levels (ARMv8) | **EL0**: User apps. **EL1**: Embedded Linux Kernel. **EL2**: Hypervisor. **EL3**: ARM TrustZone / Secure Monitor. |
| **MMU** | Memory Management Unit | Hardware unit inside the CPU that translates **Virtual Addresses** into **Physical RAM Addresses** using page tables and enforces memory isolation between processes. |
| **TLB** | Translation Lookaside Buffer | Ultra-fast hardware cache inside the MMU storing recent virtual-to-physical page translation. |
| **ISR** | Interrupt Service Routine | Hardware interrupt handler function triggered asynchronously by a peripheral or PCIe device. |

---

## 2. Memory, Bus & Hardware Interfaces

| Acronym | Full Name | Meaning & Cross-Architecture Equivalent |
| :--- | :--- | :--- |
| **DMA** | Direct Memory Access | Hardware engine that transfers bulk data between RAM and peripherals (SSD, GPU, AI chip) without tying up CPU cores. 
| **MMIO** | Memory-Mapped I/O | Hardware control registers mapped to physical memory addresses; accessed in C via `volatile` pointers or `read()` / `write()`. |
| **BAR** | Base Address Register | PCIe configuration register defining where a devices's MMIO control registers or VRAM sit in physical CPU address space. |
| **PFN** | Page Frame Number | Index of a physical 4 KB RAM page (`physical_address >> 12`). Used by by `remap_pfn_range()` to map physical pages into User Space. |
| **VMA** | Virtual Memory Area | Kernel struct (`vm_area_struct`) representing a contiguous virtual address range inside a user process (`mmap` region, stack, heap). |
| **SHM** | Shared Memory | Physical RAM pages mapped simultaneously into two worlds (e.g., User Space + Kernel SPace, or Cortex-A + Cortex-M). |
| **SMP** | Symmetric Multiprocessing | Multi-core CPU architecture where multiple cores share main memory (requires memory barriers like `smp)mb()` to coordinate cache visibility). |
| **NoC** | Network-on-Chip | On-die packet-switched interconnect routing data between cores and SRAM tiles (used in Qualcomm SoCs and Tenstorrent's 2D-Torus Tensix grid). |
| **MSI-X** | Message Signaled Interrupts (Extended) | Modern PCIe interrupt mechanism where a device writes a 32-bit value to a special memory address to trigger a CPU interrupt vector without physical IRQ wires. |

---

## 3. Linux Kernel, Boot & Storage

| Acronym | Full Name | Meaning & Cross-Architecture Equivalent |
| :--- | :--- | :--- |
| **KMD** | Kernel Mode Driver | Privileged driver running in Ring 0 / EL1 (e.g., `zc_accel_kmd.ko` or Tenstorrent's `tt-kmd`). |
| **UMD** | User Mode Driver | User-Space C++ runtime library talking to the KMD via `mmap` and `ioctl` (e.g., `libzc_accel` or Tenstorrent's `tt-umd`). |
| **UAPI** | User-Space API | Shared C header (`ac_accel_uapi.h`) defining the binary struct layouts and `ioctl` codes agreed upon bt both Kernel Space and User Space. |
| **VFS** | Virtual File System | Kernel abstraction layer allowing uniform syscalls (`open`, `read`, `mmap`, `ioctl`) across filesystems and `/dev` characte devices. |
| **IOCTL** | Input/Output Control | Syscall (`ioctl()`) used to send custom device-specific control commands ("doorbells") to a kernel driver. |
| **UEFI** | Unified Extensible Firmware Interface | Modern PC boot firmware that initializes DDR RAM/PCIe and loads the bootloader (`grubx64.efi`) from a FAT32 partition (`/boot/efi`). |
| **UUID** | Universally Unique Identifier | 128-bit ID stored in a filesystem's superblock so `/etc/fstab` mounts the exact right disk even if `/dev/nvme0` and `dev/nvme1` swap names across reboots. |

---

## 4. Data Structures, Concurency & AI Compute

| Acronym | Full Name | Meaning & Cross-Architecture Equivalent |
| :--- | :--- | :--- |
| **SPSC** | Single-Producer Single-Consumer | Lock-free circular queue with strictly one writer (`head`) and one reader (`tail`), requiring zero mutex locks. |
| **FIFO** | First-In, First-Out | Standard queue ordering where the oldest enqueued item is processed first. |
| **RAII** | Resource Acquisition Is Initialization | C++ idiom tying resource lifetime (file descriptors, `mmap` pointers, GPU memory) to object constructors/destructors so leaks are impossible |
| **GEMM** | General Matrix Multiplication | Core linear algebra operation ($C = \alpha AB + \beta C$) powering neural networks; optimized via 32x32 SRAM tiling. |
| **SIMT** | Single Instruction, Multiple Threads | NVIDIA GPU execution model where 32 threads (a warp) execute the same instruction in lockstep across different data elements. |
| **SRAM / VRAM** | Static RAM / Video RAM | **SRAM**: Ultra-fast, tiny on-chip scratchpad memory (L1/Shared Memory). **VRAM**: High-capacity, slower off-chip GPU memory (GDDR6). |
| **KV-Cache** | Key-Value Cache | Stored attention tensors from previous tokens during LLM inference; pruned dynamically via ring-buffer eviction to save memory. |